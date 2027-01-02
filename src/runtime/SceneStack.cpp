#include <tina/runtime/SceneStack.hpp>

#include <tina/asset/AssetErrors.hpp>
#include <tina/core/base/ScopeExit.hpp>

#include <exception>
#include <new>
#include <utility>

namespace Tina::Runtime {

Core::Result<SceneStack> SceneStack::Create(Asset::AssetSystem& assets)
{
    auto groups = Asset::AssetBundles::Create(assets);
    if (!groups) return Core::failure(std::move(groups.error()));
    return SceneStack{assets, std::move(*groups)};
}

SceneStack::SceneStack(Asset::AssetSystem& assets, Asset::AssetBundles groups)
    : m_assets(&assets), m_groups(std::move(groups)) {}

SceneStack::~SceneStack() noexcept
{
    if (m_busy || (m_assets && !m_assets->store().onOwnerThread())) std::terminate();
    m_busy = true;
    while (!m_entries.empty()) erase(m_entries.begin());
}

Asset::AssetSystem* SceneStack::prepareMove(SceneStack& other) noexcept
{
    if (other.m_busy || (other.m_assets && !other.m_assets->store().onOwnerThread())) std::terminate();
    return std::exchange(other.m_assets, nullptr);
}

SceneStack::SceneStack(SceneStack&& other) noexcept
    : m_assets(prepareMove(other)), m_groups(std::move(other.m_groups)), m_entries(std::move(other.m_entries)) {}

Core::Status SceneStack::check(bool mutating) const
{
    if (!m_assets) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if (!m_assets->store().onOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (mutating && m_busy) return Core::failure(Core::CoreErrorCode::AlreadyExists, "Scene mutation in progress");
    return Core::success();
}

Core::Status SceneStack::begin(Core::u64 key, SceneLoadMode mode,
                              std::span<const Core::AssetId> dependencies, Populate populate, int priority)
try {
    if (auto status = check(); !status) return status;
    if (!key || !populate || mode > SceneLoadMode::Persistent) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if (m_entries.contains(key)) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    const auto it = m_entries.try_emplace(key).first;
    auto rollback = Core::makeScopeExit([&]() noexcept { m_entries.erase(it); });
    if (!dependencies.empty()) {
        if (auto status = m_groups.queue(key, dependencies, priority); !status) return status;
        it->second.group = true;
    }
    it->second.mode = mode;
    it->second.populate = std::move(populate);
    rollback.release();
    return Core::success();
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }

Core::Result<Asset::AssetPumpStats> SceneStack::pump(Core::u32 budget)
{
    if (auto status = check(); !status) return Core::failure(std::move(status.error()));
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    return m_groups.pump(budget);
}

Core::Result<Asset::BundleProgress> SceneStack::progress(Core::u64 key) const
{
    if (auto status = check(false); !status) return Core::failure(std::move(status.error()));
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    if (it->second.group) return m_groups.progress(key);
    return Asset::BundleProgress{};
}

Core::Result<SceneLoadStatus> SceneStack::loadStatus(Core::u64 key) const
{
    if (auto status = check(false); !status) return Core::failure(std::move(status.error()));
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    const auto ready = progress(key);
    if (!ready) return SceneLoadStatus{.phase = SceneLoadPhase::Failed, .error = ready.error().code};
    if (it->second.populationError)
        return SceneLoadStatus{.phase = SceneLoadPhase::Failed, .dependencies = *ready, .error = it->second.populationError};
    return SceneLoadStatus{.phase = it->second.world ? SceneLoadPhase::Active :
        (ready->complete() ? SceneLoadPhase::Ready : SceneLoadPhase::Loading), .dependencies = *ready};
}

Core::Status SceneStack::commit(Core::u64 key)
try {
    if (auto status = check(); !status) return status;
    auto ready = progress(key);
    if (!ready) return Core::failure(std::move(ready.error()));
    if (!ready->complete()) return Core::failure(Asset::AssetErrorCode::AssetNotReady);
    auto& entry = m_entries.at(key);
    if (entry.world) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    entry.populationError.reset();
    auto candidate = Scene::World::Create({.initialEntityReserve = 0});
    if (!candidate) { entry.populationError = candidate.error().code; return Core::failure(std::move(candidate.error())); }
    if (auto status = entry.populate(*candidate, *m_assets); !status) {
        entry.populationError = status.error().code; return status;
    }
    if (auto status = candidate->updateWorldTransforms(); !status) {
        entry.populationError = status.error().code; return status;
    }
    entry.world.emplace(std::move(*candidate));
    entry.populate = {};
    if (entry.mode == SceneLoadMode::Replace) {
        for (auto it = m_entries.begin(); it != m_entries.end();) {
            auto current = it++;
            if (current->first != key && current->second.mode != SceneLoadMode::Persistent) erase(current);
        }
    }
    return Core::success();
} catch (const std::bad_alloc&) {
    if (const auto it = m_entries.find(key); it != m_entries.end()) it->second.populationError = Core::CoreErrorCode::OutOfMemory;
    return Core::failure(Core::CoreErrorCode::OutOfMemory);
} catch (...) {
    if (const auto it = m_entries.find(key); it != m_entries.end()) it->second.populationError = Scene::SceneErrorCode::ConstructionFailed;
    return Core::failure(Scene::SceneErrorCode::ConstructionFailed);
}

Core::Status SceneStack::unload(Core::u64 key)
{
    if (auto status = check(); !status) return status;
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    erase(it);
    return Core::success();
}

Scene::World* SceneStack::world(Core::u64 key) noexcept
{
    if (!m_assets || !m_assets->store().onOwnerThread()) return nullptr;
    const auto it = m_entries.find(key);
    return it != m_entries.end() && it->second.world ? &*it->second.world : nullptr;
}

Core::Result<Asset::CacheTrimResult> SceneStack::trim(Core::u64 bytes)
{
    if (auto status = check(); !status) return Core::failure(std::move(status.error()));
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    return m_groups.trim(bytes);
}

void SceneStack::erase(std::map<Core::u64, Entry>::iterator it)
{
    const auto key = it->first;
    const bool group = it->second.group;
    // Remove the node before invoking user capture destructors. Reentrant reads
    // see a valid map; mutations stay blocked until this operation completes.
    auto removed = m_entries.extract(it);
    removed.mapped().world.reset();
    removed.mapped().populate = {};
    if (group) (void)m_groups.release(key);
}

} // namespace Tina::Runtime
