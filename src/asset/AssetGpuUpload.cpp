#include <tina/asset/AssetGpuUpload.hpp>

#include <tina/asset/AssetErrors.hpp>

#include <algorithm>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace Tina::Asset {
AssetGpuUploadCoordinator::AssetGpuUploadCoordinator(AssetStore& store, Render::NullUploadLedger& ledger,
                                                     AssetGpuUploadConfig config,
                                                     AssetRetirementLedger* retirement)
    : m_store(&store), m_ledger(&ledger), m_retirement(retirement), m_config(config)
{
    // Reuse the Store's initial allocation hint, not a lifetime queue ceiling.
    // Later growth prepares bookkeeping before accepting a ledger ticket.
    m_readyCpuQueue.reserve(store.reservedAssetSlots());
    m_pending.reserve((std::min)(ledger.capacity(), store.reservedAssetSlots()));
}

AssetGpuUploadCoordinator::~AssetGpuUploadCoordinator() noexcept
{
    // The external ledger can serve several coordinators. Only release our own
    // tickets. Teardown must not allocate new retirement records.
    for (const auto& pending : activePending())
    {
        if (!pending.ticketRetired)
        {
            if (m_ledger->state(pending.ticket) == Render::UploadTicketState::Pending)
            {
                (void)m_ledger->poll(pending.ticket);
            }
            if (m_ledger->state(pending.ticket) == Render::UploadTicketState::Ready)
            {
                (void)m_ledger->retire(pending.ticket);
            }
        }
        if (m_store->state(pending.handle) == AssetLogicalState::UploadQueued)
        {
            (void)m_store->rollbackGpuUpload(pending.handle);
        }
    }
}

Core::Status AssetGpuUploadCoordinator::reserveAdditionalReady(Core::usize count)
{
    if (count <= m_readyCpuQueue.capacity() - m_readyCpuQueue.size()) return Core::success();
    const auto spare = m_readyCpuQueue.max_size() - m_readyCpuQueue.size();
    if (count > spare)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "GPU ready queue exceeds maximum size");
    }
    const auto grow = (std::max)(count, m_readyCpuQueue.size() / 2U);
    try
    {
        m_readyCpuQueue.reserve(m_readyCpuQueue.size() + (std::min)(spare, grow));
        return Core::success();
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed, "GPU ready queue allocation failed");
    }
    catch (const std::length_error&)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "GPU ready queue exceeds maximum size");
    }
}

void AssetGpuUploadCoordinator::consumeReady() noexcept
{
    ++m_readyHead;
    if (m_readyHead == m_readyCpuQueue.size())
    {
        m_readyCpuQueue.clear();
        m_readyHead = 0;
    }
    else if (m_readyHead >= m_readyCpuQueue.size() - m_readyHead)
    {
        m_readyCpuQueue.erase(m_readyCpuQueue.begin(), readyBegin());
        m_readyHead = 0;
    }
}

void AssetGpuUploadCoordinator::erasePending(Core::usize index) noexcept
{
    if (index == 0U)
    {
        // FIFO retirement should not shift the entire batch once per upload.
        ++m_pendingHead;
    }
    else
    {
        // A targeted cancellation must preserve submission order.
        m_pending.erase(pendingBegin() + static_cast<Core::isize>(index));
    }
    if (m_pendingHead != 0U && m_pendingHead >= activePending().size())
    {
        m_pending.erase(m_pending.begin(), pendingBegin());
        m_pendingHead = 0;
    }
    if (index < m_nextPoll) --m_nextPoll;
    if (m_nextPoll >= activePending().size()) m_nextPoll = 0;
}

Core::Status AssetGpuUploadCoordinator::track(AssetHandle handle)
{
    if (!handle)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "cannot track invalid asset handle");
    }
    const auto st = m_store->state(handle);
    if (st != AssetLogicalState::ReadyCpu && st != AssetLogicalState::UploadQueued &&
        st != AssetLogicalState::ReadyGpu)
    {
        return Core::failure(AssetErrorCode::AssetNotReady, "only ReadyCpu/UploadQueued/ReadyGpu assets can be tracked");
    }
    if (std::find(readyBegin(), m_readyCpuQueue.end(), handle) != m_readyCpuQueue.end())
    {
        return Core::success();
    }
    if (std::find_if(pendingBegin(), m_pending.end(),
                     [&](const PendingUpload& p) { return p.handle == handle; }) != m_pending.end())
    {
        return Core::success();
    }
    if (st == AssetLogicalState::ReadyCpu)
    {
        if (auto status = reserveAdditionalReady(1U); !status) return status;
        m_readyCpuQueue.push_back(handle);
    }
    return Core::success();
}

