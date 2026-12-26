#include <tina/asset/AssetStore.hpp>

#include <algorithm>
#include <limits>
#include <exception>
#include <thread>
#include <utility>

namespace Tina::Asset {

struct AssetStoreLifetime final {
    explicit AssetStoreLifetime(AssetStore::Pool source) noexcept : pool(std::move(source)) {}
    [[nodiscard]] bool onOwnerThread() const noexcept
    {
        return ownerThread == std::this_thread::get_id();
    }
    void erase(AssetHandle handle, const AssetStore::Record& record) noexcept
    {
        const auto bytes = static_cast<Core::u64>(record.payload.bytes().size());
        residentCookedFileBytes -= bytes;
        (void)pool.erase(handle.id);
    }
    void accountPayload(Core::u64 bytes) noexcept
    {
        residentCookedFileBytes += bytes;
        peakResidentCookedFileBytes = (std::max)(residentCookedFileBytes, peakResidentCookedFileBytes);
    }
    Core::u64 peakResidentCookedFileBytes = 0;
    Core::u32 uploadQueuedCount = 0;
    AssetStore::Pool pool;
    Core::u64 residentCookedFileBytes = 0;
    const std::thread::id ownerThread = std::this_thread::get_id();
};

bool AssetStore::stateHasCpuPayload(AssetLogicalState state) noexcept
{
    return state == AssetLogicalState::ReadyCpu || state == AssetLogicalState::UploadQueued ||
           state == AssetLogicalState::ReadyGpu || state == AssetLogicalState::Failed ||
           state == AssetLogicalState::UnloadPending;
}

AssetLease::AssetLease(AssetHandle handle, std::shared_ptr<AssetStoreLifetime> lifetime) noexcept
    : m_lifetime(std::move(lifetime)), m_handle(handle)
{
}

AssetLease::~AssetLease() noexcept
{
    release();
}

AssetLease::AssetLease(AssetLease&& other) noexcept
    : m_lifetime(std::move(other.m_lifetime)), m_handle(std::exchange(other.m_handle, {}))
{
}

AssetLease& AssetLease::operator=(AssetLease&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    release();
    m_lifetime = std::move(other.m_lifetime);
    m_handle = std::exchange(other.m_handle, {});
    return *this;
}

const CookedAssetFile* AssetLease::get() const noexcept
{
    if (m_lifetime == nullptr || !m_lifetime->onOwnerThread())
    {
        return nullptr;
    }
    const auto* record = m_lifetime->pool.tryGet(m_handle.id);
    return record != nullptr && record->payload ? &record->payload : nullptr;
}

Core::AssetId AssetLease::assetId() const noexcept
{
    if (m_lifetime == nullptr || !m_lifetime->onOwnerThread())
    {
        return {};
    }
    const auto* record = m_lifetime->pool.tryGet(m_handle.id);
    return record != nullptr ? record->assetId : Core::AssetId{};
}

AssetFormat::AssetKind AssetLease::assetKind() const noexcept
{
    if (m_lifetime == nullptr || !m_lifetime->onOwnerThread())
    {
        return AssetFormat::AssetKind::Invalid;
    }
    const auto* record = m_lifetime->pool.tryGet(m_handle.id);
    return record != nullptr ? record->assetKind : AssetFormat::AssetKind::Invalid;
}

void AssetLease::release() noexcept
{
    if (m_lifetime == nullptr)
    {
        m_handle = {};
        return;
    }
    if (!m_lifetime->onOwnerThread())
    {
        std::terminate();
    }
    auto* record = m_lifetime->pool.tryGet(m_handle.id);
    if (record != nullptr && record->leaseCount != 0)
    {
        --record->leaseCount;
        if (record->state == AssetLogicalState::UnloadPending && record->leaseCount == 0)
        {
            m_lifetime->erase(m_handle, *record);
        }
    }
    m_lifetime.reset();
    m_handle = {};
}

AssetStore::AssetStore(std::shared_ptr<AssetStoreLifetime> lifetime) noexcept
    : m_lifetime(std::move(lifetime))
{
}

AssetStore::~AssetStore() noexcept
{
    if (m_lifetime != nullptr && !m_lifetime->onOwnerThread())
    {
        std::terminate();
    }
    // A surviving lease shares the pool, but only its own payload is pinned.
    // Do not retain unrelated file buffers and old package mappings until the
    // last surviving lease happens to be released.
    if (m_lifetime && m_lifetime.use_count() > 1)
    {
        m_lifetime->pool.forEachOccupied([this](Pool::Id id, const Record& record) noexcept {
            if (record.leaseCount == 0U)
            {
                m_lifetime->erase(AssetHandle{.id = id}, record);
            }
            else
            {
                m_lifetime->pool.tryGet(id)->state = AssetLogicalState::UnloadPending;
            }
        });
    }
}

AssetStore::AssetStore(AssetStore&& other) noexcept
    : m_lifetime(std::move(other.m_lifetime))
{
    if (m_lifetime != nullptr && !m_lifetime->onOwnerThread())
    {
        std::terminate();
    }
}

Core::Result<AssetStore> AssetStore::Create(AssetStoreConfig config)
{
    if (config.memoryResource == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "asset store requires a memory resource");
    }
    auto pool = Pool::Create(config.initialAssetReserve, *config.memoryResource);
    if (!pool)
    {
        return Core::failure(std::move(pool.error()).withContext("AssetStore::Create", "pool"));
    }
    try
    {
        auto lifetime = std::allocate_shared<AssetStoreLifetime>(
            std::pmr::polymorphic_allocator<AssetStoreLifetime>{config.memoryResource}, std::move(*pool));
        return AssetStore(std::move(lifetime));
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed, "asset store lifetime allocation failed");
    }
    catch (const std::exception& exception)
    {
        return Core::failure(Core::Error{Core::CoreErrorCode::Internal, exception.what()}.withContext(
            "AssetStore::Create", "memory resource"));
    }
    catch (...)
    {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "asset store lifetime allocation threw an unknown exception");
    }
}

