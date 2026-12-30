#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window,
    UI::UIContextCapacityConfig capacities = {
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .paintSnapshotCapacity = 8,
        .routePathCapacity = 8,
    })
{
    capacities.applyDefaultProductChrome = false;
    auto result = UI::UIContext::Create(window, capacities);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : nullptr;
}

[[nodiscard]] UI::UIRootOwner createRoot(UI::UIContext& context)
{
    auto result = context.authoring().rootBuilder().createRoot();
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UIRootOwner{};
}

[[nodiscard]] UI::UITreeUpdater createUpdater(
    UI::UIContext& context,
    UI::UIRootOwner& root)
{
    auto result = context.authoring().treeUpdater(root);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UITreeUpdater{};
}

[[nodiscard]] UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}

[[nodiscard]] UI::UIBoxPaint solidFill(
    u8 red,
    u8 green,
    u8 blue,
    u8 alpha = 255) noexcept
{
    UI::UIBoxPaint paint{};
    paint.solidFill = UI::UISolidFill{
        .color = {
            .red = red,
            .green = green,
            .blue = blue,
            .alpha = alpha,
        },
    };
    return paint;
}

void assertOk(Core::Status status)
{
    ASSERT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

void expectInvalidControlValue(Core::Status status)
{
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, UI::UIErrorCode::InvalidControlValue);
}

[[nodiscard]] const UI::UICommittedHitEntry* findHitEntry(
    UI::UICommittedHitView view,
    UI::UINodeId node) noexcept
{
    for (const UI::UICommittedHitEntry& entry : view.entries()) {
        if (entry.node == node) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UISemanticsEntry* findSemanticsEntry(
    UI::UICommittedSemanticsView view,
    UI::UINodeId node) noexcept
{
    for (const UI::UISemanticsEntry& entry : view.entries()) {
        if (entry.node == node) {
            return &entry;
        }
    }
    return nullptr;
}

class UIProgressBarTest : public testing::Test {
protected:
    void SetUp() override
    {
        auto windowsResult = WindowPool::Create(1);
        ASSERT_TRUE(windowsResult.has_value());
        windows = std::make_unique<WindowPool>(std::move(*windowsResult));
        auto windowResult = windows->tryEmplace(1);
        ASSERT_TRUE(windowResult.has_value());
        window = *windowResult;

        context = createContext(window);
        ASSERT_NE(context, nullptr);
        root = createRoot(*context);
        ASSERT_TRUE(root.hasValue());
        updater = createUpdater(*context, root);
        assertOk(updater.setLayoutStyle(
            root.rootNodeId(),
            fixedSize(200.0F, 60.0F)));
    }

    [[nodiscard]] UI::UINodeId createProgressBar(
        float width = 120.0F,
        float height = 20.0F)
    {
        auto result = updater.createElement(root.rootNodeId(), UI::makeProgressBarElement());
        EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
        if (!result) {
            return {};
        }
        assertOk(updater.setLayoutStyle(*result, fixedSize(width, height)));
        return *result;
    }

    void publishLayout()
    {
        assertOk(context->publication().commitLayout({.width = 200.0F, .height = 60.0F}));
    }

    std::unique_ptr<WindowPool> windows;
    Platform::WindowId window{};
    std::unique_ptr<UI::UIContext> context;
    UI::UIRootOwner root;
    UI::UITreeUpdater updater;
};

TEST_F(UIProgressBarTest, DefaultsToZeroAndIgnoredPointerPolicy)
{
    const UI::UINodeId progressBar = createProgressBar();
    ASSERT_TRUE(progressBar.hasValue());

    auto value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value()) << (value ? "" : value.error().message);
    EXPECT_FLOAT_EQ(*value, 0.0F);
    auto paint = updater.progressBarPaint(progressBar);
    ASSERT_TRUE(paint.has_value()) << (paint ? "" : paint.error().message);
    EXPECT_EQ(*paint, UI::UIProgressBarPaint{});

    publishLayout();
    const UI::UICommittedHitEntry* const hitEntry =
        findHitEntry(context->publication().committedHit(), progressBar);
    ASSERT_NE(hitEntry, nullptr);
    EXPECT_EQ(hitEntry->policy, UI::UIPointerHitPolicy::Ignore);
    EXPECT_TRUE(UI::hasBehavior(hitEntry->behaviors, UI::UIElementBehavior::ProgressValue));
    EXPECT_FALSE(context->input().queryPointerHit({10.0F, 10.0F}).hasTarget());
}

TEST_F(UIProgressBarTest, RangeAndValueClampAndPublishSemantics)
{
    const UI::UINodeId progressBar = createProgressBar();
    ASSERT_TRUE(progressBar.hasValue());

    assertOk(updater.setProgressBarRange(progressBar, 10.0F, 30.0F));
    auto value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value());
    EXPECT_FLOAT_EQ(*value, 10.0F);

    assertOk(updater.setProgressBarValue(progressBar, 100.0F));
    value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value());
    EXPECT_FLOAT_EQ(*value, 30.0F);

    assertOk(updater.setProgressBarValue(progressBar, 15.0F));
    const UI::UIProgressBarPaint expectedPaint{
        .fillColor = {.red = 200, .green = 100, .blue = 50, .alpha = 128},
    };
    assertOk(updater.setProgressBarPaint(progressBar, expectedPaint));
    auto paint = updater.progressBarPaint(progressBar);
    ASSERT_TRUE(paint.has_value()) << (paint ? "" : paint.error().message);
    EXPECT_EQ(*paint, expectedPaint);

    publishLayout();
    const UI::UISemanticsEntry* const semantics =
        findSemanticsEntry(context->publication().committedSemantics(), progressBar);
    ASSERT_NE(semantics, nullptr);
    EXPECT_EQ(semantics->role, UI::UISemanticsRole::ProgressBar);
    EXPECT_EQ(semantics->actions, UI::UISemanticsAction::None);
    EXPECT_TRUE(semantics->hasRange);
    EXPECT_FLOAT_EQ(semantics->minValue, 10.0F);
    EXPECT_FLOAT_EQ(semantics->maxValue, 30.0F);
    EXPECT_FLOAT_EQ(semantics->value, 15.0F);
    EXPECT_TRUE(semantics->enabled);
    EXPECT_FALSE(semantics->focused);
}

