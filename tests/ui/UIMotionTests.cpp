#include <gtest/gtest.h>
#include <tina/core/base/Types.hpp>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/core/time/MonotonicClock.hpp>
#include <tina/ui/UI.hpp>

#include "detail/UIKeyframeTimelineStorage.hpp"
#include "detail/UIMotionTrackStorage.hpp"

#include <array>
#include <chrono>
#include <memory>
#include <memory_resource>
#include <thread>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

class FakeMotionClock final : public Core::IMonotonicClock {
  public:
    [[nodiscard]] Core::MonotonicTimePoint now() const noexcept override
    {
        return now_;
    }

    void advance(Core::Duration delta) noexcept
    {
        now_ += std::chrono::duration_cast<Core::MonotonicDuration>(delta);
    }

    void set(Core::MonotonicTimePoint point) noexcept
    {
        now_ = point;
    }

  private:
    Core::MonotonicTimePoint now_{};
};

class CountingMemoryResource final : public std::pmr::memory_resource {
  public:
    explicit CountingMemoryResource(
        std::pmr::memory_resource& upstream = *std::pmr::get_default_resource()) noexcept
        : upstream_(&upstream)
    {
    }

    [[nodiscard]] usize allocationCalls() const noexcept
    {
        return allocationCalls_;
    }

  private:
    [[nodiscard]] void* do_allocate(Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        ++allocationCalls_;
        return upstream_->allocate(bytes, alignment);
    }

    void do_deallocate(void* pointer, Tina::Core::usize bytes, Tina::Core::usize alignment) override
    {
        upstream_->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

    std::pmr::memory_resource* upstream_ = nullptr;
    usize allocationCalls_ = 0;
};

[[nodiscard]] Platform::WindowId makeMotionWindow()
{
    static auto windows = [] {
        // IDs remain live for the process lifetime because these unit contexts
        // intentionally do not own the synthetic WindowPool. Keep enough slots
        // for the complete suite rather than making later tests order-dependent.
        auto pool = WindowPool::Create(64);
        EXPECT_TRUE(pool.has_value());
        return std::make_unique<WindowPool>(std::move(*pool));
    }();
    auto id = windows->tryEmplace(1);
    EXPECT_TRUE(id.has_value());
    return id ? *id : Platform::WindowId{};
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createMotionContext(usize motionTracks = 4)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .motionTrackCapacity = motionTracks,
        .applyDefaultProductChrome = false,
    };
    auto context = UI::UIContext::Create(makeMotionWindow(), config);
    EXPECT_TRUE(context.has_value()) << (context ? "" : context.error().message);
    return context ? std::move(*context) : nullptr;
}

[[nodiscard]] UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}

[[nodiscard]] const UI::UICommittedPaintEntry*
findSolidPaint(UI::UICommittedPaintView view, UI::UINodeId node) noexcept
{
    for (const UI::UICommittedPaintEntry& entry : view.entries())
    {
        if (entry.node == node && entry.kind == UI::UICommittedPaintKind::SolidQuad)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UICommittedLayoutEntry*
findLayoutEntry(UI::UICommittedLayoutView view, UI::UINodeId node) noexcept
{
    for (const UI::UICommittedLayoutEntry& entry : view.entries())
    {
        if (entry.node == node)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UICommittedHitEntry*
findHitEntry(UI::UICommittedHitView view, UI::UINodeId node) noexcept
{
    for (const UI::UICommittedHitEntry& entry : view.entries())
    {
        if (entry.node == node)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] UI::UILayoutStyle overlayStyle(
    float x, float y, float width, float height) noexcept
{
    UI::UILayoutStyle style = fixedSize(width, height);
    style.placement = UI::UILayoutPlacement::Overlay;
    style.overlay.offset.x = UI::UILayoutLength::Px(x);
    style.overlay.offset.y = UI::UILayoutLength::Px(y);
    return style;
}

TEST(UIMotionTests, EasingAndLerpHelpersAreDeterministic)
{
    EXPECT_FLOAT_EQ(UI::evaluateUIEasing(UI::UIEasing::Linear, 0.5F), 0.5F);
    EXPECT_GT(UI::evaluateUIEasing(UI::UIEasing::EaseOut, 0.5F), 0.5F);
    EXPECT_TRUE(UI::isPaintOnlyAnimatableProperty(UI::UIAnimatableProperty::BackgroundColor));
    EXPECT_FALSE(UI::isPaintOnlyAnimatableProperty(UI::UIAnimatableProperty::LayoutWidth));
    EXPECT_TRUE(UI::isLayoutAnimatableProperty(UI::UIAnimatableProperty::LayoutHeight));
    EXPECT_TRUE(UI::isTimelineAnimatableProperty(UI::UIAnimatableProperty::LayoutOffset));
    const auto mid =
        UI::lerpStraightSrgba8(UI::rgba8(0, 0, 0, 255), UI::rgba8(100, 0, 0, 255), 0.5F);
    EXPECT_EQ(mid.red, 50);
    EXPECT_EQ(mid.alpha, 255);
}

TEST(UIMotionTests, BackgroundColorTransitionSamplesWithoutLayoutDirty)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(40.0F, 30.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    ASSERT_NE(findSolidPaint(context->publication().committedPaint(), *node), nullptr);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->solidFill,
              UI::premultiply(UI::rgba8(0, 0, 0, 255)));

    UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.100},
        .delay = Core::Duration{0.0},
        .easing = UI::UIEasing::Linear,
    };
    ASSERT_TRUE(
        context->motion().beginBackgroundColorTransition(*node, UI::rgba8(100, 0, 0, 255), spec).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_TRUE(context->statistics().paintDirty);
    EXPECT_FALSE(context->statistics().layoutDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* midPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(midPaint, nullptr);
    EXPECT_EQ(midPaint->solidFill, UI::premultiply(UI::rgba8(50, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.lastSampledTrackCount, 1U);
    EXPECT_FALSE(context->statistics().layoutDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* endPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(endPaint, nullptr);
    EXPECT_EQ(endPaint->solidFill, UI::premultiply(UI::rgba8(100, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
}

TEST(UIMotionTests, ZeroActiveTracksDoNotForcePaintDirty)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    EXPECT_FALSE(context->statistics().paintDirty);
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    EXPECT_FALSE(context->statistics().paintDirty);
    EXPECT_EQ(context->statistics().motion.lastSampledTrackCount, 0U);
}

TEST(UIMotionTests, ReducedMotionSnapsWithoutActiveTrack)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(10, 20, 30, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());

    ASSERT_TRUE(context->motion().setReducedMotion(true).has_value());
    UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{1.0},
        .easing = UI::UIEasing::EaseInOut,
    };
    ASSERT_TRUE(
        context->motion().beginBackgroundColorTransition(*node, UI::rgba8(200, 100, 50, 255), spec).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());
    const auto* paint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(paint, nullptr);
    EXPECT_EQ(paint->solidFill, UI::premultiply(UI::rgba8(200, 100, 50, 255)));
}

TEST(UIMotionTests, DirectSnapPathsRejectInvalidSpecsAtomically)
{
    auto context = createMotionContext(16);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(30.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(10, 20, 30, 255), 2.0F);
    const auto panelNode = updater.createElement(root.rootNodeId(), panel);
    const auto textNode =
        updater.createElement(root.rootNodeId(), UI::makeLabelElement("Motion"));
    ASSERT_TRUE(panelNode.has_value());
    ASSERT_TRUE(textNode.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    u64 paintRevision = context->publication().committedPaint().paintRevision();
    const auto expectRejectedAtomically = [&](Core::Status status) {
        EXPECT_FALSE(status.has_value());
        if (!status)
        {
            EXPECT_EQ(status.error().code, UI::UIErrorCode::InvalidStyle);
        }
        EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
        EXPECT_FALSE(context->statistics().paintDirty);
        EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    };
    const auto exerciseInvalidSnapCalls = [&](Core::Duration snapDuration) {
        expectRejectedAtomically(context->motion().beginBackgroundColorTransition(
            *panelNode, UI::rgba8(200, 0, 0, 255),
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::BorderColor,
                .duration = snapDuration,
            }));
        expectRejectedAtomically(context->motion().beginBorderColorTransition(
            *panelNode, UI::rgba8(0, 200, 0, 255),
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::BorderColor,
                .duration = Core::Duration{-0.001},
            }));
        expectRejectedAtomically(context->motion().beginTextColorTransition(
            *textNode, UI::rgba8(0, 0, 200, 255),
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::TextColor,
                .duration = snapDuration,
                .delay = Core::Duration{-0.001},
            }));
        expectRejectedAtomically(context->motion().beginOpacityTransition(
            *panelNode, 0.25F,
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::Opacity,
                .duration = snapDuration,
                .easing = static_cast<UI::UIEasing>(255),
            }));
        expectRejectedAtomically(context->motion().beginCornerRadiusTransition(
            *panelNode, 12.0F,
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::Opacity,
                .duration = snapDuration,
            }));
        expectRejectedAtomically(context->motion().beginVisualOffsetTransition(
            *panelNode, 8.0F, 4.0F,
            UI::UITransitionSpec{
                .property = UI::UIAnimatableProperty::VisualOffset,
                .duration = Core::Duration{-0.001},
            }));
    };

    exerciseInvalidSnapCalls(Core::Duration{0.0});
    ASSERT_TRUE(context->motion().setReducedMotion(true).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    paintRevision = context->publication().committedPaint().paintRevision();
    exerciseInvalidSnapCalls(Core::Duration{1.0});

    const auto* paint = findSolidPaint(context->publication().committedPaint(), *panelNode);
    ASSERT_NE(paint, nullptr);
    EXPECT_EQ(paint->solidFill, UI::premultiply(UI::rgba8(10, 20, 30, 255)));
    EXPECT_EQ(paint->cornerRadii, UI::UILogicalCornerRadii::uniform(2.0F));
}

TEST(UIMotionTests, InvalidDirectRetargetPreservesActiveSchedule)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(30.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const UI::UITransitionSpec validSpec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{1.0},
        .easing = UI::UIEasing::Linear,
    };
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *node, UI::rgba8(100, 0, 0, 255), validSpec)
                    .has_value());
    clock.advance(Core::Duration{0.25});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* firstQuarter = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(firstQuarter, nullptr);
    ASSERT_EQ(firstQuarter->solidFill.red, 25);
    ASSERT_EQ(context->statistics().motion.activeTrackCount, 1U);
    const u64 paintRevision = context->publication().committedPaint().paintRevision();

    const Core::Status rejected = context->motion().beginBackgroundColorTransition(
        *node, UI::rgba8(0, 100, 0, 255),
        UI::UITransitionSpec{
            .property = UI::UIAnimatableProperty::BackgroundColor,
            .duration = Core::Duration{-0.001},
        });
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_FALSE(context->statistics().paintDirty);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);

    clock.advance(Core::Duration{0.25});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* halfway = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(halfway, nullptr);
    EXPECT_EQ(halfway->solidFill, UI::premultiply(UI::rgba8(50, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
}

TEST(UIMotionTests, CapacityFailureLeavesExistingTracksIntact)
{
    auto context = createMotionContext(1);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor a = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    a.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    UI::UIElementDescriptor b = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    b.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto nodeA = updater.createElement(root.rootNodeId(), a);
    const auto nodeB = updater.createElement(root.rootNodeId(), b);
    ASSERT_TRUE(nodeA.has_value());
    ASSERT_TRUE(nodeB.has_value());

    UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{1.0},
    };
    ASSERT_TRUE(
        context->motion().beginBackgroundColorTransition(*nodeA, UI::rgba8(255, 0, 0, 255), spec).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    const Core::Status overflow =
        context->motion().beginBackgroundColorTransition(*nodeB, UI::rgba8(0, 255, 0, 255), spec);
    ASSERT_FALSE(overflow.has_value());
    EXPECT_EQ(overflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
}

TEST(UIMotionTests, NodeTracksRecycleMiddleAndHeadSlotsWithoutAliasingGenerations)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    const auto other = root->rootNodeId();
    const auto panel = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    const auto node = updater->createElement(other, panel);
    ASSERT_TRUE(node.has_value());

    using Property = UI::UIAnimatableProperty;
    CountingMemoryResource resource;
    UI::Detail::UIMotionTrackStorage storage(8, 4, resource);
    const usize allocations = resource.allocationCalls();
    const auto start = UI::rgba8(40, 60, 80);
    const auto target = UI::rgba8(200, 160, 120);
    const UI::UITransitionSpec opacity{.property = Property::Opacity, .duration = Core::Duration{1.0}};
    const UI::UITransitionSpec border{.property = Property::BorderColor, .duration = Core::Duration{1.0}};
    ASSERT_TRUE(storage.reservePersistent(*node, Property::BackgroundColor));
    ASSERT_TRUE(storage.beginOrRetargetScalar(*node, Property::Opacity, 1.0F, 0.0F, opacity, {}));
    ASSERT_TRUE(storage.beginOrRetargetScalar(other, Property::Opacity, 0.5F, 0.0F, opacity, {}));
    ASSERT_TRUE(storage.beginOrRetargetColor(*node, Property::BorderColor, start, target, border, {}));
    ASSERT_EQ(storage.availableCount(), 0U);

    // Retarget at capacity, then move the middle slot to the other node.
    ASSERT_TRUE(storage.beginOrRetargetScalar(*node, Property::Opacity, 0.75F, 0.0F, opacity, {}));
    EXPECT_FLOAT_EQ(storage.presentationFor(*node).opacity, 0.75F);
    EXPECT_EQ(storage.activeCount(), 3U);
    storage.cancelActiveProperty(*node, Property::Opacity);
    ASSERT_TRUE(storage.beginOrRetargetColor(other, Property::BorderColor, target, start, border, {}));
    const auto remaining = storage.presentationFor(*node);
    EXPECT_FALSE(remaining.hasOpacity);
    EXPECT_FALSE(remaining.hasBackgroundColor);
    EXPECT_TRUE(remaining.hasBorderColor);
    EXPECT_EQ(remaining.borderColor, start);
    EXPECT_TRUE(storage.hasPersistentReservation(*node, Property::BackgroundColor));
    EXPECT_EQ(storage.presentationFor(other).borderColor, target);
    EXPECT_FLOAT_EQ(storage.presentationFor(other).opacity, 0.5F);

    storage.releaseNode(*node);
    EXPECT_EQ(storage.availableCount(), 2U);
    EXPECT_EQ(storage.reservedCount(), 0U);
    ASSERT_TRUE(updater->destroy(*node));
    const auto replacement = updater->createElement(other, panel);
    ASSERT_TRUE(replacement.has_value());
    ASSERT_EQ(replacement->index(), node->index());
    ASSERT_NE(replacement->generation(), node->generation());
    ASSERT_TRUE(storage.beginOrRetargetScalar(*replacement, Property::Opacity, 0.25F, 1.0F, opacity, {}));
    EXPECT_FALSE(storage.presentationFor(*node).hasOpacity);
    EXPECT_FALSE(storage.hasTrack(*node, Property::Opacity));
    const auto stale = storage.reservePersistent(*node, Property::BackgroundColor);
    ASSERT_FALSE(stale);
    EXPECT_EQ(stale.error().code, UI::UIErrorCode::InvalidNode);
    storage.releaseNode(*node);
    EXPECT_FLOAT_EQ(storage.presentationFor(*replacement).opacity, 0.25F);
    storage.releaseProperty(other, Property::BorderColor);
    EXPECT_FALSE(storage.presentationFor(other).hasBorderColor);
    EXPECT_TRUE(storage.presentationFor(other).hasOpacity);
    storage.snapAllActive();
    EXPECT_EQ(storage.lastCompleted().size(), 2U);
    EXPECT_EQ(storage.availableCount(), storage.capacity());
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, ReservedStyleCandidatesAreVisibleWithoutActiveTracksAndRetryPerNode)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    const auto other = root->rootNodeId();
    const auto node = updater->createElement(other, UI::makePanelElement(fixedSize(10.0F, 10.0F)));
    ASSERT_TRUE(node.has_value());

    FakeMotionClock clock;
    CountingMemoryResource resource;
    UI::Detail::UIMotionTrackStorage storage(8, 2, resource);
    const UI::UITransitionSpec spec{.property = UI::UIAnimatableProperty::BackgroundColor,
                                    .duration = Core::Duration{1.0}};
    const auto start = UI::rgba8(20, 0, 0);
    const auto target = UI::rgba8(100, 0, 0);
    ASSERT_TRUE(storage.reservePersistent(*node, spec.property));
    ASSERT_TRUE(storage.reservePersistent(other, spec.property));
    const usize allocations = resource.allocationCalls();
    storage.ensureCandidateTransaction();
    ASSERT_TRUE(storage.activateReservedStyleColor(*node, start, target, spec, clock.now()));
    ASSERT_EQ(storage.activeCount(), 0U);
    EXPECT_TRUE(storage.presentationFor(*node).hasBackgroundColor);
    EXPECT_EQ(storage.presentationFor(*node).backgroundColor, start);
    EXPECT_FALSE(storage.presentationFor(other).hasBackgroundColor);
    storage.rollbackCandidateSample();
    EXPECT_FALSE(storage.presentationFor(*node).hasBackgroundColor);

    clock.advance(Core::Duration{0.5});
    storage.beginCandidateSample(clock.now());
    EXPECT_EQ(storage.lastSampledCount(), 0U);
    EXPECT_EQ(storage.presentationFor(*node).backgroundColor, start);
    storage.commitCandidateSample();
    ASSERT_EQ(storage.activeCount(), 1U);
    clock.advance(Core::Duration{0.5});
    storage.beginCandidateSample(clock.now());
    EXPECT_EQ(storage.presentationFor(*node).backgroundColor, UI::rgba8(60, 0, 0));
    ASSERT_TRUE(storage.activateReservedStyleColor(*node, target, start, spec, clock.now()));
    EXPECT_EQ(storage.presentationFor(*node).backgroundColor, target);
    EXPECT_FALSE(storage.presentationFor(other).hasBackgroundColor);
    storage.discardCandidateSample();
    EXPECT_EQ(storage.presentationFor(*node).backgroundColor, start);
    storage.releaseAllPersistentReservations(spec.property);
    EXPECT_EQ(storage.availableCount(), 1U);
    clock.advance(Core::Duration{0.5});
    EXPECT_EQ(storage.sample(clock.now()), 0U);
    EXPECT_EQ(storage.availableCount(), storage.capacity());
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, DirectMotionCompletionDoesNotConsumeDirtyQueueCapacity)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 1,
        .paintSnapshotCapacity = 4,
        .motionTrackCapacity = 2,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor childPanel = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    childPanel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto child = updater.createElement(root.rootNodeId(), childPanel);
    ASSERT_TRUE(child.has_value()) << child.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());
    ASSERT_TRUE(updater
                    .setBoxPaint(root.rootNodeId(),
                                 UI::makeSolidBox(UI::rgba8(0, 0, 0, 255)))
                    .has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());

    const UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.100},
    };
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        root.rootNodeId(), UI::rgba8(100, 0, 0, 255), spec)
                    .has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *child, UI::rgba8(0, 100, 0, 255), spec)
                    .has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());
    ASSERT_EQ(context->statistics().motion.activeTrackCount, 2U);
    ASSERT_EQ(context->statistics().dirtyQueuePendingCount, 0U);

    clock.advance(Core::Duration{0.100});
    ASSERT_TRUE(context->publication().commitLayout({.width = 40.0F, .height = 40.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 0U);
    const auto* rootPaint = findSolidPaint(context->publication().committedPaint(), root.rootNodeId());
    const auto* childPaint = findSolidPaint(context->publication().committedPaint(), *child);
    ASSERT_NE(rootPaint, nullptr);
    ASSERT_NE(childPaint, nullptr);
    EXPECT_EQ(rootPaint->solidFill, UI::premultiply(UI::rgba8(100, 0, 0, 255)));
    EXPECT_EQ(childPaint->solidFill, UI::premultiply(UI::rgba8(0, 100, 0, 255)));
}

TEST(UIMotionTests, CornerRadiusAndOpacityTransitionsArePaintOnly)
{
    auto context = createMotionContext(8);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(40.0F, 30.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(40, 40, 40, 255), 0.0F);
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    UI::UITransitionSpec radiusSpec{
        .property = UI::UIAnimatableProperty::CornerRadius,
        .duration = Core::Duration{0.100},
        .easing = UI::UIEasing::Linear,
    };
    UI::UITransitionSpec opacitySpec{
        .property = UI::UIAnimatableProperty::Opacity,
        .duration = Core::Duration{0.100},
        .easing = UI::UIEasing::Linear,
    };
    ASSERT_TRUE(context->motion().beginCornerRadiusTransition(*node, 8.0F, radiusSpec).has_value());
    ASSERT_TRUE(context->motion().beginOpacityTransition(*node, 0.0F, opacitySpec).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 2U);
    EXPECT_FALSE(context->statistics().layoutDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* mid = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(mid, nullptr);
    // Opacity 0.5 on (40,40,40,255) -> premultiplied ~ (20,20,20,128)
    EXPECT_EQ(mid->solidFill.alpha, 128);
    EXPECT_FALSE(context->statistics().layoutDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    const auto* end = findSolidPaint(context->publication().committedPaint(), *node);
    // Opacity 0 -> transparent fill may omit solid entry or alpha 0.
    if (end != nullptr)
    {
        EXPECT_EQ(end->solidFill.alpha, 0);
    }
}

TEST(UIMotionTests, CornerRadiusTransitionRejectsAsymmetricAuthoredRadiiAtomically)
{
    auto context = createMotionContext(8);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(40.0F, 30.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(40, 40, 40, 255));
    panel.visual.boxPaint->cornerRadii = {
        .topLeft = 8.0F,
        .topRight = 6.0F,
        .bottomRight = 4.0F,
        .bottomLeft = 2.0F,
    };
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const auto* before = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(before, nullptr);
    const UI::UILogicalCornerRadii committedRadii = before->cornerRadii;
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    const usize activeTrackCount = context->statistics().motion.activeTrackCount;
    const UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::CornerRadius,
        .duration = Core::Duration{0.100},
        .easing = UI::UIEasing::Linear,
    };

    const Core::Status rejected =
        context->motion().beginCornerRadiusTransition(*node, 12.0F, spec);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, activeTrackCount);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    const auto* after = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->cornerRadii, committedRadii);
}