Core::Result<AssetGpuUploadStats> AssetGpuUploadCoordinator::pumpUploads()
{
    AssetGpuUploadStats stats{};

    Core::u32 submitBudget = m_config.submitBudget;
    if (submitBudget == 0U)
    {
        submitBudget = static_cast<Core::u32>(m_readyCpuQueue.size() - m_readyHead);
    }

    stats.retried = std::exchange(m_retryCount, 0U);

    while (stats.submitted < submitBudget && !m_readyCpuQueue.empty())
    {
        const auto handle = m_readyCpuQueue[m_readyHead];

        if (m_store->state(handle) != AssetLogicalState::ReadyCpu)
        {
            consumeReady();
            continue;
        }
        const auto* file = m_store->tryGet(handle);
        if (file == nullptr || !*file)
        {
            consumeReady();
            continue;
        }

        const auto bytes = file->bytes().size();
        const auto limit = m_config.submitBytesPerPump;
        if (limit && stats.submitted && (stats.submittedBytes >= limit || bytes > limit - stats.submittedBytes))
        {
            ++stats.backpressure;
            break;
        }
        if (m_ledger->liveCount() != 0U && m_ledger->liveCount() == m_ledger->capacity())
        {
            ++stats.backpressure;
            break;
        }

        // Reserve before submitting.  Once the ledger accepts a ticket, the
        // coordinator must have a non-throwing place to record it.
        try
        {
            if (m_pending.size() == m_pending.capacity())
            {
                const auto maximum = m_pending.max_size();
                if (m_pending.size() == maximum)
                {
                    return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                         "GPU upload pending queue exceeds addressable storage");
                }
                const auto grown = m_pending.capacity() > maximum / 2U
                    ? maximum : m_pending.capacity() * 2U;
                m_pending.reserve((std::max)(m_pending.size() + 1U, grown));
            }
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(AssetErrorCode::AllocationFailed,
                                 "GPU upload pending queue allocation failed");
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "GPU upload pending queue exceeds addressable storage");
        }

        auto beginStatus = m_store->beginUpload(handle);
        if (!beginStatus)
        {
            return Core::failure(std::move(beginStatus.error()).withContext("AssetGpuUpload", "beginUpload"));
        }

        auto ticket = m_ledger->submit(Render::UploadSubmitParams{
            .bytes = file->bytes(),
            .userTag = handle.id.index(),
        });
        if (!ticket)
        {
            if (ticket.error().code == Render::RenderErrorCode::UploadLedgerFull)
            {
                // Capacity is transient backpressure. Return the asset to the
                // CPU-ready state and preserve it for the next pump.
                auto rollback = m_store->rollbackGpuUpload(handle);
                if (!rollback)
                {
                    return Core::failure(std::move(rollback.error()).withContext(
                        "AssetGpuUpload", "rollbackGpuUpload"));
                }
                ++stats.backpressure;
                break;
            }
            if (auto failStatus = m_store->failGpu(handle); !failStatus)
            {
                return Core::failure(std::move(failStatus.error()).withContext(
                    "AssetGpuUpload", "failGpu"));
            }
            consumeReady();
            ++stats.failed;
            continue;
        }

        consumeReady();
        m_pending.push_back(PendingUpload{.handle = handle, .ticket = *ticket});
        ++stats.submitted;
        stats.submittedBytes += bytes;
    }

    // A retained Ready ticket must not monopolize a small poll budget.
    // Visit each ticket at most once per pump, even as completed entries leave.
    const auto count = static_cast<Core::u32>(activePending().size());
    const auto pollBudget = m_config.pollBudget == 0U ? count : (std::min)(count, m_config.pollBudget);
    for (Core::u32 polled = 0; polled < pollBudget; ++polled)
    {
        auto it = pendingBegin() + static_cast<Core::isize>(m_nextPoll);
        auto ticketState = m_ledger->state(it->ticket);
        if (ticketState == Render::UploadTicketState::Pending)
        {
            if (auto status = m_ledger->poll(it->ticket); !status)
            {
                return Core::failure(std::move(status.error()).withContext("AssetGpuUpload", "poll"));
            }
            ticketState = m_ledger->state(it->ticket);
        }
        if (ticketState == Render::UploadTicketState::Pending)
        {
            if (++m_nextPoll == activePending().size()) m_nextPoll = 0;
            continue;
        }
        if (ticketState == Render::UploadTicketState::Ready)
        {
            // completeGpu is idempotent-friendly: only transition UploadQueued → ReadyGpu once.
            if (m_store->state(it->handle) == AssetLogicalState::UploadQueued)
            {
                auto gpuStatus = m_store->completeGpu(it->handle);
                if (!gpuStatus)
                {
                    return Core::failure(std::move(gpuStatus.error()).withContext("AssetGpuUpload", "completeGpu"));
                }
                ++stats.becameGpuReady;
            }
            if (m_config.retireOnGpuReady)
            {
                // Normal completion and cancellation retain the same staging evidence.
                if (m_retirement != nullptr)
                {
                    const auto assetId = m_store->assetId(it->handle);
                    // A stale handle has no id to record against. That is not an
                    // error here: the upload finished, and the asset it belonged to
                    // is already gone.
                    if (assetId)
                    {
                        if (auto status = m_retirement->enqueueUploadStaging(it->handle, assetId,
                                                                            it->ticket);
                            !status)
                        {
                            return Core::failure(std::move(status.error()).withContext(
                                "AssetGpuUpload", "enqueueCompletedStaging"));
                        }
                    }
                }
                if (auto retireStatus = m_ledger->retire(it->ticket); !retireStatus)
                {
                    return Core::failure(std::move(retireStatus.error()).withContext(
                        "AssetGpuUpload", "retireReadyTicket"));
                }
                if (m_retirement != nullptr)
                {
                    m_retirement->markReleased(AssetRetirementRecord{
                        .handle = it->handle,
                        .ticket = it->ticket,
                        .kind = AssetRetirementKind::UploadStaging,
                    });
                }
                erasePending(m_nextPoll);
            } else
            {
                if (++m_nextPoll == activePending().size()) m_nextPoll = 0;
            }
            continue;
        }
        // The owner may already have retired a ticket. Never poll an invalid
        // generation or report a completed, externally retired upload as failed.
        if (m_store->state(it->handle) == AssetLogicalState::UploadQueued)
        {
            if (auto failStatus = m_store->failGpu(it->handle); !failStatus)
            {
                return Core::failure(std::move(failStatus.error()).withContext(
                    "AssetGpuUpload", "failGpuAfterStaleTicket"));
            }
            ++stats.failed;
        }
        erasePending(m_nextPoll);
    }

    stats.pendingTickets = static_cast<Core::u32>(activePending().size());
    stats.readyCpuRemaining = static_cast<Core::u32>(m_readyCpuQueue.size() - m_readyHead);
    return stats;
}

