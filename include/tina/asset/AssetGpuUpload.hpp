#pragma once

#include <tina/asset/AssetRetirement.hpp>
#include <tina/asset/AssetStore.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/render/UploadTicket.hpp>

#include <optional>
#include <span>
#include <vector>

namespace Tina::Asset {

struct AssetGpuUploadConfig final {
    // Max assets to advance from ReadyCpu → UploadQueued (and submit) per pumpUploads call.
    // 0 means process all currently ReadyCpu assets tracked by this coordinator.
    Core::u32 submitBudget = 8;
    // Max Pending tickets to poll toward Ready per pumpUploads call. 0 means all pending.
    Core::u32 pollBudget = 8;
    // When true, completeGpu() on poll Ready and retire the ticket immediately (Null ledger path).
    // False retains the staging copy until cancelUpload or coordinator teardown.
    bool retireOnGpuReady = true;
    // Zero disables the limit. A single oversized head item can run alone.
    Core::u64 submitBytesPerPump = 0;
};

struct AssetGpuUploadStats final {
    Core::u32 submitted = 0;
    Core::u32 becameGpuReady = 0;
    Core::u32 failed = 0;
    Core::u32 backpressure = 0;
    Core::u32 retried = 0;
    Core::u32 pendingTickets = 0;
    Core::u32 readyCpuRemaining = 0;
    Core::u64 submittedBytes = 0;
};

// Coordinates ReadyCpu → UploadQueued → ReadyGpu using an external NullUploadLedger.
// Owner-thread only. Does not own the ledger or store; both must outlive this coordinator.
// Optional retirement ledger records DestroyQueued→Released when unload races with upload.
class AssetGpuUploadCoordinator final {
  public:
    AssetGpuUploadCoordinator(AssetStore& store, Render::NullUploadLedger& ledger,
                              AssetGpuUploadConfig config = {},
                              AssetRetirementLedger* retirement = nullptr);

    ~AssetGpuUploadCoordinator() noexcept;
    AssetGpuUploadCoordinator(const AssetGpuUploadCoordinator&) = delete;
    AssetGpuUploadCoordinator& operator=(const AssetGpuUploadCoordinator&) = delete;
    AssetGpuUploadCoordinator(AssetGpuUploadCoordinator&&) = delete;
    AssetGpuUploadCoordinator& operator=(AssetGpuUploadCoordinator&&) = delete;

    // Enqueue a ReadyCpu handle for GPU upload tracking (idempotent if already tracked).
    [[nodiscard]] Core::Status track(AssetHandle handle);

    // 1) submit up to submitBudget ReadyCpu tracked assets (copy cooked files to ledger)
    // 2) poll up to pollBudget pending tickets → completeGpu / failGpu
    [[nodiscard]] Core::Result<AssetGpuUploadStats> pumpUploads();

    // Cancel outstanding upload for handle: retire ticket if any, update retirement ledger.
    // Safe if handle was never tracked.
    [[nodiscard]] Core::Status cancelUpload(AssetHandle handle) noexcept;

    // Recover a failed upload with a retained CPU payload and enqueue it for a
    // fresh owner-thread submission.
    [[nodiscard]] Core::Status retryUpload(AssetHandle handle);

    [[nodiscard]] std::optional<Render::UploadTicketId> pendingTicket(AssetHandle handle) const noexcept;

    [[nodiscard]] Core::u32 trackedCount() const noexcept;
    [[nodiscard]] Core::u32 pendingUploadCount() const noexcept;

  private:
    friend class AssetSystem;
    [[nodiscard]] Core::Status validateCancellation(AssetHandle handle) const noexcept;

    struct PendingUpload final {
        AssetHandle handle{};
        Render::UploadTicketId ticket{};
        // Whether the ledger already freed this ticket's staging bytes.
        //
        // Retiring a ticket bumps its slot generation, so afterwards the ledger
        // reports the id as Invalid — indistinguishable from a ticket that was
        // never valid. A cancel whose Store rollback failed must be retryable, and
        // without this flag the retry would have to infer "already retired" from
        // that same Invalid state and would retire twice or give up.
        bool ticketRetired = false;
    };

    AssetStore* m_store = nullptr;
    Render::NullUploadLedger* m_ledger = nullptr;
    AssetRetirementLedger* m_retirement = nullptr;
    AssetGpuUploadConfig m_config{};
    std::vector<AssetHandle> m_readyCpuQueue{};
    Core::usize m_readyHead = 0;
    [[nodiscard]] Core::Status reserveAdditionalReady(Core::usize count);
    void consumeReady() noexcept;
    [[nodiscard]] auto readyBegin() noexcept
    {
        return m_readyCpuQueue.begin() + static_cast<Core::isize>(m_readyHead);
    }
    std::vector<PendingUpload> m_pending{};
    Core::usize m_pendingHead = 0;
    Core::usize m_nextPoll = 0; // relative to the active prefix
    [[nodiscard]] auto pendingBegin() noexcept
    {
        return m_pending.begin() + static_cast<Core::isize>(m_pendingHead);
    }
    [[nodiscard]] std::span<const PendingUpload> activePending() const noexcept
    {
        return std::span<const PendingUpload>{m_pending}.subspan(m_pendingHead);
    }
    void erasePending(Core::usize index) noexcept;
    Core::u32 m_retryCount = 0;
};

} // namespace Tina::Asset