Core::usize AssetStore::reservedAssetSlots() const noexcept
{
    return onOwnerThread() ? m_lifetime->pool.capacity() : 0;
}

Core::usize AssetStore::activeCount() const noexcept
{
    return onOwnerThread() ? m_lifetime->pool.activeCount() : 0;
}

Core::usize AssetStore::availableCount() const noexcept
{
    return onOwnerThread() ? m_lifetime->pool.availableCount() : 0;
}

Core::u64 AssetStore::residentCookedFileBytes() const noexcept
{
    return onOwnerThread() ? m_lifetime->residentCookedFileBytes : 0;
}

Core::u64 AssetStore::peakResidentCookedFileBytes() const noexcept
{
    return onOwnerThread() ? m_lifetime->peakResidentCookedFileBytes : 0U;
}

Core::u32 AssetStore::uploadQueuedCount() const noexcept
{
    return onOwnerThread() ? m_lifetime->uploadQueuedCount : 0U;
}

AssetResidencyStats AssetStore::residencyStats(std::optional<AssetFormat::AssetKind> kind) const noexcept
{
    AssetResidencyStats stats{};
    if (!onOwnerThread()) return stats;
    m_lifetime->pool.forEachOccupied([&](Pool::Id, const Record& record) noexcept {
        if (!record.payload || (kind && *kind != record.assetKind)) return;
        const auto bytes = static_cast<Core::u64>(record.payload.bytes().size());
        ++stats.residentFiles;
        stats.residentBytes += bytes;
        if (record.leaseCount != 0U)
        {
            ++stats.leasedFiles;
            stats.leasedBytes += bytes;
        }
        if (record.state == AssetLogicalState::UnloadPending)
        {
            ++stats.pendingUnloadFiles;
            stats.pendingUnloadBytes += bytes;
        }
    });
    return stats;
}

bool AssetStore::onOwnerThread() const noexcept
{
    return m_lifetime != nullptr && m_lifetime->onOwnerThread();
}

Core::Status AssetStore::reserveAdditionalAssets(Core::usize count)
{
    if (!onOwnerThread())
    {
        return Core::failure(AssetErrorCode::WrongOwnerThread,
                             "asset store reservation requires its live owner thread");
    }
    const auto available = m_lifetime->pool.availableCount();
    if (count <= available) { return Core::success(); }
    const auto additional = count - available;
    const auto reserved = m_lifetime->pool.capacity();
    if (additional > Pool::Id::InvalidIndex - reserved)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "asset store generation index range is exhausted");
    }
    return m_lifetime->pool.reserve(reserved + additional);
}