Core::Status AssetGpuUploadCoordinator::validateCancellation(AssetHandle handle) const noexcept
{
    if (!handle || !m_store->assetId(handle))
    {
        return Core::failure(AssetErrorCode::InvalidHandle,
                             "cannot cancel upload for an invalid or stale asset handle");
    }
    for (const auto& pending : activePending())
    {
        if (pending.handle != handle)
        {
            continue;
        }
        const auto state = m_ledger->state(pending.ticket);
        if (pending.ticketRetired || state == Render::UploadTicketState::Pending ||
            state == Render::UploadTicketState::Ready)
        {
            return Core::success();
        }
        return Core::failure(Render::RenderErrorCode::UploadTicketInvalid,
                             "upload ticket cannot be cancelled in its current state");
    }
    if (m_store->state(handle) == AssetLogicalState::UploadQueued)
    {
        return Core::failure(AssetErrorCode::AssetUploadFailed,
                             "UploadQueued asset has no coordinator ticket to cancel");
    }
    return Core::success();
}

Core::Status AssetGpuUploadCoordinator::cancelUpload(AssetHandle handle) noexcept
{
    if (!handle)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "cannot cancel an invalid asset handle");
    }

    for (auto it = pendingBegin(); it != m_pending.end(); ++it)
    {
        if (it->handle != handle)
        {
            continue;
        }
        const auto assetId = m_store->assetId(handle);
        if (!assetId)
        {
            return Core::failure(AssetErrorCode::InvalidHandle,
                                 "cannot cancel upload for a stale asset handle");
        }

        // A previous invocation may have retired the ticket but failed while
        // rolling the Store back. The pending record is intentionally retained so
        // this retry can finish that transaction, and ticketRetired says which
        // half already happened. Without it the retry could only look at the
        // ledger, which reports a retired id as Invalid — the same answer it gives
        // for an id that was never live.
        if (!it->ticketRetired)
        {
            auto ticketState = m_ledger->state(it->ticket);
            if (ticketState == Render::UploadTicketState::Pending)
            {
                if (auto status = m_ledger->poll(it->ticket); !status)
                {
                    return status;
                }
                ticketState = m_ledger->state(it->ticket);
            }
            if (ticketState != Render::UploadTicketState::Ready)
            {
                // The staging bytes are gone but this coordinator never retired
                // them, so the pending entry describes a ticket that no longer
                // exists. Resolve it as a definite failure and drop the entry
                // rather than leaving it to occupy pendingUploadCount forever.
                if (m_store->state(handle) == AssetLogicalState::UploadQueued)
                {
                    if (auto status = m_store->failGpu(handle); !status)
                    {
                        return Core::failure(std::move(status.error()).withContext(
                            "AssetGpuUpload", "failGpuAfterStaleCancel"));
                    }
                }
                erasePending(static_cast<Core::usize>(it - pendingBegin()));
                return Core::failure(Render::RenderErrorCode::UploadTicketInvalid,
                                     "upload ticket cannot be cancelled in its current state");
            }

            if (m_retirement != nullptr)
            {
                if (auto status = m_retirement->enqueueUploadStaging(handle, assetId, it->ticket); !status)
                {
                    return status;
                }
                m_retirement->markRetiring(AssetRetirementRecord{
                    .handle = handle,
                    .ticket = it->ticket,
                    .kind = AssetRetirementKind::UploadStaging,
                });
            }
            if (auto status = m_ledger->retire(it->ticket); !status)
            {
                return status;
            }
            // Record the retirement before attempting the Store transition: if
            // that half fails, the next call must skip straight to the rollback.
            it->ticketRetired = true;
        }

        // Do not mark the retirement record Released until the logical Store
        // transition also succeeds. If rollback fails, the record and pending
        // entry remain retryable (the ticket is already retired, as intended).
        if (m_store->state(handle) == AssetLogicalState::UploadQueued)
        {
            if (auto status = m_store->rollbackGpuUpload(handle); !status)
            {
                return Core::failure(std::move(status.error()).withContext(
                    "AssetGpuUpload", "rollbackAfterCancel"));
            }
        }
        if (m_retirement != nullptr)
        {
            m_retirement->markReleased(AssetRetirementRecord{
                .handle = handle,
                .ticket = it->ticket,
                .kind = AssetRetirementKind::UploadStaging,
            });
        }
        erasePending(static_cast<Core::usize>(it - pendingBegin()));
        return Core::success();
    }

    // A ReadyCpu item has no external ticket yet; cancellation only removes
    // the coordinator's queue entry.  Do this after the pending search so a
    // failed ticket retirement never loses the retryable entry.
    if (m_store->state(handle) == AssetLogicalState::UploadQueued)
    {
        return Core::failure(AssetErrorCode::AssetUploadFailed,
                             "UploadQueued asset has no coordinator ticket to cancel");
    }
    m_readyCpuQueue.erase(std::remove(readyBegin(), m_readyCpuQueue.end(), handle),
                          m_readyCpuQueue.end());
    if (m_readyHead == m_readyCpuQueue.size())
    {
        m_readyCpuQueue.clear();
        m_readyHead = 0;
    }
    return Core::success();
}

