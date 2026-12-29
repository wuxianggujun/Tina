#include <gtest/gtest.h>

#include "detail/UILayoutPrimitives.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace Tina::Tests {
namespace {

TEST(UILayoutPrimitivesTests, NormalizesNegativeZeroAndChecksFiniteExtent)
{
    const float normalized = UI::Detail::normalizeFloat(-0.0F);

    EXPECT_FLOAT_EQ(normalized, 0.0F);
    EXPECT_FALSE(std::signbit(normalized));
    EXPECT_TRUE(UI::Detail::isFiniteNonNegative(0.0F));
    EXPECT_FALSE(UI::Detail::isFiniteNonNegative(-1.0F));
    EXPECT_FALSE(UI::Detail::isFiniteNonNegative(
        (std::numeric_limits<float>::infinity)()));
}

TEST(UILayoutPrimitivesTests, LayoutRectRequiresFiniteOriginExtentAndEdges)
{
    EXPECT_TRUE(UI::Detail::isFiniteLayoutRect(
        {.x = 1.0F, .y = 2.0F, .width = 3.0F, .height = 4.0F}));
    EXPECT_FALSE(UI::Detail::isFiniteLayoutRect(
        {.x = 1.0F, .y = 2.0F, .width = -1.0F, .height = 4.0F}));
    EXPECT_FALSE(UI::Detail::isFiniteLayoutRect(
        {.x = (std::numeric_limits<float>::infinity)(),
         .y = 2.0F,
         .width = 3.0F,
         .height = 4.0F}));
    EXPECT_FALSE(UI::Detail::isFiniteLayoutRect(
        {.x = (std::numeric_limits<float>::max)(),
         .y = 2.0F,
         .width = (std::numeric_limits<float>::max)(),
         .height = 4.0F}));
}

TEST(UILayoutPrimitivesTests, LayoutStateModelsStartStableAndComparePreparedInputs)
{
    const UI::Detail::LayoutScratchState scratch{};
    const UI::Detail::LayoutPreparedInputs initial{};
    UI::Detail::LayoutPreparedInputs changed{};
    changed.contentConstraints.width = UI::UILayoutAxisConstraint::Tight(0.0F);

    EXPECT_EQ(scratch.effectiveVisibility, UI::UIVisibility::Visible);
    EXPECT_EQ(scratch.paintLayer, UI::Detail::UIPaintLayer::Content);
    EXPECT_EQ(scratch.preparedInputs, initial);
    EXPECT_NE(initial, changed);
}

TEST(UILayoutPrimitivesTest, PaintLayerOrdersContentBelowModalPopupAndTooltip)
{
    using Layer = UI::Detail::UIPaintLayer;
    using Kind = UI::Detail::BuiltinElementKind;

    EXPECT_LT(Layer::Content, Layer::Modal);
    EXPECT_LT(Layer::Modal, Layer::Popup);
    EXPECT_LT(Layer::Popup, Layer::Tooltip);

    EXPECT_EQ(UI::Detail::paintLayerForKind(Kind::Panel), Layer::Content);
    EXPECT_EQ(UI::Detail::paintLayerForKind(Kind::Modal), Layer::Modal);
    EXPECT_EQ(UI::Detail::paintLayerForKind(Kind::Popup), Layer::Popup);
    EXPECT_EQ(UI::Detail::paintLayerForKind(Kind::Menu), Layer::Popup);
    EXPECT_EQ(UI::Detail::paintLayerForKind(Kind::Tooltip), Layer::Tooltip);

    // Promotion moves whole subtrees and never demotes: a child cannot outrank
    // its own parent, which is what the hit and semantics builders rely on.
    EXPECT_EQ(UI::Detail::combinePaintLayer(Layer::Popup, Layer::Content), Layer::Popup);
    EXPECT_EQ(UI::Detail::combinePaintLayer(Layer::Content, Layer::Popup), Layer::Popup);
    EXPECT_EQ(UI::Detail::combinePaintLayer(Layer::Popup, Layer::Tooltip), Layer::Tooltip);
    EXPECT_EQ(UI::Detail::combinePaintLayer(Layer::Tooltip, Layer::Popup), Layer::Tooltip);
}

TEST(UILayoutPrimitivesTests, PaintOrderScansPreorderOnceAndFollowsOnlyCurrentLayerLinks)
{
    using Layer = UI::Detail::UIPaintLayer;
    constexpr u32 count = 4096;
    std::vector<UI::Detail::LayoutScratchState> scratch(count);
    std::vector<u32> order(count);
    for (u32 i = 0; i < count; ++i)
    {
        order[i] = count - 1U - i;
    }
    std::vector<u32> emitted;
    emitted.reserve(count);
    usize accesses = 0;
    usize menuChecks = 0;
    const auto visit = [&](std::span<const u32> preorder) {
        emitted.clear();
        accesses = menuChecks = 0;
        UI::Detail::visitLayoutInPaintOrder(preorder,
            [&](u32 index) -> auto& { ++accesses; return scratch[index]; },
            [&](u32 index) { emitted.push_back(index); },
            [&](u32) { ++menuChecks; return false; }, [] {});
    };
    visit({});
    EXPECT_EQ(accesses, 0U);
    EXPECT_TRUE(emitted.empty());
    visit(order);
    EXPECT_EQ(accesses, count);
    EXPECT_EQ(menuChecks, 0U);
    EXPECT_EQ(emitted, order);

    // Widely separated elevated entries must not trigger scans of the gaps.
    scratch[4095].paintLayer = scratch[0].paintLayer = Layer::Tooltip;
    scratch[4094].paintLayer = scratch[1].paintLayer = Layer::Popup;
    scratch[4093].paintLayer = scratch[2].paintLayer = Layer::Modal;
    visit(order);
    EXPECT_EQ(accesses, count + 6U); // One write and one read per link.
    EXPECT_EQ(menuChecks, 2U);
    std::vector<u32> expected(order.begin() + 3, order.end() - 3);
    expected.insert(expected.end(), {4093, 2, 4094, 1, 4095, 0});
    EXPECT_EQ(emitted, expected);

    // The old heads become singletons. Their stale links now point at holes.
    const std::array sparse{4095U, 4094U, 4093U, 4U};
    visit(sparse);
    EXPECT_EQ(accesses, sparse.size());
    EXPECT_EQ(menuChecks, 1U);
    EXPECT_EQ(emitted, (std::vector<u32>{4, 4093, 4094, 4095}));
}

TEST(UILayoutPrimitivesTests, ResolvesAndClampsAxisSpecificOuterSizes)
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Percent(50.0F);
    style.size.height = UI::UILayoutLength::Px(24.0F);
    style.minMax.minWidth = UI::UILayoutLength::Px(60.0F);
    style.minMax.maxHeight = UI::UILayoutLength::Px(20.0F);
    UI::Detail::LayoutScratchState scratch{};
    scratch.parentContentConstraints = UI::UILayoutConstraints::Tight({100.0F, 80.0F});
    UI::Detail::LayoutPassStatistics statistics{};