TEST_F(UIProgressBarTest, RangeAndValueChangesPublishUpdatedSemanticsRevision)
{
    const UI::UINodeId progressBar = createProgressBar();
    ASSERT_TRUE(progressBar.hasValue());
    publishLayout();

    const UI::UICommittedSemanticsView initialView = context->publication().committedSemantics();
    const u64 initialRevision = initialView.semanticsRevision();
    const u64 initialLayoutRevision = initialView.layoutRevision();
    const UI::UISemanticsEntry* initial = findSemanticsEntry(initialView, progressBar);
    ASSERT_NE(initial, nullptr);
    EXPECT_FLOAT_EQ(initial->minValue, 0.0F);
    EXPECT_FLOAT_EQ(initial->maxValue, 1.0F);
    EXPECT_FLOAT_EQ(initial->value, 0.0F);

    assertOk(updater.setProgressBarRange(progressBar, 10.0F, 30.0F));
    publishLayout();
    const UI::UICommittedSemanticsView rangedView = context->publication().committedSemantics();
    EXPECT_EQ(rangedView.semanticsRevision(), initialRevision + 1U);
    EXPECT_EQ(rangedView.layoutRevision(), initialLayoutRevision);
    const UI::UISemanticsEntry* ranged = findSemanticsEntry(rangedView, progressBar);
    ASSERT_NE(ranged, nullptr);
    EXPECT_FLOAT_EQ(ranged->minValue, 10.0F);
    EXPECT_FLOAT_EQ(ranged->maxValue, 30.0F);
    EXPECT_FLOAT_EQ(ranged->value, 10.0F);

    assertOk(updater.setProgressBarValue(progressBar, 20.0F));
    publishLayout();
    const UI::UICommittedSemanticsView valuedView = context->publication().committedSemantics();
    EXPECT_EQ(valuedView.semanticsRevision(), initialRevision + 2U);
    EXPECT_EQ(valuedView.layoutRevision(), initialLayoutRevision);
    const UI::UISemanticsEntry* valued = findSemanticsEntry(valuedView, progressBar);
    ASSERT_NE(valued, nullptr);
    EXPECT_FLOAT_EQ(valued->minValue, 10.0F);
    EXPECT_FLOAT_EQ(valued->maxValue, 30.0F);
    EXPECT_FLOAT_EQ(valued->value, 20.0F);

    assertOk(updater.setProgressBarValue(progressBar, 20.0F));
    publishLayout();
    EXPECT_EQ(
        context->publication().committedSemantics().semanticsRevision(),
        valuedView.semanticsRevision());
}

