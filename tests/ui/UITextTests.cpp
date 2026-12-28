#include <gtest/gtest.h>

#include "detail/UITextWrapping.hpp"

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window,
    UI::UIContextCapacityConfig capacities = {})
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

void assertOk(Core::Status status)
{
    ASSERT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

} // namespace

TEST(UITextTests, MeasurePlaceholderTextIsDeterministicForLatinAndCjk)
{
    const auto latin = UI::measurePlaceholderText("AB", {});
    ASSERT_TRUE(latin.has_value()) << (latin ? "" : latin.error().message);
    EXPECT_EQ(latin->codepointCount, 2U);
    EXPECT_EQ(latin->lineCount, 1U);
    EXPECT_FLOAT_EQ(latin->measuredSize.width, 16.0F * 0.6F * 2.0F);
    EXPECT_FLOAT_EQ(latin->measuredSize.height, 16.0F * 1.2F);

    // Source files are UTF-8; use char literals (not char8_t) for string_view APIs.
    const auto cjk = UI::measurePlaceholderText("中文", {});
    ASSERT_TRUE(cjk.has_value()) << (cjk ? "" : cjk.error().message);
    EXPECT_EQ(cjk->codepointCount, 2U);
    EXPECT_EQ(cjk->lineCount, 1U);
    EXPECT_FLOAT_EQ(cjk->measuredSize.width, latin->measuredSize.width);
    EXPECT_FLOAT_EQ(cjk->measuredSize.height, latin->measuredSize.height);

    const auto multiLine = UI::measurePlaceholderText("A\nBC", {});
    ASSERT_TRUE(multiLine.has_value()) << (multiLine ? "" : multiLine.error().message);
    EXPECT_EQ(multiLine->codepointCount, 4U);
    EXPECT_EQ(multiLine->lineCount, 2U);
    EXPECT_FLOAT_EQ(multiLine->measuredSize.width, 16.0F * 0.6F * 2.0F);
    EXPECT_FLOAT_EQ(multiLine->measuredSize.height, 16.0F * 1.2F * 2.0F);
}

TEST(UITextTests, RejectsInvalidUtf8AndNonPositiveStyle)
{
    const auto invalidUtf8 =
        UI::measurePlaceholderText(std::string_view("\xC3\x28", 2), {});
    ASSERT_FALSE(invalidUtf8.has_value());
    EXPECT_EQ(invalidUtf8.error().code, UI::UIErrorCode::InvalidText);

    UI::UITextStyle style{};
    style.logicalSize = 0.0F;
    const auto invalidStyle = UI::measurePlaceholderText("A", style);
    ASSERT_FALSE(invalidStyle.has_value());
    EXPECT_EQ(invalidStyle.error().code, UI::UIErrorCode::InvalidText);
}

TEST(UITextTests, LabelAutoSizeUsesPlaceholderMetricsAndStoresUtf8)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .textByteCapacity = 128,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root.hasValue());
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value()) << (labelResult ? "" : labelResult.error().message);
    const UI::UINodeId label = *labelResult;

    assertOk(updater.setText(label, "你好"));

    auto textResult = updater.text(label);
    ASSERT_TRUE(textResult.has_value()) << (textResult ? "" : textResult.error().message);
    EXPECT_EQ(*textResult, "你好");

    auto styleResult = updater.textStyle(label);
    ASSERT_TRUE(styleResult.has_value()) << (styleResult ? "" : styleResult.error().message);
    EXPECT_FLOAT_EQ(styleResult->logicalSize, 16.0F);

    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 320.0F, .height = 180.0F}));
    const UI::UICommittedLayoutView layout = context->publication().committedLayout();
    ASSERT_FALSE(layout.empty());

    const auto metrics = UI::measurePlaceholderText("你好", {});
    ASSERT_TRUE(metrics.has_value());
    bool foundLabel = false;
    for (const UI::UICommittedLayoutEntry& entry : layout.entries()) {
        if (entry.node != label) {
            continue;
        }
        foundLabel = true;
        EXPECT_FLOAT_EQ(entry.worldRect.width, metrics->measuredSize.width);
        EXPECT_FLOAT_EQ(entry.worldRect.height, metrics->measuredSize.height);
    }
    EXPECT_TRUE(foundLabel);

    const UI::UIContextStatistics stats = context->statistics();
    EXPECT_EQ(stats.textByteCapacity, 128U);
    EXPECT_GE(stats.textByteUsed, 6U);
    EXPECT_GE(stats.textByteHighWater, stats.textByteUsed);
}