    EXPECT_FLOAT_EQ(UI::Detail::resolvedWidth(style, scratch, statistics), 50.0F);
    EXPECT_FLOAT_EQ(UI::Detail::resolvedHeight(style, scratch, statistics), 24.0F);
    EXPECT_FLOAT_EQ(UI::Detail::clampWidth(50.0F, style, scratch, statistics), 60.0F);
    EXPECT_FLOAT_EQ(UI::Detail::clampHeight(24.0F, style, scratch, statistics), 20.0F);
    EXPECT_FLOAT_EQ(UI::Detail::resolveInset(
                        UI::UILayoutLength::Percent(25.0F), 80.0F, statistics),
                    20.0F);
    EXPECT_FALSE(UI::Detail::isCrossAxisAuto(style, UI::UIFlexDirection::Column));
    EXPECT_FALSE(UI::Detail::isCrossAxisAuto(style, UI::UIFlexDirection::Row));
    const UI::UILayoutStyle autoStyle{};
    EXPECT_TRUE(UI::Detail::isCrossAxisAuto(autoStyle, UI::UIFlexDirection::Column));
    EXPECT_TRUE(UI::Detail::isCrossAxisAuto(autoStyle, UI::UIFlexDirection::Row));
    EXPECT_EQ(statistics.percentMeasureFallbackCount, 0U);
}