TEST(UIMotionTests, CornerRadiusTimelineUsesExplicitUniformKeyframeFromAsymmetricPaint)
{
    auto context = createMotionContext(8);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(40.0F, 30.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(40, 40, 40, 255));
    panel.visual.boxPaint->cornerRadii = {
        .topLeft = 8.0F,
        .topRight = 6.0F,
        .bottomRight = 4.0F,
        .bottomLeft = 2.0F,
    };
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* authored = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(authored, nullptr);
    EXPECT_EQ(authored->cornerRadii, panel.visual.boxPaint->cornerRadii);

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(3.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(11.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.100}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const auto* firstFrame = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(firstFrame, nullptr);
    EXPECT_EQ(firstFrame->cornerRadii, UI::UILogicalCornerRadii::uniform(3.0F));

    ASSERT_TRUE(context->motion().cancelTimeline(*timeline).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* finalTarget = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(finalTarget, nullptr);
    EXPECT_EQ(finalTarget->cornerRadii, UI::UILogicalCornerRadii::uniform(11.0F));
}

TEST(UIMotionTests, CornerRadiusMotionChecksPrimitiveAtPlaybackTime)
{
    auto context = createMotionContext(8);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor shape = UI::makePanelElement(fixedSize(30.0F, 20.0F));
    shape.visual.boxPaint = UI::makeSolidEllipse(UI::rgba8(40, 40, 40, 255));
    const auto node = updater.createElement(root.rootNodeId(), shape);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const UI::UITransitionSpec radiusSpec{
        .property = UI::UIAnimatableProperty::CornerRadius,
        .duration = Core::Duration{0.100},
        .easing = UI::UIEasing::Linear,
    };
    const Core::Status ellipseDirect =
        context->motion().beginCornerRadiusTransition(*node, 8.0F, radiusSpec);
    ASSERT_FALSE(ellipseDirect.has_value());
    EXPECT_EQ(ellipseDirect.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);

    const std::array initialFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(2.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(8.0F)},
    };
    const std::array initialTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = initialFrames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.100}, .tracks = initialTracks});
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;

    const std::array replacementFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(3.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(11.0F)},
    };
    const std::array replacementTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = replacementFrames},
    };
    ASSERT_TRUE(context
                    ->motion().replaceTimeline(
                        *timeline,
                        UI::UITimelineDesc{
                            .duration = Core::Duration{0.100},
                            .tracks = replacementTracks,
                        })
                    .has_value());

    const Core::Status ellipsePlay = context->motion().playTimeline(*timeline);
    ASSERT_FALSE(ellipsePlay.has_value());
    EXPECT_EQ(ellipsePlay.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);

    const UI::UIBoxPaint linePaint = UI::makeSolidLine(
        UI::rgba8(40, 40, 40, 255), {.x = 0.0F, .y = 0.0F},
        {.x = 30.0F, .y = 20.0F}, 2.0F);
    ASSERT_TRUE(updater.setBoxPaint(*node, linePaint).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const Core::Status lineDirect =
        context->motion().beginCornerRadiusTransition(*node, 8.0F, radiusSpec);
    ASSERT_FALSE(lineDirect.has_value());
    EXPECT_EQ(lineDirect.error().code, UI::UIErrorCode::InvalidStyle);
    const Core::Status linePlay = context->motion().playTimeline(*timeline);
    ASSERT_FALSE(linePlay.has_value());
    EXPECT_EQ(linePlay.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);

    ASSERT_TRUE(
        updater
            .setBoxPaint(*node, UI::makeSolidBox(UI::rgba8(40, 40, 40, 255), 3.0F))
            .has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    ASSERT_TRUE(context->motion().cancelTimeline(*timeline).has_value());
}

TEST(UIMotionTests, BoxPaintSetterPreservesDirectOwnersWhenDirtyQueueIsFull)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 1,
        .paintSnapshotCapacity = 8,
        .motionTrackCapacity = 3,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    const UI::UIBoxPaint targetPaint =
        UI::makeSolidBox(UI::rgba8(10, 20, 30, 255), 2.0F);
    UI::UIElementDescriptor targetDescriptor =
        UI::makePanelElement(fixedSize(30.0F, 20.0F));
    targetDescriptor.visual.boxPaint = targetPaint;
    UI::UIElementDescriptor blockerDescriptor =
        UI::makePanelElement(fixedSize(30.0F, 20.0F));
    blockerDescriptor.visual.boxPaint = UI::makeSolidBox(UI::rgba8(1, 2, 3, 255));
    const auto target = updater.createElement(root.rootNodeId(), targetDescriptor);
    const auto blocker = updater.createElement(root.rootNodeId(), blockerDescriptor);
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(blocker.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());

    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *target, UI::rgba8(100, 0, 0, 255),
                        UI::UITransitionSpec{
                            .property = UI::UIAnimatableProperty::BackgroundColor,
                            .duration = Core::Duration{1.0},
                        })
                    .has_value());
    ASSERT_TRUE(context
                    ->motion().beginBorderColorTransition(
                        *target, UI::rgba8(0, 100, 0, 255),
                        UI::UITransitionSpec{
                            .property = UI::UIAnimatableProperty::BorderColor,
                            .duration = Core::Duration{1.0},
                        })
                    .has_value());
    ASSERT_TRUE(context
                    ->motion().beginCornerRadiusTransition(
                        *target, 12.0F,
                        UI::UITransitionSpec{
                            .property = UI::UIAnimatableProperty::CornerRadius,
                            .duration = Core::Duration{1.0},
                        })
                    .has_value());
    ASSERT_EQ(context->statistics().motion.activeTrackCount, 3U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());

    ASSERT_TRUE(
        updater
            .setBoxPaint(*blocker, UI::makeSolidBox(UI::rgba8(9, 8, 7, 255)))
            .has_value());
    ASSERT_EQ(context->statistics().dirtyQueuePendingCount, 1U);
    const Core::Status rejected = updater.setBoxPaint(*target, targetPaint);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 3U);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 1U);

    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    ASSERT_EQ(context->statistics().motion.activeTrackCount, 3U);
    ASSERT_TRUE(updater.setBoxPaint(*target, targetPaint).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    const auto* finalPaint = findSolidPaint(context->publication().committedPaint(), *target);
    ASSERT_NE(finalPaint, nullptr);
    EXPECT_EQ(finalPaint->solidFill,
              UI::premultiply(UI::rgba8(10, 20, 30, 255)));
    EXPECT_EQ(finalPaint->cornerRadii, UI::UILogicalCornerRadii::uniform(2.0F));
}