TEST(UITextTests, LabelWrapsAgainstFinalContentWidthAndRemeasuresHeight)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());

    auto context = createContext(
        *windowResult,
        {.nodeCapacity = 3,
         .rootCapacity = 1,
         .paintSnapshotCapacity = 8,
         .textByteCapacity = 64});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));
    UI::UILayoutStyle labelStyle{};
    labelStyle.size.width = UI::UILayoutLength::Px(50.0F);
    auto label = updater.createElement(
        root.rootNodeId(), UI::makeLabelElement("AA AA AA", labelStyle));
    ASSERT_TRUE(label.has_value()) << label.error().message;

    auto wrapMode = updater.textWrapMode(*label);
    ASSERT_TRUE(wrapMode.has_value()) << wrapMode.error().message;
    EXPECT_EQ(*wrapMode, UI::UITextWrapMode::Words);
    assertOk(context->publication().commitLayout(
        {.width = 200.0F, .height = 100.0F}));

    const auto layout = context->publication().committedLayout();
    const auto found = std::ranges::find_if(
        layout, [label](const UI::UICommittedLayoutEntry& entry) {
            return entry.node == *label;
        });
    ASSERT_NE(found, layout.end());
    EXPECT_FLOAT_EQ(found->worldRect.width, 50.0F);
    EXPECT_FLOAT_EQ(found->worldRect.height, 38.4F);
    EXPECT_FLOAT_EQ(found->contentPlacement.intrinsicSize.width, 48.0F);
    EXPECT_FLOAT_EQ(found->contentPlacement.intrinsicSize.height, 38.4F);
    EXPECT_EQ(context->statistics().lastLayoutPassCount, 2U);

    const auto paint = context->publication().committedPaint();
    // The break separator after the first "AA" is discarded, while the
    // internal separator in the second visual line "AA AA" remains part of
    // the emitted text run: 2 entries on line one plus 5 on line two.
    ASSERT_EQ(paint.size(), 7U);
    EXPECT_FLOAT_EQ(paint.entries()[0].worldRect.y, 0.0F);
    const auto secondLine = std::ranges::find_if(
        paint.entries(), [](const UI::UICommittedPaintEntry& entry) {
            return entry.worldRect.y == 19.2F;
        });
    ASSERT_NE(secondLine, paint.entries().end());
}

TEST(UITextTests, WrappedLabelReusesCleanMetricsUntilTextOrAllocatedWidthChanges)
{
    auto windows = WindowPool::Create(1);
    ASSERT_TRUE(windows);
    auto window = windows->tryEmplace(1);
    ASSERT_TRUE(window);
    auto context = createContext(*window, {.nodeCapacity = 4, .rootCapacity = 1,
                                           .paintSnapshotCapacity = 32, .textByteCapacity = 64});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto tree = createUpdater(*context, root);
    UI::UILayoutStyle row{};
    row.size.width = UI::UILayoutLength::Px(100.0F);
    row.flexContainer.direction = UI::UIFlexDirection::Row;
    row.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(tree.setLayoutStyle(root.rootNodeId(), row));
    UI::UILayoutStyle side{};
    side.size.width = UI::UILayoutLength::Px(50.0F);
    side.flexItem.shrink = 0.0F;
    auto panel = tree.createElement(root.rootNodeId(), UI::makePanelElement(side));
    ASSERT_TRUE(panel);
    UI::UILayoutStyle fill{};
    fill.flexItem.grow = 1.0F;
    fill.flexItem.basis = UI::UILayoutLength::Px(0.0F);
    fill.minMax.minWidth = UI::UILayoutLength::Px(0.0F);
    auto label = tree.createElement(root.rootNodeId(), UI::makeLabelElement("AA AA AA", fill));
    ASSERT_TRUE(label);
    const auto check = [&](float width, float height) {
        assertOk(context->publication().commitLayout({100.0F, 100.0F}));
        auto layout = context->publication().committedLayout();
        auto it = std::ranges::find(layout, *label, &UI::UICommittedLayoutEntry::node);
        ASSERT_NE(it, layout.end());
        EXPECT_FLOAT_EQ(it->worldRect.width, width);
        EXPECT_FLOAT_EQ(it->contentPlacement.intrinsicSize.height, height);
    };
    check(50.0F, 38.4F);
    side.size.height = UI::UILayoutLength::Px(30.0F);
    assertOk(tree.setLayoutStyle(*panel, side));
    check(50.0F, 38.4F);
    EXPECT_EQ(context->statistics().lastLayoutPassCount, 1U);
    side.visibility = UI::UIVisibility::Collapsed;
    assertOk(tree.setLayoutStyle(*panel, side));
    check(100.0F, 19.2F);
    side.visibility = UI::UIVisibility::Visible;
    assertOk(tree.setLayoutStyle(*panel, side));
    check(50.0F, 38.4F);
    assertOk(tree.setText(*label, "AA"));
    check(50.0F, 19.2F);
    assertOk(tree.setText(*label, "AA AA AA"));
    assertOk(tree.setTextLineClamp(*label, {.maximumLines = 1U}));
    check(50.0F, 19.2F);
}