TEST_F(UIProgressBarTest, FillColorReusesSemanticsAndPreservesValueAndRangeChanges)
{
    const auto bar = createProgressBar();
    ASSERT_TRUE(bar.hasValue());
    assertOk(updater.setProgressBarValue(bar, 0.5F));
    publishLayout();
    const auto before = context->statistics();
    const UI::UIProgressBarPaint red{.fillColor = UI::rgba8(200, 20, 40, 128)};
    const UI::UIProgressBarPaint green{.fillColor = UI::rgb(0x28CB70)};
    const auto checkFill = [&](const UI::UIProgressBarPaint& paint, float width) {
        const auto entries = context->publication().committedPaint().entries();
        ASSERT_EQ(entries.size(), 1U);
        EXPECT_EQ(entries.front().node, bar);
        EXPECT_EQ(entries.front().solidFill, UI::premultiply(paint.fillColor));
        EXPECT_FLOAT_EQ(entries.front().worldRect.width, width);
    };

    assertOk(updater.setProgressBarPaint(bar, red));
    publishLayout();
    checkFill(red, 60.0F);
    const auto tinted = context->statistics();
    EXPECT_EQ(tinted.paintRevision, before.paintRevision + 1U);
    EXPECT_EQ(tinted.layoutRevision, before.layoutRevision);
    EXPECT_EQ(tinted.hitRevision, before.hitRevision);
    EXPECT_EQ(tinted.semanticsRevision, before.semanticsRevision);
    EXPECT_EQ(tinted.pmrAllocationCount, before.pmrAllocationCount);
    assertOk(updater.setProgressBarPaint(bar, red));
    EXPECT_FALSE(context->statistics().paintDirty);

    assertOk(updater.setProgressBarPaint(bar, green));
    assertOk(updater.setProgressBarValue(bar, 0.75F));
    publishLayout();
    checkFill(green, 90.0F);
    EXPECT_EQ(context->statistics().semanticsRevision, before.semanticsRevision + 1U);
    const auto* valued = findSemanticsEntry(context->publication().committedSemantics(), bar);
    ASSERT_NE(valued, nullptr);
    EXPECT_FLOAT_EQ(valued->value, 0.75F);

    assertOk(updater.setProgressBarRange(bar, 0.0F, 3.0F));
    assertOk(updater.setProgressBarPaint(bar, red));
    publishLayout();
    checkFill(red, 30.0F);
    EXPECT_EQ(context->statistics().semanticsRevision, before.semanticsRevision + 2U);
    const auto* ranged = findSemanticsEntry(context->publication().committedSemantics(), bar);
    ASSERT_NE(ranged, nullptr);
    EXPECT_FLOAT_EQ(ranged->maxValue, 3.0F);
    EXPECT_FLOAT_EQ(ranged->value, 0.75F);
}