TEST(UIMotionTests, BoxPaintSetterRequiresExplicitTimelineCancel)
{
    auto context = createMotionContext(8);
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(30.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(10, 20, 30, 255), 2.0F);
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array radiusFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(2.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(12.0F)},
    };
    const std::array radiusTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = radiusFrames},
    };
    const std::array offsetFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Offset(0.0F, 0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Offset(8.0F, 4.0F)},
    };
    const std::array offsetTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::VisualOffset,
                                .keyframes = offsetFrames},
    };
    auto radiusTimeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{1.0}, .tracks = radiusTracks});
    auto offsetTimeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{1.0}, .tracks = offsetTracks});
    ASSERT_TRUE(radiusTimeline.has_value());
    ASSERT_TRUE(offsetTimeline.has_value());
    ASSERT_TRUE(context->motion().playTimeline(*radiusTimeline).has_value());
    ASSERT_TRUE(context->motion().playTimeline(*offsetTimeline).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    ASSERT_EQ(context->statistics().motion.activeTimelineCount, 2U);

    const UI::UIBoxPaint replacement =
        UI::makeSolidBox(UI::rgba8(0, 80, 0, 255), 4.0F);
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    const Core::Status rejected = updater.setBoxPaint(*node, replacement);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 2U);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    EXPECT_FALSE(context->statistics().paintDirty);

    ASSERT_TRUE(context->motion().cancelTimeline(*radiusTimeline).has_value());
    ASSERT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    ASSERT_TRUE(updater.setBoxPaint(*node, replacement).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    auto offsetActive = context->motion().isTimelineActive(*offsetTimeline);
    ASSERT_TRUE(offsetActive.has_value());
    EXPECT_TRUE(*offsetActive);
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* finalPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(finalPaint, nullptr);
    EXPECT_EQ(finalPaint->solidFill, UI::premultiply(UI::rgba8(0, 80, 0, 255)));
    EXPECT_EQ(finalPaint->cornerRadii, UI::UILogicalCornerRadii::uniform(4.0F));
    ASSERT_TRUE(context->motion().cancelTimeline(*offsetTimeline).has_value());
}

TEST(UIMotionTests, VisualOffsetShiftsPaintWorldRectNotLayout)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(10, 20, 30, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}).has_value());
    const auto* before = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(before, nullptr);
    const float beforeX = before->worldRect.x;
    const float beforeY = before->worldRect.y;

    UI::UITransitionSpec spec{
        .property = UI::UIAnimatableProperty::VisualOffset,
        .duration = Core::Duration{0.0},
    };
    ASSERT_TRUE(context->motion().beginVisualOffsetTransition(*node, 12.0F, 8.0F, spec).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}).has_value());
    const auto* after = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(after, nullptr);
    EXPECT_FLOAT_EQ(after->worldRect.x, beforeX + 12.0F);
    EXPECT_FLOAT_EQ(after->worldRect.y, beforeY + 8.0F);
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_FALSE(context->statistics().hitDirty);
}

TEST(UIMotionTests, StyleStateChangeCanDriveBackgroundColorTransition)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .styleClassCapacity = 4,
        .styleTokenCapacity = 4,
        .styleRuleCapacity = 8,
        .styleBucketCapacity = 8,
        .styleRulesPerBucketCapacity = 4,
        .motionTrackCapacity = 4,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto styleClass = context->style().registerStyleClass();
    ASSERT_TRUE(styleClass.has_value()) << styleClass.error().message;
    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .styleClass = *styleClass,
            .color = UI::rgba8(0, 0, 0, 255),
        },
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .styleClass = *styleClass,
            .requiredStates = UI::UIStyleState::Hovered,
            .color = UI::rgba8(100, 0, 0, 255),
        },
    };
    ASSERT_TRUE(context->style().installStyleSheet(rules).has_value());
    ASSERT_TRUE(context
                    ->motion().setStyleBackgroundColorTransition(UI::UITransitionSpec{
                        .property = UI::UIAnimatableProperty::BackgroundColor,
                        .duration = Core::Duration{0.100},
                        .easing = UI::UIEasing::Linear,
                    })
                    .has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor button = UI::makeButtonElement("Go", fixedSize(80.0F, 40.0F));
    button.visual.styleRole = UI::UIStyleRoleId::ButtonPrimary;
    const UI::UIStyleClassId classId = *styleClass;
    button.visual.styleClasses = std::span(&classId, 1);
    const auto node = updater.createElement(root.rootNodeId(), button);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    ASSERT_NE(findSolidPaint(context->publication().committedPaint(), *node), nullptr);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->solidFill, UI::premultiply(UI::rgba8(0, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);

    const UI::UIPointerInputEvent hoverInput{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = context->ownerWindow(),
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::Move,
        .position = {.x = 40.0F, .y = 20.0F},
        .delta = {.x = 1.0F, .y = 0.0F},
        .button = Platform::PointerButton::Primary,
    };
    auto route = context->input().routePointerInput(hoverInput);
    ASSERT_TRUE(route.has_value()) << route.error().message;
    // Style→motion retarget runs during paint rebuild on commitLayout.
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
    EXPECT_FALSE(context->statistics().layoutDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    const auto* mid = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(mid, nullptr);
    EXPECT_EQ(mid->solidFill, UI::premultiply(UI::rgba8(50, 0, 0, 255)));

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    const auto* completed = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(completed, nullptr);
    EXPECT_EQ(completed->solidFill, UI::premultiply(UI::rgba8(100, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);

    const UI::UIPointerInputEvent leaveInput{
        .platformFrame = Platform::PlatformFrameId{2},
        .transitionOrdinal = 0,
        .sourceSequence = 2,
        .window = context->ownerWindow(),
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::Move,
        .position = {.x = 140.0F, .y = 70.0F},
        .delta = {.x = 100.0F, .y = 50.0F},
        .button = Platform::PointerButton::Primary,
    };
    route = context->input().routePointerInput(leaveInput);
    ASSERT_TRUE(route.has_value()) << route.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);

    ASSERT_TRUE(updater.setBoxPaint(*node, UI::makeSolidBox(UI::rgba8(0, 80, 0, 255))).has_value());
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    const auto* overridden = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(overridden, nullptr);
    EXPECT_EQ(overridden->solidFill, UI::premultiply(UI::rgba8(0, 80, 0, 255)));
}

TEST(UIMotionTests, ElementCreationReservesAgainstAuthoredStyleBinding)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 16,
        .styleRuleCapacity = 4,
        .styleBucketCapacity = 4,
        .styleRulesPerBucketCapacity = 4,
        .motionTrackCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);

    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .color = UI::rgba8(0, 0, 0, 255),
        },
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .requiredStates = UI::UIStyleState::Hovered,
            .color = UI::rgba8(100, 0, 0, 255),
        },
    };
    ASSERT_TRUE(context->style().installStyleSheet(rules).has_value());
    ASSERT_TRUE(context
                    ->motion().setStyleBackgroundColorTransition(UI::UITransitionSpec{
                        .property = UI::UIAnimatableProperty::BackgroundColor,
                        .duration = Core::Duration{0.100},
                        .easing = UI::UIEasing::Linear,
                    })
                    .has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor button = UI::makeButtonElement("No motion", fixedSize(80.0F, 40.0F));
    button.visual.styleRole = UI::UIStyleRoleId::None;
    auto unbound = updater.createElement(root.rootNodeId(), button);
    ASSERT_TRUE(unbound.has_value()) << unbound.error().message;
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);

    const Core::Status initialCommit = context->publication().commitLayout({.width = 160.0F, .height = 80.0F});
    ASSERT_TRUE(initialCommit.has_value()) << initialCommit.error().message;
    const UI::UIPointerInputEvent hoverUnbound{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = context->ownerWindow(),
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::Move,
        .position = {.x = 40.0F, .y = 20.0F},
        .delta = {.x = 1.0F, .y = 0.0F},
        .button = Platform::PointerButton::Primary,
    };
    ASSERT_TRUE(context->input().routePointerInput(hoverUnbound).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 160.0F, .height = 80.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);

    button.visual.styleRole = UI::UIStyleRoleId::ButtonPrimary;
    auto firstBound = updater.createElement(root.rootNodeId(), button);
    ASSERT_TRUE(firstBound.has_value()) << firstBound.error().message;
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);

    button.text = "Capacity full";
    auto secondBound = updater.createElement(root.rootNodeId(), button);
    ASSERT_FALSE(secondBound.has_value());
    EXPECT_EQ(secondBound.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);

    ASSERT_TRUE(updater.setStyleRole(*firstBound, UI::UIStyleRoleId::None).has_value());
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);

    auto reusedReservation = updater.createElement(root.rootNodeId(), button);
    ASSERT_TRUE(reusedReservation.has_value()) << reusedReservation.error().message;
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
    ASSERT_TRUE(updater.destroy(*reusedReservation).has_value());
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);

    ASSERT_TRUE(updater.setStyleRole(*firstBound, UI::UIStyleRoleId::ButtonPrimary).has_value());
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
    ASSERT_TRUE(updater.destroy(*firstBound).has_value());
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);
}

TEST(UIMotionTests, StyleTransitionEnablePreflightsReservationsAtomically)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .styleClassCapacity = 2,
        .styleRuleCapacity = 4,
        .styleBucketCapacity = 4,
        .styleRulesPerBucketCapacity = 4,
        .motionTrackCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);

    auto styleClass = context->style().registerStyleClass();
    ASSERT_TRUE(styleClass.has_value()) << styleClass.error().message;
    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .styleClass = *styleClass,
            .color = UI::rgba8(0, 0, 0, 255),
        },
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .styleClass = *styleClass,
            .requiredStates = UI::UIStyleState::Hovered,
            .color = UI::rgba8(100, 0, 0, 255),
        },
    };
    ASSERT_TRUE(context->style().installStyleSheet(rules).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    const UI::UIStyleClassId classId = *styleClass;
    UI::UIElementDescriptor button = UI::makeButtonElement("One", fixedSize(80.0F, 40.0F));
    button.visual.styleRole = UI::UIStyleRoleId::ButtonPrimary;
    button.visual.styleClasses = std::span(&classId, 1);
    ASSERT_TRUE(updater.createElement(root.rootNodeId(), button).has_value());
    button.text = "Two";
    ASSERT_TRUE(updater.createElement(root.rootNodeId(), button).has_value());

    const UI::UITransitionSpec transition{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.100},
        .easing = UI::UIEasing::Linear,
    };
    const Core::Status enable = context->motion().setStyleBackgroundColorTransition(transition);
    ASSERT_FALSE(enable.has_value());
    EXPECT_EQ(enable.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->motion().styleBackgroundColorTransition().duration.count(), 0.0);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
}