TEST(UITextTests, WrappedLineCursorHandlesWhitespaceCjkAndLongWords)
{
    const UI::UITextStyle style{};
    UI::Detail::UITextLineLayout lines{*std::pmr::get_default_resource()};
    const auto trailingSpaces = lines.measure(
        "AA   ", style, nullptr, {}, {20.0F, UI::UITextWrapMode::Words});
    ASSERT_TRUE(trailingSpaces);
    EXPECT_EQ(trailingSpaces->lineCount, 1U);
    EXPECT_FLOAT_EQ(trailingSpaces->measuredSize.width, 19.2F);

    const auto hardWord = lines.measure(
        "ABCD", style, nullptr, {}, {20.0F, UI::UITextWrapMode::Words});
    ASSERT_TRUE(hardWord);
    EXPECT_EQ(hardWord->lineCount, 2U);
    EXPECT_FLOAT_EQ(hardWord->measuredSize.width, 19.2F);

    const auto cjk = lines.measure(
        "中文中文", style, nullptr, {}, {20.0F, UI::UITextWrapMode::Words});
    ASSERT_TRUE(cjk);
    EXPECT_EQ(cjk->lineCount, 2U);
    EXPECT_FLOAT_EQ(cjk->measuredSize.width, 19.2F);

    const auto explicitLines = lines.measure(
        "A\n", style, nullptr, {}, {100.0F, UI::UITextWrapMode::Words});
    ASSERT_TRUE(explicitLines);
    EXPECT_EQ(explicitLines->lineCount, 2U);
    EXPECT_EQ(explicitLines->codepointCount, 2U);
    EXPECT_FLOAT_EQ(explicitLines->measuredSize.height, 38.4F);
}

TEST(UITextTests, LineClampLimitsMetricsAndPreservesGraphemeBoundaries)
{
    const UI::UITextStyle style{};
    UI::Detail::UITextLineLayout lines{*std::pmr::get_default_resource()};
    const auto clamped = lines.measure(
        "ABCD", style, nullptr, {}, {20.0F, UI::UITextWrapMode::Words, {.maximumLines = 1}});
    ASSERT_TRUE(clamped);
    EXPECT_EQ(clamped->codepointCount, 4U);
    EXPECT_EQ(clamped->lineCount, 1U);
    EXPECT_FLOAT_EQ(clamped->measuredSize.width, 19.2F);
    EXPECT_FLOAT_EQ(clamped->measuredSize.height, 19.2F);

    const std::string_view combining = "A\xCC\x81" "BCD";
    UI::Detail::UITextClampedLineCursor cursor{};
    UI::Detail::UITextVisualLine line{};
    ASSERT_TRUE(UI::Detail::nextClampedTextLine(
        combining, 20.0F, UI::UITextWrapMode::Words,
        {.maximumLines = 1}, 9.6F, 9.6F, {}, cursor, line));
    EXPECT_EQ(line.byteBegin, 0U);
    EXPECT_EQ(line.byteEnd, 0U);
    EXPECT_EQ(line.scalarBegin, 0U);
    EXPECT_EQ(line.scalarEnd, 0U);
    EXPECT_TRUE(line.showEllipsis);
    EXPECT_FALSE(UI::Detail::nextClampedTextLine(
        combining, 20.0F, UI::UITextWrapMode::Words,
        {.maximumLines = 1}, 9.6F, 9.6F, {}, cursor, line));
}

TEST(UITextTests, NarrowWrappedClampNeverSplitsCombiningOrZwjClusters)
{
    const auto expectLeadingClusterPreserved = [](
        std::string_view text, usize clusterByteCount,
        usize clusterCodepointCount)
    {
        UI::Detail::UITextClampedLineCursor cursor{};
        UI::Detail::UITextVisualLine line{};
        ASSERT_TRUE(UI::Detail::nextClampedTextLine(
            text, 10.0F, UI::UITextWrapMode::Words,
            {.maximumLines = 2}, 9.6F, 9.6F, {}, cursor, line));
        EXPECT_EQ(line.byteBegin, 0U);
        EXPECT_EQ(line.byteEnd, clusterByteCount);
        EXPECT_EQ(line.scalarBegin, 0U);
        EXPECT_EQ(line.scalarEnd, clusterCodepointCount);
        EXPECT_FALSE(line.showEllipsis);

        ASSERT_TRUE(UI::Detail::nextClampedTextLine(
            text, 10.0F, UI::UITextWrapMode::Words,
            {.maximumLines = 2}, 9.6F, 9.6F, {}, cursor, line));
        EXPECT_EQ(line.byteBegin, clusterByteCount);
        EXPECT_EQ(line.byteEnd, clusterByteCount);
        EXPECT_EQ(line.scalarBegin, clusterCodepointCount);
        EXPECT_EQ(line.scalarEnd, clusterCodepointCount);
        EXPECT_TRUE(line.showEllipsis);
    };

    expectLeadingClusterPreserved("A\xCC\x81" "BC", 3U, 2U);
    expectLeadingClusterPreserved("\xF0\x9F\x91\xA9\xE2\x80\x8D"
                                  "\xF0\x9F\x92\xBB" "BC",
                                  11U, 3U);
}

