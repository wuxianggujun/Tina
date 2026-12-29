#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/ui/UIDirty.hpp>
#include <tina/ui/UINodeId.hpp>

#include <memory_resource>
#include <span>
#include <vector>

namespace Tina::UI::Detail {

enum class UIDirtyQueueEntryDisposition : u8 {
    Keep = 0,
    DiscardStale,
    DiscardCurrent,
};

struct UIDirtyQueueEntryClassifier final {
    using Classify = UIDirtyQueueEntryDisposition (*)(const void* context, UINodeId node) noexcept;

    const void* context = nullptr;
    Classify classify = nullptr;
};

class UIDirtyQueueStorage final {
  public:
    UIDirtyQueueStorage(usize nodeCapacity, usize queueCapacity, std::pmr::memory_resource& resource);

    [[nodiscard]] usize nodeCapacity() const noexcept;
    [[nodiscard]] usize queueCapacity() const noexcept;
    [[nodiscard]] usize reservationCount() const noexcept;
    [[nodiscard]] usize occupiedSlotCount() const noexcept;
    [[nodiscard]] usize highWater() const noexcept;

    [[nodiscard]] UIDirty flags(u32 nodeIndex) const noexcept;
    [[nodiscard]] bool isQueued(u32 nodeIndex) const noexcept;
    [[nodiscard]] bool isReserved(u32 nodeIndex) const noexcept;
    [[nodiscard]] bool isRouteCandidate(u32 nodeIndex) const noexcept;

    void resetNode(u32 nodeIndex) noexcept;
    void compact(UIDirtyQueueEntryClassifier classifier) noexcept;
    [[nodiscard]] usize validCount(UIDirtyQueueEntryClassifier classifier) const noexcept;

    void reserve(u32 nodeIndex) noexcept;
    // After capacity preflight, merge all writes through this entry point.
    // A nonempty flag mask is also the current generation's queue membership.
    void enqueue(UINodeId node, UIDirty dirty);
    // Borrowed until the next queue mutation. A destroyed node can still be
    // present alongside its replacement, so classify IDs before reading flags.
    [[nodiscard]] std::span<const UINodeId> queuedNodes() const noexcept;

    // liveOrder covers the entire current tree. Layout work is merged by OR,
    // so candidates can arrive in any order and may include clean slots.
    // The visitor must not mutate the queue.
    template <typename IsLive, typename Visit>
    void visitLayoutCandidates(std::span<const u32> liveOrder, IsLive isLive, Visit visit) const noexcept
    {
        // Once the IDs alone cost as many bytes as the live indices, use
        // those indices directly. They already refer to the current generation.
        if (queuedNodes().size_bytes() < liveOrder.size_bytes())
        {
            for (const UINodeId& node : queue_)
            {
                if (isLive(node))
                {
                    visit(node.index(), flagsByNodeIndex_[node.index()]);
                }
            }
            return;
        }
        for (const u32 index : liveOrder)
        {
            visit(index, flagsByNodeIndex_[index]);
        }
    }

    void addRouteCandidate(UINodeId node);
    [[nodiscard]] std::span<const UINodeId> routeCandidates() const noexcept;
    void releaseRouteReservations() noexcept;

    // Successful publication only. Returns the number of flag slots written,
    // counting repeated indices when stale generations remain in the queue.
    usize clearQueuedDirtyState() noexcept;

  private:
    void consumeReservation(u32 nodeIndex) noexcept;

    std::pmr::vector<UIDirty> flagsByNodeIndex_;
    std::pmr::vector<u8> reservedByNodeIndex_;
    std::pmr::vector<UINodeId> queue_;
    std::pmr::vector<UINodeId> routeCandidateScratch_;
    std::pmr::vector<u8> routeCandidateByNodeIndex_;
    usize queueCapacity_ = 0;
    usize reservationCount_ = 0;
    usize highWater_ = 0;
};

} // namespace Tina::UI::Detail