TEST_F(UIProgressBarTest, RejectedFillChangePreservesThemeBindingUntilRetry)
{
    auto limited = UI::UIContext::Create(window, {.nodeCapacity = 4, .rootCapacity = 1, .dirtyQueueCapacity = 1});
    ASSERT_TRUE(limited.has_value());
    auto owner = createRoot(**limited);
    auto tree = createUpdater(**limited, owner);
    const auto descriptor = UI::makeProgressBarElement(fixedSize(120.0F, 20.0F));
    const auto first = tree.createElement(owner.rootNodeId(), descriptor);
    const auto second = tree.createElement(owner.rootNodeId(), descriptor);
    ASSERT_TRUE(first && second);
    const auto publish = [&] { assertOk((*limited)->publication().commitLayout({200.0F, 60.0F})); };
    publish();
    const auto before = (*limited)->statistics();
    const auto original = tree.progressBarPaint(*second).value();
    const UI::UIProgressBarPaint custom{.fillColor = UI::rgb(0x22AACC)};
    assertOk(tree.setProgressBarPaint(*first, custom));
    const auto rejected = tree.setProgressBarPaint(*second, custom);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(tree.progressBarPaint(*second).value(), original);
    publish();
    EXPECT_EQ((*limited)->statistics().semanticsRevision, before.semanticsRevision);

    auto theme = (*limited)->style().productTheme();
    theme.colors.primary = UI::rgb(0xCC5522);
    assertOk((*limited)->style().setProductTheme(theme));
    EXPECT_EQ(tree.progressBarPaint(*first).value(), custom);
    EXPECT_EQ(tree.progressBarPaint(*second).value().fillColor, theme.colors.primary);
    publish();
    assertOk(tree.setProgressBarPaint(*second, custom));
    publish();
    EXPECT_EQ(tree.progressBarPaint(*second).value(), custom);
}

TEST_F(UIProgressBarTest, TrackAndFillPublishDeterministicGeometry)
{
    const UI::UINodeId progressBar = createProgressBar(120.0F, 20.0F);
    ASSERT_TRUE(progressBar.hasValue());
    assertOk(updater.setBoxPaint(progressBar, solidFill(20, 40, 60, 128)));
    assertOk(updater.setProgressBarRange(progressBar, 10.0F, 30.0F));
    assertOk(updater.setProgressBarValue(progressBar, 15.0F));
    assertOk(updater.setProgressBarPaint(
        progressBar,
        {.fillColor = {.red = 200, .green = 100, .blue = 50, .alpha = 128}}));

    publishLayout();
    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 2U);
    const UI::UICommittedPaintEntry& track = paint.entries()[0];
    const UI::UICommittedPaintEntry& fill = paint.entries()[1];
    EXPECT_EQ(track.node, progressBar);
    EXPECT_EQ(fill.node, progressBar);
    EXPECT_EQ(track.paintOrdinal, 1U);
    EXPECT_EQ(fill.paintOrdinal, 2U);
    EXPECT_EQ(
        track.worldRect,
        (UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 120.0F, .height = 20.0F}));
    EXPECT_EQ(
        fill.worldRect,
        (UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 30.0F, .height = 20.0F}));
    EXPECT_EQ(track.effectiveClip, fill.effectiveClip);
    EXPECT_EQ(
        track.solidFill,
        (UI::UIPremultipliedRgba8Color{
            .red = 10,
            .green = 20,
            .blue = 30,
            .alpha = 128,
        }));
    EXPECT_EQ(
        fill.solidFill,
        (UI::UIPremultipliedRgba8Color{
            .red = 100,
            .green = 50,
            .blue = 25,
            .alpha = 128,
        }));
}