TEST(UITextTests, LabelLineClampRemeasuresHeightAndKeepsFullSemanticsName)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    auto context = createContext(
        *windowResult,
        {.nodeCapacity = 3, .rootCapacity = 1, .textByteCapacity = 32});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    UI::UILayoutStyle labelStyle{};
    labelStyle.size.width = UI::UILayoutLength::Px(20.0F);
    UI::UIElementDescriptor descriptor =
        UI::makeLabelElement("ABCD", labelStyle);
    descriptor.textLineClamp = {.maximumLines = 1};
    auto label = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(label.has_value()) << label.error().message;
    assertOk(context->publication().commitLayout(
        {.width = 100.0F, .height = 100.0F}));

    const auto layout = context->publication().committedLayout();
    const auto layoutEntry = std::ranges::find_if(
        layout, [label](const UI::UICommittedLayoutEntry& entry) {
            return entry.node == *label;
        });
    ASSERT_NE(layoutEntry, layout.end());
    EXPECT_FLOAT_EQ(layoutEntry->worldRect.height, 19.2F);
    EXPECT_FLOAT_EQ(layoutEntry->contentPlacement.intrinsicSize.height, 19.2F);

    const auto semantics = context->publication().committedSemantics();
    const auto semanticsEntry = std::ranges::find_if(
        semantics, [label](const UI::UISemanticsEntry& entry) {
            return entry.node == *label;
        });
    ASSERT_NE(semanticsEntry, semantics.end());
    EXPECT_EQ(semanticsEntry->name, "ABCD");
}

TEST(UITextTests, LineClampAuthoringRequiresWordsAndRejectsTextEdit)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    auto context = createContext(
        *windowResult, {.nodeCapacity = 5, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);

    auto label = updater.createElement(
        root.rootNodeId(), UI::makeLabelElement("ABCD"));
    ASSERT_TRUE(label.has_value());
    assertOk(updater.setTextLineClamp(*label, {.maximumLines = 2}));
    auto lineClamp = updater.textLineClamp(*label);
    ASSERT_TRUE(lineClamp.has_value());
    EXPECT_EQ(lineClamp->maximumLines, 2U);

    Core::Status noWrap =
        updater.setTextWrapMode(*label, UI::UITextWrapMode::NoWrap);
    ASSERT_FALSE(noWrap.has_value());
    EXPECT_EQ(noWrap.error().code, UI::UIErrorCode::InvalidText);
    assertOk(updater.setTextLineClamp(*label, {}));
    assertOk(updater.setTextWrapMode(*label, UI::UITextWrapMode::NoWrap));
    Core::Status clampWithoutWrap =
        updater.setTextLineClamp(*label, {.maximumLines = 1});
    ASSERT_FALSE(clampWithoutWrap.has_value());
    EXPECT_EQ(clampWithoutWrap.error().code, UI::UIErrorCode::InvalidText);

    auto edit = updater.createElement(
        root.rootNodeId(), UI::makeTextEditElement("editable"));
    ASSERT_TRUE(edit.has_value());
    Core::Status editClamp =
        updater.setTextLineClamp(*edit, {.maximumLines = 1});
    ASSERT_FALSE(editClamp.has_value());
    EXPECT_EQ(editClamp.error().code, UI::UIErrorCode::InvalidText);

    UI::UIElementDescriptor invalid = UI::makeLabelElement("invalid");
    invalid.textWrapMode = UI::UITextWrapMode::NoWrap;
    invalid.textLineClamp = {.maximumLines = 1};
    auto rejected = updater.createElement(root.rootNodeId(), invalid);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidElementDescriptor);
}

TEST(UITextTests, TextEditRejectsOrdinaryWrapModeAndEllipsisRequiresNoWrap)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    auto context = createContext(*windowResult, {.nodeCapacity = 4, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);

    auto label = updater.createElement(
        root.rootNodeId(), UI::makeLabelElement("long label"));
    ASSERT_TRUE(label.has_value());
    Core::Status ellipsis =
        updater.setTextOverflow(*label, UI::UITextOverflow::Ellipsis);
    ASSERT_FALSE(ellipsis.has_value());
    EXPECT_EQ(ellipsis.error().code, UI::UIErrorCode::InvalidText);
    assertOk(updater.setTextWrapMode(*label, UI::UITextWrapMode::NoWrap));
    assertOk(updater.setTextOverflow(*label, UI::UITextOverflow::Ellipsis));

    auto edit = updater.createElement(
        root.rootNodeId(), UI::makeTextEditElement("editable"));
    ASSERT_TRUE(edit.has_value());
    Core::Status editWrap =
        updater.setTextWrapMode(*edit, UI::UITextWrapMode::Words);
    ASSERT_FALSE(editWrap.has_value());
    EXPECT_EQ(editWrap.error().code, UI::UIErrorCode::InvalidText);
}