TEST(UILayoutPrimitivesTests, ResolvesPixelsAndPercentWithExplicitFallbackCount)
{
    UI::Detail::LayoutPassStatistics statistics{};

    const auto pixels = UI::Detail::resolveLength(
        UI::UILayoutLength::Px(12.0F), {}, &statistics);
    const auto percent = UI::Detail::resolveLength(
        UI::UILayoutLength::Percent(25.0F), UI::UILayoutAxisConstraint::Tight(200.0F), &statistics);
    const auto fallback = UI::Detail::resolveLength(
        UI::UILayoutLength::Percent(25.0F), {.maximum = 200.0F}, &statistics);

    EXPECT_TRUE(pixels.hasValue);
    EXPECT_FLOAT_EQ(pixels.value, 12.0F);
    EXPECT_TRUE(percent.hasValue);
    EXPECT_FLOAT_EQ(percent.value, 50.0F);
    EXPECT_FALSE(fallback.hasValue);
    EXPECT_EQ(statistics.percentMeasureFallbackCount, 1U);
}

TEST(UILayoutPrimitivesTests, ResolverWithoutStatisticsRejectsUnresolvedLengths)
{
    const auto unresolved = UI::Detail::resolveLength(
        UI::UILayoutLength::Percent(50.0F), {.maximum = 100.0F});
    const auto automatic = UI::Detail::resolveLength(
        UI::UILayoutLength::Auto(), UI::UILayoutAxisConstraint::Tight(100.0F));

    EXPECT_FALSE(unresolved.hasValue);
    EXPECT_FALSE(automatic.hasValue);
}

TEST(UILayoutPrimitivesTests, MinimumWinsConflictingRangeAndOutputIsNonNegative)
{
    UI::Detail::LayoutPassStatistics statistics{};

    EXPECT_FLOAT_EQ(UI::Detail::clampWithMinMax(
                        15.0F, UI::UILayoutLength::Px(20.0F),
                        UI::UILayoutLength::Px(10.0F), {}, statistics),
                    20.0F);
    EXPECT_FLOAT_EQ(UI::Detail::clampWithMinMax(
                        -10.0F, UI::UILayoutLength::Auto(),
                        UI::UILayoutLength::Auto(), {}, statistics),
                    0.0F);
}


TEST(UILayoutPrimitivesTests, FlexBasisOverridesMeasuredMainSizeAndStillAppliesConstraints)
{
    UI::UILayoutStyle style{};
    style.flexItem.basis = UI::UILayoutLength::Px(80.0F);
    style.minMax.maxWidth = UI::UILayoutLength::Px(70.0F);
    UI::Detail::LayoutScratchState scratch{};
    scratch.measuredSize = {.width = 25.0F, .height = 30.0F};
    UI::Detail::LayoutPassStatistics statistics{};

    EXPECT_FLOAT_EQ(
        UI::Detail::flexBaseMainSize(style, scratch, true, 200.0F, statistics),
        70.0F);
    EXPECT_FLOAT_EQ(
        UI::Detail::flexBaseMainSize(style, scratch, false, 200.0F, statistics),
        80.0F);
}

TEST(UILayoutPrimitivesTests, OverlayPlacementResolvesAlignmentOffsetsAndStretch)
{
    UI::UILayoutStyle style{};
    style.margin = {
        .left = 5.0F,
        .top = 7.0F,
        .right = 15.0F,
        .bottom = 13.0F,
    };
    style.overlay.horizontal = UI::UIAxisAlignment::Center;
    style.overlay.vertical = UI::UIAxisAlignment::End;
    style.overlay.offset.x = UI::UILayoutLength::Percent(10.0F);
    style.overlay.offset.y = UI::UILayoutLength::Px(3.0F);
    UI::Detail::LayoutScratchState scratch{};
    scratch.measuredSize = {.width = 40.0F, .height = 20.0F};
    UI::Detail::LayoutPassStatistics statistics{};
    constexpr UI::UILogicalRect Parent{
        .x = 10.0F,
        .y = 20.0F,
        .width = 200.0F,
        .height = 100.0F,
    };

    EXPECT_EQ(
        UI::Detail::resolveOverlayRect(style, scratch, Parent, statistics),
        (UI::UILogicalRect{
            .x = 105.0F,
            .y = 90.0F,
            .width = 40.0F,
            .height = 20.0F,
        }));

    style.overlay.horizontal = UI::UIAxisAlignment::Stretch;
    style.overlay.vertical = UI::UIAxisAlignment::Stretch;
    style.overlay.offset = {};
    EXPECT_EQ(
        UI::Detail::resolveOverlayRect(style, scratch, Parent, statistics),
        (UI::UILogicalRect{
            .x = 15.0F,
            .y = 27.0F,
            .width = 180.0F,
            .height = 80.0F,
        }));
}