TEST(UIMotionTests, StyleTransitionEnableDrainsDeferredRootsBeforeCapacityPreflight)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 2,
        .styleRuleCapacity = 4,
        .styleBucketCapacity = 4,
        .styleRulesPerBucketCapacity = 4,
        .motionTrackCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);

    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .color = UI::rgba8(0, 0, 0, 255),
        },
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .requiredStates = UI::UIStyleState::Hovered,
            .color = UI::rgba8(100, 0, 0, 255),
        },
    };
    ASSERT_TRUE(context->style().installStyleSheet(rules).has_value());

    auto firstRootResult = context->authoring().rootBuilder().createRoot();
    auto deferredRootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(firstRootResult.has_value());
    ASSERT_TRUE(deferredRootResult.has_value());
    UI::UIRootOwner firstRoot = std::move(*firstRootResult);
    UI::UIRootOwner deferredRoot = std::move(*deferredRootResult);

    UI::UIElementDescriptor button = UI::makeButtonElement("Bound", fixedSize(80.0F, 40.0F));
    button.visual.styleRole = UI::UIStyleRoleId::ButtonPrimary;
    auto firstUpdaterResult = context->authoring().treeUpdater(firstRoot);
    auto deferredUpdaterResult = context->authoring().treeUpdater(deferredRoot);
    ASSERT_TRUE(firstUpdaterResult.has_value());
    ASSERT_TRUE(deferredUpdaterResult.has_value());
    const auto firstNode = firstUpdaterResult->createElement(firstRoot.rootNodeId(), button);
    const auto deferredNode = deferredUpdaterResult->createElement(deferredRoot.rootNodeId(), button);
    ASSERT_TRUE(firstNode.has_value());
    ASSERT_TRUE(deferredNode.has_value());

    std::thread releaseThread([ownedRoot = std::move(deferredRoot)]() mutable {
        ownedRoot.reset();
    });
    releaseThread.join();

    ASSERT_TRUE(context
                    ->motion().setStyleBackgroundColorTransition(UI::UITransitionSpec{
                        .property = UI::UIAnimatableProperty::BackgroundColor,
                        .duration = Core::Duration{0.100},
                        .easing = UI::UIEasing::Linear,
                    })
                    .has_value());
    EXPECT_TRUE(context->contains(*firstNode));
    EXPECT_FALSE(context->contains(*deferredNode));
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
}

TEST(UIMotionTests, LongTimelineVisitsOnlyTheCurrentAndNewSegmentsDuringForwardPlayback)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    const auto node = root->rootNodeId();

    constexpr usize segmentCount = 1024;
    std::array<UI::UIKeyframe, segmentCount + 1> frames{};
    for (usize i = 0; i < frames.size(); ++i)
    {
        frames[i] = {
            .normalizedTime = static_cast<float>(i) / static_cast<float>(segmentCount),
            .value = UI::UIKeyframeValue::Scalar(static_cast<float>(i)),
            .easingToNext = UI::UIEasing::EaseOut,
        };
    }
    const std::array tracks{
        UI::UITimelineTrackDesc{node, UI::UIAnimatableProperty::LayoutWidth, frames},
    };
    CountingMemoryResource resource;
    UI::Detail::UIKeyframeTimelineStorage storage(8, 1, 1, frames.size(), 1, resource);
    const usize allocations = resource.allocationCalls();
    const auto id = storage.create({.duration = Core::Duration{segmentCount}, .tracks = tracks});
    ASSERT_TRUE(id);
    FakeMotionClock clock;
    ASSERT_TRUE(storage.play(*id, clock.now()));

    usize visits = 0;
    for (usize i = 0; i < segmentCount; ++i)
    {
        clock.advance(Core::Duration{0.5});
        ASSERT_EQ(storage.sample(clock.now()), 1U);
        ASSERT_FLOAT_EQ(storage.presentationFor(node).layoutWidth, static_cast<float>(i) + 0.75F);
        ASSERT_EQ(storage.lastSampledSegmentCount(), i == 0 ? 1U : 2U);
        visits += storage.lastSampledSegmentCount();

        // An exact interior keyframe still belongs to the previous segment.
        clock.advance(Core::Duration{0.5});
        const bool complete = i + 1 == segmentCount;
        ASSERT_EQ(storage.sample(clock.now()), complete ? 0U : 1U);
        ASSERT_EQ(storage.lastSampledSegmentCount(), complete ? 0U : 1U);
        visits += storage.lastSampledSegmentCount();
        if (!complete)
        {
            ASSERT_FLOAT_EQ(storage.presentationFor(node).layoutWidth, static_cast<float>(i + 1));
        }
    }
    EXPECT_EQ(visits, 3 * segmentCount - 2);
    ASSERT_EQ(storage.lastTargets().size(), 1U);
    EXPECT_FLOAT_EQ(storage.lastTargets().front().value.scalar, static_cast<float>(segmentCount));
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, TimelineRecoversEarlierSegmentsAndRestartsFromTheRetargetSample)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    const auto node = root->rootNodeId();
    const std::array frames{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{0.25F, UI::UIKeyframeValue::Scalar(8.0F)},
        UI::UIKeyframe{0.5F, UI::UIKeyframeValue::Scalar(4.0F)},
        UI::UIKeyframe{0.75F, UI::UIKeyframeValue::Scalar(12.0F)},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Scalar(0.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{node, UI::UIAnimatableProperty::CornerRadius, frames},
    };
    CountingMemoryResource resource;
    UI::Detail::UIKeyframeTimelineStorage storage(8, 1, 1, frames.size(), 1, resource);
    const auto id = storage.create({
        .duration = Core::Duration{8.0}, .delay = Core::Duration{1.0}, .tracks = tracks,
    });
    ASSERT_TRUE(id);
    ASSERT_TRUE(storage.play(*id, {}));
    const auto at = [](double seconds) {
        return Core::MonotonicTimePoint{} +
               std::chrono::duration_cast<Core::MonotonicDuration>(Core::Duration{seconds});
    };
    const auto check = [&](double time, float expected, usize segments) {
        EXPECT_EQ(storage.sample(at(time)), 1U);
        EXPECT_FLOAT_EQ(storage.presentationFor(node).cornerRadius, expected);
        EXPECT_EQ(storage.lastSampledSegmentCount(), segments);
    };
    check(8.0, 6.0F, 4);
    check(7.0, 12.0F, 3); // Exactly the cached lower bound.
    check(4.0, 6.0F, 2);
    check(6.0, 8.0F, 2);

    // Retarget samples the old schedule at 8s, keeping the 6s value published.
    ASSERT_TRUE(storage.play(*id, at(8.0)));
    EXPECT_FLOAT_EQ(storage.presentationFor(node).cornerRadius, 8.0F);
    check(8.5, 6.0F, 1);
    check(10.0, 7.0F, 1);
    check(16.0, 6.0F, 4);
    ASSERT_TRUE(storage.cancel(*id));
    ASSERT_TRUE(storage.play(*id, at(16.0)));
    check(17.0, 0.0F, 1);
    check(18.0, 4.0F, 1);
}

TEST(UIMotionTests, TimelineSamplesTypedTracksWithoutLayoutOrHitRebuild)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 32,
        .timelineCapacity = 2,
        .timelineTrackCapacity = 8,
        .timelineKeyframeCapacity = 16,
        .activeTimelineCapacity = 2,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(40.0F, 30.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());

    const std::array colorFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
    };
    const std::array opacityFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(1.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(0.5F)},
    };
    const std::array radiusFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(8.0F)},
    };
    const std::array offsetFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Offset(0.0F, 0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Offset(12.0F, 4.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = colorFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::Opacity,
                                .keyframes = opacityFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = radiusFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::VisualOffset,
                                .keyframes = offsetFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .delay = Core::Duration{0.0},
        .tracks = tracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    EXPECT_EQ(context->statistics().motion.timelineCount, 1U);
    EXPECT_EQ(context->statistics().motion.timelineTrackCount, 4U);
    EXPECT_EQ(context->statistics().motion.keyframeCount, 8U);

    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_FALSE(context->statistics().hitDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());
    const auto* middle = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(middle, nullptr);
    // Background 50 with opacity 0.75 is premultiplied with integer truncation.
    EXPECT_EQ(middle->solidFill.red, 37);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    EXPECT_GT(context->statistics().motion.lastSampledTimelineTrackCount, 0U);
    EXPECT_GT(context->statistics().motion.lastSampledKeyframeSegmentCount, 0U);
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_FALSE(context->statistics().hitDirty);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    EXPECT_EQ(context->statistics().motion.lastSampledTimelineCount, 1U);
    EXPECT_EQ(context->statistics().motion.lastSampledTimelineTrackCount, 4U);
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    EXPECT_EQ(context->statistics().motion.lastSampledTimelineCount, 0U);
    EXPECT_EQ(context->statistics().motion.lastSampledTimelineTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.lastSampledTimelineLayoutTrackCount, 0U);
    EXPECT_EQ(context->statistics().motion.lastSampledKeyframeSegmentCount, 0U);
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    EXPECT_EQ(context->statistics().motion.timelineTrackCount, 4U);
    const auto* finalPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(finalPaint, nullptr);
    EXPECT_EQ(finalPaint->solidFill.red, 50);
}

TEST(UIMotionTests, LabelSharesTimelineOpacityWithDirectTextColorAndBoxOffset)
{
    CountingMemoryResource resource;
    FakeMotionClock clock;
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 2, // One fill and one glyph, no spare entries.
        .textByteCapacity = 32,
        .motionTrackCapacity = 2,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 1,
        .timelineKeyframeCapacity = 2,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config, resource);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());

    auto label = UI::makeLabelElement("A", fixedSize(40.0F, 24.0F));
    label.visual.boxPaint = UI::makeSolidBox(UI::rgba8(200, 0, 0));
    label.textStyle = UI::UITextStyle{.color = UI::rgba8(0, 0, 0)};
    const auto node = updater->createElement(root->rootNodeId(), label);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    constexpr UI::UILogicalSize viewport{80.0F, 60.0F};
    ASSERT_TRUE(context->publication().commitLayout(viewport).has_value());
    const auto initial = context->publication().committedPaint().entries();
    ASSERT_EQ(initial.size(), 2U);
    const auto box = initial[0].worldRect;
    const auto glyph = initial[1].worldRect;

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(1.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(0.5F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::Opacity,
                                .keyframes = frames},
    };
    constexpr Core::Duration duration{0.1};
    auto timeline = context->motion().createTimeline({.duration = duration, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    ASSERT_TRUE(context->motion().beginTextColorTransition(*node, UI::rgba8(0, 200, 0),
        {.property = UI::UIAnimatableProperty::TextColor, .duration = duration}).has_value());
    ASSERT_TRUE(context->motion().beginVisualOffsetTransition(*node, 8.0F, 4.0F,
        {.property = UI::UIAnimatableProperty::VisualOffset, .duration = duration}).has_value());

    const auto advance = [&] {
        clock.advance(Core::Duration{0.05});
        ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
        ASSERT_TRUE(context->publication().commitLayout(viewport).has_value());
    };
    const auto expectPaint = [&](u8 alpha, u8 green, float dx, float dy) {
        const auto entries = context->publication().committedPaint().entries();
        ASSERT_EQ(entries.size(), 2U);
        EXPECT_EQ(entries[0].node, *node);
        EXPECT_EQ(entries[0].solidFill, UI::premultiply(UI::rgba8(200, 0, 0, alpha)));
        EXPECT_FLOAT_EQ(entries[0].worldRect.x, box.x + dx);
        EXPECT_FLOAT_EQ(entries[0].worldRect.y, box.y + dy);
        EXPECT_EQ(entries[1].node, *node);
        EXPECT_EQ(entries[1].solidFill, UI::premultiply(UI::rgba8(0, green, 0, alpha)));
        EXPECT_EQ(entries[1].worldRect, glyph);
    };
    const auto allocations = resource.allocationCalls();
    advance();
    expectPaint(191, 100, 4.0F, 2.0F);
    advance();
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 0U);
    expectPaint(128, 200, 8.0F, 4.0F);

    // A new direct fade starts from the completed timeline value. At zero
    // opacity preflight must drop both entries, then restore them on snap.
    ASSERT_TRUE(context->motion().beginOpacityTransition(*node, 0.0F,
        {.property = UI::UIAnimatableProperty::Opacity, .duration = duration}).has_value());
    advance();
    expectPaint(64, 200, 8.0F, 4.0F);
    advance();
    EXPECT_TRUE(context->publication().committedPaint().entries().empty());
    ASSERT_TRUE(context->motion().beginOpacityTransition(*node, 1.0F,
        {.property = UI::UIAnimatableProperty::Opacity}).has_value());
    ASSERT_TRUE(context->publication().commitLayout(viewport).has_value());
    expectPaint(255, 200, 8.0F, 4.0F);
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, LayoutTimelinePublishesLayoutHitAndPaintFromOneSample)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 8,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 4,
        .timelineKeyframeCapacity = 8,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(overlayStyle(10.0F, 12.0F, 20.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(updater.setPointerHitPolicy(*node, UI::UIPointerHitPolicy::Targetable).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 120.0F, .height = 80.0F}).has_value());

    const std::array widthFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(20.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(60.0F)},
    };
    const std::array heightFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(10.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(30.0F)},
    };
    const std::array layoutOffsetFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Offset(10.0F, 12.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Offset(50.0F, 32.0F)},
    };
    const std::array colorFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutWidth,
                                .keyframes = widthFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutHeight,
                                .keyframes = heightFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutOffset,
                                .keyframes = layoutOffsetFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = colorFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .tracks = tracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 hitRevision = context->publication().committedHit().hitRevision();
    const u64 paintRevision = context->publication().committedPaint().paintRevision();

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->publication().commitLayout({.width = 120.0F, .height = 80.0F}).has_value());
    const auto* layout = findLayoutEntry(context->publication().committedLayout(), *node);
    const auto* hit = findHitEntry(context->publication().committedHit(), *node);
    const auto* paint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(layout, nullptr);
    ASSERT_NE(hit, nullptr);
    ASSERT_NE(paint, nullptr);
    const UI::UILogicalRect expected{
        .x = 30.0F,
        .y = 22.0F,
        .width = 40.0F,
        .height = 20.0F,
    };
    EXPECT_EQ(layout->worldRect, expected);
    EXPECT_EQ(hit->worldRect, expected);
    EXPECT_EQ(paint->worldRect, expected);
    EXPECT_EQ(paint->solidFill, UI::premultiply(UI::rgba8(50, 0, 0, 255)));
    const UI::UIPointerHitQueryResult movedHit = context->input().queryPointerHit({50.0F, 30.0F});
    ASSERT_TRUE(movedHit.hasTarget());
    EXPECT_EQ(movedHit.target.node, *node);
    EXPECT_FALSE(context->input().queryPointerHit({15.0F, 15.0F}).hasTarget());
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision + 1U);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision + 1U);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision + 1U);

    const UI::UIContextStatistics statistics = context->statistics();
    EXPECT_EQ(statistics.motion.lastSampledTimelineCount, 1U);
    EXPECT_EQ(statistics.motion.lastSampledTimelineTrackCount, 4U);
    EXPECT_EQ(statistics.motion.lastSampledTimelineLayoutTrackCount, 3U);
    EXPECT_EQ(statistics.motion.lastSampledKeyframeSegmentCount, 4U);
    EXPECT_EQ(statistics.lastLayoutPassCount, 1U);
    EXPECT_EQ(statistics.lastHitRebuildCount, 1U);
    EXPECT_EQ(statistics.lastPaintSnapshotRebuildCount, 1U);
    EXPECT_FALSE(statistics.layoutDirty);
    EXPECT_FALSE(statistics.hitDirty);
    EXPECT_FALSE(statistics.paintDirty);
}

