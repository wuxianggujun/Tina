#include <tina/render/UploadTicket.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace Tina::Render {

NullUploadLedger::NullUploadLedger(UploadLedgerConfig config, Pool slots) noexcept
    : m_memoryResource(config.memoryResource), m_slots(std::move(slots)),
      m_stagingBudgetBytes(config.stagingBudgetBytes)
{
}

NullUploadLedger::~NullUploadLedger() noexcept = default;

NullUploadLedger::NullUploadLedger(NullUploadLedger&& other) noexcept
    : m_memoryResource(std::exchange(other.m_memoryResource, nullptr)), m_slots(std::move(other.m_slots)),
      m_stagingBudgetBytes(std::exchange(other.m_stagingBudgetBytes, 0U)),
      m_stagingBytes(std::exchange(other.m_stagingBytes, 0U)),
      m_peakStagingBytes(std::exchange(other.m_peakStagingBytes, 0U)),
      m_pending(std::exchange(other.m_pending, 0U))
{
}

Core::Result<NullUploadLedger> NullUploadLedger::Create(UploadLedgerConfig config)
{
    if (config.memoryResource == nullptr || config.capacity == 0)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "upload ledger requires capacity and memory resource");
    }
    auto slots = Pool::Create(config.capacity, *config.memoryResource);
    if (!slots)
    {
        if (slots.error().code == Core::CoreErrorCode::OutOfMemory)
        {
            return Core::failure(RenderErrorCode::DisplayListStorageAllocationFailed, "upload ledger allocation failed");
        }
        return Core::failure(std::move(slots.error()).withContext("NullUploadLedger", "create"));
    }
    return NullUploadLedger(config, std::move(*slots));
}

Core::usize NullUploadLedger::capacity() const noexcept
{
    return m_slots.capacity() - m_slots.retiredCount();
}

Core::u32 NullUploadLedger::liveCount() const noexcept
{
    return static_cast<Core::u32>(m_slots.activeCount());
}

Core::u32 NullUploadLedger::pendingCount() const noexcept
{
    return m_pending;
}

Core::u32 NullUploadLedger::readyCount() const noexcept
{
    return liveCount() - m_pending;
}

Core::Result<UploadTicketId> NullUploadLedger::submit(UploadSubmitParams params)
{
    if (params.bytes.empty())
    {
        return Core::failure(RenderErrorCode::InvalidDrawCommand, "upload submit requires non-empty staging bytes");
    }
    const auto bytes = static_cast<Core::u64>(params.bytes.size());
    if (m_slots.availableCount() == 0U)
    {
        if (capacity() == 0U)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded, "upload ledger has no reusable generations");
        }
        return Core::failure(RenderErrorCode::UploadLedgerFull, "upload ledger capacity exceeded");
    }
    if (m_stagingBudgetBytes != 0U && liveCount() != 0U &&
        (m_stagingBytes >= m_stagingBudgetBytes || bytes > m_stagingBudgetBytes - m_stagingBytes))
    {
        return Core::failure(RenderErrorCode::UploadLedgerFull, "upload staging byte budget reached");
    }
    if (bytes > (std::numeric_limits<Core::u64>::max)() - m_stagingBytes)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "upload staging byte count overflow");
    }
    // Construct with the requested allocator. Move-assigning an empty PMR vector
    // would leave the old allocator installed. The pool rolls back a failed copy.
    auto ticket = m_slots.tryEmplace(params, m_memoryResource);
    if (!ticket)
    {
        if (ticket.error().code == Core::CoreErrorCode::OutOfMemory)
        {
            return Core::failure(RenderErrorCode::DisplayListStorageAllocationFailed, "upload staging allocation failed");
        }
        return Core::failure(std::move(ticket.error()).withContext("NullUploadLedger", "submit"));
    }
    m_stagingBytes += bytes;
    m_peakStagingBytes = (std::max)(m_peakStagingBytes, m_stagingBytes);
    ++m_pending;
    return *ticket;
}

Core::Status NullUploadLedger::poll(UploadTicketId ticket) noexcept
{
    auto* slot = m_slots.tryGet(ticket);
    if (slot == nullptr)
    {
        return Core::failure(RenderErrorCode::UploadTicketInvalid, "upload ticket is invalid or stale");
    }
    if (slot->state == UploadTicketState::Pending)
    {
        slot->state = UploadTicketState::Ready;
        --m_pending;
    }
    return Core::success();
}

UploadTicketState NullUploadLedger::state(UploadTicketId ticket) const noexcept
{
    const auto* slot = m_slots.tryGet(ticket);
    if (slot == nullptr)
    {
        return UploadTicketState::Invalid;
    }
    return slot->state;
}

std::span<const std::byte> NullUploadLedger::staging(UploadTicketId ticket) const noexcept
{
    const auto* slot = m_slots.tryGet(ticket);
    if (slot == nullptr)
    {
        return {};
    }
    return slot->staging;
}

Core::u64 NullUploadLedger::userTag(UploadTicketId ticket) const noexcept
{
    const auto* slot = m_slots.tryGet(ticket);
    if (slot == nullptr)
    {
        return 0;
    }
    return slot->userTag;
}

Core::Status NullUploadLedger::retire(UploadTicketId ticket) noexcept
{
    auto* slot = m_slots.tryGet(ticket);
    if (slot == nullptr)
    {
        return Core::failure(RenderErrorCode::UploadTicketInvalid, "upload ticket is invalid or stale");
    }
    if (slot->state != UploadTicketState::Ready)
    {
        return Core::failure(RenderErrorCode::UploadTicketNotRetirable, "only Ready upload tickets can be retired");
    }
    m_stagingBytes -= static_cast<Core::u64>(slot->staging.size());
    (void)m_slots.erase(ticket);
    return Core::success();
}

} // namespace Tina::Render