TEST(UILayoutPrimitivesTests, PopupPlacementMatchesAnchorFlipsAndClampsToViewport)
{
    UI::UILayoutStyle layout{};
    UI::Detail::LayoutScratchState scratch{};
    scratch.measuredSize = {.width = 100.0F, .height = 60.0F};
    UI::UIPopupStyle popup{};
    popup.placement = UI::UIPopupPlacement::Auto;
    popup.anchorGap = 4.0F;
    popup.matchAnchorWidth = true;
    UI::Detail::LayoutPassStatistics statistics{};
    constexpr UI::UILogicalRect Viewport{
        .x = 0.0F,
        .y = 0.0F,
        .width = 300.0F,
        .height = 200.0F,
    };

    const auto above = UI::Detail::resolvePopupPlacement(
        layout, scratch, popup,
        {.x = 250.0F, .y = 160.0F, .width = 80.0F, .height = 30.0F},
        Viewport, statistics);
    EXPECT_EQ(above.placement, UI::UIPopupPlacement::Above);
    EXPECT_EQ(
        above.rect,
        (UI::UILogicalRect{
            .x = 220.0F,
            .y = 96.0F,
            .width = 80.0F,
            .height = 60.0F,
        }));

    popup.placement = UI::UIPopupPlacement::Above;
    const auto below = UI::Detail::resolvePopupPlacement(
        layout, scratch, popup,
        {.x = 20.0F, .y = 5.0F, .width = 80.0F, .height = 30.0F},
        Viewport, statistics);
    EXPECT_EQ(below.placement, UI::UIPopupPlacement::Below);
    EXPECT_FLOAT_EQ(below.rect.y, 39.0F);
}

TEST(UILayoutPrimitivesTests, ContentPlacementAppliesPaddingReservedChromeAndAlignment)
{
    constexpr UI::UILogicalRect WorldRect{
        .x = 10.0F,
        .y = 20.0F,
        .width = 200.0F,
        .height = 100.0F,
    };
    constexpr UI::UIEdgeSpacing Padding{
        .left = 10.0F,
        .top = 5.0F,
        .right = 20.0F,
        .bottom = 15.0F,
    };
    constexpr UI::UILogicalSize Intrinsic{.width = 60.0F, .height = 20.0F};
    constexpr UI::UIContentAlignment Alignment{
        .horizontal = UI::UIAxisAlignment::End,
        .vertical = UI::UIAxisAlignment::Center,
    };

    const auto placement = UI::Detail::resolveContentPlacement(
        WorldRect, Padding, 40.0F, 30.0F, Alignment, &Intrinsic);
    EXPECT_EQ(
        placement.contentBox,
        (UI::UILogicalRect{
            .x = 60.0F,
            .y = 25.0F,
            .width = 100.0F,
            .height = 80.0F,
        }));
    EXPECT_EQ(
        placement.origin,
        (UI::UILogicalPoint{.x = 100.0F, .y = 55.0F}));
    EXPECT_EQ(placement.intrinsicSize, Intrinsic);
    EXPECT_TRUE(placement.hasIntrinsicContent);

    const auto empty = UI::Detail::resolveContentPlacement(
        WorldRect, Padding, 0.0F, 0.0F, {}, nullptr);
    EXPECT_EQ(empty.origin, empty.contentBox.origin());
    EXPECT_FALSE(empty.hasIntrinsicContent);
}

TEST(UILayoutPrimitivesTests, CombinesSpacingVisibilityAndIntersection)
{
    const UI::UIEdgeSpacing spacing{
        .left = 2.0F,
        .top = 3.0F,
        .right = 5.0F,
        .bottom = 7.0F,
    };
    const auto intersection = UI::Detail::intersectRects(
        UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 20.0F, .height = 10.0F},
        UI::UILogicalRect{.x = 5.0F, .y = 4.0F, .width = 20.0F, .height = 10.0F});

    EXPECT_FLOAT_EQ(UI::Detail::horizontalMargin(spacing), 7.0F);
    EXPECT_FLOAT_EQ(UI::Detail::verticalMargin(spacing), 10.0F);
    EXPECT_EQ(intersection,
              (UI::UILogicalRect{.x = 5.0F, .y = 4.0F, .width = 15.0F, .height = 6.0F}));
    EXPECT_EQ(UI::Detail::combineVisibility(UI::UIVisibility::Visible,
                                            UI::UIVisibility::Hidden),
              UI::UIVisibility::Hidden);
    EXPECT_EQ(UI::Detail::combineVisibility(UI::UIVisibility::Hidden,
                                            UI::UIVisibility::Collapsed),
              UI::UIVisibility::Collapsed);
}