TEST(UIMotionTests, MixedDirtyBatchPromotesSharedAncestorsAndRetriesAtExactCapacity)
{
    CountingMemoryResource resource;
    FakeMotionClock clock;
    const UI::UIContextCapacityConfig config{
        .nodeCapacity = 6,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 4,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 6,
        .timelineKeyframeCapacity = 12,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto result = UI::UIContext::Create(makeMotionWindow(), config, resource);
    ASSERT_TRUE(result);
    auto& context = **result;
    auto motion = context.motion();
    ASSERT_TRUE(motion.setMotionClock(&clock));
    auto root = context.authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = context.authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    auto panel = UI::makePanelElement(overlayStyle(0.0F, 0.0F, 10.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0));
    const auto branch = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(branch);
    const auto leaf = updater->createElement(*branch, panel);
    const auto sibling = updater->createElement(*branch, panel);
    const auto paintOnly = updater->createElement(root->rootNodeId(), panel);
    const auto unrelated = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(leaf && sibling && paintOnly && unrelated);
    auto publication = context.publication();
    const auto commit = [&] { return publication.commitLayout({.width = 80.0F, .height = 60.0F}); };
    ASSERT_TRUE(commit());

    using Property = UI::UIAnimatableProperty;
    const std::array size{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Scalar(10.0F)},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Scalar(20.0F)},
    };
    const std::array offset{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Offset(0.0F, 0.0F)},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Offset(20.0F, 0.0F)},
    };
    const std::array color{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0))},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0))},
    };
    // The branch is reached from the leaf before its own layout request.
    // Only the leaf, branch, root and paint-only node need queue slots.
    const std::array tracks{
        UI::UITimelineTrackDesc{*leaf, Property::LayoutWidth, size},
        UI::UITimelineTrackDesc{*branch, Property::LayoutOffset, offset},
        UI::UITimelineTrackDesc{*leaf, Property::LayoutHeight, size},
        UI::UITimelineTrackDesc{*paintOnly, Property::BackgroundColor, color},
        UI::UITimelineTrackDesc{*leaf, Property::BackgroundColor, color},
        UI::UITimelineTrackDesc{*paintOnly, Property::VisualOffset, offset},
    };
    const auto timeline = motion.createTimeline({.duration = Core::Duration{1.0}, .tracks = tracks});
    ASSERT_TRUE(timeline);
    const auto allocations = resource.allocationCalls();
    const auto changed = UI::makeSolidBox(UI::rgba8(1, 2, 3));
    ASSERT_TRUE(updater->setBoxPaint(*unrelated, changed));
    const auto blocked = motion.playTimeline(*timeline);
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code, UI::UIErrorCode::CapacityExceeded);
    const auto failed = context.statistics();
    EXPECT_EQ(failed.dirtyQueuePendingCount, 1U);
    EXPECT_FALSE(failed.layoutDirty);
    EXPECT_FALSE(failed.hitDirty);
    EXPECT_EQ(failed.motion.activeTimelineCount, 0U);
    ASSERT_TRUE(commit());
    EXPECT_EQ(context.statistics().lastLayoutPassCount, 0U);

    ASSERT_TRUE(updater->setBoxPaint(*leaf, changed));
    ASSERT_TRUE(motion.playTimeline(*timeline));
    EXPECT_EQ(context.statistics().dirtyQueuePendingCount, 4U);
    ASSERT_TRUE(commit());
    // At time zero all constraints are unchanged. Only a direct style change
    // on the branch can require its unanimated child to be measured again.
    EXPECT_EQ(context.statistics().lastLayoutMeasuredNodeCount, 4U);
    EXPECT_EQ(context.statistics().dirtyQueuePendingCount, 0U);
    clock.advance(Core::Duration{0.5});
    ASSERT_TRUE(commit());
    const auto* moved = findLayoutEntry(publication.committedLayout(), *sibling);
    const auto* resized = findSolidPaint(publication.committedPaint(), *leaf);
    const auto* shifted = findSolidPaint(publication.committedPaint(), *paintOnly);
    ASSERT_NE(moved, nullptr);
    ASSERT_NE(resized, nullptr);
    ASSERT_NE(shifted, nullptr);
    EXPECT_EQ(moved->worldRect.x, 10.0F);
    EXPECT_EQ(resized->worldRect.width, 15.0F);
    EXPECT_EQ(resized->worldRect.height, 15.0F);
    EXPECT_EQ(resized->solidFill.red, 50);
    EXPECT_EQ(shifted->worldRect.x, 10.0F);
    EXPECT_EQ(shifted->solidFill.red, 50);
    EXPECT_EQ(context.statistics().dirtyQueueHighWater, 4U);
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, MixedLayoutTimelineFailureKeepsPublishedSampleAndRetriesAtAbsoluteTime)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 1,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 2,
        .timelineKeyframeCapacity = 7,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(overlayStyle(10.0F, 12.0F, 20.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(updater.setPointerHitPolicy(*node, UI::UIPointerHitPolicy::Targetable).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 120.0F, .height = 80.0F}).has_value());

    const std::array widthFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(20.0F)},
        UI::UIKeyframe{.normalizedTime = 0.125F, .value = UI::UIKeyframeValue::Scalar(25.0F)},
        UI::UIKeyframe{.normalizedTime = 0.375F, .value = UI::UIKeyframeValue::Scalar(35.0F)},
        UI::UIKeyframe{.normalizedTime = 0.625F, .value = UI::UIKeyframeValue::Scalar(45.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(60.0F)},
    };
    const std::array colorFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutWidth,
                                .keyframes = widthFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = colorFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .tracks = tracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    // Commit width segment 2, then overflow Paint while sampling segment 3.
    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->publication().commitLayout({.width = 120.0F, .height = 80.0F}).has_value());
    ASSERT_EQ(context->statistics().motion.lastSampledKeyframeSegmentCount, 3U);
    ASSERT_TRUE(updater
                    .setBoxPaint(root.rootNodeId(), UI::makeSolidBox(UI::rgba8(1, 2, 3, 255)))
                    .has_value());

    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 hitRevision = context->publication().committedHit().hitRevision();
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    const auto* publishedLayout = findLayoutEntry(context->publication().committedLayout(), *node);
    const auto* publishedPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(publishedLayout, nullptr);
    ASSERT_NE(publishedPaint, nullptr);
    const UI::UILogicalRect publishedRect = publishedLayout->worldRect;
    const UI::UIPremultipliedRgba8Color publishedFill = publishedPaint->solidFill;

    clock.advance(Core::Duration{0.025});
    const Core::Status rejected = context->publication().commitLayout({.width = 120.0F, .height = 80.0F});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    EXPECT_EQ(findLayoutEntry(context->publication().committedLayout(), *node)->worldRect, publishedRect);
    EXPECT_EQ(findHitEntry(context->publication().committedHit(), *node)->worldRect, publishedRect);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->worldRect, publishedRect);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->solidFill, publishedFill);
    EXPECT_EQ(context->statistics().motion.layoutTimelineCommitFailureCount, 1U);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    ASSERT_TRUE(context->motion().isTimelineActive(*timeline).has_value());
    EXPECT_TRUE(*context->motion().isTimelineActive(*timeline));

    ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), {}).has_value());
    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->publication().commitLayout({.width = 120.0F, .height = 80.0F}).has_value());
    const auto* recoveredLayout = findLayoutEntry(context->publication().committedLayout(), *node);
    const auto* recoveredHit = findHitEntry(context->publication().committedHit(), *node);
    const auto* recoveredPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(recoveredLayout, nullptr);
    ASSERT_NE(recoveredHit, nullptr);
    ASSERT_NE(recoveredPaint, nullptr);
    EXPECT_FLOAT_EQ(recoveredLayout->worldRect.width, 50.0F);
    EXPECT_EQ(recoveredHit->worldRect, recoveredLayout->worldRect);
    EXPECT_EQ(recoveredPaint->worldRect, recoveredLayout->worldRect);
    EXPECT_EQ(recoveredPaint->solidFill, UI::premultiply(UI::rgba8(75, 0, 0, 255)));
    // Retry visits width segments 2, 3 and 4 plus the single color segment.
    EXPECT_EQ(context->statistics().motion.lastSampledKeyframeSegmentCount, 4U);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision + 1U);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision + 1U);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision + 1U);
    EXPECT_EQ(context->statistics().motion.layoutTimelineCommitFailureCount, 1U);
}

TEST(UIMotionTests, LayoutTimelineLateFailureRollsBackDirectMotionCandidates)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 3,
        .motionTrackCapacity = 2,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 1,
        .timelineKeyframeCapacity = 2,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    const auto createPaintedPanel = [&](float y) {
        UI::UIElementDescriptor panel =
            UI::makePanelElement(overlayStyle(0.0F, y, 20.0F, 10.0F));
        panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
        return updater.createElement(root.rootNodeId(), panel);
    };
    const auto layoutNode = createPaintedPanel(0.0F);
    const auto unfinishedDirectNode = createPaintedPanel(20.0F);
    const auto completingDirectNode = createPaintedPanel(40.0F);
    ASSERT_TRUE(layoutNode.has_value()) << layoutNode.error().message;
    ASSERT_TRUE(unfinishedDirectNode.has_value()) << unfinishedDirectNode.error().message;
    ASSERT_TRUE(completingDirectNode.has_value()) << completingDirectNode.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());

    const std::array widthFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(20.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(60.0F)},
    };
    const std::array layoutTracks{
        UI::UITimelineTrackDesc{.node = *layoutNode,
                                .property = UI::UIAnimatableProperty::LayoutWidth,
                                .keyframes = widthFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .tracks = layoutTracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());

    const UI::UITransitionSpec unfinishedSpec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.100},
    };
    const UI::UITransitionSpec completingSpec{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.050},
    };
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *unfinishedDirectNode, UI::rgba8(200, 0, 0, 255), unfinishedSpec)
                    .has_value());
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *completingDirectNode, UI::rgba8(0, 100, 0, 255), completingSpec)
                    .has_value());
    ASSERT_TRUE(updater
                    .setBoxPaint(root.rootNodeId(),
                                 UI::makeSolidBox(UI::rgba8(1, 2, 3, 255)))
                    .has_value());

    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 hitRevision = context->publication().committedHit().hitRevision();
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    clock.advance(Core::Duration{0.050});
    const Core::Status rejected = context->publication().commitLayout({.width = 100.0F, .height = 80.0F});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 2U);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
    EXPECT_EQ(context->statistics().motion.layoutTimelineCommitFailureCount, 1U);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    const auto* rejectedUnfinishedPaint =
        findSolidPaint(context->publication().committedPaint(), *unfinishedDirectNode);
    const auto* rejectedCompletingPaint =
        findSolidPaint(context->publication().committedPaint(), *completingDirectNode);
    ASSERT_NE(rejectedUnfinishedPaint, nullptr);
    ASSERT_NE(rejectedCompletingPaint, nullptr);
    EXPECT_EQ(rejectedUnfinishedPaint->solidFill,
              UI::premultiply(UI::rgba8(0, 0, 0, 255)));
    EXPECT_EQ(rejectedCompletingPaint->solidFill,
              UI::premultiply(UI::rgba8(0, 0, 0, 255)));

    // A failed candidate must not become the retarget start. At the next
    // half-sample this is 100 from the last committed 0, not 150 from 100.
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *unfinishedDirectNode, UI::rgba8(200, 0, 0, 255), unfinishedSpec)
                    .has_value());
    ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), {}).has_value());
    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F}).has_value());

    const auto* recoveredLayout = findLayoutEntry(context->publication().committedLayout(), *layoutNode);
    const auto* unfinishedPaint =
        findSolidPaint(context->publication().committedPaint(), *unfinishedDirectNode);
    const auto* completedPaint =
        findSolidPaint(context->publication().committedPaint(), *completingDirectNode);
    ASSERT_NE(recoveredLayout, nullptr);
    ASSERT_NE(unfinishedPaint, nullptr);
    ASSERT_NE(completedPaint, nullptr);
    EXPECT_FLOAT_EQ(recoveredLayout->worldRect.width, 60.0F);
    EXPECT_EQ(unfinishedPaint->solidFill,
              UI::premultiply(UI::rgba8(100, 0, 0, 255)));
    EXPECT_EQ(completedPaint->solidFill,
              UI::premultiply(UI::rgba8(0, 100, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    EXPECT_EQ(context->statistics().motion.layoutTimelineCommitFailureCount, 1U);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision + 1U);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision + 1U);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision + 1U);
}

