#pragma once

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetHandle.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/core/id/AssetId.hpp>
#include <tina/core/id/GenerationPool.hpp>

#include <memory>
#include <memory_resource>
#include <optional>
#include <utility>

namespace Tina::Asset {

// Logical asset residency. ReadyCpu = cooked CPU payload; ReadyGpu = GPU-resident.
// Do not introduce a bare "Ready" alias — it collides with upload ticket Ready and hides CPU/GPU.
enum class AssetLogicalState : Core::u8 {
    Queued = 1,
    Loading = 2,
    ReadyCpu = 3,
    UploadQueued = 4,
    ReadyGpu = 5,
    Failed = 6,
    UnloadPending = 7,
    Unloaded = 8,
};

// Logical cooked-file lengths. Leased and pending-unload files are subsets
// of resident files and can overlap. Count each generation once, even with many leases.
struct AssetResidencyStats final {
    Core::u64 residentBytes = 0;
    Core::u64 leasedBytes = 0;
    Core::u64 pendingUnloadBytes = 0;
    Core::u32 residentFiles = 0;
    Core::u32 leasedFiles = 0;
    Core::u32 pendingUnloadFiles = 0;
};

struct AssetStoreConfig final {
    // Allocation hint only. Zero starts empty and grows stable slots on demand.
    Core::usize initialAssetReserve = 0;
    std::pmr::memory_resource* memoryResource = nullptr;
};

class AssetStore;
struct AssetStoreLifetime;

// Move-only, owner-thread strong reference. Its stable storage retains CPU
// payloads across Store moves/destruction. The PMR resource must outlive all leases.
class AssetLease final {
  public:
    AssetLease() noexcept = default;
    ~AssetLease() noexcept;

    AssetLease(const AssetLease&) = delete;
    AssetLease& operator=(const AssetLease&) = delete;
    AssetLease(AssetLease&& other) noexcept;
    AssetLease& operator=(AssetLease&& other) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_lifetime != nullptr && static_cast<bool>(m_handle);
    }
    [[nodiscard]] AssetHandle handle() const noexcept
    {
        return m_handle;
    }
    [[nodiscard]] const CookedAssetFile* get() const noexcept;
    [[nodiscard]] Core::AssetId assetId() const noexcept;
    [[nodiscard]] AssetFormat::AssetKind assetKind() const noexcept;

  private:
    friend class AssetStore;

    AssetLease(AssetHandle handle, std::shared_ptr<AssetStoreLifetime> lifetime) noexcept;

    void release() noexcept;

    std::shared_ptr<AssetStoreLifetime> m_lifetime{};
    AssetHandle m_handle{};
};

// Owner-thread asset registry (ADR 0016).
// Queued→Loading→ReadyCpu→UploadQueued→ReadyGpu (+ Failed/UnloadPending).
// GPU fence is external (NullUploadLedger poll); this store only tracks logical state.
class AssetStore final {
  public:
    AssetStore() = delete;
    ~AssetStore() noexcept;

    AssetStore(const AssetStore&) = delete;
    AssetStore& operator=(const AssetStore&) = delete;
    AssetStore(AssetStore&&) noexcept;
    AssetStore& operator=(AssetStore&&) = delete;

    [[nodiscard]] static Core::Result<AssetStore> Create(AssetStoreConfig config);

    [[nodiscard]] Core::usize reservedAssetSlots() const noexcept;
    [[nodiscard]] Core::usize activeCount() const noexcept;
    [[nodiscard]] Core::usize availableCount() const noexcept;
    [[nodiscard]] Core::u64 residentCookedFileBytes() const noexcept;
    [[nodiscard]] Core::u64 peakResidentCookedFileBytes() const noexcept;
    [[nodiscard]] Core::u32 uploadQueuedCount() const noexcept;
    // Owner-thread diagnostic scan over reserved slots. Use the byte counters on hot paths.
    [[nodiscard]] AssetResidencyStats residencyStats(
        std::optional<AssetFormat::AssetKind> kind = std::nullopt) const noexcept;
    [[nodiscard]] bool onOwnerThread() const noexcept;

