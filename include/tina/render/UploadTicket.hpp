#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/core/id/GenerationPool.hpp>
#include <tina/render/RenderErrors.hpp>

#include <cstddef>
#include <memory_resource>
#include <span>
#include <vector>

namespace Tina::Render {

// Backend-neutral CPU-side staging ownership for a queued GPU upload (ADR 0016).
// This Null ledger owns the staging copy until an explicit retire and may advance
// Pending → Ready immediately.
//
// It is deliberately NOT a GPU completion mechanism. ADR 0016 originally cast the
// ticket as the upload itself, to be driven toward Ready by a backend fence, but
// RENDER-FENCE settled on a separate proof: a 1x1 BLIT_DST | READ_BACK marker whose
// readback ready frame completes the retirement timeline. So the ticket kept
// only the half it actually implements -- who owns the staging bytes and when they
// are freed -- and GPU resource retirement does not reuse it (docs/rendering.md).
//
// That leaves no failure state to report: submit() copies the bytes and either
// returns a ticket or fails immediately, so once a ticket exists nothing downstream
// can fail. There is no Failed enumerator for that reason. A future ledger that does
// wait on a real fence would need one, and would have to define who publishes it.
enum class UploadTicketState : Core::u8 {
    Invalid = 0,
    Pending = 1,
    Ready = 2,
};

// A ticket belongs to one ledger, including across a move. Slot numbers alone
// cannot distinguish two ledgers or detect a destroyed and recreated owner.
struct UploadTicketTag;
using UploadTicketId = Core::GenerationId<UploadTicketTag>;

struct UploadSubmitParams final {
    std::span<const std::byte> bytes{};
    // Opaque association returned by userTag() while this ticket is live.
    Core::u64 userTag = 0;
};

struct UploadLedgerConfig final {
    Core::usize capacity = 0;
    std::pmr::memory_resource* memoryResource = nullptr;
    // Soft cap on the sum of live staging copies. Zero disables the byte cap.
    // An oversized upload may proceed alone. The slot limit is always enforced.
    Core::u64 stagingBudgetBytes = 0;
};

// Owner-thread CPU-side ledger for staging ownership. Not thread-safe.
// Null path: submit copies staging, poll() promotes Pending→Ready, retire frees staging.
class NullUploadLedger final {
  public:
    NullUploadLedger() = delete;
    ~NullUploadLedger() noexcept;

    NullUploadLedger(const NullUploadLedger&) = delete;
    NullUploadLedger& operator=(const NullUploadLedger&) = delete;
    NullUploadLedger(NullUploadLedger&&) noexcept;
    NullUploadLedger& operator=(NullUploadLedger&&) = delete;

    [[nodiscard]] static Core::Result<NullUploadLedger> Create(UploadLedgerConfig config);

    [[nodiscard]] Core::usize capacity() const noexcept;
    [[nodiscard]] Core::u32 liveCount() const noexcept;
    [[nodiscard]] Core::u32 pendingCount() const noexcept;
    [[nodiscard]] Core::u32 readyCount() const noexcept;
    [[nodiscard]] Core::u64 stagingBytes() const noexcept { return m_stagingBytes; }
    [[nodiscard]] Core::u64 peakStagingBytes() const noexcept { return m_peakStagingBytes; }
    [[nodiscard]] Core::u64 stagingBudgetBytes() const noexcept { return m_stagingBudgetBytes; }

    // Copies bytes into owned staging and returns a Pending ticket.
    [[nodiscard]] Core::Result<UploadTicketId> submit(UploadSubmitParams params);

    // Null backend: Pending → Ready immediately (simulates a completed upload).
    // A backend that waits on a real fence would drive this transition instead.
    [[nodiscard]] Core::Status poll(UploadTicketId ticket) noexcept;

    [[nodiscard]] UploadTicketState state(UploadTicketId ticket) const noexcept;
    [[nodiscard]] std::span<const std::byte> staging(UploadTicketId ticket) const noexcept;
    [[nodiscard]] Core::u64 userTag(UploadTicketId ticket) const noexcept;

    // Frees staging. Allowed only from Ready. Invalidates the ticket.
    [[nodiscard]] Core::Status retire(UploadTicketId ticket) noexcept;

  private:
    struct Slot final {
        Slot(UploadSubmitParams params, std::pmr::memory_resource* resource)
            : userTag(params.userTag), staging(params.bytes.begin(), params.bytes.end(), resource) {}

        Core::u64 userTag = 0;
        std::pmr::vector<std::byte> staging;
        UploadTicketState state = UploadTicketState::Pending;
    };
    using Pool = Core::GenerationPool<Slot, UploadTicketTag>;
    explicit NullUploadLedger(UploadLedgerConfig config, Pool slots) noexcept;

    std::pmr::memory_resource* m_memoryResource = nullptr;
    Pool m_slots;
    Core::u64 m_stagingBudgetBytes = 0;
    Core::u64 m_stagingBytes = 0;
    Core::u64 m_peakStagingBytes = 0;
    Core::u32 m_pending = 0;
};

} // namespace Tina::Render