TEST(UIMotionTests, LayoutTimelineLateFailureDefersStyleActivationAndKeepsDirectSample)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 3,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 2,
        .styleRuleCapacity = 4,
        .styleBucketCapacity = 4,
        .styleRulesPerBucketCapacity = 4,
        .motionTrackCapacity = 2,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 1,
        .timelineKeyframeCapacity = 2,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .color = UI::rgba8(0, 0, 0, 255),
        },
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::ButtonPrimary,
            .requiredStates = UI::UIStyleState::Disabled,
            .color = UI::rgba8(100, 0, 0, 255),
        },
    };
    ASSERT_TRUE(context->style().installStyleSheet(rules).has_value());
    ASSERT_TRUE(context
                    ->motion().setStyleBackgroundColorTransition(UI::UITransitionSpec{
                        .property = UI::UIAnimatableProperty::BackgroundColor,
                        .duration = Core::Duration{0.100},
                        .easing = UI::UIEasing::Linear,
                    })
                    .has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor stylePanel =
        UI::makeButtonElement({}, overlayStyle(0.0F, 0.0F, 20.0F, 10.0F));
    stylePanel.visual.styleRole = UI::UIStyleRoleId::ButtonPrimary;
    const auto styleNode = updater.createElement(root.rootNodeId(), stylePanel);
    ASSERT_TRUE(styleNode.has_value()) << styleNode.error().message;

    UI::UIElementDescriptor directPanel =
        UI::makePanelElement(overlayStyle(0.0F, 20.0F, 20.0F, 10.0F));
    directPanel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto directNode = updater.createElement(root.rootNodeId(), directPanel);
    ASSERT_TRUE(directNode.has_value()) << directNode.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    ASSERT_NE(findSolidPaint(context->publication().committedPaint(), *styleNode), nullptr);
    ASSERT_NE(findSolidPaint(context->publication().committedPaint(), *directNode), nullptr);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);

    const std::array widthFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(20.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(60.0F)},
    };
    const std::array layoutTracks{
        UI::UITimelineTrackDesc{.node = *styleNode,
                                .property = UI::UIAnimatableProperty::LayoutWidth,
                                .keyframes = widthFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .tracks = layoutTracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    ASSERT_TRUE(context
                    ->motion().beginBackgroundColorTransition(
                        *directNode, UI::rgba8(200, 0, 0, 255),
                        UI::UITransitionSpec{
                            .property = UI::UIAnimatableProperty::BackgroundColor,
                            .duration = Core::Duration{0.100},
                            .easing = UI::UIEasing::Linear,
                        })
                    .has_value());
    ASSERT_TRUE(updater.setEnabled(*styleNode, false).has_value());
    ASSERT_TRUE(updater
                    .setBoxPaint(root.rootNodeId(),
                                 UI::makeSolidBox(UI::rgba8(1, 2, 3, 255)))
                    .has_value());

    clock.advance(Core::Duration{0.050});
    const Core::Status rejected = context->publication().commitLayout({.width = 100.0F, .height = 60.0F});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_EQ(context->statistics().motion.reservedTrackCount, 1U);
    const auto* rejectedStyle = findSolidPaint(context->publication().committedPaint(), *styleNode);
    const auto* rejectedDirect = findSolidPaint(context->publication().committedPaint(), *directNode);
    ASSERT_NE(rejectedStyle, nullptr);
    ASSERT_NE(rejectedDirect, nullptr);
    EXPECT_EQ(rejectedStyle->solidFill, UI::premultiply(UI::rgba8(0, 0, 0, 255)));
    EXPECT_EQ(rejectedDirect->solidFill, UI::premultiply(UI::rgba8(0, 0, 0, 255)));

    ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), {}).has_value());
    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    const auto* recoveredLayout = findLayoutEntry(context->publication().committedLayout(), *styleNode);
    const auto* recoveredStyle = findSolidPaint(context->publication().committedPaint(), *styleNode);
    const auto* recoveredDirect = findSolidPaint(context->publication().committedPaint(), *directNode);
    ASSERT_NE(recoveredLayout, nullptr);
    ASSERT_NE(recoveredStyle, nullptr);
    ASSERT_NE(recoveredDirect, nullptr);
    EXPECT_FLOAT_EQ(recoveredLayout->worldRect.width, 50.0F);
    EXPECT_EQ(recoveredStyle->solidFill, UI::premultiply(UI::rgba8(0, 0, 0, 255)));
    EXPECT_EQ(recoveredDirect->solidFill, UI::premultiply(UI::rgba8(150, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 2U);

    clock.advance(Core::Duration{0.050});
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    const auto* finalLayout = findLayoutEntry(context->publication().committedLayout(), *styleNode);
    const auto* styleMiddle = findSolidPaint(context->publication().committedPaint(), *styleNode);
    const auto* directFinal = findSolidPaint(context->publication().committedPaint(), *directNode);
    ASSERT_NE(finalLayout, nullptr);
    ASSERT_NE(styleMiddle, nullptr);
    ASSERT_NE(directFinal, nullptr);
    EXPECT_FLOAT_EQ(finalLayout->worldRect.width, 60.0F);
    EXPECT_EQ(styleMiddle->solidFill, UI::premultiply(UI::rgba8(50, 0, 0, 255)));
    EXPECT_EQ(directFinal->solidFill, UI::premultiply(UI::rgba8(200, 0, 0, 255)));
    EXPECT_EQ(context->statistics().motion.activeTrackCount, 1U);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
}

TEST(UIMotionTests, ReducedMotionSnapsActiveLayoutTimelineThroughOneAtomicCommit)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 4,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 3,
        .timelineKeyframeCapacity = 6,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel =
        UI::makePanelElement(overlayStyle(2.0F, 4.0F, 20.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(20, 30, 40, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value()) << node.error().message;
    ASSERT_TRUE(updater.setPointerHitPolicy(*node, UI::UIPointerHitPolicy::Targetable).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());

    const std::array widthFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(20.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(70.0F)},
    };
    const std::array heightFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(10.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(35.0F)},
    };
    const std::array offsetFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Offset(2.0F, 4.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Offset(22.0F, 14.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutWidth,
                                .keyframes = widthFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutHeight,
                                .keyframes = heightFrames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::LayoutOffset,
                                .keyframes = offsetFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{1.0},
        .tracks = tracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    clock.advance(Core::Duration{0.5});
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    const UI::UILogicalRect middle{
        .x = 12.0F,
        .y = 9.0F,
        .width = 45.0F,
        .height = 22.5F,
    };
    ASSERT_NE(findLayoutEntry(context->publication().committedLayout(), *node), nullptr);
    ASSERT_NE(findHitEntry(context->publication().committedHit(), *node), nullptr);
    ASSERT_NE(findSolidPaint(context->publication().committedPaint(), *node), nullptr);
    EXPECT_EQ(findLayoutEntry(context->publication().committedLayout(), *node)->worldRect, middle);
    EXPECT_EQ(findHitEntry(context->publication().committedHit(), *node)->worldRect, middle);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->worldRect, middle);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);

    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 hitRevision = context->publication().committedHit().hitRevision();
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    ASSERT_TRUE(context->motion().setReducedMotion(true).has_value());
    EXPECT_TRUE(context->motion().reducedMotion());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    EXPECT_EQ(findLayoutEntry(context->publication().committedLayout(), *node)->worldRect, middle);
    EXPECT_EQ(findHitEntry(context->publication().committedHit(), *node)->worldRect, middle);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *node)->worldRect, middle);

    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    const auto* finalLayout = findLayoutEntry(context->publication().committedLayout(), *node);
    const auto* finalHit = findHitEntry(context->publication().committedHit(), *node);
    const auto* finalPaint = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(finalLayout, nullptr);
    ASSERT_NE(finalHit, nullptr);
    ASSERT_NE(finalPaint, nullptr);
    const UI::UILogicalRect final{
        .x = 22.0F,
        .y = 14.0F,
        .width = 70.0F,
        .height = 35.0F,
    };
    EXPECT_EQ(finalLayout->worldRect, final);
    EXPECT_EQ(finalHit->worldRect, final);
    EXPECT_EQ(finalPaint->worldRect, final);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision + 1U);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), hitRevision + 1U);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision + 1U);

    const u64 finalLayoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 finalHitRevision = context->publication().committedHit().hitRevision();
    const u64 finalPaintRevision = context->publication().committedPaint().paintRevision();
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}).has_value());
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), finalLayoutRevision);
    EXPECT_EQ(context->publication().committedHit().hitRevision(), finalHitRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), finalPaintRevision);
    EXPECT_EQ(context->statistics().lastLayoutPassCount, 0U);
}

TEST(UIMotionTests, TimelinePlayFailsClosedWhenPaintTargetsCannotReserveDirtyQueue)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 1,
        .paintSnapshotCapacity = 4,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 2,
        .timelineKeyframeCapacity = 4,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    const auto child = updater.createElement(root.rootNodeId(), UI::makePanelElement(fixedSize(20.0F, 10.0F)));
    ASSERT_TRUE(child.has_value()) << child.error().message;
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array rootFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 0))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(20, 30, 40, 255))},
    };
    const std::array childFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 0))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(50, 60, 70, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = root.rootNodeId(),
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = rootFrames},
        UI::UITimelineTrackDesc{.node = *child,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = childFrames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.100},
        .tracks = tracks,
    });
    ASSERT_TRUE(timeline.has_value()) << timeline.error().message;

    const Core::Status play = context->motion().playTimeline(*timeline);
    ASSERT_FALSE(play.has_value());
    EXPECT_EQ(play.error().code, UI::UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(context->motion().isTimelineActive(*timeline).has_value());
    EXPECT_FALSE(*context->motion().isTimelineActive(*timeline));
    const UI::UIContextStatistics statistics = context->statistics();
    EXPECT_EQ(statistics.dirtyQueuePendingCount, 0U);
    EXPECT_FALSE(statistics.layoutDirty);
    EXPECT_FALSE(statistics.paintDirty);
    EXPECT_TRUE(context->publication().committedPaint().empty());
}

TEST(UIMotionTests, TimelineActiveCapacityFailurePreservesExistingPlayback)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 16,
        .timelineCapacity = 2,
        .timelineTrackCapacity = 2,
        .timelineKeyframeCapacity = 4,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto firstNode = updater.createElement(root.rootNodeId(), panel);
    const auto secondNode = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(firstNode.has_value());
    ASSERT_TRUE(secondNode.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array firstFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(80, 0, 0, 255))},
    };
    const std::array secondFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(8.0F)},
    };
    const std::array firstTracks{
        UI::UITimelineTrackDesc{.node = *firstNode,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = firstFrames},
    };
    const std::array secondTracks{
        UI::UITimelineTrackDesc{.node = *secondNode,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = secondFrames},
    };
    auto firstTimeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = firstTracks});
    auto secondTimeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = secondTracks});
    ASSERT_TRUE(firstTimeline.has_value());
    ASSERT_TRUE(secondTimeline.has_value());

    ASSERT_TRUE(context->motion().playTimeline(*firstTimeline).has_value());
    const Core::Status secondPlay = context->motion().playTimeline(*secondTimeline);
    ASSERT_FALSE(secondPlay.has_value());
    EXPECT_EQ(secondPlay.error().code, UI::UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(context->motion().isTimelineActive(*firstTimeline).has_value());
    EXPECT_TRUE(*context->motion().isTimelineActive(*firstTimeline));
    ASSERT_TRUE(context->motion().isTimelineActive(*secondTimeline).has_value());
    EXPECT_FALSE(*context->motion().isTimelineActive(*secondTimeline));
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);

    clock.advance(Core::Duration{0.1});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
}