TEST(UILayoutPrimitivesTests, HalfOpenPointContainmentExcludesRightAndBottom)
{
    constexpr UI::UILogicalRect Rect{
        .x = 10.0F,
        .y = 20.0F,
        .width = 30.0F,
        .height = 40.0F,
    };

    EXPECT_TRUE(UI::Detail::containsPointHalfOpen(Rect, {.x = 10.0F, .y = 20.0F}));
    EXPECT_TRUE(UI::Detail::containsPointHalfOpen(Rect, {.x = 39.0F, .y = 59.0F}));
    EXPECT_FALSE(UI::Detail::containsPointHalfOpen(Rect, {.x = 40.0F, .y = 20.0F}));
    EXPECT_FALSE(UI::Detail::containsPointHalfOpen(Rect, {.x = 10.0F, .y = 60.0F}));
}

TEST(UILayoutPrimitivesTests, WorkMaskPublishesOnlyRequestedCompletionBits)
{
    constexpr u8 Work = UI::Detail::LayoutWorkMeasure |
                        UI::Detail::LayoutWorkArrange;
    constexpr u8 Completion = UI::Detail::LayoutWorkMeasureComplete |
                              UI::Detail::LayoutWorkArrangeComplete;

    EXPECT_TRUE(UI::Detail::hasLayoutWork(Work, UI::Detail::LayoutWorkMeasure));
    EXPECT_TRUE(UI::Detail::hasLayoutWork(Work, UI::Detail::LayoutWorkArrange));
    EXPECT_EQ(UI::Detail::layoutSubtreeCompletionMask(Work), Completion);
    EXPECT_EQ(UI::Detail::layoutSubtreeCompletionMask(0), 0U);
}

struct LayoutLinks final {
    static constexpr u32 End = (std::numeric_limits<u32>::max)();
    u32 parentIndex = End;
    u32 firstChildIndex = End;
    u32 nextSiblingIndex = End;
};

TEST(UILayoutPrimitivesTests, CoveredBranchesSkipDescendantsButKeepSiblingsAndMeasureUpgrades)
{
    // 0 -> [1, 6], 1 -> 2 -> [3, 5], 3 -> 4, 6 -> 7. Root 8 is separate.
    constexpr u32 End = LayoutLinks::End;
    constexpr std::array<LayoutLinks, 9> tree{{
        {End, 1, 8}, {0, 2, 6}, {1, 3}, {2, 4, 5}, {3}, {2}, {0, 7}, {6}, {},
    }};
    constexpr u8 Arrange = UI::Detail::LayoutWorkArrange;
    constexpr u8 Both = Arrange | UI::Detail::LayoutWorkMeasure;
    constexpr u8 Path = UI::Detail::LayoutWorkArrangePathComplete;
    constexpr u8 Scheduled = Arrange | UI::Detail::LayoutWorkArrangeComplete;
    constexpr u8 Full = Scheduled | UI::Detail::LayoutWorkMeasure | UI::Detail::LayoutWorkMeasureComplete;
    std::array<u8, tree.size()> work{Arrange | Path, Arrange | Path, Arrange | Path, 0, 0, 0, Arrange};
    std::array<usize, tree.size()> reads{};
    const auto record = [&](u32 index) noexcept {
        ++reads[index];
        return &tree[index];
    };

    UI::Detail::markLayoutSubtreeWork(work, 3, Arrange, record);
    EXPECT_EQ(work[4], Scheduled);
    EXPECT_EQ(work[5], 0U);
    reads.fill(0);
    UI::Detail::markLayoutSubtreeWork(work, 0, Arrange, record);
    EXPECT_EQ(reads[4], 0U);
    EXPECT_EQ(work, (std::array<u8, 9>{Scheduled | Path, Scheduled | Path, Scheduled | Path,
                                      Scheduled, Scheduled, Scheduled, Scheduled, Scheduled, 0}));

    reads.fill(0);
    UI::Detail::markLayoutSubtreeWork(work, 0, Arrange, record);
    UI::Detail::markLayoutSubtreeWork(work, 3, Arrange, record);
    EXPECT_EQ(reads, (std::array<usize, 9>{}));
    UI::Detail::markLayoutSubtreeWork(work, 6, Both, record);
    reads.fill(0);
    UI::Detail::markLayoutSubtreeWork(work, 0, Both, record);
    EXPECT_EQ(reads[4], 1U);
    EXPECT_EQ(reads[7], 0U);
    EXPECT_EQ(reads[8], 0U);
    EXPECT_EQ(work, (std::array<u8, 9>{Full | Path, Full | Path, Full | Path, Full, Full, Full, Full, Full, 0}));
}