TEST(UITextTests, ButtonContentAlignmentPublishesOnePlacementForLayoutPaintAndPointerConsumers)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());

    auto context = createContext(*windowResult, {.nodeCapacity = 3, .rootCapacity = 1, .textByteCapacity = 32});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    auto buttonResult = updater.createElement(root.rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(buttonResult.has_value());
    const UI::UINodeId button = *buttonResult;

    UI::UILayoutStyle buttonLayout{};
    buttonLayout.size = {
        .width = UI::UILayoutLength::Px(100.0F),
        .height = UI::UILayoutLength::Px(40.0F),
    };
    buttonLayout.padding = UI::UIEdgeSpacing::HorizontalVertical(10.0F, 4.0F);
    assertOk(updater.setLayoutStyle(button, buttonLayout));
    assertOk(updater.setText(button, "OK"));

    auto defaultAlignment = updater.contentAlignment(button);
    ASSERT_TRUE(defaultAlignment.has_value());
    EXPECT_EQ(defaultAlignment->horizontal, UI::UIAxisAlignment::Center);
    EXPECT_EQ(defaultAlignment->vertical, UI::UIAxisAlignment::Center);

    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 100.0F}));
    const UI::UICommittedLayoutView centeredLayout = context->publication().committedLayout();
    const auto centeredEntry = std::ranges::find_if(
        centeredLayout, [button](const UI::UICommittedLayoutEntry& entry) { return entry.node == button; });
    ASSERT_NE(centeredEntry, centeredLayout.end());
    const UI::UICommittedLayoutEntry& centered = *centeredEntry;
    EXPECT_TRUE(centered.contentPlacement.hasIntrinsicContent);
    EXPECT_FLOAT_EQ(centered.contentPlacement.contentBox.x, 10.0F);
    EXPECT_FLOAT_EQ(centered.contentPlacement.contentBox.y, 4.0F);
    EXPECT_FLOAT_EQ(centered.contentPlacement.contentBox.width, 80.0F);
    EXPECT_FLOAT_EQ(centered.contentPlacement.contentBox.height, 32.0F);
    EXPECT_FLOAT_EQ(centered.contentPlacement.origin.x, 40.4F);
    EXPECT_FLOAT_EQ(centered.contentPlacement.origin.y, 10.4F);

    assertOk(updater.setContentAlignment(button, {
                                                     .horizontal = UI::UIAxisAlignment::End,
                                                     .vertical = UI::UIAxisAlignment::Start,
                                                 }));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 100.0F}));
    const UI::UICommittedLayoutView alignedLayout = context->publication().committedLayout();
    const auto alignedEntry = std::ranges::find_if(
        alignedLayout, [button](const UI::UICommittedLayoutEntry& entry) { return entry.node == button; });
    ASSERT_NE(alignedEntry, alignedLayout.end());
    const UI::UICommittedLayoutEntry& aligned = *alignedEntry;
    EXPECT_FLOAT_EQ(aligned.contentPlacement.origin.x, 70.8F);
    EXPECT_FLOAT_EQ(aligned.contentPlacement.origin.y, 4.0F);

    const Core::Status rejected = updater.setContentAlignment(button, {
                                                                          .horizontal = UI::UIAxisAlignment::Stretch,
                                                                          .vertical = UI::UIAxisAlignment::Center,
                                                                      });
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidLayout);
}

TEST(UITextTests, RejectsPanelTextInvalidUtf8AndTextByteCapacity)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .textByteCapacity = 4,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);

    auto panelResult = updater.createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panelResult.has_value());
    const Core::Status panelText = updater.setText(*panelResult, "x");
    ASSERT_FALSE(panelText);
    EXPECT_EQ(panelText.error().code, UI::UIErrorCode::InvalidText);

    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const Core::Status invalid =
        updater.setText(*labelResult, std::string_view("\xC3\x28", 2));
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, UI::UIErrorCode::InvalidText);

    const Core::Status overflow = updater.setText(*labelResult, "12345");
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, UI::UIErrorCode::CapacityExceeded);

    assertOk(updater.setText(*labelResult, "1234"));
    assertOk(updater.setText(*labelResult, ""));
    EXPECT_EQ(context->statistics().textByteUsed, 0U);
}