TEST(UIMotionTests, TimelineDefinitionReusesPropertyMasksAfterLateFailuresAtFullCapacity)
{
    constexpr usize nodeCount = 256;
    constexpr usize trackCount = nodeCount * 4;
    CountingMemoryResource resource;
    const UI::UIContextCapacityConfig config{
        .nodeCapacity = nodeCount,
        .rootCapacity = 1,
        .timelineCapacity = 1,
        .timelineTrackCapacity = trackCount,
        .timelineKeyframeCapacity = trackCount * 2,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto result = UI::UIContext::Create(makeMotionWindow(), config, resource);
    ASSERT_TRUE(result);
    auto& context = **result;
    auto root = context.authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = context.authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    const auto panel = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    const auto stale = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(stale);
    ASSERT_TRUE(updater->destroy(*stale));
    auto other = createMotionContext();
    ASSERT_NE(other, nullptr);
    auto foreign = other->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(foreign);

    using Property = UI::UIAnimatableProperty;
    const std::array scalar{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Scalar(1.0F)},
    };
    const std::array offset{
        UI::UIKeyframe{0.0F, UI::UIKeyframeValue::Offset(0.0F, 0.0F)},
        UI::UIKeyframe{1.0F, UI::UIKeyframeValue::Offset(2.0F, 3.0F)},
    };
    // Separate each node's properties by a full block. LayoutOffset uses bit 8.
    std::array<UI::UITimelineTrackDesc, trackCount> tracks{};
    for (usize i = 0; i < nodeCount; ++i)
    {
        auto node = root->rootNodeId();
        if (i != 0)
        {
            const auto child = updater->createElement(node, panel);
            ASSERT_TRUE(child);
            node = *child;
        }
        tracks[i] = {node, Property::Opacity, scalar};
        tracks[nodeCount + i] = {node, Property::CornerRadius, scalar};
        tracks[2 * nodeCount + i] = {node, Property::LayoutWidth, scalar};
        tracks[3 * nodeCount + i] = {node, Property::LayoutOffset, offset};
    }
    ASSERT_EQ(stale->index(), tracks[1].node.index());
    ASSERT_NE(stale->generation(), tracks[1].node.generation());
    ASSERT_EQ(foreign->rootNodeId().index(), tracks.front().node.index());
    const UI::UITimelineDesc desc{.duration = Core::Duration{1.0}, .tracks = tracks};
    const auto last = tracks.back();
    const usize allocations = resource.allocationCalls();
    auto motion = context.motion();
    tracks.back() = tracks[3 * nodeCount];
    const auto duplicate = motion.createTimeline(desc);
    ASSERT_FALSE(duplicate);
    EXPECT_EQ(duplicate.error().code, UI::UIErrorCode::InvalidStyle);
    EXPECT_EQ(context.statistics().motion.timelineTrackHighWater, 0U);
    tracks.back() = last;
    const auto timeline = motion.createTimeline(desc);
    ASSERT_TRUE(timeline);

    const auto rejectLast = [&](UI::UITimelineTrackDesc invalid, auto expected) {
        tracks.back() = invalid;
        const auto status = motion.replaceTimeline(*timeline, desc);
        ASSERT_FALSE(status);
        EXPECT_EQ(status.error().code, expected);
    };
    rejectLast(tracks.front(), UI::UIErrorCode::InvalidStyle);
    rejectLast({*stale, Property::Opacity, scalar}, UI::UIErrorCode::InvalidNode);
    rejectLast({foreign->rootNodeId(), Property::Opacity, scalar}, UI::UIErrorCode::WrongOwnerWindow);
    rejectLast({last.node, static_cast<Property>(0xFFFF), scalar}, UI::UIErrorCode::InvalidStyle);
    rejectLast({last.node, Property::LayoutOffset, scalar}, UI::UIErrorCode::InvalidStyle);
    tracks.back() = last;
    ASSERT_TRUE(motion.replaceTimeline(*timeline, desc));
    EXPECT_EQ(context.statistics().motion.timelineTrackCount, trackCount);
    EXPECT_EQ(context.statistics().motion.keyframeCount, trackCount * 2);
    EXPECT_EQ(context.statistics().motion.timelineCancelCount, 0U);
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, TimelineActiveReplacementValidatesBeforeReservingDirtyNodesAndCanRetry)
{
    const UI::UIContextCapacityConfig config{
        .nodeCapacity = 2,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 1,
        .paintSnapshotCapacity = 4,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 2,
        .timelineKeyframeCapacity = 4,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto result = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(result);
    auto& context = **result;
    FakeMotionClock clock;
    auto motion = context.motion();
    ASSERT_TRUE(motion.setMotionClock(&clock));
    auto root = context.authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = context.authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    auto panel = UI::makePanelElement(fixedSize(20.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(node);
    auto publication = context.publication();
    const auto commit = [&] { return publication.commitLayout({.width = 80.0F, .height = 60.0F}); };
    ASSERT_TRUE(commit());

    const auto frame = [](float time, u8 red) {
        return UI::UIKeyframe{time, UI::UIKeyframeValue::Color(UI::rgba8(red, 0, 0, 255))};
    };
    const std::array original{frame(0.0F, 0), frame(1.0F, 80)};
    const std::array replacement{frame(0.0F, 120), frame(1.0F, 200)};
    const auto property = UI::UIAnimatableProperty::BackgroundColor;
    const std::array tracks{UI::UITimelineTrackDesc{*node, property, original}};
    const std::array nextTracks{UI::UITimelineTrackDesc{*node, property, replacement}};
    const UI::UITimelineDesc next{.duration = Core::Duration{1.0}, .tracks = nextTracks};
    const auto timeline = motion.createTimeline({.duration = Core::Duration{1.0}, .tracks = tracks});
    ASSERT_TRUE(timeline);
    ASSERT_TRUE(motion.playTimeline(*timeline));
    ASSERT_TRUE(commit());
    ASSERT_TRUE(updater->setBoxPaint(root->rootNodeId(), UI::makeSolidBox(UI::rgba8(1, 2, 3, 255))));
    ASSERT_EQ(context.statistics().dirtyQueuePendingCount, 1U);

    const std::array repeated{nextTracks[0], nextTracks[0]};
    const auto invalid = motion.replaceTimeline(*timeline, {.duration = next.duration, .tracks = repeated});
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, UI::UIErrorCode::InvalidStyle);
    const auto blocked = motion.replaceTimeline(*timeline, next);
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context.statistics().dirtyQueuePendingCount, 1U);
    EXPECT_EQ(context.statistics().motion.activeTimelineCount, 1U);
    EXPECT_EQ(context.statistics().motion.timelineCancelCount, 0U);
    ASSERT_TRUE(commit());

    const auto expectRed = [&](u8 red) {
        ASSERT_TRUE(commit());
        const auto* paint = findSolidPaint(publication.committedPaint(), *node);
        ASSERT_NE(paint, nullptr);
        EXPECT_EQ(paint->solidFill.red, red);
    };
    clock.advance(Core::Duration{0.5});
    ASSERT_TRUE(motion.sampleMotion(clock.now()));
    expectRed(40);
    ASSERT_TRUE(motion.replaceTimeline(*timeline, next));
    EXPECT_EQ(context.statistics().motion.activeTimelineCount, 0U);
    EXPECT_EQ(context.statistics().motion.timelineCancelCount, 1U);
    expectRed(80);
    ASSERT_TRUE(motion.playTimeline(*timeline));
    clock.advance(Core::Duration{0.5});
    ASSERT_TRUE(motion.sampleMotion(clock.now()));
    expectRed(160);
}

TEST(UIMotionTests, TimelineReplaceCapacityFailurePreservesActiveDefinitionAtomically)
{
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 8,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 1,
        .timelineKeyframeCapacity = 2,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array originalFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(80, 0, 0, 255))},
    };
    const std::array originalTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = originalFrames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = originalTracks});
    ASSERT_TRUE(timeline.has_value());
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());

    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* beforeFailure = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(beforeFailure, nullptr);
    EXPECT_EQ(beforeFailure->solidFill.red, 20);
    const usize cancelCount = context->statistics().motion.timelineCancelCount;

    const std::array oversizedFrames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(10, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 0.5F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(200, 0, 0, 255))},
    };
    const std::array oversizedTracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = oversizedFrames},
    };
    const Core::Status replace = context->motion().replaceTimeline(
        *timeline,
        UI::UITimelineDesc{.duration = Core::Duration{0.2}, .tracks = oversizedTracks});
    ASSERT_FALSE(replace.has_value());
    EXPECT_EQ(replace.error().code, UI::UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(context->motion().isTimelineActive(*timeline).has_value());
    EXPECT_TRUE(*context->motion().isTimelineActive(*timeline));
    EXPECT_EQ(context->statistics().motion.timelineTrackCount, 1U);
    EXPECT_EQ(context->statistics().motion.keyframeCount, 2U);
    EXPECT_EQ(context->statistics().motion.timelineCancelCount, cancelCount);

    clock.advance(Core::Duration{0.075});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* completed = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(completed, nullptr);
    EXPECT_EQ(completed->solidFill.red, 80);
}

TEST(UIMotionTests, TimelineRetargetUsesCurrentPresentationAsEffectiveFirstKeyframe)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 0.5F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(200, 0, 0, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value());
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());

    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* firstQuarter = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(firstQuarter, nullptr);
    EXPECT_EQ(firstQuarter->solidFill.red, 50);

    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    EXPECT_EQ(context->statistics().motion.timelineRetargetCount, 1U);
    clock.advance(Core::Duration{0.025});
    ASSERT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* retargetedQuarter = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(retargetedQuarter, nullptr);
    EXPECT_EQ(retargetedQuarter->solidFill.red, 75);
}

TEST(UIMotionTests, TimelineIdentityRejectsStaleGenerationAndForeignContext)
{
    auto firstContext = createMotionContext();
    auto secondContext = createMotionContext();
    ASSERT_NE(firstContext, nullptr);
    ASSERT_NE(secondContext, nullptr);

    auto firstRootResult = firstContext->authoring().rootBuilder().createRoot();
    auto secondRootResult = secondContext->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(firstRootResult.has_value());
    ASSERT_TRUE(secondRootResult.has_value());
    UI::UIRootOwner firstRoot = std::move(*firstRootResult);
    UI::UIRootOwner secondRoot = std::move(*secondRootResult);
    auto firstUpdaterResult = firstContext->authoring().treeUpdater(firstRoot);
    auto secondUpdaterResult = secondContext->authoring().treeUpdater(secondRoot);
    ASSERT_TRUE(firstUpdaterResult.has_value());
    ASSERT_TRUE(secondUpdaterResult.has_value());
    UI::UITreeUpdater firstUpdater = std::move(*firstUpdaterResult);
    UI::UITreeUpdater secondUpdater = std::move(*secondUpdaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto firstNode = firstUpdater.createElement(firstRoot.rootNodeId(), panel);
    const auto secondNode = secondUpdater.createElement(secondRoot.rootNodeId(), panel);
    ASSERT_TRUE(firstNode.has_value());
    ASSERT_TRUE(secondNode.has_value());

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(4.0F)},
    };
    const std::array firstTracks{
        UI::UITimelineTrackDesc{.node = *firstNode,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = frames},
    };
    const std::array secondTracks{
        UI::UITimelineTrackDesc{.node = *secondNode,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = frames},
    };
    auto stale = firstContext->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = firstTracks});
    auto foreignPeer = secondContext->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = secondTracks});
    ASSERT_TRUE(stale.has_value());
    ASSERT_TRUE(foreignPeer.has_value());
    EXPECT_EQ(stale->index(), foreignPeer->index());
    EXPECT_EQ(stale->generation(), foreignPeer->generation());
    EXPECT_NE(*stale, *foreignPeer);
    EXPECT_FALSE(secondContext->motion().isTimelineActive(*stale).has_value());
    EXPECT_FALSE(secondContext->motion().playTimeline(*stale).has_value());

    ASSERT_TRUE(firstContext->motion().destroyTimeline(*stale).has_value());
    auto replacement = firstContext->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = firstTracks});
    ASSERT_TRUE(replacement.has_value());
    EXPECT_EQ(stale->index(), replacement->index());
    EXPECT_NE(stale->generation(), replacement->generation());
    EXPECT_FALSE(firstContext->motion().isTimelineActive(*stale).has_value());
    EXPECT_FALSE(firstContext->motion().playTimeline(*stale).has_value());
    ASSERT_TRUE(firstContext->motion().playTimeline(*replacement).has_value());
}