TEST(UILayoutPrimitivesTests, BottomUpSizeChangesReadOnlyEachRootAndItsCoveredChild)
{
    constexpr u32 Depth = 50'000;
    std::vector<LayoutLinks> chain(Depth);
    for (u32 index = 1; index < Depth; ++index)
    {
        chain[index - 1U].firstChildIndex = index;
        chain[index].parentIndex = index - 1U;
    }
    std::array<u8, Depth> work{};
    work.fill(UI::Detail::LayoutWorkMeasure | UI::Detail::LayoutWorkArrange);
    usize reads = 0;
    const auto record = [&](u32 index) noexcept {
        ++reads;
        return &chain[index];
    };
    // Measure visits the leaf first, then every Auto ancestor changes size.
    for (u32 end = Depth; end > 0; --end)
    {
        UI::Detail::markLayoutSubtreeWork(work, end - 1U, UI::Detail::LayoutWorkArrange, record);
    }
    EXPECT_EQ(reads, 2U * Depth - 1U);
    EXPECT_TRUE(UI::Detail::hasLayoutWork(work.front(), UI::Detail::LayoutWorkArrangeComplete));
    EXPECT_FALSE(UI::Detail::hasLayoutWork(work.back(), UI::Detail::LayoutWorkMeasureComplete));
}

TEST(UILayoutPrimitivesTests, ArrangePathsShareAncestorsIndependentlyOfSubtreeWork)
{
    constexpr u32 End = (std::numeric_limits<u32>::max)();
    constexpr std::array<u32, 6> Parents{End, 0, 1, 2, 1, 0};
    constexpr u8 Arrange = UI::Detail::LayoutWorkArrange;
    constexpr u8 FullSubtree = Arrange | UI::Detail::LayoutWorkMeasure |
                               UI::Detail::LayoutWorkArrangeComplete | UI::Detail::LayoutWorkMeasureComplete;
    std::array<u8, Parents.size()> work{0, Arrange, FullSubtree, FullSubtree, 0, 0};
    std::array<usize, Parents.size()> reads{};
    const auto parent = [&](u32 index) noexcept {
        ++reads[index];
        return Parents[index];
    };

    UI::Detail::markLayoutArrangePath(work, 3, parent);
    EXPECT_EQ(reads, (std::array<usize, 6>{1, 1, 1, 1, 0, 0}));
    UI::Detail::markLayoutArrangePath(work, 4, parent);
    UI::Detail::markLayoutArrangePath(work, 2, parent);
    UI::Detail::markLayoutArrangePath(work, 3, parent);
    EXPECT_EQ(reads, (std::array<usize, 6>{1, 1, 1, 1, 1, 0}));
    constexpr u8 Path = Arrange | UI::Detail::LayoutWorkArrangePathComplete;
    EXPECT_EQ(work, (std::array<u8, 6>{Path, Path, FullSubtree | Path, FullSubtree | Path, Path, 0}));
}

TEST(UILayoutPrimitivesTests, InheritedChangesReadEachParentOnceOnADeepChain)
{
    constexpr u32 Depth = 50'000;
    std::array<u8, Depth> work{};
    usize reads = 0;
    const auto parent = [&](u32 index) noexcept {
        ++reads;
        return index == 0 ? (std::numeric_limits<u32>::max)() : index - 1U;
    };
    // A direct style edit is followed by inherited input changes in preorder.
    UI::Detail::markLayoutArrangePath(work, 0, parent);
    for (u32 index = 0; index < Depth; ++index)
    {
        UI::Detail::markLayoutArrangePath(work, index, parent);
    }
    EXPECT_EQ(reads, Depth);
}

} // namespace
} // namespace Tina::Tests
