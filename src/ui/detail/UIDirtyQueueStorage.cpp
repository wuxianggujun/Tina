#include "UIDirtyQueueStorage.hpp"

#include <algorithm>

namespace Tina::UI::Detail {

UIDirtyQueueStorage::UIDirtyQueueStorage(usize nodeCapacity, usize queueCapacity,
                                         std::pmr::memory_resource& resource)
    : flagsByNodeIndex_(&resource), reservedByNodeIndex_(&resource),
      queue_(&resource), routeCandidateScratch_(&resource), routeCandidateByNodeIndex_(&resource),
      queueCapacity_(queueCapacity)
{
    flagsByNodeIndex_.resize(nodeCapacity, UIDirty::None);
    reservedByNodeIndex_.resize(nodeCapacity, 0);
    queue_.reserve(queueCapacity);
    routeCandidateScratch_.reserve(nodeCapacity);
    routeCandidateByNodeIndex_.resize(nodeCapacity, 0);
}

usize UIDirtyQueueStorage::nodeCapacity() const noexcept
{
    return flagsByNodeIndex_.size();
}

usize UIDirtyQueueStorage::queueCapacity() const noexcept
{
    return queueCapacity_;
}

usize UIDirtyQueueStorage::reservationCount() const noexcept
{
    return reservationCount_;
}

usize UIDirtyQueueStorage::occupiedSlotCount() const noexcept
{
    return queue_.size() + reservationCount_;
}

usize UIDirtyQueueStorage::highWater() const noexcept
{
    return highWater_;
}

UIDirty UIDirtyQueueStorage::flags(u32 nodeIndex) const noexcept
{
    return flagsByNodeIndex_[nodeIndex];
}

bool UIDirtyQueueStorage::isQueued(u32 nodeIndex) const noexcept
{
    return nodeIndex < flagsByNodeIndex_.size() && anyDirty(flagsByNodeIndex_[nodeIndex]);
}

bool UIDirtyQueueStorage::isReserved(u32 nodeIndex) const noexcept
{
    return nodeIndex < reservedByNodeIndex_.size() && reservedByNodeIndex_[nodeIndex] != 0;
}

bool UIDirtyQueueStorage::isRouteCandidate(u32 nodeIndex) const noexcept
{
    return nodeIndex < routeCandidateByNodeIndex_.size() && routeCandidateByNodeIndex_[nodeIndex] != 0;
}

void UIDirtyQueueStorage::resetNode(u32 nodeIndex) noexcept
{
    if (nodeIndex >= flagsByNodeIndex_.size())
    {
        return;
    }
    flagsByNodeIndex_[nodeIndex] = UIDirty::None;
    consumeReservation(nodeIndex);
    routeCandidateByNodeIndex_[nodeIndex] = 0;
}

void UIDirtyQueueStorage::compact(UIDirtyQueueEntryClassifier classifier) noexcept
{
    if (classifier.context == nullptr || classifier.classify == nullptr)
    {
        return;
    }
    usize writeIndex = 0;
    for (const UINodeId queued : queue_)
    {
        if (!queued.hasValue() || queued.index() >= flagsByNodeIndex_.size())
        {
            continue;
        }
        const UIDirtyQueueEntryDisposition disposition = classifier.classify(classifier.context, queued);
        if (disposition == UIDirtyQueueEntryDisposition::DiscardCurrent)
        {
            flagsByNodeIndex_[queued.index()] = UIDirty::None;
            continue;
        }
        if (disposition == UIDirtyQueueEntryDisposition::DiscardStale)
        {
            continue;
        }
        queue_[writeIndex++] = queued;
    }
    queue_.resize(writeIndex);
}

usize UIDirtyQueueStorage::validCount(UIDirtyQueueEntryClassifier classifier) const noexcept
{
    if (classifier.context == nullptr || classifier.classify == nullptr)
    {
        return 0;
    }
    return static_cast<usize>(std::count_if(queue_.begin(), queue_.end(), [&](UINodeId queued) noexcept {
        return queued.hasValue() && queued.index() < flagsByNodeIndex_.size() &&
               classifier.classify(classifier.context, queued) == UIDirtyQueueEntryDisposition::Keep;
    }));
}

void UIDirtyQueueStorage::consumeReservation(u32 nodeIndex) noexcept
{
    if (nodeIndex >= reservedByNodeIndex_.size() || reservedByNodeIndex_[nodeIndex] == 0)
    {
        return;
    }
    reservedByNodeIndex_[nodeIndex] = 0;
    if (reservationCount_ != 0)
    {
        --reservationCount_;
    }
}

void UIDirtyQueueStorage::reserve(u32 nodeIndex) noexcept
{
    if (nodeIndex >= reservedByNodeIndex_.size() || isQueued(nodeIndex) ||
        reservedByNodeIndex_[nodeIndex] != 0)
    {
        return;
    }
    reservedByNodeIndex_[nodeIndex] = 1;
    ++reservationCount_;
}

void UIDirtyQueueStorage::enqueue(UINodeId node, UIDirty dirty)
{
    const u32 nodeIndex = node.index();
    if (!node.hasValue() || nodeIndex >= flagsByNodeIndex_.size() || !anyDirty(dirty))
    {
        return;
    }
    UIDirty& pending = flagsByNodeIndex_[nodeIndex];
    if (!anyDirty(pending))
    {
        queue_.push_back(node);
        consumeReservation(nodeIndex);
        highWater_ = (std::max)(highWater_, queue_.size());
    }
    pending |= dirty;
}

std::span<const UINodeId> UIDirtyQueueStorage::queuedNodes() const noexcept
{
    return queue_;
}

void UIDirtyQueueStorage::addRouteCandidate(UINodeId node)
{
    const u32 nodeIndex = node.index();
    if (!node.hasValue() || nodeIndex >= routeCandidateByNodeIndex_.size() ||
        routeCandidateByNodeIndex_[nodeIndex] != 0)
    {
        return;
    }
    routeCandidateByNodeIndex_[nodeIndex] = 1;
    routeCandidateScratch_.push_back(node);
}

std::span<const UINodeId> UIDirtyQueueStorage::routeCandidates() const noexcept
{
    return routeCandidateScratch_;
}

void UIDirtyQueueStorage::releaseRouteReservations() noexcept
{
    for (const UINodeId node : routeCandidateScratch_)
    {
        if (!node.hasValue() || node.index() >= routeCandidateByNodeIndex_.size())
        {
            continue;
        }
        consumeReservation(node.index());
        routeCandidateByNodeIndex_[node.index()] = 0;
    }
    routeCandidateScratch_.clear();
}

usize UIDirtyQueueStorage::clearQueuedDirtyState() noexcept
{
    if (queue_.empty())
    {
        return 0;
    }

    // Prefer a contiguous fill once reading the queued IDs alone would span
    // as many bytes as the entire mask array.
    usize writes = 0;
    if (queuedNodes().size_bytes() >= std::span{flagsByNodeIndex_}.size_bytes())
    {
        std::fill(flagsByNodeIndex_.begin(), flagsByNodeIndex_.end(), UIDirty::None);
        writes = flagsByNodeIndex_.size();
    } else
    {
        // Unlike compaction, successful publication retires every generation.
        // Repeated indices are safe. Reservations belong to the route, not here.
        for (const UINodeId& node : queue_)
        {
            flagsByNodeIndex_[node.index()] = UIDirty::None;
            ++writes;
        }
    }
    queue_.clear();
    return writes;
}

} // namespace Tina::UI::Detail