TEST(UIMotionTests, InactiveTimelineCancelAndDestroyDoNotApplyAuthoredTarget)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);

    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(10, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(10, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(200, 0, 0, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value());

    ASSERT_TRUE(context->motion().cancelTimeline(*timeline).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* afterCancel = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(afterCancel, nullptr);
    EXPECT_EQ(afterCancel->solidFill.red, 10);

    ASSERT_TRUE(context->motion().destroyTimeline(*timeline).has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* afterDestroy = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(afterDestroy, nullptr);
    EXPECT_EQ(afterDestroy->solidFill.red, 10);
    EXPECT_FALSE(context->motion().isTimelineActive(*timeline).has_value());
}

TEST(UIMotionTests, TimelineActivityQueryRejectsWrongOwnerThread)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    const auto node = updater.createElement(
        root.rootNodeId(), UI::makePanelElement(fixedSize(20.0F, 20.0F)));
    ASSERT_TRUE(node.has_value());
    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Scalar(4.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value());

    bool queryHasValue = true;
    Core::ErrorCode queryError{};
    std::thread worker([&] {
        const Core::Result<bool> query = context->motion().isTimelineActive(*timeline);
        queryHasValue = query.has_value();
        if (!query)
        {
            queryError = query.error().code;
        }
    });
    worker.join();

    EXPECT_FALSE(queryHasValue);
    EXPECT_EQ(queryError, UI::UIErrorCode::WrongOwnerThread);
}

TEST(UIMotionTests, TimelineWarmPlaybackDoesNotAllocateFromContextResource)
{
    CountingMemoryResource resource;
    UI::UIContextCapacityConfig config{
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 8,
        .timelineCapacity = 1,
        .timelineTrackCapacity = 1,
        .timelineKeyframeCapacity = 3,
        .activeTimelineCapacity = 1,
        .applyDefaultProductChrome = false,
    };
    auto contextResult = UI::UIContext::Create(makeMotionWindow(), config, resource);
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 0.5F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(50, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F,
                       .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0, 255))},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node,
                                .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(
        UI::UITimelineDesc{.duration = Core::Duration{0.1}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value());

    const auto runPlayback = [&] {
        EXPECT_TRUE(context->motion().playTimeline(*timeline).has_value());
        clock.advance(Core::Duration{0.05});
        EXPECT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
        clock.advance(Core::Duration{0.05});
        EXPECT_TRUE(context->motion().sampleMotion(clock.now()).has_value());
        EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    };
    runPlayback();
    const usize allocationCallsAfterWarmup = resource.allocationCalls();
    runPlayback();
    runPlayback();
    EXPECT_EQ(resource.allocationCalls(), allocationCallsAfterWarmup);
}

TEST(UIMotionTests, TimelineValidationConflictAndReducedMotionAreFailClosed)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock).has_value());
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0, 255));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());

    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0, 255))},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(80, 0, 0, 255))},
    };
    const std::array duplicateTracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
    };
    const auto invalid = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.1}, .tracks = duplicateTracks});
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(context->statistics().motion.timelineCount, 0U);

    const std::array validTracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::BackgroundColor,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.1}, .tracks = validTracks});
    ASSERT_TRUE(timeline.has_value());
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    UI::UITransitionSpec direct{
        .property = UI::UIAnimatableProperty::BackgroundColor,
        .duration = Core::Duration{0.1},
    };
    EXPECT_FALSE(context->motion().beginBackgroundColorTransition(*node, UI::rgba8(0, 80, 0, 255), direct));

    ASSERT_TRUE(context->motion().setReducedMotion(true).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    EXPECT_TRUE(context->motion().isTimelineActive(*timeline).has_value());
    EXPECT_FALSE(*context->motion().isTimelineActive(*timeline));
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const auto* snapped = findSolidPaint(context->publication().committedPaint(), *node);
    ASSERT_NE(snapped, nullptr);
    EXPECT_EQ(snapped->solidFill.red, 80);
}

TEST(UIMotionTests, DestroyingBoundNodeCancelsTimelineAndStaleDefinitionFails)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value());
    UI::UIRootOwner root = std::move(*rootResult);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value());
    UI::UITreeUpdater updater = std::move(*updaterResult);
    UI::UIElementDescriptor panel = UI::makePanelElement(fixedSize(20.0F, 20.0F));
    const auto node = updater.createElement(root.rootNodeId(), panel);
    ASSERT_TRUE(node.has_value());
    ASSERT_TRUE(context->publication().commitLayout({.width = 80.0F, .height = 60.0F}).has_value());
    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(4.0F)},
    };
    const std::array tracks{
        UI::UITimelineTrackDesc{.node = *node, .property = UI::UIAnimatableProperty::CornerRadius,
                                .keyframes = frames},
    };
    auto timeline = context->motion().createTimeline(UI::UITimelineDesc{
        .duration = Core::Duration{0.1}, .tracks = tracks});
    ASSERT_TRUE(timeline.has_value());
    ASSERT_TRUE(context->motion().playTimeline(*timeline).has_value());
    ASSERT_TRUE(updater.destroy(*node).has_value());
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 0U);
    ASSERT_TRUE(context->motion().destroyTimeline(*timeline).has_value());
    EXPECT_FALSE(context->motion().cancelTimeline(*timeline));
}

TEST(UIMotionTests, TimelineReleaseChecksWindowAndGenerationAtFullCapacity)
{
    constexpr usize timelineCount = 256;
    constexpr usize nodeCount = timelineCount + 1;
    constexpr usize trackCount = timelineCount * 4;
    auto context = UI::UIContext::Create(makeMotionWindow(), {.nodeCapacity = nodeCount, .rootCapacity = 1});
    ASSERT_TRUE(context);
    auto root = (*context)->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = (*context)->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    const auto panel = UI::makePanelElement(fixedSize(10.0F, 10.0F));
    const auto stale = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(stale);
    ASSERT_TRUE(updater->destroy(*stale));
    auto otherContext = createMotionContext();
    ASSERT_NE(otherContext, nullptr);
    auto otherRoot = otherContext->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(otherRoot);

    using Property = UI::UIAnimatableProperty;
    CountingMemoryResource resource;
    UI::Detail::UIKeyframeTimelineStorage storage(
        nodeCount, timelineCount, trackCount, 2 * trackCount, timelineCount, resource);
    const usize allocations = resource.allocationCalls();
    const std::array frames{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Scalar(0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Scalar(1.0F)},
    };
    std::array<UI::UINodeId, nodeCount> nodes{};
    nodes[0] = root->rootNodeId();
    for (usize i = 1; i < nodeCount; ++i)
    {
        const auto node = updater->createElement(nodes[0], panel);
        ASSERT_TRUE(node);
        nodes[i] = *node;
    }
    for (usize i = 0; i < timelineCount; ++i)
    {
        const std::array tracks{
            UI::UITimelineTrackDesc{nodes[i], Property::Opacity, frames},
            UI::UITimelineTrackDesc{nodes[i], Property::CornerRadius, frames},
            UI::UITimelineTrackDesc{nodes[i], Property::LayoutWidth, frames},
            UI::UITimelineTrackDesc{nodes[i], Property::LayoutHeight, frames},
        };
        const auto id = storage.create({.duration = Core::Duration{1.0}, .tracks = tracks});
        ASSERT_TRUE(id);
        ASSERT_TRUE(storage.play(*id, {}));
    }
    ASSERT_EQ(storage.trackCount(), trackCount);
    const auto foreign = otherRoot->rootNodeId();
    ASSERT_EQ(foreign.index(), nodes[0].index());
    ASSERT_EQ(foreign.generation(), nodes[0].generation());
    ASSERT_NE(foreign.ownerWindow(), nodes[0].ownerWindow());
    ASSERT_EQ(stale->index(), nodes[1].index());
    ASSERT_NE(stale->generation(), nodes[1].generation());
    for (const auto unrelated : {foreign, *stale, nodes.back(), UI::UINodeId{}})
    {
        EXPECT_FALSE(storage.hasPresentationOwner(unrelated, Property::Opacity));
        EXPECT_FALSE(storage.presentationFor(unrelated).hasOpacity);
        storage.releaseNode(unrelated);
        EXPECT_TRUE(storage.lastTargets().empty());
    }
    EXPECT_EQ(storage.cancelCount(), 0U);
    ASSERT_EQ(storage.activeCount(), timelineCount);

    // Discard a pending completion before removing the first active entry.
    // The last timeline moves into its place and must remain independently live.
    FakeMotionClock clock;
    clock.advance(Core::Duration{1.0});
    storage.beginCandidateSample(clock.now());
    ASSERT_TRUE(storage.hasCandidateSample());
    EXPECT_EQ(storage.lastSampledTrackCount(), trackCount);
    storage.releaseNode(nodes[0]);
    EXPECT_FALSE(storage.hasCandidateSample());
    storage.commitCandidateSample();
    EXPECT_EQ(storage.activeCount(), timelineCount - 1);
    EXPECT_FLOAT_EQ(storage.presentationFor(nodes[1]).opacity, 0.0F);
    EXPECT_TRUE(storage.hasPresentationOwner(nodes[timelineCount - 1], Property::LayoutHeight));
    for (const auto node : nodes)
    {
        storage.releaseNode(node);
        EXPECT_FALSE(storage.hasPresentationOwner(node, Property::Opacity));
        EXPECT_TRUE(storage.lastTargets().empty());
    }
    EXPECT_EQ(storage.cancelCount(), timelineCount);
    EXPECT_EQ(storage.activeCount(), 0U);
    EXPECT_EQ(storage.timelineCount(), timelineCount);
    EXPECT_EQ(storage.trackCount(), trackCount);
    EXPECT_EQ(resource.allocationCalls(), allocations);
}

TEST(UIMotionTests, DestroySubtreeCancelsOnlyBoundTimelinesAndPublishesSurvivingTargets)
{
    auto context = createMotionContext();
    ASSERT_NE(context, nullptr);
    FakeMotionClock clock;
    ASSERT_TRUE(context->motion().setMotionClock(&clock));
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater);
    auto panel = UI::makePanelElement(overlayStyle(0.0F, 0.0F, 20.0F, 10.0F));
    panel.visual.boxPaint = UI::makeSolidBox(UI::rgba8(0, 0, 0));
    const auto parent = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(parent);
    const auto child = updater->createElement(*parent, panel);
    const auto survivor = updater->createElement(root->rootNodeId(), panel);
    const auto independent = updater->createElement(root->rootNodeId(), panel);
    ASSERT_TRUE(child);
    ASSERT_TRUE(survivor);
    ASSERT_TRUE(independent);
    ASSERT_TRUE(updater->setPointerHitPolicy(*survivor, UI::UIPointerHitPolicy::Targetable));
    const UI::UILogicalSize viewport{120.0F, 80.0F};
    ASSERT_TRUE(context->publication().commitLayout(viewport));

    using Property = UI::UIAnimatableProperty;
    const std::array colors{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(0, 0, 0))},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Color(UI::rgba8(100, 0, 0))},
    };
    const std::array offsets{
        UI::UIKeyframe{.normalizedTime = 0.0F, .value = UI::UIKeyframeValue::Offset(0.0F, 0.0F)},
        UI::UIKeyframe{.normalizedTime = 1.0F, .value = UI::UIKeyframeValue::Offset(40.0F, 0.0F)},
    };
    const std::array paintTracks{
        UI::UITimelineTrackDesc{*child, Property::BackgroundColor, colors},
        UI::UITimelineTrackDesc{*child, Property::BorderColor, colors},
        UI::UITimelineTrackDesc{*parent, Property::BackgroundColor, colors},
        UI::UITimelineTrackDesc{*survivor, Property::BackgroundColor, colors},
    };
    const std::array layoutTracks{
        UI::UITimelineTrackDesc{*child, Property::LayoutOffset, offsets},
        UI::UITimelineTrackDesc{*survivor, Property::LayoutOffset, offsets},
    };
    const std::array otherTracks{UI::UITimelineTrackDesc{*independent, Property::BackgroundColor, colors}};
    const auto create = [&](std::span<const UI::UITimelineTrackDesc> tracks) {
        return context->motion().createTimeline({.duration = Core::Duration{1.0}, .tracks = tracks});
    };
    const auto paint = create(paintTracks);
    const auto layout = create(layoutTracks);
    const auto other = create(otherTracks);
    const auto inactive = create(paintTracks);
    ASSERT_TRUE(paint);
    ASSERT_TRUE(layout);
    ASSERT_TRUE(other);
    ASSERT_TRUE(inactive);
    ASSERT_TRUE(context->motion().playTimeline(*paint));
    ASSERT_TRUE(context->motion().playTimeline(*layout));
    ASSERT_TRUE(context->motion().playTimeline(*other));
    clock.advance(Core::Duration{0.25});
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto* before = findSolidPaint(context->publication().committedPaint(), *survivor);
    ASSERT_NE(before, nullptr);
    EXPECT_FLOAT_EQ(before->worldRect.x, 10.0F);
    EXPECT_EQ(before->solidFill.red, 25);

    ASSERT_TRUE(updater->destroy(*parent));
    const auto motion = context->statistics().motion;
    EXPECT_EQ(motion.timelineCancelCount, 2U);
    EXPECT_EQ(motion.timelineCount, 4U);
    EXPECT_EQ(motion.activeTimelineCount, 1U);
    ASSERT_TRUE(context->motion().isTimelineActive(*other).value_or(false));
    clock.advance(Core::Duration{0.25});
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto* hit = findHitEntry(context->publication().committedHit(), *survivor);
    const auto* finalPaint = findSolidPaint(context->publication().committedPaint(), *survivor);
    const auto* continuing = findSolidPaint(context->publication().committedPaint(), *independent);
    ASSERT_NE(hit, nullptr);
    ASSERT_NE(finalPaint, nullptr);
    ASSERT_NE(continuing, nullptr);
    EXPECT_FLOAT_EQ(hit->worldRect.x, 40.0F);
    EXPECT_EQ(hit->worldRect, finalPaint->worldRect);
    EXPECT_EQ(finalPaint->solidFill.red, 100);
    EXPECT_EQ(continuing->solidFill.red, 50);
    EXPECT_EQ(findSolidPaint(context->publication().committedPaint(), *child), nullptr);

    // Reuse both node slots. Neither the cancelled nor the never-played
    // definition may now claim the new generations.
    ASSERT_TRUE(updater->createElement(root->rootNodeId(), panel));
    ASSERT_TRUE(updater->createElement(root->rootNodeId(), panel));
    EXPECT_FALSE(context->motion().playTimeline(*paint));
    EXPECT_FALSE(context->motion().playTimeline(*layout));
    EXPECT_FALSE(context->motion().playTimeline(*inactive));
    EXPECT_EQ(context->statistics().motion.timelineCancelCount, 2U);
    EXPECT_EQ(context->statistics().motion.activeTimelineCount, 1U);
}

} // namespace
} // namespace Tina::Tests