TEST_F(UIProgressBarTest, ClampedEndpointsPublishNoZeroWidthFillAndExactFullWidth)
{
    const UI::UINodeId progressBar = createProgressBar(120.0F, 20.0F);
    ASSERT_TRUE(progressBar.hasValue());
    assertOk(updater.setBoxPaint(progressBar, solidFill(20, 40, 60)));
    assertOk(updater.setProgressBarRange(progressBar, 10.0F, 30.0F));
    assertOk(updater.setProgressBarPaint(
        progressBar,
        {.fillColor = {.red = 200, .green = 100, .blue = 50, .alpha = 255}}));

    assertOk(updater.setProgressBarValue(progressBar, -100.0F));
    auto value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value());
    EXPECT_FLOAT_EQ(*value, 10.0F);
    publishLayout();

    const UI::UICommittedPaintView emptyFillPaint = context->publication().committedPaint();
    ASSERT_EQ(emptyFillPaint.size(), 1U);
    EXPECT_EQ(emptyFillPaint.entries().front().node, progressBar);
    EXPECT_EQ(
        emptyFillPaint.entries().front().worldRect,
        (UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 120.0F, .height = 20.0F}));

    assertOk(updater.setProgressBarValue(progressBar, 100.0F));
    value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value());
    EXPECT_FLOAT_EQ(*value, 30.0F);
    publishLayout();

    const UI::UICommittedPaintView fullFillPaint = context->publication().committedPaint();
    ASSERT_EQ(fullFillPaint.size(), 2U);
    const UI::UICommittedPaintEntry& fill = fullFillPaint.entries()[1];
    EXPECT_EQ(fill.node, progressBar);
    EXPECT_EQ(
        fill.worldRect,
        (UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 120.0F, .height = 20.0F}));
}

TEST_F(UIProgressBarTest, ExtremeFiniteRangePublishesFiniteHalfWidthFill)
{
    const UI::UINodeId progressBar = createProgressBar(120.0F, 20.0F);
    ASSERT_TRUE(progressBar.hasValue());
    const float maximum = (std::numeric_limits<float>::max)();
    assertOk(updater.setProgressBarRange(progressBar, -maximum, maximum));
    assertOk(updater.setProgressBarValue(progressBar, 0.0F));
    assertOk(updater.setProgressBarPaint(
        progressBar,
        {.fillColor = {.red = 40, .green = 80, .blue = 120, .alpha = 255}}));

    publishLayout();
    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 1U);
    const UI::UICommittedPaintEntry& fill = paint.entries().front();
    EXPECT_EQ(fill.node, progressBar);
    EXPECT_TRUE(std::isfinite(fill.worldRect.width));
    EXPECT_FLOAT_EQ(fill.worldRect.width, 60.0F);

    const UI::UISemanticsEntry* semantics =
        findSemanticsEntry(context->publication().committedSemantics(), progressBar);
    ASSERT_NE(semantics, nullptr);
    EXPECT_TRUE(std::isfinite(semantics->minValue));
    EXPECT_TRUE(std::isfinite(semantics->maxValue));
    EXPECT_TRUE(std::isfinite(semantics->value));
    EXPECT_FLOAT_EQ(semantics->minValue, -maximum);
    EXPECT_FLOAT_EQ(semantics->maxValue, maximum);
    EXPECT_FLOAT_EQ(semantics->value, 0.0F);
}