    // Prepares free slots before a batch publishes new generations. Existing
    // handles, AssetLease objects and CookedAssetFile pointers remain valid.
    [[nodiscard]] Core::Status reserveAdditionalAssets(Core::usize count);

    // Immediate ReadyCpu publish (sync path). Empty files are rejected.
    [[nodiscard]] Core::Result<AssetHandle> publish(CookedAssetFile asset);

    [[nodiscard]] Core::Result<AssetHandle> beginQueued(Core::AssetId assetId, AssetFormat::AssetKind assetKind);
    [[nodiscard]] Core::Status markLoading(AssetHandle handle) noexcept;
    // Loading/Queued → ReadyCpu
    [[nodiscard]] Core::Status complete(AssetHandle handle, CookedAssetFile asset) noexcept;
    [[nodiscard]] Core::Status fail(AssetHandle handle) noexcept;

    // ReadyCpu → UploadQueued (CPU payload still queryable).
    [[nodiscard]] Core::Status beginUpload(AssetHandle handle) noexcept;
    // UploadQueued → ReadyGpu (after external UploadTicket becomes Ready).
    [[nodiscard]] Core::Status completeGpu(AssetHandle handle) noexcept;
    // UploadQueued → Failed (non-transient upload failure; CPU payload retained for retry).
    [[nodiscard]] Core::Status failGpu(AssetHandle handle) noexcept;
    // UploadQueued → ReadyCpu when submission was rejected by temporary backpressure.
    [[nodiscard]] Core::Status rollbackGpuUpload(AssetHandle handle) noexcept;
    // Failed → ReadyCpu when a failed GPU upload is explicitly retried.
    [[nodiscard]] Core::Status retryGpuUpload(AssetHandle handle) noexcept;

    // Weak lookup. Payload for ReadyCpu/UploadQueued/ReadyGpu/Failed/UnloadPending
    // when the state retains a CPU payload.
    [[nodiscard]] const CookedAssetFile* tryGet(AssetHandle handle) const noexcept;
    [[nodiscard]] AssetLogicalState state(AssetHandle handle) const noexcept;
    [[nodiscard]] Core::u32 leaseCount(AssetHandle handle) const noexcept;
    [[nodiscard]] Core::AssetId assetId(AssetHandle handle) const noexcept;
    [[nodiscard]] AssetFormat::AssetKind assetKind(AssetHandle handle) const noexcept;
    [[nodiscard]] bool hasCpuPayload(AssetHandle handle) const noexcept;
    [[nodiscard]] bool isGpuReady(AssetHandle handle) const noexcept;

    // Strong acquire: ReadyCpu, UploadQueued or ReadyGpu (CPU payload must exist).
    [[nodiscard]] Core::Result<AssetLease> acquire(AssetHandle handle);

    [[nodiscard]] Core::Status unload(AssetHandle handle) noexcept;

  private:
    friend class AssetLease;
    friend struct AssetStoreLifetime;

    struct Record final {
        Core::AssetId assetId{};
        AssetFormat::AssetKind assetKind = AssetFormat::AssetKind::Invalid;
        AssetLogicalState state = AssetLogicalState::Unloaded;
        Core::u32 leaseCount = 0;
        CookedAssetFile payload{};
    };

    using Pool = Core::GenerationPool<Record, AssetHandleTag>;

    explicit AssetStore(std::shared_ptr<AssetStoreLifetime> lifetime) noexcept;

    void eraseRecord(AssetHandle handle, const Record& record) noexcept;
    [[nodiscard]] Record* findRecord(AssetHandle handle) noexcept;
    [[nodiscard]] const Record* findRecord(AssetHandle handle) const noexcept;
    [[nodiscard]] static bool stateHasCpuPayload(AssetLogicalState state) noexcept;

    std::shared_ptr<AssetStoreLifetime> m_lifetime{};
};

} // namespace Tina::Asset
