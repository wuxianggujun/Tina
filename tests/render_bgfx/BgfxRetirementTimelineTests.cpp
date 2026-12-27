#include "BgfxRetirementTimeline.hpp"
#include "BgfxResourceSlotGeneration.hpp"
#include "../../src/render/RenderResourceStorage.hpp"

#include <gtest/gtest.h>

#include <limits>

namespace Tina::Render::Bgfx::RetirementDetail {
namespace {

struct DeferredTestSlot final {
    BgfxTextureResourceSlotGeneration identity{};
    Core::u32 nextSlot = Tina::Render::Detail::NoResourceSlot;
    bool live = false;
    bool retirementPending = false;
    FramePin completionPin{};
};

using TestSlots = Tina::Render::Detail::DeferredResourceSlots<DeferredTestSlot>;

TEST(BgfxRetirementTimelineTests, CallbackReusesCompletedSlotAndQueuesOnlyForNextMarker)
{
    struct State final {
        TestSlots* slots;
        Core::u32 callbacks = 0;
        Core::u32 reused = Tina::Render::Detail::NoResourceSlot;
    } state{};
    TestSlots slots;
    state.slots = &slots;
    auto first = slots.acquire();
    auto second = slots.acquire();
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    FramePin pin{FramePinKind::Custom, 1U, &state, [](void* context) noexcept {
        auto& data = *static_cast<State*>(context);
        ++data.callbacks;
        auto& table = *data.slots;
        auto reused = table.acquire();
        if (!reused) return;
        data.reused = *reused;
        table[*reused].identity.advanceAfterRelease();
        FramePin empty;
        table.queue(*reused, empty);
        // Force vector growth while the original batch still has another link.
        for (unsigned i = 0; i < 32; ++i) (void)table.acquire();
    }};
    FramePin empty;
    slots[*first].identity.advanceAfterRelease();
    slots[*second].identity.advanceAfterRelease();
    slots.queue(*first, pin);
    slots.queue(*second, empty);
    EXPECT_FALSE(pin.hasValue());
    EXPECT_FALSE(slots.hasFreeSlot());
    ASSERT_EQ(slots.beginRetirements(), 2U);
    EXPECT_EQ(state.callbacks, 0U);
    const auto destroy = [](DeferredTestSlot& slot) noexcept { EXPECT_TRUE(slot.retirementPending); };
    EXPECT_EQ(slots.completeRetirements(destroy), 2U);
    EXPECT_EQ(state.callbacks, 1U);
    EXPECT_EQ(state.reused, *first);
    EXPECT_EQ(slots[*first].identity.value(), 3U);
    EXPECT_TRUE(slots[*first].retirementPending);
    EXPECT_FALSE(slots[*second].retirementPending);
    EXPECT_EQ(slots.completeRetirements(destroy), 0U);
    EXPECT_EQ(slots.beginRetirements(), 1U);
    EXPECT_EQ(slots.completeRetirements(destroy), 1U);
    EXPECT_EQ(state.callbacks, 1U);
    EXPECT_FALSE(slots[*first].retirementPending);
}

TEST(BgfxRetirementTimelineTests, ExhaustedGenerationIsNeverReturnedToTheFreeList)
{
    TestSlots slots;
    const auto index = slots.acquire();
    ASSERT_TRUE(index);
    auto& slot = slots[*index];
    slot.identity = BgfxTextureResourceSlotGeneration::fromGenerationForTesting(
        (std::numeric_limits<Core::u32>::max)());
    slot.identity.advanceAfterRelease();
    slots.finish(*index);
    EXPECT_FALSE(slots.hasFreeSlot());
    const auto next = slots.acquire();
    ASSERT_TRUE(next);
    EXPECT_NE(*index, *next);
}

TEST(BgfxRetirementPolicyTests, SelectsMarkerImmediateDestroyOrAtomicRejection)
{
    EXPECT_EQ(selectRetirementDisposition(true, false),
              RetirementDisposition::QueueMarker);
    EXPECT_EQ(selectRetirementDisposition(true, true),
              RetirementDisposition::QueueMarker);
    EXPECT_EQ(selectRetirementDisposition(false, false),
              RetirementDisposition::DestroyImmediately);
    EXPECT_EQ(selectRetirementDisposition(false, true),
              RetirementDisposition::RejectExternalPin);
}

TEST(BgfxRetirementTimelineTests, MarkerCompletesOnlyAtReadbackReadyFrame)
{
    BgfxRetirementTimeline timeline;
    timeline.queue(2);

    ASSERT_TRUE(timeline.needsMarker());
    ASSERT_TRUE(timeline.beginMarker(12));
    EXPECT_EQ(timeline.queuedCount(), 0U);
    EXPECT_EQ(timeline.waitingCount(), 2U);
    EXPECT_EQ(timeline.completeThrough(11), 0U);
    EXPECT_EQ(timeline.completeThrough(12), 2U);
    EXPECT_EQ(timeline.pendingCount(), 0U);
    EXPECT_FALSE(timeline.markerInFlight());
}

TEST(BgfxRetirementTimelineTests, LaterRequestsWaitForNextMarker)
{
    BgfxRetirementTimeline timeline;
    timeline.queue();
    ASSERT_TRUE(timeline.beginMarker(7));

    timeline.queue(3);
    EXPECT_FALSE(timeline.needsMarker());
    EXPECT_EQ(timeline.completeThrough(7), 1U);
    EXPECT_TRUE(timeline.needsMarker());
    ASSERT_TRUE(timeline.beginMarker(10));
    EXPECT_EQ(timeline.completeThrough(10), 3U);
}

TEST(BgfxRetirementTimelineTests, ReadyFrameZeroIsAValidMarker)
{
    BgfxRetirementTimeline timeline;
    timeline.queue();
    ASSERT_TRUE(timeline.beginMarker(0));
    EXPECT_TRUE(timeline.markerInFlight());
    EXPECT_EQ(timeline.completeThrough(0), 1U);
}

TEST(BgfxRetirementTimelineTests, FrameComparisonHandlesUint32Wrap)
{
    constexpr Core::u32 Maximum = (std::numeric_limits<Core::u32>::max)();
    EXPECT_FALSE(BgfxRetirementTimeline::frameReached(Maximum - 1U, 1U));
    EXPECT_TRUE(BgfxRetirementTimeline::frameReached(1U, 1U));
    EXPECT_TRUE(BgfxRetirementTimeline::frameReached(2U, 1U));

    BgfxRetirementTimeline timeline;
    timeline.queue(4);
    ASSERT_TRUE(timeline.beginMarker(1U));
    EXPECT_EQ(timeline.completeThrough(Maximum), 0U);
    EXPECT_EQ(timeline.completeThrough(1U), 4U);
}

TEST(BgfxRetirementTimelineTests, EmptyOrActiveTimelineRejectsMarkerSubmission)
{
    BgfxRetirementTimeline timeline;
    EXPECT_FALSE(timeline.beginMarker(1));
    EXPECT_EQ(timeline.completeThrough(1), 0U);

    timeline.queue();
    ASSERT_TRUE(timeline.beginMarker(2));
    timeline.queue();
    EXPECT_FALSE(timeline.beginMarker(3));
}

} // namespace
} // namespace Tina::Render::Bgfx::RetirementDetail