TEST(UITextTests, TextPlaceholderPaintEmitsPerCodepointSolidQuads)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 8,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const UI::UINodeId label = *labelResult;
    UI::UITextStyle style{};
    style.color = {.red = 255, .green = 0, .blue = 0, .alpha = 128};
    assertOk(updater.setTextStyle(label, style));
    assertOk(updater.setText(label, "AB"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 2U);
    EXPECT_EQ(paint.entries()[0].node, label);
    EXPECT_EQ(paint.entries()[1].node, label);
    EXPECT_LT(paint.entries()[0].paintOrdinal, paint.entries()[1].paintOrdinal);
    // D10: placeholder raster packs monospaced cells into the glyph atlas.
    EXPECT_EQ(paint.entries()[0].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_EQ(paint.entries()[1].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_GT(paint.entries()[0].atlasWidth, 0U);
    EXPECT_GT(paint.entries()[0].atlasHeight, 0U);
    // Cursor advances by raster advance (9.6); draw width is atlas cell pixels.
    EXPECT_FLOAT_EQ(paint.entries()[0].worldRect.width, 9.0F);
    EXPECT_FLOAT_EQ(paint.entries()[1].worldRect.x, 9.6F);
    EXPECT_EQ(
        paint.entries()[0].solidFill,
        (UI::UIPremultipliedRgba8Color{
            .red = 128,
            .green = 0,
            .blue = 0,
            .alpha = 128,
        }));
    EXPECT_FALSE(context->publication().glyphAtlasPixels().empty());
    EXPECT_EQ(context->publication().glyphAtlasWidth(), UI::UIGlyphAtlasCapacity::DefaultWidth);

    style.color.alpha = 0;
    assertOk(updater.setTextStyle(label, style));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));
    EXPECT_TRUE(context->publication().committedPaint().empty());
}

TEST(UITextTests, TextPaintUsesRasterizerAdvancesForMultiLine)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());

    auto context = createContext(
        *windowResult,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 16,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 16,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const UI::UINodeId label = *labelResult;
    UI::UITextStyle style{};
    style.color = {.red = 0, .green = 255, .blue = 0, .alpha = 255};
    assertOk(updater.setTextStyle(label, style));
    assertOk(updater.setText(label, "A\nBC"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 3U);
    EXPECT_EQ(paint.entries()[0].node, label);
    EXPECT_EQ(paint.entries()[1].node, label);
    EXPECT_EQ(paint.entries()[2].node, label);
    // "A\nBC": A on line 0; B then C on line 1. Placeholder drawY tracks cursorY.
    EXPECT_FLOAT_EQ(
        paint.entries()[1].worldRect.y,
        paint.entries()[0].worldRect.y + 16.0F * 1.2F);
    EXPECT_FLOAT_EQ(paint.entries()[1].worldRect.x, paint.entries()[0].worldRect.x);
    EXPECT_FLOAT_EQ(paint.entries()[2].worldRect.x, 9.6F);
    EXPECT_FLOAT_EQ(paint.entries()[2].worldRect.y, paint.entries()[1].worldRect.y);
    EXPECT_EQ(paint.entries()[0].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_EQ(paint.entries()[1].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_EQ(paint.entries()[2].kind, UI::UICommittedPaintKind::Glyph);
}

TEST(UITextTests, TextPaintAndAutoSizeRespectLayoutPaddingAcrossLines)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());

    auto context = createContext(
        *windowResult,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 8,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const UI::UINodeId label = *labelResult;
    UI::UILayoutStyle labelStyle{};
    labelStyle.padding = {
        .left = 7.0F,
        .top = 5.0F,
        .right = 3.0F,
        .bottom = 2.0F,
    };
    assertOk(updater.setLayoutStyle(label, labelStyle));
    assertOk(updater.setText(label, "A\nB"));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 100.0F}));

    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 2U);
    EXPECT_FLOAT_EQ(paint.entries()[0].worldRect.x, 7.0F);
    EXPECT_FLOAT_EQ(paint.entries()[0].worldRect.y, 5.0F);
    EXPECT_FLOAT_EQ(paint.entries()[1].worldRect.x, 7.0F);
    EXPECT_FLOAT_EQ(
        paint.entries()[1].worldRect.y,
        5.0F + 16.0F * 1.2F);

    bool foundLabel = false;
    const UI::UICommittedLayoutView layout = context->publication().committedLayout();
    for (const UI::UICommittedLayoutEntry& entry : layout.entries()) {
        if (entry.node != label) {
            continue;
        }
        foundLabel = true;
        EXPECT_FLOAT_EQ(entry.worldRect.width, 16.0F * 0.6F + 10.0F);
        EXPECT_FLOAT_EQ(entry.worldRect.height, 16.0F * 1.2F * 2.0F + 7.0F);
    }
    EXPECT_TRUE(foundLabel);
}