TEST_F(UIProgressBarTest, PaintCapacityCountsValueDerivedFillAtomically)
{
    auto limitedContext = createContext(
        window,
        {
            .nodeCapacity = 2,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 1,
        });
    ASSERT_NE(limitedContext, nullptr);
    auto limitedRoot = createRoot(*limitedContext);
    ASSERT_TRUE(limitedRoot.hasValue());
    auto limitedUpdater = createUpdater(*limitedContext, limitedRoot);
    auto progressResult = limitedUpdater.createElement(limitedRoot.rootNodeId(), UI::makeProgressBarElement());
    ASSERT_TRUE(progressResult.has_value())
        << (progressResult ? "" : progressResult.error().message);
    const UI::UINodeId progressBar = *progressResult;
    assertOk(limitedUpdater.setLayoutStyle(
        limitedRoot.rootNodeId(),
        fixedSize(100.0F, 20.0F)));
    assertOk(limitedUpdater.setLayoutStyle(progressBar, fixedSize(100.0F, 20.0F)));
    assertOk(limitedUpdater.setBoxPaint(progressBar, solidFill(1, 2, 3)));
    assertOk(limitedUpdater.setProgressBarPaint(
        progressBar,
        {.fillColor = {.red = 4, .green = 5, .blue = 6, .alpha = 255}}));
    assertOk(limitedContext->publication().commitLayout({.width = 100.0F, .height = 20.0F}));
    ASSERT_EQ(limitedContext->publication().committedPaint().size(), 1U);
    const u64 publishedRevision = limitedContext->publication().committedPaint().paintRevision();

    assertOk(limitedUpdater.setProgressBarValue(progressBar, 0.5F));
    const Core::Status overflow =
        limitedContext->publication().commitLayout({.width = 100.0F, .height = 20.0F});
    ASSERT_FALSE(overflow.has_value());
    EXPECT_EQ(overflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(limitedContext->publication().committedPaint().paintRevision(), publishedRevision);
    ASSERT_EQ(limitedContext->publication().committedPaint().size(), 1U);
    EXPECT_EQ(limitedContext->publication().committedPaint().entries()[0].node, progressBar);
    EXPECT_TRUE(limitedContext->statistics().paintDirty);

    assertOk(limitedUpdater.setProgressBarValue(progressBar, 0.0F));
    assertOk(limitedContext->publication().commitLayout({.width = 100.0F, .height = 20.0F}));
    EXPECT_EQ(limitedContext->publication().committedPaint().size(), 1U);
}

TEST_F(UIProgressBarTest, RejectsInvalidInputsAndWrongKindsWithoutMutation)
{
    const UI::UINodeId progressBar = createProgressBar();
    ASSERT_TRUE(progressBar.hasValue());
    auto buttonResult = updater.createElement(root.rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(buttonResult.has_value()) << (buttonResult ? "" : buttonResult.error().message);
    const UI::UINodeId button = *buttonResult;

    assertOk(updater.setProgressBarRange(progressBar, 5.0F, 10.0F));
    assertOk(updater.setProgressBarValue(progressBar, 7.0F));
    const UI::UIProgressBarPaint expectedPaint{
        .fillColor = {.red = 9, .green = 8, .blue = 7, .alpha = 6},
    };
    assertOk(updater.setProgressBarPaint(progressBar, expectedPaint));

    const float nan = (std::numeric_limits<float>::quiet_NaN)();
    const float infinity = (std::numeric_limits<float>::infinity)();
    expectInvalidControlValue(updater.setProgressBarRange(progressBar, nan, 10.0F));
    expectInvalidControlValue(updater.setProgressBarRange(progressBar, 5.0F, infinity));
    expectInvalidControlValue(updater.setProgressBarRange(progressBar, 5.0F, 5.0F));
    expectInvalidControlValue(updater.setProgressBarRange(progressBar, 10.0F, 5.0F));
    expectInvalidControlValue(updater.setProgressBarValue(progressBar, nan));
    expectInvalidControlValue(updater.setProgressBarValue(progressBar, infinity));

    expectInvalidControlValue(updater.setProgressBarRange(button, 0.0F, 1.0F));
    expectInvalidControlValue(updater.setProgressBarValue(button, 0.5F));
    expectInvalidControlValue(updater.setProgressBarPaint(button, expectedPaint));
    auto wrongValue = updater.progressBarValue(button);
    ASSERT_FALSE(wrongValue.has_value());
    EXPECT_EQ(wrongValue.error().code, UI::UIErrorCode::InvalidControlValue);
    auto wrongPaint = updater.progressBarPaint(button);
    ASSERT_FALSE(wrongPaint.has_value());
    EXPECT_EQ(wrongPaint.error().code, UI::UIErrorCode::InvalidControlValue);

    auto value = updater.progressBarValue(progressBar);
    ASSERT_TRUE(value.has_value());
    EXPECT_FLOAT_EQ(*value, 7.0F);
    auto paint = updater.progressBarPaint(progressBar);
    ASSERT_TRUE(paint.has_value());
    EXPECT_EQ(*paint, expectedPaint);

    publishLayout();
    const UI::UISemanticsEntry* const semantics =
        findSemanticsEntry(context->publication().committedSemantics(), progressBar);
    ASSERT_NE(semantics, nullptr);
    EXPECT_FLOAT_EQ(semantics->minValue, 5.0F);
    EXPECT_FLOAT_EQ(semantics->maxValue, 10.0F);
    EXPECT_FLOAT_EQ(semantics->value, 7.0F);
}

} // namespace
} // namespace Tina::Tests
