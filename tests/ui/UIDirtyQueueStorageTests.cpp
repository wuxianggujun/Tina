#include "UILayoutTestSupport.hpp"

#include "detail/UIDirtyQueueStorage.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <vector>

namespace Tina::Tests {
namespace {

using namespace UILayoutTestSupport;
using UIDirtyQueueStorageTest = UILayoutTest;
using UI::UIDirty;
using UI::Detail::UIDirtyQueueEntryDisposition;
using UI::Detail::UIDirtyQueueStorage;

TEST_F(UIDirtyQueueStorageTest, LayoutCandidatesCheckSparseGenerationsAndSwitchToLiveOrderForDenseQueues)
{
    auto context = makeContext({.nodeCapacity = 3, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    const auto old = createPanel(*context, root.rootNodeId());
    const auto reserved = createPanel(*context, root.rootNodeId());

    // Model a large live index set without allocating a full UI tree. Only
    // the queued IDs need real window, pool and generation information.
    std::vector<u32> order(50'000);
    std::iota(order.begin(), order.end(), 0U);
    ObservingMemoryResource resource;
    UIDirtyQueueStorage storage(order.size(), 4, resource);
    const auto allocations = resource.allocationCount();
    storage.reserve(reserved.index());
    storage.enqueue(old, UIDirty::Paint);
    assertOk(updater.destroy(old));
    storage.resetNode(old.index());
    const auto current = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(old.index(), current.index());
    ASSERT_NE(old.generation(), current.generation());
    storage.enqueue(current, UIDirty::Measure);
    storage.enqueue(current, UIDirty::Style);
    storage.enqueue(root.rootNodeId(), UIDirty::Arrange);

    usize checks = 0;
    usize visits = 0;
    std::vector<UIDirty> seen(order.size());
    const auto live = [&](UI::UINodeId node) noexcept {
        ++checks;
        return context->contains(node);
    };
    const auto visit = [&](u32 index, UIDirty dirty) noexcept {
        ++visits;
        seen[index] = dirty;
    };
    storage.visitLayoutCandidates(order, live, visit);
    EXPECT_EQ(checks, 3U);
    EXPECT_EQ(visits, 2U);
    EXPECT_EQ(seen[current.index()], UIDirty::Measure | UIDirty::Style);
    EXPECT_EQ(seen[root.rootNodeId().index()], UIDirty::Arrange);
    EXPECT_EQ(seen[reserved.index()], UIDirty::None);

    // The same queue is dense for three live slots, even at high capacity.
    const std::array smallOrder{root.rootNodeId().index(), reserved.index(), current.index()};
    checks = visits = 0;
    std::fill(seen.begin(), seen.end(), UIDirty::Paint);
    storage.visitLayoutCandidates(smallOrder, live, visit);
    EXPECT_EQ(checks, 0U);
    EXPECT_EQ(visits, smallOrder.size());
    EXPECT_EQ(seen[current.index()], UIDirty::Measure | UIDirty::Style);
    EXPECT_EQ(seen[root.rootNodeId().index()], UIDirty::Arrange);
    EXPECT_EQ(seen[reserved.index()], UIDirty::None);
    EXPECT_EQ(storage.queuedNodes().size(), 3U);
    EXPECT_TRUE(storage.isReserved(reserved.index()));
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UIDirtyQueueStorageTest, SparseClearWritesOnlyQueuedSlotsAndPreservesRouteReservations)
{
    auto context = makeContext({.nodeCapacity = 3, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const auto panel = createPanel(*context, root.rootNodeId());
    const auto reserved = createPanel(*context, root.rootNodeId());

    ObservingMemoryResource resource;
    UIDirtyQueueStorage storage(65'536, 3, resource);
    const auto allocations = resource.allocationCount();
    const auto bytes = resource.currentBytes();
    storage.addRouteCandidate(reserved);
    storage.reserve(reserved.index());
    storage.enqueue(reserved, UIDirty::None);
    EXPECT_EQ(storage.clearQueuedDirtyState(), 0U);
    for (usize frame = 0; frame < 64; ++frame)
    {
        storage.enqueue(panel, UIDirty::Paint);
        storage.enqueue(panel, UIDirty::HitTest);
        storage.enqueue(root.rootNodeId(), UIDirty::Measure);
        EXPECT_EQ(storage.flags(panel.index()), UIDirty::Paint | UIDirty::HitTest);
        EXPECT_EQ(storage.occupiedSlotCount(), 3U);
        EXPECT_EQ(storage.clearQueuedDirtyState(), 2U);
        EXPECT_EQ(storage.flags(panel.index()), UIDirty::None);
        EXPECT_FALSE(storage.isQueued(root.rootNodeId().index()));
        EXPECT_TRUE(storage.queuedNodes().empty());
        EXPECT_EQ(storage.occupiedSlotCount(), 1U);
    }
    EXPECT_EQ(storage.highWater(), 2U);
    EXPECT_TRUE(storage.isReserved(reserved.index()));
    EXPECT_TRUE(storage.isRouteCandidate(reserved.index()));
    storage.enqueue(reserved, UIDirty::Semantics);
    EXPECT_EQ(storage.reservationCount(), 0U);
    EXPECT_EQ(storage.clearQueuedDirtyState(), 1U);
    storage.releaseRouteReservations();
    EXPECT_FALSE(storage.isRouteCandidate(reserved.index()));
    EXPECT_EQ(resource.allocationCount(), allocations);
    EXPECT_EQ(resource.currentBytes(), bytes);
}

TEST_F(UIDirtyQueueStorageTest, CompactionKeepsReusedGenerationAndClearsDiscardedCurrentFlags)
{
    auto context = makeContext({.nodeCapacity = 3, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    const auto old = createPanel(*context, root.rootNodeId());
    const auto sibling = createPanel(*context, root.rootNodeId());
    UIDirtyQueueStorage storage(256, 3, *std::pmr::get_default_resource());
    storage.enqueue(old, UIDirty::Measure);
    storage.enqueue(sibling, UIDirty::Semantics);
    assertOk(updater.destroy(old));
    storage.resetNode(old.index());
    const auto replacement = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(old.index(), replacement.index());
    ASSERT_NE(old.generation(), replacement.generation());
    storage.enqueue(replacement, UIDirty::Paint);
    const UI::Detail::UIDirtyQueueEntryClassifier classifier{
        .context = &replacement,
        .classify = [](const void* data, UI::UINodeId queued) noexcept {
            const auto& current = *static_cast<const UI::UINodeId*>(data);
            if (queued.index() != current.index())
            {
                return UIDirtyQueueEntryDisposition::DiscardCurrent;
            }
            return queued == current ? UIDirtyQueueEntryDisposition::Keep : UIDirtyQueueEntryDisposition::DiscardStale;
        },
    };
    EXPECT_EQ(storage.validCount(classifier), 1U);
    EXPECT_EQ(storage.occupiedSlotCount(), 3U);
    storage.compact(classifier);
    ASSERT_EQ(storage.queuedNodes().size(), 1U);
    EXPECT_EQ(storage.queuedNodes().front(), replacement);
    EXPECT_EQ(storage.flags(replacement.index()), UIDirty::Paint);
    EXPECT_EQ(storage.flags(sibling.index()), UIDirty::None);
    storage.enqueue(sibling, UIDirty::Arrange);
    EXPECT_EQ(storage.flags(sibling.index()), UIDirty::Arrange);
    EXPECT_EQ(storage.clearQueuedDirtyState(), 2U);
    EXPECT_FALSE(storage.isQueued(replacement.index()));
    EXPECT_FALSE(storage.isQueued(sibling.index()));
}

TEST_F(UIDirtyQueueStorageTest, SparseClearRetiresBothGenerationsWithoutCompaction)
{
    auto context = makeContext({.nodeCapacity = 2, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    UIDirtyQueueStorage storage(256, 2, *std::pmr::get_default_resource());
    const auto old = createPanel(*context, root.rootNodeId());
    storage.enqueue(old, UIDirty::Paint);
    assertOk(updater.destroy(old));
    storage.resetNode(old.index());
    const auto current = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(old.index(), current.index());
    ASSERT_NE(old.generation(), current.generation());
    storage.enqueue(current, UIDirty::Measure);
    EXPECT_EQ(storage.flags(current.index()), UIDirty::Measure);
    EXPECT_EQ(storage.clearQueuedDirtyState(), 2U);
    EXPECT_FALSE(storage.isQueued(current.index()));
    storage.enqueue(current, UIDirty::HitTest);
    ASSERT_EQ(storage.queuedNodes().size(), 1U);
    EXPECT_EQ(storage.queuedNodes().front(), current);
    EXPECT_EQ(storage.flags(current.index()), UIDirty::HitTest);
}

TEST_F(UIDirtyQueueStorageTest, DenseClearResetsMembershipAndLeavesReservedSlotAvailable)
{
    auto context = makeContext({.nodeCapacity = 3, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const auto panel = createPanel(*context, root.rootNodeId());
    const auto reserved = createPanel(*context, root.rootNodeId());
    UIDirtyQueueStorage storage(3, 3, *std::pmr::get_default_resource());
    storage.addRouteCandidate(reserved);
    storage.reserve(reserved.index());
    storage.enqueue(panel, UIDirty::Paint);
    storage.enqueue(root.rootNodeId(), UIDirty::Arrange);
    EXPECT_EQ(storage.clearQueuedDirtyState(), storage.nodeCapacity());
    EXPECT_FALSE(storage.isQueued(panel.index()));
    EXPECT_FALSE(storage.isQueued(root.rootNodeId().index()));
    EXPECT_TRUE(storage.isReserved(reserved.index()));
    storage.releaseRouteReservations();
    EXPECT_EQ(storage.occupiedSlotCount(), 0U);
    storage.enqueue(panel, UIDirty::HitTest);
    EXPECT_EQ(storage.occupiedSlotCount(), 1U);
    EXPECT_EQ(storage.flags(panel.index()), UIDirty::HitTest);
}

} // namespace
} // namespace Tina::Tests