Core::Result<AssetHandle> AssetStore::publish(CookedAssetFile asset)
{
    if (!onOwnerThread())
    {
        return Core::failure(AssetErrorCode::WrongOwnerThread, "asset store publication requires its live owner thread");
    }
    if (!asset)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "cannot publish empty cooked asset");
    }
    const auto cookedFileBytes = static_cast<Core::u64>(asset.bytes().size());
    if (cookedFileBytes > (std::numeric_limits<Core::u64>::max)() - m_lifetime->residentCookedFileBytes)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "asset store resident cooked-file byte count overflowed");
    }
    if (auto status = reserveAdditionalAssets(1); !status)
    {
        return Core::failure(std::move(status.error()).withContext("AssetStore::publish", "reserve"));
    }
    Record record{
        .assetId = asset.header().assetId,
        .assetKind = asset.header().assetKind,
        .state = AssetLogicalState::ReadyCpu,
        .leaseCount = 0,
        .payload = std::move(asset),
    };
    auto id = m_lifetime->pool.tryEmplace(std::move(record));
    if (!id)
    {
        return Core::failure(std::move(id.error()).withContext("AssetStore::publish", "emplace"));
    }
    m_lifetime->accountPayload(cookedFileBytes);
    return AssetHandle{.id = *id};
}

Core::Result<AssetHandle> AssetStore::beginQueued(Core::AssetId assetId, AssetFormat::AssetKind assetKind)
{
    if (!onOwnerThread())
    {
        return Core::failure(AssetErrorCode::WrongOwnerThread, "asset store queueing requires its live owner thread");
    }
    if (!assetId || assetKind == AssetFormat::AssetKind::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "queued asset requires valid id and kind");
    }
    if (auto status = reserveAdditionalAssets(1); !status)
    {
        return Core::failure(std::move(status.error()).withContext("AssetStore::beginQueued", "reserve"));
    }
    Record record{
        .assetId = assetId,
        .assetKind = assetKind,
        .state = AssetLogicalState::Queued,
        .leaseCount = 0,
        .payload = {},
    };
    auto id = m_lifetime->pool.tryEmplace(std::move(record));
    if (!id)
    {
        return Core::failure(std::move(id.error()).withContext("AssetStore::beginQueued", "emplace"));
    }
    return AssetHandle{.id = *id};
}

Core::Status AssetStore::markLoading(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::Queued)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only Queued assets can enter Loading");
    }
    record->state = AssetLogicalState::Loading;
    return Core::success();
}

Core::Status AssetStore::complete(AssetHandle handle, CookedAssetFile asset) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::Queued && record->state != AssetLogicalState::Loading)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only Queued/Loading assets can complete");
    }
    if (!asset)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "cannot complete with empty cooked asset");
    }
    if (asset.header().assetId != record->assetId || asset.header().assetKind != record->assetKind)
    {
        return Core::failure(AssetErrorCode::CatalogEntryMismatch, "completed asset id or kind does not match slot");
    }
    const auto cookedFileBytes = static_cast<Core::u64>(asset.bytes().size());
    if (cookedFileBytes > (std::numeric_limits<Core::u64>::max)() - m_lifetime->residentCookedFileBytes)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "asset store resident cooked-file byte count overflowed");
    }
    record->payload = std::move(asset);
    m_lifetime->accountPayload(cookedFileBytes);
    record->state = AssetLogicalState::ReadyCpu;
    return Core::success();
}

Core::Status AssetStore::fail(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::Queued && record->state != AssetLogicalState::Loading)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only Queued/Loading assets can fail");
    }
    if (record->leaseCount != 0U)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "cannot fail asset while leases are held");
    }
    record->payload = CookedAssetFile{};
    record->state = AssetLogicalState::Failed;
    return Core::success();
}

Core::Status AssetStore::beginUpload(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::ReadyCpu || !record->payload)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only ReadyCpu assets can begin upload");
    }
    ++m_lifetime->uploadQueuedCount;
    record->state = AssetLogicalState::UploadQueued;
    return Core::success();
}

Core::Status AssetStore::completeGpu(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::UploadQueued || !record->payload)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only UploadQueued assets can complete GPU");
    }
    --m_lifetime->uploadQueuedCount;
    record->state = AssetLogicalState::ReadyGpu;
    return Core::success();
}

Core::Status AssetStore::failGpu(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::UploadQueued)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only UploadQueued assets can fail GPU");
    }
    // Keep CPU payload for diagnosis/retry; mark Failed.
    --m_lifetime->uploadQueuedCount;
    record->state = AssetLogicalState::Failed;
    return Core::success();
}

Core::Status AssetStore::rollbackGpuUpload(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::UploadQueued || !record->payload)
    {
        return Core::failure(AssetErrorCode::AssetNotReady,
                             "only UploadQueued assets with CPU payload can roll back GPU upload");
    }
    --m_lifetime->uploadQueuedCount;
    record->state = AssetLogicalState::ReadyCpu;
    return Core::success();
}

