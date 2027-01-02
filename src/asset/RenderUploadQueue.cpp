#include <tina/asset/RenderUploadQueue.hpp>

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetGpuMesh.hpp>
#include <tina/asset/AssetGpuShader.hpp>
#include <tina/asset/AssetGpuTexture.hpp>
#include <tina/asset/Mesh3DBindingRegistry.hpp>
#include <tina/asset/ShaderBindingRegistry.hpp>
#include <tina/asset/Sprite2DBindingRegistry.hpp>
#include <tina/core/base/ScopeExit.hpp>

#include <exception>
#include <limits>
#include <utility>

namespace Tina::Asset {

Core::Result<RenderUploadQueue> RenderUploadQueue::Create(AssetSystem& assets, Render::IRenderDevice& device)
{
    auto borrow = assets.acquireStableBorrow();
    if (!borrow) return Core::failure(std::move(borrow.error()));
    return RenderUploadQueue{assets, std::move(*borrow), device};
}
RenderUploadQueue::RenderUploadQueue(AssetSystem& assets, AssetSystemBorrow borrow, Render::IRenderDevice& device)
    : m_borrow(std::move(borrow)), m_assets(&assets), m_device(&device) {}

AssetSystem* RenderUploadQueue::prepareMove(RenderUploadQueue& other) noexcept
{
    if (other.m_busy || (other.m_assets && !other.m_assets->store().onOwnerThread())) std::terminate();
    return std::exchange(other.m_assets, nullptr);
}
RenderUploadQueue::RenderUploadQueue(RenderUploadQueue&& other) noexcept
    : m_borrow(std::move(other.m_borrow)), m_assets(prepareMove(other)), m_device(other.m_device),
      m_entries(std::move(other.m_entries)), m_clock(other.m_clock), m_stopping(other.m_stopping) {}
RenderUploadQueue::~RenderUploadQueue() noexcept
{
    if (m_assets && !shutdown()) std::terminate();
}
Core::Status RenderUploadQueue::check(bool mutating) const
{
    if (!m_assets) return Core::failure(AssetErrorCode::InvalidHandle);
    if (!m_assets->store().onOwnerThread()) return Core::failure(AssetErrorCode::WrongOwnerThread);
    if (mutating && m_busy) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    return Core::success();
}
Core::Status RenderUploadQueue::queue(Core::u64 key, AssetHandle asset, int priority)
try {
    if (auto result = check(); !result) return result;
    if (m_stopping || !key) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if (m_entries.contains(key)) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    const auto kind = m_assets->store().assetKind(asset);
    if (kind != AssetFormat::AssetKind::Texture2D && kind != AssetFormat::AssetKind::StaticMesh &&
        kind != AssetFormat::AssetKind::SkinnedMesh && kind != AssetFormat::AssetKind::Shader)
        return Core::failure(AssetErrorCode::InvalidHandle);
    if (m_clock == (std::numeric_limits<Core::u64>::max)()) return Core::failure(Core::CoreErrorCode::CapacityExceeded);
    Entry entry;
    entry.asset = asset; entry.kind = kind; entry.priority = priority; entry.order = m_clock + 1;
    m_entries.emplace(key, std::move(entry));
    ++m_clock;
    return Core::success();
} catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed); }

Core::Status RenderUploadQueue::reprioritize(Core::u64 key, int priority)
{
    if (auto result = check(); !result) return result;
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    if (m_stopping || it->second.phase != RenderUploadPhase::Pending) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    it->second.priority = priority;
    return Core::success();
}

Core::Result<RenderUploadPumpStats> RenderUploadQueue::pump(RenderUploadBudget budget)
try {
    if (auto result = check(); !result) return Core::failure(std::move(result.error()));
    if (m_stopping) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    m_busy = true;
    auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    RenderUploadPumpStats stats;
    Core::usize attempted = 0;
    while (!budget.uploads || attempted < budget.uploads) {
        Entry* next = nullptr;
        for (auto& [key, entry] : m_entries) {
            (void)key;
            if (entry.phase != RenderUploadPhase::Pending) continue;
            const auto state = m_assets->state(entry.asset);
            if (state == AssetLogicalState::Failed || state == AssetLogicalState::Unloaded || state == AssetLogicalState::UnloadPending) {
                entry.phase = RenderUploadPhase::Failed;
                entry.error = state == AssetLogicalState::Failed ? AssetErrorCode::AssetFailed : AssetErrorCode::AssetUnloaded;
                ++stats.failed;
                continue;
            }
            if (!m_assets->tryGet(entry.asset)) continue;
            if (!next || entry.priority > next->priority || (entry.priority == next->priority && entry.order < next->order)) next = &entry;
        }
        if (!next) break;
        const auto bytes = static_cast<Core::u64>(m_assets->tryGet(next->asset)->bytes().size());
        if (stats.uploaded && budget.cookedBytes && (stats.cookedBytes >= budget.cookedBytes ||
            bytes > budget.cookedBytes - stats.cookedBytes)) break;
        if (bytes > (std::numeric_limits<Core::u64>::max)() - stats.cookedBytes) return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        if (!next->lease) {
            auto lease = m_assets->acquire(next->asset);
            if (!lease) return Core::failure(std::move(lease.error()));
            next->lease = std::move(*lease);
        }
        ++attempted;
        Core::Status uploaded = Core::success();
        try {
        switch (next->kind) {
        case AssetFormat::AssetKind::Texture2D: {
            auto value = uploadTexture2DFromCooked(*m_device, *next->lease.get());
            if (value) next->texture = *value; else uploaded = Core::failure(std::move(value.error()));
            break;
        }
        case AssetFormat::AssetKind::StaticMesh:
        case AssetFormat::AssetKind::SkinnedMesh: {
            auto value = next->kind == AssetFormat::AssetKind::StaticMesh ?
                uploadStaticMeshFromCooked(*m_device, *next->lease.get()) : uploadSkinnedMeshFromCooked(*m_device, *next->lease.get());
            if (value) next->mesh = *value; else uploaded = Core::failure(std::move(value.error()));
            break;
        }
        case AssetFormat::AssetKind::Shader: {
            auto value = uploadShaderFromCooked(*m_device, *next->lease.get());
            if (value) next->shader = *value; else uploaded = Core::failure(std::move(value.error()));
            break;
        }
        default: uploaded = Core::failure(AssetErrorCode::InvalidHandle); break;
        }
        } catch (const std::bad_alloc&) {
            uploaded = Core::failure(AssetErrorCode::AllocationFailed);
        } catch (...) {
            uploaded = Core::failure(AssetErrorCode::AssetUploadFailed);
        }
        if (!uploaded) { next->phase = RenderUploadPhase::Failed; next->error = uploaded.error().code; ++stats.failed; continue; }
        next->phase = RenderUploadPhase::Uploaded;
        ++stats.uploaded; stats.cookedBytes += bytes;
        if (budget.cookedBytes && bytes > budget.cookedBytes) ++stats.oversized;
    }
    for (const auto& [key, entry] : m_entries) { (void)key; if (entry.phase == RenderUploadPhase::Pending) ++stats.pending; }
    return stats;
} catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed); }

