#include <tina/asset/AssetBundles.hpp>
#include <tina/asset/AssetErrors.hpp>
#include <algorithm>
#include <memory_resource>

namespace Tina::Asset {

Core::Result<AssetBundles> AssetBundles::Create(AssetSystem& assets)
{
    auto token = assets.acquireStableBorrow();
    if (!token) return Core::failure(std::move(token.error()));
    return AssetBundles{assets, std::move(*token)};
}

Core::Status AssetBundles::queue(Core::u64 key, std::span<const Core::AssetId> roots, int priority)
try {
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    if (!key || roots.empty() || !m_assets->catalog()) return Core::failure(AssetErrorCode::InvalidCatalogConfig);
    if (m_groups.contains(key)) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    // The plan is queue-time scratch; the owning group copies its IDs and sizes.
    auto plan = planCatalogLoads(*m_assets->catalog(), roots,
                                {.memoryResource = std::pmr::new_delete_resource()});
    if (!plan) return Core::failure(std::move(plan.error()));
    auto total = totalCookedFileBytes(*plan);
    if (!total) return Core::failure(std::move(total.error()));
    Group group;
    group.order = ++m_clock;
    group.priority = priority;
    group.total = *total;
    group.items.reserve(plan->size());
    for (const auto& row : *plan) group.items.push_back({row.assetId, row.cookedFileBytes});
    m_groups.emplace(key, std::move(group));
    return Core::success();
} catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed); }

Core::Status AssetBundles::reprioritize(Core::u64 key, int priority)
{
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    auto it = m_groups.find(key);
    if (it == m_groups.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    if (it->second.admitted) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    it->second.priority = priority;
    return Core::success();
}

Core::Result<AssetPumpStats> AssetBundles::pump(Core::u32 ioBudget, Core::usize admissionBudget)
try {
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    for (Core::usize i = 0; i < admissionBudget; ++i) {
        Group* next = nullptr;
        for (auto& pair : m_groups) {
            auto& group = pair.second;
            if (group.admitted || group.admissionFailure) continue;
            if (!next || group.priority > next->priority ||
                (group.priority == next->priority && group.order < next->order)) next = &group;
        }
        if (!next) break;
        std::vector<Core::AssetId> ids;
        ids.reserve(next->items.size());
        m_cache.reserve(m_cache.size() + next->items.size());
        for (auto& item : next->items) {
            ids.push_back(item.id);
            item.handle = m_assets->find(item.id).value_or(AssetHandle{});
        }
        auto handles = m_assets->request(ids);
        if (!handles) {
            if (handles.error().code == AssetErrorCode::AssetQueueBudgetExceeded && m_assets->pendingCount()) break;
            if (handles.error().code == AssetErrorCode::AllocationFailed ||
                handles.error().code == Core::CoreErrorCode::OutOfMemory)
                return Core::failure(std::move(handles.error()));
            next->admissionFailure.emplace(std::move(handles.error()));
            continue;
        }
        for (Core::usize j = 0; j < handles->size(); ++j) {
            auto& item = next->items[j];
            if (!item.handle) m_cache.push_back({(*handles)[j], ++m_clock});
            item.handle = (*handles)[j];
        }
        next->admitted = true;
    }
    auto stats = m_assets->pump(ioBudget);
    if (!stats) return Core::failure(std::move(stats.error()));
    for (auto& pair : m_groups) if (pair.second.admitted) {
        for (auto& item : pair.second.items) {
            const auto state = m_assets->state(item.handle);
            // Failure belongs to this consumer. Keep servicing other bundles.
            if (state == AssetLogicalState::Failed || state == AssetLogicalState::Unloaded ||
                state == AssetLogicalState::UnloadPending) continue;
            if (item.lease || !m_assets->tryGet(item.handle)) continue;
            auto lease = m_assets->acquire(item.handle);
            if (!lease) return Core::failure(std::move(lease.error()));
            item.lease = std::move(*lease);
        }
    }
    return stats;
} catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed); }

Core::Result<BundleProgress> AssetBundles::progress(Core::u64 key) const
try
{
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    const auto it = m_groups.find(key);
    if (it == m_groups.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    const auto& group = it->second;
    if (group.admissionFailure) return Core::failure(*group.admissionFailure);
    BundleProgress result{.total = group.items.size(), .totalBytes = group.total};
    if (group.admitted) for (const auto& item : group.items) {
        const auto state = m_assets->state(item.handle);
        if (state == AssetLogicalState::Failed) return Core::failure(AssetErrorCode::AssetFailed);
        if (state == AssetLogicalState::Unloaded || state == AssetLogicalState::UnloadPending)
            return Core::failure(AssetErrorCode::AssetUnloaded);
        if (item.lease) { ++result.ready; result.readyBytes += item.bytes; }
    }
    return result;
} catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed); }

Core::Status AssetBundles::release(Core::u64 key)
{
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    auto group = m_groups.find(key);
    if (group == m_groups.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    for (auto& item : group->second.items) {
        auto cached = std::ranges::find(m_cache, item.handle, &Cached::handle);
        if (cached != m_cache.end()) cached->lastUse = ++m_clock;
    }
    m_groups.erase(group);
    return Core::success();
}

Core::Result<CacheTrimResult> AssetBundles::trim(Core::u64 targetResidentBytes)
{
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    const auto& store = m_assets->store();
    CacheTrimResult result{.beforeBytes = store.residentCookedFileBytes()};
    std::ranges::sort(m_cache, {}, &Cached::lastUse);
    for (auto& entry : m_cache) {
        const auto state = m_assets->state(entry.handle);
        if (state == AssetLogicalState::Unloaded || state == AssetLogicalState::UnloadPending) { entry.handle = {}; continue; }
        if (store.leaseCount(entry.handle) || state == AssetLogicalState::Loading || state == AssetLogicalState::Queued ||
            state == AssetLogicalState::UploadQueued) continue;
        if (state != AssetLogicalState::Failed && store.residentCookedFileBytes() <= targetResidentBytes) continue;
        if (std::ranges::any_of(m_groups, [&](const auto& pair) {
            return std::ranges::find(pair.second.items, entry.handle, &Item::handle) != pair.second.items.end();
        })) continue;
        if (auto status = m_assets->unload(entry.handle); !status) return Core::failure(std::move(status.error()));
        entry.handle = {};
        ++result.evicted;
    }
    std::erase_if(m_cache, [](auto entry) { return !entry.handle; });
    result.afterBytes = store.residentCookedFileBytes();
    result.overBudget = result.afterBytes > targetResidentBytes;
    return result;
}

Core::Result<CatalogReloadResult> AssetBundles::applyPatch(std::string_view root, CatalogReloadConfig config)
{
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    if (!m_groups.empty()) return Core::failure(AssetErrorCode::CatalogReloadBusy);
    auto result = m_assets->reloadCatalog(root, config);
    if (result) for (const auto& migration : result->residentMigrations)
        for (auto& entry : m_cache) if (entry.handle && entry.handle == migration.previous) entry.handle = migration.current;
    return result;
}
} // namespace Tina::Asset