TEST(UITextTests, SameTextIsNoOpAndClearingTextShrinksAutoSize)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));
    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const UI::UINodeId label = *labelResult;

    assertOk(updater.setText(label, "Hello"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));
    const u64 layoutRevision = context->statistics().layoutRevision;
    const u64 paintRevision = context->statistics().paintRevision;

    assertOk(updater.setText(label, "Hello"));
    EXPECT_EQ(context->statistics().layoutRevision, layoutRevision);
    EXPECT_EQ(context->statistics().paintRevision, paintRevision);

    assertOk(updater.setText(label, ""));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));
    bool found = false;
    const UI::UICommittedLayoutView layout = context->publication().committedLayout();
    for (const UI::UICommittedLayoutEntry& entry : layout.entries()) {
        if (entry.node != label) {
            continue;
        }
        found = true;
        EXPECT_FLOAT_EQ(entry.worldRect.width, 0.0F);
        EXPECT_FLOAT_EQ(entry.worldRect.height, 0.0F);
    }
    EXPECT_TRUE(found);
}

TEST(UITextTests, TextEditImeFocusCompositionAndCommitAtCaret)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .textByteCapacity = 256,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto textEditResult = updater.createElement(root.rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEditResult.has_value());
    const UI::UINodeId textEdit = *textEditResult;
    UI::UILayoutStyle textEditStyle{};
    textEditStyle.size.width = UI::UILayoutLength::Px(100.0F);
    textEditStyle.size.height = UI::UILayoutLength::Px(40.0F);
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    assertOk(updater.setText(textEdit, "Hi"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    EXPECT_FALSE(context->text().imeFocus().hasValue());

    // Primary Down on the TextEdit sets text/IME focus.
    auto down = context->input().routePointerInput(UI::UIPointerInputEvent{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::ButtonDown,
        .position = {.x = 10.0F, .y = 10.0F},
        .button = Platform::PointerButton::Primary,
    });
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    EXPECT_EQ(context->text().imeFocus(), textEdit);
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 2, .caretCodepoint = 2}));

    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{2},
        2,
        "ni",
        2,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value()) << (composition ? "" : composition.error().message);
    EXPECT_TRUE(composition->consumed);
    EXPECT_TRUE(composition->applied);
    EXPECT_TRUE(context->text().imeCompositionActive());
    EXPECT_EQ(context->text().imePreeditUtf8(), "ni");
    EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 2U);

    auto updated = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{3},
        3,
        "你",
        1,
        Platform::TextCompositionStage::Updated);
    ASSERT_TRUE(updated.has_value());
    EXPECT_EQ(context->text().imePreeditUtf8(), "你");

    auto commit = context->text().routeTextInput(
        window,
        Platform::PlatformFrameId{4},
        4,
        "好");
    ASSERT_TRUE(commit.has_value()) << (commit ? "" : commit.error().message);
    EXPECT_TRUE(commit->consumed);
    EXPECT_TRUE(commit->applied);
    EXPECT_FALSE(context->text().imeCompositionActive());
    EXPECT_TRUE(context->text().imePreeditUtf8().empty());

    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "Hi好");
}

TEST(UITextTests, TextInputWithoutImeFocusIsNotConsumed)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(window, {.nodeCapacity = 4, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);

    auto idle = context->text().routeTextInput(
        window,
        Platform::PlatformFrameId{1},
        1,
        "x");
    ASSERT_TRUE(idle.has_value());
    EXPECT_FALSE(idle->consumed);
    EXPECT_FALSE(idle->applied);
}

TEST(UITextTests, TextEditImePreeditPaintsAtCaret)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 32,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 32,
            .textByteCapacity = 256,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto textEditResult = updater.createElement(root.rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEditResult.has_value());
    const UI::UINodeId textEdit = *textEditResult;
    UI::UILayoutStyle textEditStyle{};
    textEditStyle.size.width = UI::UILayoutLength::Px(200.0F);
    textEditStyle.size.height = UI::UILayoutLength::Px(40.0F);
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    assertOk(updater.setText(textEdit, "A"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    auto down = context->input().routePointerInput(UI::UIPointerInputEvent{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::ButtonDown,
        .position = {.x = 10.0F, .y = 10.0F},
        .button = Platform::PointerButton::Primary,
    });
    ASSERT_TRUE(down.has_value());
    ASSERT_TRUE(context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{2},
        2,
        "B",
        1,
        Platform::TextCompositionStage::Started));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    // Committed "A" + preedit "B" => two paint entries.
    ASSERT_GE(paint.size(), 2U);
    EXPECT_EQ(paint.entries()[0].node, textEdit);
    EXPECT_EQ(paint.entries()[1].node, textEdit);
    // Preedit uses cyan-ish tint (0,180,255) premultiplied.
    EXPECT_EQ(paint.entries()[1].solidFill.green, 180);
    EXPECT_EQ(paint.entries()[1].solidFill.blue, 255);
    // Preedit should start to the right of committed "A".
    EXPECT_GT(paint.entries()[1].worldRect.x, paint.entries()[0].worldRect.x);

    ASSERT_TRUE(context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{3},
        3,
        "",
        0,
        Platform::TextCompositionStage::Cancelled));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));
    // Committed "A" + caret remain after preedit cancel.
    ASSERT_EQ(context->publication().committedPaint().size(), 2U);
    EXPECT_EQ(context->publication().committedPaint().entries()[1].solidFill.red, 255);
    EXPECT_EQ(context->publication().committedPaint().entries()[1].solidFill.green, 255);
    EXPECT_FLOAT_EQ(context->publication().committedPaint().entries()[1].worldRect.width, 2.0F);
}