Core::Result<RenderUploadStatus> RenderUploadQueue::status(Core::u64 key) const
{
    if (auto result = check(false); !result) return Core::failure(std::move(result.error()));
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    return RenderUploadStatus{it->second.phase, it->second.error};
}
Core::Status RenderUploadQueue::retry(Core::u64 key)
{
    if (auto result = check(); !result) return result;
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    if (m_stopping || it->second.phase != RenderUploadPhase::Failed) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    it->second.phase = RenderUploadPhase::Pending; it->second.error.reset();
    return Core::success();
}
Core::Result<RenderUploadQueue::Entry*> RenderUploadQueue::ready(Core::u64 key, AssetFormat::AssetKind kind)
{
    if (auto result = check(); !result) return Core::failure(std::move(result.error()));
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    if (m_stopping || it->second.kind != kind) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if (it->second.phase != RenderUploadPhase::Uploaded) return Core::failure(AssetErrorCode::AssetNotReady);
    return &it->second;
}
Core::Result<Core::u32> RenderUploadQueue::publishSpriteTexture(Core::u64 key, Sprite2DBindingRegistry& registry)
{
    auto entry = ready(key, AssetFormat::AssetKind::Texture2D);
    if (!entry) return Core::failure(std::move(entry.error()));
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    auto binding = registry.registerTextureBinding((*entry)->asset, (*entry)->texture);
    if (binding) m_entries.erase(key);
    return binding;
}
Core::Status RenderUploadQueue::publishMaterialTexture(Core::u64 key, Mesh3DBindingRegistry& registry)
{
    auto entry = ready(key, AssetFormat::AssetKind::Texture2D);
    if (!entry) return Core::failure(std::move(entry.error()));
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    auto result = registry.registerMaterialTexture((*entry)->asset, (*entry)->texture);
    if (result) m_entries.erase(key);
    return result;
}
Core::Result<Core::u32> RenderUploadQueue::publishMesh(Core::u64 key, Mesh3DBindingRegistry& registry)
{
    if (auto result = check(); !result) return Core::failure(std::move(result.error()));
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    const auto kind = it->second.kind;
    if (kind != AssetFormat::AssetKind::StaticMesh && kind != AssetFormat::AssetKind::SkinnedMesh) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    auto entry = ready(key, kind);
    if (!entry) return Core::failure(std::move(entry.error()));
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    auto binding = kind == AssetFormat::AssetKind::StaticMesh ? registry.registerMeshBinding((*entry)->asset, (*entry)->mesh) :
        registry.registerSkinnedMeshBinding((*entry)->asset, (*entry)->mesh);
    if (binding) m_entries.erase(key);
    return binding;
}
Core::Result<Core::u32> RenderUploadQueue::publishShader(Core::u64 key, ShaderBindingRegistry& registry)
{
    auto entry = ready(key, AssetFormat::AssetKind::Shader);
    if (!entry) return Core::failure(std::move(entry.error()));
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    auto binding = registry.registerShaderBinding((*entry)->asset, (*entry)->shader);
    if (binding) m_entries.erase(key);
    return binding;
}
Core::Status RenderUploadQueue::retire(Entry& entry)
{
    if (entry.texture) return m_assets->retireTexture2D(*m_device, entry.lease, entry.texture);
    if (entry.mesh) return m_assets->retireGpuMesh(*m_device, entry.lease, entry.mesh);
    if (entry.shader) return m_assets->retireGpuShader(*m_device, entry.lease, entry.shader);
    return Core::success();
}
Core::Status RenderUploadQueue::release(Core::u64 key)
{
    if (auto result = check(); !result) return result;
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) return Core::failure(Core::CoreErrorCode::NotFound);
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    if (auto result = retire(it->second); !result) return result;
    m_entries.erase(it);
    return Core::success();
}
Core::Status RenderUploadQueue::shutdown()
{
    if (auto result = check(); !result) return result;
    m_stopping = true;
    m_busy = true; auto guard = Core::makeScopeExit([this]() noexcept { m_busy = false; });
    while (!m_entries.empty()) {
        const auto it = m_entries.begin();
        if (auto result = retire(it->second); !result) return result;
        m_entries.erase(it);
    }
    return Core::success();
}

} // namespace Tina::Asset