Core::Status AssetStore::retryGpuUpload(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state != AssetLogicalState::Failed || !record->payload)
    {
        return Core::failure(AssetErrorCode::AssetNotReady,
                             "only failed GPU assets with retained CPU payload can be retried");
    }
    record->state = AssetLogicalState::ReadyCpu;
    return Core::success();
}

const CookedAssetFile* AssetStore::tryGet(AssetHandle handle) const noexcept
{
    const auto* record = findRecord(handle);
    if (record == nullptr || !stateHasCpuPayload(record->state) || !record->payload)
    {
        return nullptr;
    }
    return &record->payload;
}

AssetLogicalState AssetStore::state(AssetHandle handle) const noexcept
{
    const auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return AssetLogicalState::Unloaded;
    }
    return record->state;
}

Core::u32 AssetStore::leaseCount(AssetHandle handle) const noexcept
{
    const auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return 0;
    }
    return record->leaseCount;
}

Core::AssetId AssetStore::assetId(AssetHandle handle) const noexcept
{
    const auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return {};
    }
    return record->assetId;
}

AssetFormat::AssetKind AssetStore::assetKind(AssetHandle handle) const noexcept
{
    const auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return AssetFormat::AssetKind::Invalid;
    }
    return record->assetKind;
}

bool AssetStore::hasCpuPayload(AssetHandle handle) const noexcept
{
    return tryGet(handle) != nullptr;
}

bool AssetStore::isGpuReady(AssetHandle handle) const noexcept
{
    return state(handle) == AssetLogicalState::ReadyGpu;
}

Core::Result<AssetLease> AssetStore::acquire(AssetHandle handle)
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state == AssetLogicalState::Failed)
    {
        return Core::failure(AssetErrorCode::AssetFailed, "asset load failed");
    }
    if (record->state == AssetLogicalState::Queued || record->state == AssetLogicalState::Loading ||
        record->state == AssetLogicalState::UnloadPending)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "asset is not ready for lease acquire");
    }
    if (record->state == AssetLogicalState::Unloaded || !record->payload)
    {
        return Core::failure(AssetErrorCode::AssetUnloaded, "asset payload is unloaded");
    }
    // ReadyCpu / UploadQueued / ReadyGpu all expose CPU payload for leases.
    if (!stateHasCpuPayload(record->state))
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "asset is not ready");
    }
    if (record->leaseCount == (std::numeric_limits<Core::u32>::max)())
    {
        return Core::failure(AssetErrorCode::LeaseCountOverflow, "asset lease count overflow");
    }
    ++record->leaseCount;
    return AssetLease(handle, m_lifetime);
}

Core::Status AssetStore::unload(AssetHandle handle) noexcept
{
    auto* record = findRecord(handle);
    if (record == nullptr)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "asset handle is invalid or stale");
    }
    if (record->state == AssetLogicalState::Unloaded)
    {
        return Core::success();
    }
    // Failed GPU uploads can still have CPU leases. Retire those payloads
    // through the same UnloadPending path as any other leased generation.
    if (record->state == AssetLogicalState::Queued || record->state == AssetLogicalState::Loading)
    {
        if (record->leaseCount != 0U)
        {
            return Core::failure(AssetErrorCode::AssetNotReady, "cannot unload in-flight asset with leases");
        }
        eraseRecord(handle, *record);
        return Core::success();
    }
    if (record->state == AssetLogicalState::UploadQueued)
    {
        // The upload coordinator must retire staging and roll this state back
        // before logical unload.  Erasing here would invalidate a live ticket
        // and let a later poll address a recycled generation.
        return Core::failure(AssetErrorCode::AssetNotReady,
                             "cancel GPU upload before unloading an UploadQueued asset");
    }
    if (record->leaseCount == 0U)
    {
        eraseRecord(handle, *record);
        return Core::success();
    }
    record->state = AssetLogicalState::UnloadPending;
    return Core::success();
}

void AssetStore::eraseRecord(AssetHandle handle, const Record& record) noexcept
{
    m_lifetime->erase(handle, record);
}

AssetStore::Record* AssetStore::findRecord(AssetHandle handle) noexcept
{
    return onOwnerThread() ? m_lifetime->pool.tryGet(handle.id) : nullptr;
}

const AssetStore::Record* AssetStore::findRecord(AssetHandle handle) const noexcept
{
    return onOwnerThread() ? m_lifetime->pool.tryGet(handle.id) : nullptr;
}

} // namespace Tina::Asset