Core::Status AssetGpuUploadCoordinator::retryUpload(AssetHandle handle)
{
    if (!handle)
    {
        return Core::failure(AssetErrorCode::InvalidHandle, "cannot retry an invalid asset handle");
    }
    const bool alreadyTracked =
        std::find(readyBegin(), m_readyCpuQueue.end(), handle) != m_readyCpuQueue.end() ||
        std::find_if(pendingBegin(), m_pending.end(),
                     [&](const PendingUpload& pending) { return pending.handle == handle; }) != m_pending.end();
    if (!alreadyTracked)
    {
        if (auto status = reserveAdditionalReady(1U); !status) return status;
    }
    if (!alreadyTracked && m_retryCount == (std::numeric_limits<Core::u32>::max)())
    {
        return Core::failure(AssetErrorCode::AssetUploadFailed, "GPU upload retry counter overflow");
    }
    auto status = m_store->retryGpuUpload(handle);
    if (!status)
    {
        return status;
    }
    if (!alreadyTracked)
    {
        m_readyCpuQueue.push_back(handle);
        ++m_retryCount;
    }
    return Core::success();
}

std::optional<Render::UploadTicketId> AssetGpuUploadCoordinator::pendingTicket(AssetHandle handle) const noexcept
{
    for (const auto& pending : activePending())
    {
        if (pending.handle == handle)
        {
            return pending.ticket;
        }
    }
    return std::nullopt;
}

Core::u32 AssetGpuUploadCoordinator::trackedCount() const noexcept
{
    return static_cast<Core::u32>(m_readyCpuQueue.size() - m_readyHead + activePending().size());
}

Core::u32 AssetGpuUploadCoordinator::pendingUploadCount() const noexcept
{
    return static_cast<Core::u32>(activePending().size());
}

} // namespace Tina::Asset