TEST(UITextTests, FocusedTextEditPaintsCaretAfterCommittedText)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 32,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 16,
            .textByteCapacity = 64,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle{};
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));

    auto textEditResult = updater.createElement(root.rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEditResult.has_value());
    const UI::UINodeId textEdit = *textEditResult;
    UI::UILayoutStyle textEditStyle{};
    textEditStyle.size.width = UI::UILayoutLength::Px(200.0F);
    textEditStyle.size.height = UI::UILayoutLength::Px(40.0F);
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    assertOk(updater.setText(textEdit, "A"));
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    // Before focus: only committed text glyph(s).
    ASSERT_EQ(context->publication().committedPaint().size(), 1U);

    auto down = context->input().routePointerInput(UI::UIPointerInputEvent{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::ButtonDown,
        .position = {.x = 10.0F, .y = 10.0F},
        .button = Platform::PointerButton::Primary,
    });
    ASSERT_TRUE(down.has_value());
    assertOk(context->publication().commitLayout(UI::UILogicalSize{.width = 200.0F, .height = 100.0F}));

    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 2U);
    EXPECT_EQ(paint.entries()[0].node, textEdit);
    EXPECT_EQ(paint.entries()[1].node, textEdit);
    EXPECT_FLOAT_EQ(paint.entries()[1].worldRect.width, 2.0F);
    EXPECT_GT(paint.entries()[1].worldRect.height, 0.0F);
    EXPECT_GT(paint.entries()[1].worldRect.x, paint.entries()[0].worldRect.x);
    EXPECT_EQ(paint.entries()[1].solidFill.red, 255);
    EXPECT_EQ(paint.entries()[1].solidFill.green, 255);
    EXPECT_EQ(paint.entries()[1].solidFill.blue, 255);
}

TEST(UITextTests, ImeReplacementCapacityCountsOnlyThePaintedSelectionReplacement)
{
    auto windowsResult = WindowPool::Create(1);
    ASSERT_TRUE(windowsResult.has_value());
    WindowPool windows = std::move(*windowsResult);
    auto windowResult = windows.tryEmplace(1);
    ASSERT_TRUE(windowResult.has_value());
    const Platform::WindowId window = *windowResult;

    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 2,
            .textByteCapacity = 64,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(root.rootNodeId(), UI::UILayoutStyle{}));

    auto textEditResult = updater.createElement(root.rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEditResult.has_value());
    const UI::UINodeId textEdit = *textEditResult;
    UI::UILayoutStyle textEditStyle{};
    textEditStyle.size.width = UI::UILayoutLength::Px(200.0F);
    textEditStyle.size.height = UI::UILayoutLength::Px(40.0F);
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 100.0F}));

    auto down = context->input().routePointerInput(UI::UIPointerInputEvent{
        .platformFrame = Platform::PlatformFrameId{1},
        .transitionOrdinal = 0,
        .sourceSequence = 1,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = UI::UIRoutedPointerEventKind::ButtonDown,
        .position = {.x = 10.0F, .y = 10.0F},
        .button = Platform::PointerButton::Primary,
    });
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);

    assertOk(updater.setText(textEdit, "ABCDEFGHIJ"));
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 0, .caretCodepoint = 10}));
    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{2},
        2,
        "X",
        1,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value())
        << (composition ? "" : composition.error().message);

    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 100.0F}));
    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 2U);
    EXPECT_EQ(paint.entries()[0].node, textEdit);
    EXPECT_EQ(paint.entries()[0].solidFill.green, 180);
    EXPECT_EQ(paint.entries()[0].solidFill.blue, 255);
    EXPECT_EQ(paint.entries()[1].node, textEdit);
    EXPECT_FLOAT_EQ(paint.entries()[1].worldRect.width, 2.0F);
}

} // namespace Tina::Tests
