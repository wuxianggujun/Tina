#include "UITextEditTestSupport.hpp"

#include <tina/core/time/MonotonicClock.hpp>

#include <chrono>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

namespace Tina::Tests {
namespace {

using namespace UITextEditTestSupport;

class TextEditDragClock final : public Core::IMonotonicClock {
public:
    Core::MonotonicTimePoint time{};

    [[nodiscard]] Core::MonotonicTimePoint now() const noexcept override { return time; }
};

[[nodiscard]] UI::UIElementDescriptor multilineDragDescriptor()
{
    auto descriptor = UI::makeTextEditElement("A\nB\nC\nD\nE");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::NoWrap, .maximumVisualLines = 5,
        .verticalScrollEnabled = true,
    };
    return descriptor;
}

TEST_F(UITextEditTest, DefaultsTargetableWhileLabelRemainsReadOnly)
{
    auto labelResult = updater.createElement(root.rootNodeId(), UI::makeLabelElement());
    ASSERT_TRUE(labelResult.has_value());
    const UI::UINodeId label = *labelResult;
    assertOk(updater.setLayoutStyle(label, fixedSize(100.0F, 24.0F)));
    const Core::Status wrongPaint = updater.setTextEditPaint(label, {});
    ASSERT_FALSE(wrongPaint.has_value());
    EXPECT_EQ(wrongPaint.error().code, UI::UIErrorCode::InvalidControlValue);
    auto wrongPaintQuery = updater.textEditPaint(label);
    ASSERT_FALSE(wrongPaintQuery.has_value());
    EXPECT_EQ(wrongPaintQuery.error().code, UI::UIErrorCode::InvalidControlValue);

    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    publishLayout();

    bool sawLabelHit = false;
    bool sawTextEditHit = false;
    const UI::UICommittedHitView hit = context->publication().committedHit();
    for (const UI::UICommittedHitEntry& entry : hit.entries()) {
        if (entry.node == label) {
            sawLabelHit = true;
            EXPECT_EQ(entry.policy, UI::UIPointerHitPolicy::Ignore);
        }
        if (entry.node == textEdit) {
            sawTextEditHit = true;
            EXPECT_EQ(entry.policy, UI::UIPointerHitPolicy::Targetable);
        }
    }
    EXPECT_TRUE(sawLabelHit);
    EXPECT_TRUE(sawTextEditHit);

    auto focus = context->input().routeDefaultActionFocusStep(false);
    ASSERT_TRUE(focus.has_value()) << (focus ? "" : focus.error().message);
    EXPECT_TRUE(focus->consumed);
    EXPECT_EQ(focus->focus, textEdit);
    EXPECT_EQ(context->input().defaultActionFocus(), textEdit);
    EXPECT_EQ(context->text().imeFocus(), textEdit);

    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value()) << (selection ? "" : selection.error().message);
    EXPECT_EQ(*selection, (UI::UITextSelection{}));
}

TEST_F(UITextEditTest, PaintStatesReuseHoverArmAndFocusWithoutStalePressedFeedback)
{
    constexpr UI::UIStraightSrgba8Color Normal = UI::rgb(0x203040);
    constexpr UI::UITextEditPaint Paint{
        .hoveredBackgroundColor = UI::rgb(0x315170),
        .pressedBackgroundColor = UI::rgb(0x102030),
        .focusedBackgroundColor = UI::rgb(0x406080),
        .disabledBackgroundColor = UI::rgb(0x000000),
    };
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setBoxPaint(textEdit, UI::makeSolidBox(Normal)));
    assertOk(updater.setTextEditPaint(textEdit, Paint));
    auto currentPaint = updater.textEditPaint(textEdit);
    ASSERT_TRUE(currentPaint.has_value()) << (currentPaint ? "" : currentPaint.error().message);
    EXPECT_EQ(*currentPaint, Paint);

    const auto expectBackground = [&](UI::UIPremultipliedRgba8Color expected) {
        const UI::UICommittedPaintEntry* background = nullptr;
        const UI::UICommittedPaintView paint = context->publication().committedPaint();
        for (const UI::UICommittedPaintEntry& entry : paint.entries()) {
            if (entry.node == textEdit && entry.kind != UI::UICommittedPaintKind::Glyph && entry.worldRect.width == 240.0F &&
                entry.worldRect.height == 32.0F) {
                background = &entry;
                break;
            }
        }
        ASSERT_NE(background, nullptr);
        EXPECT_EQ(background->solidFill, expected);
    };

    publishLayout();
    expectBackground(UI::premultiply(Normal));

    auto hovered = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 1));
    ASSERT_TRUE(hovered.has_value()) << (hovered ? "" : hovered.error().message);
    publishLayout();
    expectBackground(UI::premultiply(Paint.hoveredBackgroundColor));

    auto down = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 2));
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    publishLayout();
    expectBackground(UI::premultiply(Paint.pressedBackgroundColor));

    assertOk(context->input().cancelPointerInteraction(window));
    publishLayout();
    expectBackground(UI::premultiply(Normal));

    hovered = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 3));
    ASSERT_TRUE(hovered.has_value()) << (hovered ? "" : hovered.error().message);
    down = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 4));
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    publishLayout();
    expectBackground(UI::premultiply(Paint.pressedBackgroundColor));

    auto up = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 5));
    ASSERT_TRUE(up.has_value()) << (up ? "" : up.error().message);
    publishLayout();
    expectBackground(UI::premultiply(Paint.hoveredBackgroundColor));

    auto outside = context->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 6, 300.0F, 10.0F));
    ASSERT_TRUE(outside.has_value()) << (outside ? "" : outside.error().message);
    publishLayout();
    expectBackground(UI::premultiply(Normal));

    auto keyboardNavigation = context->input().routeFocusNavigation(
        UI::UIFocusNavigationDirection::Right, true,
        UI::UIInputModality::Keyboard);
    ASSERT_TRUE(keyboardNavigation.has_value()) << keyboardNavigation.error().message;
    publishLayout();
    expectBackground(UI::premultiply(Paint.focusedBackgroundColor));

    assertOk(updater.setEnabled(textEdit, false));
    publishLayout();
    expectBackground(UI::UIPremultipliedRgba8Color{.alpha = 140});
    EXPECT_FALSE(context->input().defaultActionFocus().hasValue());
    EXPECT_FALSE(context->text().imeFocus().hasValue());
}

TEST_F(UITextEditTest, MultilineConfigAcceptsLfRejectsCrAndEnforcesByteLimit)
{
    UI::UIElementDescriptor descriptor = UI::makeTextEditElement();
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 32,
        .maximumVisualLines = 4,
    };
    auto result = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const UI::UINodeId textEdit = *result;
    assertOk(updater.setLayoutStyle(textEdit, fixedSize(120.0F, 60.0F)));

    assertOk(updater.setText(textEdit, "A\nB"));
    publishLayout();
    EXPECT_FALSE(context->publication().committedPaint().entries().empty());
    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "A\nB");

    const Core::Status carriageReturn = updater.setText(textEdit, "A\rB");
    ASSERT_FALSE(carriageReturn.has_value());
    EXPECT_EQ(carriageReturn.error().code, UI::UIErrorCode::InvalidText);
    const Core::Status overLimit = updater.setText(textEdit, "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567");
    ASSERT_FALSE(overLimit.has_value());
    EXPECT_EQ(overLimit.error().code, UI::UIErrorCode::CapacityExceeded);
    const Core::Status tooManyHardLines = updater.setText(textEdit, "A\nB\nC\nD\nE");
    ASSERT_FALSE(tooManyHardLines.has_value());
    EXPECT_EQ(tooManyHardLines.error().code, UI::UIErrorCode::CapacityExceeded);
    text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "A\nB");
}
TEST_F(UITextEditTest, MultilineTextInputCommitsLfThroughFocusedImeRoute)
{
    UI::UIElementDescriptor descriptor = UI::makeTextEditElement();
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 32,
        .maximumVisualLines = 4,
    };
    auto result = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const UI::UINodeId textEdit = *result;
    assertOk(updater.setLayoutStyle(textEdit, fixedSize(120.0F, 60.0F)));
    assertOk(updater.setText(textEdit, "A"));
    assertOk(updater.setTextSelection(textEdit, {.anchorCodepoint = 1, .caretCodepoint = 1}));
    focusWithTab(textEdit);

    auto input = context->text().routeTextInput(window, Platform::PlatformFrameId{1}, 1, "\nB");
    ASSERT_TRUE(input.has_value()) << (input ? "" : input.error().message);
    EXPECT_TRUE(input->consumed);
    EXPECT_TRUE(input->applied);
    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "A\nB");
}

TEST_F(UITextEditTest, SoftWrapVerticalNavigationPreservesCaretRowAndPreferredColumn)
{
    UI::UIElementDescriptor descriptor = UI::makeTextEditElement("ABCDEF");
    descriptor.contentAlignment = {
        .horizontal = UI::UIAxisAlignment::Start,
        .vertical = UI::UIAxisAlignment::Start,
    };
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 32,
        .maximumVisualLines = 4,
    };
    auto result = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const UI::UINodeId textEdit = *result;
    assertOk(updater.setLayoutStyle(textEdit, fixedSize(20.0F, 80.0F)));
    focusWithTab(textEdit);

    auto route = [&](u64 sequence, UI::UITextEditCommand command) {
        auto routed = context->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{sequence}, sequence, command, false);
        EXPECT_TRUE(routed.has_value()) << (routed ? "" : routed.error().message);
        if (routed)
        {
            EXPECT_TRUE(routed->consumed);
        }
        return routed;
    };

    auto end = route(1U, UI::UITextEditCommand::MoveEnd);
    ASSERT_TRUE(end.has_value());
    EXPECT_TRUE(end->applied);
    publishLayout();
    const auto firstCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(firstCaret.has_value());
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));

    auto down = route(2U, UI::UITextEditCommand::MoveDown);
    ASSERT_TRUE(down.has_value());
    EXPECT_TRUE(down->applied);
    publishLayout();
    const auto secondCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(secondCaret.has_value());
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 4U, .caretCodepoint = 4U}));
    EXPECT_GT(secondCaret->y, firstCaret->y);

    down = route(3U, UI::UITextEditCommand::MoveDown);
    ASSERT_TRUE(down.has_value());
    EXPECT_TRUE(down->applied);
    publishLayout();
    const auto thirdCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(thirdCaret.has_value());
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 6U, .caretCodepoint = 6U}));
    EXPECT_GT(thirdCaret->y, secondCaret->y);
}

TEST_F(UITextEditTest, MultilineKeyboardUsesLiveLinesBeforeRepublishingLayout)
{
    auto descriptor = UI::makeTextEditElement("AB\nCD");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 4};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(80.0F, 60.0F)));
    focusWithTab(edit);

    using Command = UI::UITextEditCommand;
    u64 sequence = 0;
    const auto move = [&](Command command, bool extend, UI::UITextSelection expected) {
        const auto result = context->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{1}, ++sequence, command, extend);
        ASSERT_TRUE(result) << result.error().message;
        EXPECT_TRUE(result->consumed);
        EXPECT_EQ(updater.textSelection(edit).value(), expected);
    };

    assertOk(updater.setText(edit, "猫"));
    move(Command::MoveEnd, false, {1, 1});
    move(Command::MoveDown, true, {1, 1});
    move(Command::MoveLeft, false, {0, 0});

    // The old first row ends inside e + combining acute. The last new row
    // begins beyond the end of the published document.
    assertOk(updater.setText(edit, "Ae\u0301\n中\n猫B"));
    assertOk(updater.setTextSelection(edit, {0, 0}));
    move(Command::MoveEnd, true, {0, 3});
    move(Command::MoveDown, true, {0, 5});
    move(Command::MoveDown, true, {0, 8});
    move(Command::MoveHome, true, {0, 6});
    move(Command::MoveUp, true, {0, 4});
    publishLayout();
    const auto caret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret.has_value());
    EXPECT_FLOAT_EQ(caret->x, 0.0F);
    EXPECT_FLOAT_EQ(caret->y, 15.0F);
}

TEST_F(UITextEditTest, VerticalNavigationShapesOnlyRequiredVisualRows)
{
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* counts = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.textEditVisualLineCapacity = 64, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    // All 64 rows are 24 px wide. The second row reuses the rasterizer's
    // scalar buffer but has six narrow letters instead of one wide letter.
    const std::string value = "Wiiiiii" + std::string(62, 'W');
    auto descriptor = UI::makeTextEditElement(value);
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 64};
    const auto edit = tree.createElement(localRoot.rootNodeId(), descriptor).value();
    assertOk(tree.setLayoutStyle(edit, fixedSize(24.0F, 60.0F)));
    assertOk(local->publication().commitLayout({120.0F, 60.0F}));
    assertOk(local->input().requestFocus(edit));
    using Command = UI::UITextEditCommand;
    u64 sequence = 0;
    const auto move = [&](Command command, bool extend, UI::UITextSelection expected,
                          usize calls, usize bytes) {
        counts->shapeCalls = counts->shapedBytes = 0;
        ++sequence;
        const auto result = local->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{sequence}, sequence, command, extend);
        ASSERT_TRUE(result) << result.error().message;
        EXPECT_EQ(tree.textSelection(edit).value(), expected);
        EXPECT_EQ(counts->shapeCalls, calls);
        EXPECT_EQ(counts->shapedBytes, bytes);
    };
    move(Command::MoveEnd, false, {1, 1}, 0, 0);
    move(Command::MoveDown, false, {7, 7}, 2, 7);
    move(Command::MoveDown, false, {8, 8}, 1, 1);
    move(Command::MoveUp, true, {8, 7}, 1, 6);
    move(Command::MoveUp, false, {7, 7}, 0, 0);
    move(Command::MoveUp, false, {1, 1}, 2, 7);
    move(Command::MoveRight, false, {1, 1}, 0, 0);
    move(Command::MoveUp, false, {0, 0}, 2, 7);
    move(Command::MoveHome, false, {0, 0}, 0, 0);
    move(Command::MoveUp, false, {0, 0}, 1, 1);
}

TEST_F(UITextEditTest, PaintOnlyCommitsReuseMultilineRowsUntilLayoutChanges)
{
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* counts = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.textEditVisualLineCapacity = 64, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    const std::string value(64, 'W'); // 24 px per glyph, one row per glyph initially.
    auto descriptor = UI::makeTextEditElement(value);
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 64,
        .wheelStep = 15.0F};
    const auto edit = tree.createElement(localRoot.rootNodeId(), descriptor).value();
    const auto commit = [&](usize calls, usize bytes) {
        counts->shapeCalls = counts->shapedBytes = 0;
        assertOk(local->publication().commitLayout({120.0F, 60.0F}));
        EXPECT_EQ(counts->shapeCalls, calls);
        EXPECT_EQ(counts->shapedBytes, bytes);
    };
    assertOk(tree.setLayoutStyle(edit, fixedSize(24.0F, 15.0F)));
    commit(1, 64);
    assertOk(local->input().requestFocus(edit));
    assertOk(tree.setTextSelection(edit, {63, 63}));
    commit(0, 0); // The caret uses the row's existing raster positions.
    ASSERT_TRUE(local->publication().committedTextInputCaretRect());
    EXPECT_FLOAT_EQ(local->publication().committedTextInputCaretRect()->y, 0.0F);

    auto wheel = makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 1, 1.0F, 2.0F);
    wheel.delta.y = 3.0F;
    const auto scrolled = local->input().routePointerInput(wheel);
    ASSERT_TRUE(scrolled && scrolled->consumed);
    commit(0, 0); // The caret is outside the painted rows.
    EXPECT_FALSE(local->publication().committedTextInputCaretRect());
    assertOk(local->input().clearFocus());
    commit(0, 0);
    const auto clicked = local->input().routePointerInput(makePrimaryPointerDown(window, 2, 1.0F, 2.0F));
    ASSERT_TRUE(clicked && clicked->consumed);
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{60, 60}));
    commit(0, 0);

    assertOk(tree.setLayoutStyle(edit, fixedSize(48.0F, 15.0F)));
    commit(1, 64); // Rewrap the document once.
    assertOk(tree.setTextSelection(edit, {61, 61}));
    commit(0, 0);
    ASSERT_TRUE(local->publication().committedTextInputCaretRect());
    EXPECT_FLOAT_EQ(local->publication().committedTextInputCaretRect()->x, 24.0F);
    assertOk(tree.setText(edit, "iii"));
    commit(1, 3);
    ASSERT_TRUE(local->publication().committedTextInputCaretRect());
    EXPECT_FLOAT_EQ(local->publication().committedTextInputCaretRect()->x, 12.0F);
}

TEST_F(UITextEditTest, MultilinePreeditReusesRasterPositionsWhileMovingAcrossWraps)
{
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* probe = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.textEditVisualLineCapacity = 64, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    const std::string value(64, 'W');
    auto descriptor = UI::makeTextEditElement(value);
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 64};
    const auto edit = tree.createElement(localRoot.rootNodeId(), descriptor).value();
    assertOk(tree.setLayoutStyle(edit, fixedSize(24.0F, 15.0F)));
    // Other text uses the shared rasterizer between the two passes.
    auto sibling = UI::makeLabelElement("label");
    sibling.textWrapMode = UI::UITextWrapMode::NoWrap;
    const auto label = tree.createElement(localRoot.rootNodeId(), sibling).value();
    assertOk(tree.setBoxPaint(label, UI::makeSolidBox(UI::rgb(0x102030))));
    assertOk(tree.setLayoutStyle(label, fixedSize(48.0F, 15.0F)));
    constexpr UI::UILogicalSize viewport{120.0F, 60.0F};
    assertOk(local->publication().commitLayout(viewport));
    assertOk(local->input().requestFocus(edit));
    assertOk(tree.setTextSelection(edit, {64, 63}));
    const auto compose = [&](u64 sequence, std::string_view text, u32 cursor, Platform::TextCompositionStage stage) {
        const auto result = local->text().routeTextComposition(
            window, Platform::PlatformFrameId{sequence}, sequence, text, cursor, stage);
        ASSERT_TRUE(result && result->applied);
        probe->shapeCalls = probe->shapedBytes = 0;
    };
    const auto publish = [&](usize compositionBytes, float x) {
        assertOk(local->publication().commitLayout(viewport));
        EXPECT_EQ(probe->shapeCalls, compositionBytes == 0 ? 0U : 1U);
        EXPECT_EQ(probe->shapedBytes, compositionBytes);
        const auto caret = local->publication().committedTextInputCaretRect();
        ASSERT_TRUE(caret);
        EXPECT_FLOAT_EQ(caret->x, x);
        EXPECT_FLOAT_EQ(caret->y, 0.0F);
        EXPECT_EQ(tree.text(edit).value(), value);
    };
    using Stage = Platform::TextCompositionStage;
    // The first 63 rows each contain a W. The preedit wraps after six letters.
    compose(1, "abcdefgh", 1, Stage::Started);
    publish(71, 4.0F);
    compose(2, "abcdefgh", 6, Stage::Updated);
    publish(0, 0.0F);
    compose(3, "abcdefgh", 8, Stage::Updated);
    publish(0, 8.0F);
    compose(4, "abcdefgh", 5, Stage::Updated);
    publish(0, 20.0F);
    // Identical byte count, different advances and wrap boundary.
    compose(5, "Wbcdefgh", 6, Stage::Updated);
    publish(71, 20.0F);
    assertOk(local->text().setRasterScale({2.0F, 2.0F}));
    compose(6, "Wbcdefgh", 7, Stage::Updated);
    publish(71, 0.0F);
    const auto revision = local->statistics().paintRevision;
    compose(7, "nin", 3, Stage::Updated);
    probe->failSecondRasterOf = "label";
    EXPECT_FALSE(local->publication().commitLayout(viewport));
    EXPECT_EQ(probe->matchedRasterCalls, 2U);
    EXPECT_EQ(local->statistics().paintRevision, revision);
    ASSERT_TRUE(local->publication().committedTextInputCaretRect());
    EXPECT_FLOAT_EQ(local->publication().committedTextInputCaretRect()->x, 0.0F);
    probe->failSecondRasterOf.reset();
    compose(8, "nin", 2, Stage::Updated);
    publish(66, 8.0F);
    compose(9, "", 0, Stage::Cancelled);
    compose(10, "nin", 1, Stage::Started);
    publish(66, 4.0F);
    compose(11, "", 0, Stage::Cancelled);
    assertOk(local->publication().commitLayout(viewport));
    EXPECT_EQ(tree.text(edit).value(), value);
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{64, 63}));
}

class MultilineFailedPaintTest : public UITextEditTest, public ::testing::WithParamInterface<UI::UITextEditWrapMode> {};

TEST_P(MultilineFailedPaintTest, KeepsPublishedPointerRowAndColumn)
{
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* probe = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.nodeCapacity = 4, .rootCapacity = 1, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    auto descriptor = UI::makeTextEditElement("WWWW");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = GetParam(), .maximumVisualLines = 4};
    const auto edit = tree.createElement(localRoot.rootNodeId(), descriptor).value();
    assertOk(tree.setLayoutStyle(edit, fixedSize(24.0F, 15.0F)));
    // Keep the failure trigger's word wrapping out of the shared shape counter.
    auto sibling = UI::makeLabelElement("i");
    sibling.textWrapMode = UI::UITextWrapMode::NoWrap;
    const auto label = tree.createElement(localRoot.rootNodeId(), sibling).value();
    assertOk(tree.setBoxPaint(label, UI::makeSolidBox(UI::rgb(0x102030))));
    assertOk(tree.setLayoutStyle(label, fixedSize(24.0F, 15.0F)));
    constexpr UI::UILogicalSize viewport{120.0F, 60.0F};
    assertOk(local->publication().commitLayout(viewport));
    assertOk(local->input().requestFocus(edit));
    assertOk(tree.setTextSelection(edit, {0, 0}));
    assertOk(local->publication().commitLayout(viewport));
    const auto revision = local->statistics().paintRevision;

    // Fail on the label after the edit has staged a vertical or horizontal scroll.
    assertOk(tree.setTextSelection(edit, {3, 3}));
    probe->shapeCalls = 0;
    probe->failSecondRasterOf = "i";
    const auto failed = local->publication().commitLayout(viewport);
    ASSERT_FALSE(failed);
    EXPECT_EQ(probe->shapeCalls, 0U);
    EXPECT_EQ(probe->matchedRasterCalls, 2U);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(local->statistics().paintRevision, revision);
    probe->failSecondRasterOf.reset();
    const auto clicked = local->input().routePointerInput(makePrimaryPointerDown(window, 1, 1.0F, 2.0F));
    ASSERT_TRUE(clicked && clicked->consumed);
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{0, 0}));
    assertOk(local->publication().commitLayout(viewport));
    EXPECT_GT(local->statistics().paintRevision, revision);
}

INSTANTIATE_TEST_SUITE_P(TextEdit, MultilineFailedPaintTest,
    ::testing::Values(UI::UITextEditWrapMode::SoftWrap, UI::UITextEditWrapMode::NoWrap));

TEST_F(UITextEditTest, SelectionChecksBothEndsAcrossSoftWrapsEmptyRowsAndJoinedGraphemes)
{
    auto descriptor = UI::makeTextEditElement("中\n\nABe\u0301\U0001F469\u200D\U0001F680Z\n");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F};
    descriptor.textEditMultiline = {.enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
                                    .maximumVisualLines = 8};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(10.0F, 90.0F)));
    publishLayout();
    const auto revision = context->statistics().layoutRevision;
    for (const u32 position : {0U, 1U, 2U, 3U, 4U, 5U, 7U, 10U, 11U, 12U})
    {
        assertOk(updater.setTextSelection(edit, {position, position}));
        EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{position, position}));
    }
    const UI::UITextSelection reversed{12, 2};
    assertOk(updater.setTextSelection(edit, reversed));
    for (const u32 interior : {6U, 8U, 9U})
    {
        for (const auto selection : {UI::UITextSelection{interior, interior}, UI::UITextSelection{2, interior},
                                     UI::UITextSelection{interior, 12}})
        {
            const auto result = updater.setTextSelection(edit, selection);
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().code, UI::UIErrorCode::InvalidText);
            EXPECT_EQ(updater.textSelection(edit).value(), reversed);
        }
    }
    publishLayout();
    EXPECT_EQ(context->statistics().layoutRevision, revision);
}

TEST_F(UITextEditTest, SelectionIgnoresStaleRowOffsetsBeforeAndAfterFailedPublication)
{
    auto descriptor = UI::makeTextEditElement("A\néB");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F};
    descriptor.textEditMultiline = {.enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
                                    .maximumVisualLines = 2};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(10.0F, 60.0F)));
    assertOk(updater.setTextSelection(edit, {2, 2}));
    publishLayout();

    // The same five bytes and four scalars now put the old second row's
    // start (byte 2, scalar 2) inside the accented grapheme.
    assertOk(updater.setText(edit, "Ae\u0301B"));
    assertOk(updater.setTextSelection(edit, {3, 1}));
    EXPECT_FALSE(updater.setTextSelection(edit, {2, 2}));
    assertOk(updater.setLayoutStyle(edit, fixedSize(5.0F, 60.0F)));
    const auto failed = context->publication().commitLayout({320.0F, 120.0F});
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_FALSE(updater.setTextSelection(edit, {2, 4}));
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{3, 1}));
    assertOk(updater.setLayoutStyle(edit, fixedSize(15.0F, 60.0F)));
    publishLayout();
    EXPECT_FALSE(updater.setTextSelection(edit, {4, 2}));
    assertOk(updater.setTextSelection(edit, {4, 3}));
}

TEST_F(UITextEditTest, MultilinePointerUsesLiveGraphemeBoundariesBeforeRepublishingLayout)
{
    auto descriptor = UI::makeTextEditElement("中\nAB");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 4};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(80.0F, 45.0F)));
    publishLayout();

    // The published second row starts at scalar 2, byte 4. Only its scalar
    // position survives this equal-size replacement.
    assertOk(updater.setText(edit, "A\n中B"));
    auto down = context->input().routePointerInput(makePrimaryPointerDown(window, 1, 19.0F, 17.0F));
    ASSERT_TRUE(down && down->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{4, 4}));

    // While captured, the old row start falls inside a grapheme, then past EOF.
    assertOk(updater.setText(edit, "Ae\u0301B"));
    auto move = context->input().routePointerInput(
        makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Move, 2, 0.0F, 17.0F));
    ASSERT_TRUE(move.has_value());
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{4, 3}));
    assertOk(updater.setText(edit, "猫"));
    auto up = context->input().routePointerInput(
        makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 3, 1.0F, 17.0F));
    ASSERT_TRUE(up && up->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{1, 1}));
    publishLayout();
    const auto caret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret.has_value());
    EXPECT_FLOAT_EQ(caret->x, 5.0F);
    EXPECT_FLOAT_EQ(caret->y, 0.0F);
}

TEST_F(UITextEditTest, SoftWrapPointerHitKeepsSharedBoundaryOnClickedRow)
{
    UI::UIElementDescriptor descriptor = UI::makeTextEditElement("ABCD");
    descriptor.contentAlignment = {
        .horizontal = UI::UIAxisAlignment::Start,
        .vertical = UI::UIAxisAlignment::Start,
    };
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 32,
        .maximumVisualLines = 4,
    };
    auto result = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const UI::UINodeId textEdit = *result;
    assertOk(updater.setLayoutStyle(textEdit, fixedSize(20.0F, 60.0F)));
    publishLayout();

    auto first = context->input().routePointerInput(
        makePrimaryPointerDown(window, 1U, 19.0F, 1.0F));
    ASSERT_TRUE(first.has_value()) << (first ? "" : first.error().message);
    EXPECT_TRUE(first->consumed);
    publishLayout();
    const auto upstreamCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(upstreamCaret.has_value());
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));

    auto release = context->input().routePointerInput(
        makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 2U, 19.0F, 1.0F));
    ASSERT_TRUE(release.has_value()) << (release ? "" : release.error().message);
    EXPECT_TRUE(release->consumed);

    auto second = context->input().routePointerInput(
        makePrimaryPointerDown(window, 3U, 0.0F, 19.5F));
    ASSERT_TRUE(second.has_value()) << (second ? "" : second.error().message);
    EXPECT_TRUE(second->consumed);
    publishLayout();
    const auto downstreamCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(downstreamCaret.has_value());
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));
    EXPECT_GT(downstreamCaret->y, upstreamCaret->y);
}

TEST_F(UITextEditTest, MultilinePaintAndPointerKeepTheSameRowsAcrossFocusAndScroll)
{
    auto descriptor = UI::makeTextEditElement("A中CD\nEF");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumVisualLines = 4,
        .verticalScrollEnabled = true,
        .wheelStep = 15.0F,
    };
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit.has_value());
    assertOk(updater.setLayoutStyle(*edit, fixedSize(12.0F, 15.0F)));
    focusWithTab(*edit);
    // Keep the active endpoint on the first row before losing focus.
    assertOk(updater.setTextSelection(*edit, {.anchorCodepoint = 2, .caretCodepoint = 0}));
    publishLayout();

    // The built-in face is a rasterizer, so retain one adjacent row at
    // either edge. Only two glyphs should intersect the content box.
    const auto expectUnfocusedRows = [&](float scrollY, usize expectedCount) {
        EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());
        usize count = 0;
        usize visible = 0;
        for (const auto& entry : context->publication().committedPaint().entries()) {
            if (entry.node != *edit) { continue; }
            EXPECT_EQ(entry.kind, UI::UICommittedPaintKind::Glyph);
            EXPECT_FLOAT_EQ(entry.worldRect.x, static_cast<float>(count % 2) * 5.0F);
            EXPECT_FLOAT_EQ(entry.worldRect.y, static_cast<float>(count / 2) * 15.0F - scrollY);
            if (entry.worldRect.bottom() > entry.effectiveClip.y && entry.worldRect.y < entry.effectiveClip.bottom()) {
                EXPECT_FLOAT_EQ(entry.worldRect.y, 0.0F);
                ++visible;
            }
            ++count;
        }
        EXPECT_EQ(count, expectedCount);
        EXPECT_EQ(visible, 2U);
    };
    assertOk(context->input().clearFocus());
    publishLayout();
    expectUnfocusedRows(0.0F, 4U);

    auto wheel = makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 1, 1.0F, 2.0F);
    wheel.delta.y = -1.0F;
    auto scrolled = context->input().routePointerInput(wheel);
    ASSERT_TRUE(scrolled && scrolled->consumed);
    publishLayout();
    expectUnfocusedRows(15.0F, 6U);

    // C is now the first visible character, after two Unicode scalars.
    auto clicked = context->input().routePointerInput(makePrimaryPointerDown(window, 2, 1.0F, 2.0F));
    ASSERT_TRUE(clicked && clicked->consumed);
    publishLayout();
    const auto selection = updater.textSelection(*edit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{.anchorCodepoint = 2, .caretCodepoint = 2}));
    const auto caret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret.has_value());
    EXPECT_FLOAT_EQ(caret->x, 0.0F);
    EXPECT_FLOAT_EQ(caret->y, 0.0F);
}

TEST_F(UITextEditTest, FullyClippedTextCommitsCaretScrollWithoutEmittingQuads)
{
    // Keep a strip of padding hittable while all of the text is clipped.
    auto panelStyle = fixedSize(3.0F, 15.0F);
    panelStyle.clipDescendants = true;
    const auto panel = updater.createElement(root.rootNodeId(), UI::makePanelElement(panelStyle)).value();
    auto descriptor = UI::makeTextEditElement("A\nB\nC");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 4, .verticalScrollEnabled = true};
    const auto edit = updater.createElement(panel, descriptor).value();
    auto style = fixedSize(80.0F, 15.0F);
    style.placement = UI::UILayoutPlacement::Overlay;
    style.padding.left = 4.0F;
    assertOk(updater.setLayoutStyle(edit, style));
    focusWithTab(edit);
    assertOk(updater.setTextSelection(edit, {5, 5}));
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect());
    EXPECT_TRUE(context->publication().committedPaint().entries().empty());

    // Defocus before exposing the content, so a new caret follow cannot mask a lost offset.
    assertOk(context->input().clearFocus());
    assertOk(updater.setLayoutStyle(panel, fixedSize(80.0F, 15.0F)));
    publishLayout();
    const auto click = context->input().routePointerInput(makePrimaryPointerDown(window, 1, 4.0F, 2.0F));
    ASSERT_TRUE(click && click->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{4, 4}));
}

TEST_F(UITextEditTest, SingleLineDragScrollsAcrossWholeGraphemesAndStopsAtTheViewportEdges)
{
    using namespace std::chrono_literals;
    TextEditDragClock clock;
    assertOk(context->motion().setMotionClock(&clock));
    auto descriptor = UI::makeTextEditElement("A中Ce\u0301FGH");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    auto style = fixedSize(24.0F, 20.0F);
    style.padding.left = 4.0F;
    style.padding.right = 3.0F; // 15 px of text plus the 2 px caret.
    assertOk(updater.setLayoutStyle(edit, style));
    publishLayout();

    u64 sequence = 0;
    const auto pointer = [&](UI::UIRoutedPointerEventKind kind, float x) {
        const auto result = context->input().routePointerInput(makePrimaryPointerInput(window, kind, ++sequence, x, 5.0F));
        ASSERT_TRUE(result) << (result ? "" : result.error().message);
    };
    const auto tick = [&](std::chrono::milliseconds elapsed, u32 caret, float x) {
        clock.time += elapsed;
        publishLayout();
        EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{1, caret}));
        const auto rect = context->publication().committedTextInputCaretRect();
        ASSERT_TRUE(rect);
        EXPECT_FLOAT_EQ(rect->x, x);
    };

    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 9.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 500.0F);
    tick(49ms, 3, 19.0F);
    tick(1ms, 5, 19.0F); // Skip the interior of e + combining acute.
    tick(50ms, 6, 19.0F);
    tick(50ms, 7, 19.0F);
    tick(50ms, 8, 19.0F);
    const auto endRevision = context->statistics().paintRevision;
    tick(50ms, 8, 19.0F);
    EXPECT_EQ(context->statistics().paintRevision, endRevision);

    pointer(UI::UIRoutedPointerEventKind::Move, -500.0F);
    tick(49ms, 5, 4.0F);
    tick(1ms, 3, 4.0F);
    tick(50ms, 2, 4.0F);
    tick(50ms, 1, 4.0F);
    tick(50ms, 0, 4.0F);
    const auto startRevision = context->statistics().paintRevision;
    tick(50ms, 0, 4.0F);
    EXPECT_EQ(context->statistics().paintRevision, startRevision);

    pointer(UI::UIRoutedPointerEventKind::Move, 21.0F);
    tick(50ms, 5, 19.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 9.0F);
    tick(100ms, 3, 9.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 500.0F);
    tick(50ms, 6, 19.0F);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 500.0F);
    tick(100ms, 6, 19.0F);
    assertOk(context->motion().setMotionClock(nullptr));
}

TEST_F(UITextEditTest, SingleLineDragRetriesAWideGlyphAfterFailedPaint)
{
    using namespace std::chrono_literals;
    TextEditDragClock clock;
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* probe = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.nodeCapacity = 4, .rootCapacity = 1, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    assertOk(local->motion().setMotionClock(&clock));
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    const auto edit = tree.createElement(localRoot.rootNodeId(), UI::makeTextEditElement("iiWiii")).value();
    assertOk(tree.setLayoutStyle(edit, fixedSize(14.0F, 24.0F)));
    constexpr UI::UILogicalSize Viewport{120.0F, 60.0F};
    assertOk(local->publication().commitLayout(Viewport));
    ASSERT_TRUE(local->input().routePointerInput(makePrimaryPointerDown(window, 1, 4.0F, 5.0F)));
    ASSERT_TRUE(local->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 2, 15.0F, 5.0F)));
    assertOk(local->publication().commitLayout(Viewport));
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{1, 2}));
    const auto revision = local->statistics().paintRevision;
    const auto caret = local->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret);
    EXPECT_FLOAT_EQ(caret->x, 8.0F);

    clock.time += 50ms;
    probe->failSecondRasterOf = "iiWiii";
    const auto failed = local->publication().commitLayout(Viewport);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(local->statistics().paintRevision, revision);
    EXPECT_EQ(local->publication().committedTextInputCaretRect(), caret);
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{1, 2}));

    probe->failSecondRasterOf.reset();
    assertOk(local->publication().commitLayout(Viewport));
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{1, 3}));
    EXPECT_FLOAT_EQ(local->publication().committedTextInputCaretRect().value().x, 12.0F);
    EXPECT_FLOAT_EQ(local->publication().committedPaint().entries().back().glyphRunOrigin.x, -20.0F);
}

TEST_F(UITextEditTest, MultilineDragScrollsWithAStationaryPointerAndKeepsTheAnchor)
{
    using namespace std::chrono_literals;
    TextEditDragClock clock;
    assertOk(context->motion().setMotionClock(&clock));
    const auto edit = updater.createElement(root.rootNodeId(), multilineDragDescriptor());
    ASSERT_TRUE(edit.has_value());
    assertOk(updater.setLayoutStyle(*edit, fixedSize(40.0F, 30.0F)));
    publishLayout();

    const auto pointer = [&](UI::UIRoutedPointerEventKind kind, u64 sequence, float y) {
        const auto result = context->input().routePointerInput(makePrimaryPointerInput(window, kind, sequence, 1.0F, y));
        ASSERT_TRUE(result) << (result ? "" : result.error().message);
        if (kind == UI::UIRoutedPointerEventKind::Move)
        {
            EXPECT_TRUE(result->claimedPointerButtons.test(static_cast<usize>(Platform::PointerButton::Primary)));
        }
        else
        {
            EXPECT_TRUE(result->consumed);
        }
    };
    const auto expectSelection = [&](u32 caret) {
        EXPECT_EQ(updater.textSelection(*edit).value(), (UI::UITextSelection{2, caret}));
    };
    const auto tick = [&](std::chrono::milliseconds elapsed) {
        clock.time += elapsed;
        publishLayout();
    };

    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 1, 17.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 2, 100.0F);
    tick(49ms);
    expectSelection(2);
    tick(1ms);
    expectSelection(4);
    tick(50ms);
    expectSelection(6);
    tick(50ms);
    expectSelection(8);
    const auto bottomRevision = context->statistics().paintRevision;
    tick(50ms);
    expectSelection(8);
    EXPECT_EQ(context->statistics().paintRevision, bottomRevision);

    pointer(UI::UIRoutedPointerEventKind::Move, 3, -20.0F);
    expectSelection(6);
    tick(49ms);
    expectSelection(6);
    tick(1ms);
    expectSelection(4);
    tick(50ms);
    expectSelection(2);
    tick(50ms);
    expectSelection(0);
    const auto topRevision = context->statistics().paintRevision;
    tick(50ms);
    EXPECT_EQ(context->statistics().paintRevision, topRevision);

    pointer(UI::UIRoutedPointerEventKind::Move, 4, 100.0F);
    tick(50ms);
    expectSelection(4);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 5, 100.0F);
    tick(50ms);
    expectSelection(4);
    const auto releaseRevision = context->statistics().paintRevision;
    tick(50ms);
    EXPECT_EQ(context->statistics().paintRevision, releaseRevision);
    assertOk(context->motion().setMotionClock(nullptr));
}

TEST_F(UITextEditTest, FailedDragScrollPaintKeepsPublishedCaretAndCanRetryImmediately)
{
    using namespace std::chrono_literals;
    TextEditDragClock clock;
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* probe = rasterizer.get();
    auto local = UI::UIContext::Create(window,
        {.nodeCapacity = 4, .rootCapacity = 1, .applyDefaultProductChrome = false},
        std::move(rasterizer)).value();
    assertOk(local->motion().setMotionClock(&clock));
    auto localRoot = createRoot(*local);
    auto tree = createUpdater(*local, localRoot);
    const auto edit = tree.createElement(localRoot.rootNodeId(), multilineDragDescriptor()).value();
    assertOk(tree.setLayoutStyle(edit, fixedSize(40.0F, 30.0F)));
    const auto label = tree.createElement(localRoot.rootNodeId(), UI::makeLabelElement("i")).value();
    assertOk(tree.setBoxPaint(label, UI::makeSolidBox(UI::rgb(0x102030))));
    assertOk(tree.setLayoutStyle(label, fixedSize(40.0F, 15.0F)));
    constexpr UI::UILogicalSize Viewport{120.0F, 60.0F};
    assertOk(local->publication().commitLayout(Viewport));
    const auto down = local->input().routePointerInput(makePrimaryPointerDown(window, 1, 1.0F, 2.0F));
    ASSERT_TRUE(down && down->consumed);
    const auto move = local->input().routePointerInput(makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 2, 1.0F, 50.0F));
    ASSERT_TRUE(move && move->claimedPointerButtons.test(static_cast<usize>(Platform::PointerButton::Primary)));
    const auto composition = local->text().routeTextComposition(
        window, Platform::PlatformFrameId{3}, 3, "Z", 1, Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition && local->text().imeCompositionActive());
    assertOk(local->publication().commitLayout(Viewport));
    const auto revision = local->statistics().paintRevision;
    const auto caret = local->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret.has_value());
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{0, 2}));

    clock.time += 50ms;
    probe->failSecondRasterOf = "i";
    const auto failed = local->publication().commitLayout(Viewport);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(local->statistics().paintRevision, revision);
    EXPECT_EQ(local->publication().committedTextInputCaretRect(), caret);
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{0, 2}));
    EXPECT_TRUE(local->text().imeCompositionActive());
    EXPECT_EQ(local->text().imePreeditUtf8(), "Z");

    probe->failSecondRasterOf.reset();
    assertOk(local->publication().commitLayout(Viewport));
    EXPECT_EQ(tree.textSelection(edit).value(), (UI::UITextSelection{0, 4}));
    EXPECT_FALSE(local->text().imeCompositionActive());
    EXPECT_GT(local->statistics().paintRevision, revision);
}

TEST_F(UITextEditTest, MultilineCaretFollowsNavigationAndTypingButAllowsWheelBrowsing)
{
    auto descriptor = UI::makeTextEditElement("A中CD\nEF");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumVisualLines = 6, .wheelStep = 15.0F,
    };
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit.has_value());
    assertOk(updater.setLayoutStyle(*edit, fixedSize(12.0F, 15.0F)));
    focusWithTab(*edit);
    const auto expectCaret = [&](float x) {
        publishLayout();
        const auto caret = context->publication().committedTextInputCaretRect();
        ASSERT_TRUE(caret.has_value());
        EXPECT_FLOAT_EQ(caret->x, x);
        EXPECT_FLOAT_EQ(caret->y, 0.0F);
    };
    const auto move = [&](u64 sequence, UI::UITextEditCommand command, bool extend = false) {
        const auto result = context->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{sequence}, sequence, command, extend);
        ASSERT_TRUE(result && result->applied);
    };
    // Same scalar boundary, opposite sides of the soft wrap.
    move(1, UI::UITextEditCommand::MoveEnd);
    expectCaret(10.0F);
    move(2, UI::UITextEditCommand::MoveRight);
    expectCaret(0.0F);
    move(3, UI::UITextEditCommand::MoveDown, true);
    expectCaret(0.0F);
    move(4, UI::UITextEditCommand::MoveUp, true);
    expectCaret(0.0F);

    auto wheel = makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 5, 1.0F, 2.0F);
    wheel.delta.y = 1.0F;
    const auto scrolled = context->input().routePointerInput(wheel);
    ASSERT_TRUE(scrolled && scrolled->consumed);
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());
    assertOk(updater.setBoxPaint(*edit, UI::makeSolidBox(UI::rgb(0x102030))));
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());

    const auto typed = context->text().routeTextInput(window, Platform::PlatformFrameId{6}, 6, "Q\nZ");
    ASSERT_TRUE(typed && typed->applied);
    expectCaret(5.0F);
    const auto clicked = context->input().routePointerInput(makePrimaryPointerDown(window, 7, 1.0F, 2.0F));
    ASSERT_TRUE(clicked && clicked->consumed);
    const auto selection = updater.textSelection(*edit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{4, 4})); // Before Z in A中Q\nZCD\nEF.
}

TEST_F(UITextEditTest, MultilineCaretFitsAtFullWidthWrapAndCompositionBoundaries)
{
    auto descriptor = UI::makeTextEditElement("A中B");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 4,
    };
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit);
    assertOk(updater.setLayoutStyle(*edit, fixedSize(10.0F, 45.0F)));
    focusWithTab(*edit);
    const auto expectCaret = [&](float x, float y) {
        publishLayout();
        const auto entries = context->publication().committedPaint().entries();
        ASSERT_FALSE(entries.empty());
        const auto& painted = entries.back();
        EXPECT_EQ(painted.node, *edit);
        EXPECT_EQ(painted.kind, UI::UICommittedPaintKind::SolidQuad);
        EXPECT_EQ(painted.worldRect, (UI::UILogicalRect{x, y, 2.0F, 15.0F}));
        EXPECT_LE(painted.worldRect.right(), painted.effectiveClip.right());
        const auto caret = context->publication().committedTextInputCaretRect();
        ASSERT_TRUE(caret);
        EXPECT_EQ(*caret, painted.worldRect);
    };
    const auto end = context->text().routeTextEditCommand(
        window, Platform::PlatformFrameId{1}, 1, UI::UITextEditCommand::MoveEnd, false);
    ASSERT_TRUE(end && end->applied);
    expectCaret(8.0F, 0.0F);
    EXPECT_EQ(updater.textSelection(*edit).value(), (UI::UITextSelection{2, 2}));
    const auto right = context->text().routeTextEditCommand(
        window, Platform::PlatformFrameId{2}, 2, UI::UITextEditCommand::MoveRight, false);
    ASSERT_TRUE(right && right->applied);
    expectCaret(0.0F, 15.0F);
    EXPECT_EQ(updater.textSelection(*edit).value(), (UI::UITextSelection{2, 2}));

    assertOk(updater.setTextSelection(*edit, {3, 3}));
    const auto started = context->text().routeTextComposition(
        window, Platform::PlatformFrameId{3}, 3, "文", 1, Platform::TextCompositionStage::Started);
    ASSERT_TRUE(started && started->applied);
    expectCaret(8.0F, 15.0F);
    assertOk(updater.setLayoutStyle(*edit, fixedSize(10.75F, 45.0F)));
    expectCaret(8.75F, 15.0F);
    EXPECT_EQ(updater.text(*edit).value(), "A中B");
}

TEST_F(UITextEditTest, MultilineNoWrapKeepsFullRowsStillAndRevealsOverflowInNarrowBoxes)
{
    auto descriptor = UI::makeTextEditElement("AB\nC");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 2};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit);
    assertOk(updater.setLayoutStyle(*edit, fixedSize(10.0F, 30.0F)));
    focusWithTab(*edit);
    assertOk(updater.setTextSelection(*edit, {0, 2}));
    publishLayout();
    const auto caret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret);
    EXPECT_FLOAT_EQ(caret->right(), 10.0F);
    const auto paints = context->publication().committedPaint().entries();
    ASSERT_FALSE(paints.empty());
    EXPECT_EQ(paints.front().worldRect, (UI::UILogicalRect{0.0F, 0.0F, 10.0F, 15.0F}));

    assertOk(updater.setLayoutStyle(*edit, fixedSize(1.0F, 30.0F)));
    publishLayout();
    const auto end = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(end);
    EXPECT_EQ(*end, (UI::UILogicalRect{0.0F, 0.0F, 1.0F, 15.0F}));
    EXPECT_FLOAT_EQ(context->publication().committedPaint().entries().front().worldRect.x, -9.0F);
    assertOk(updater.setTextSelection(*edit, {0, 0}));
    publishLayout();
    EXPECT_FLOAT_EQ(context->publication().committedPaint().entries().front().worldRect.x, 0.0F);
    const auto narrow = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(narrow);
    EXPECT_EQ(*narrow, (UI::UILogicalRect{0.0F, 0.0F, 1.0F, 15.0F}));
}

TEST_F(UITextEditTest, MultilineNoWrapScrollsEveryRowAndUsesPublishedOffsetForDragSelection)
{
    auto descriptor = UI::makeTextEditElement("A中CDE\nFGHIJ\nKLMNO");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 3};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(15.0F, 45.0F)));
    focusWithTab(edit);
    assertOk(updater.setTextSelection(edit, {0, 11}));
    publishLayout();
    const auto entries = context->publication().committedPaint().entries();
    ASSERT_EQ(entries.size(), 18U); // 15 glyphs, two selection spans, one caret.
    for (const auto& entry : entries) { EXPECT_FLOAT_EQ(entry.glyphRunOrigin.x, -10.0F); }
    EXPECT_EQ(entries.front().worldRect, (UI::UILogicalRect{-10, 0, 25, 15}));
    EXPECT_FLOAT_EQ(entries[1].worldRect.x, -10.0F);
    EXPECT_FLOAT_EQ(entries[12].worldRect.x, -10.0F);
    EXPECT_EQ(entries.back().worldRect, (UI::UILogicalRect{13, 15, 2, 15}));
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), entries.back().worldRect);

    const auto down = context->input().routePointerInput(makePrimaryPointerDown(window, 1, 1.0F, 2.0F));
    ASSERT_TRUE(down && down->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{2, 2}));
    publishLayout();
    const auto move = context->input().routePointerInput(
        makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Move, 2, 6.0F, 32.0F));
    ASSERT_TRUE(move);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{2, 15}));
    const auto up = context->input().routePointerInput(
        makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 3, 11.0F, 32.0F));
    ASSERT_TRUE(up && up->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{2, 16}));
    assertOk(updater.setLayoutStyle(edit, fixedSize(30.0F, 45.0F)));
    publishLayout();
    EXPECT_FLOAT_EQ(context->publication().committedPaint().entries().front().glyphRunOrigin.x, 0.0F);
}

TEST_F(UITextEditTest, MultilineNoWrapRestoresHorizontalViewportOnImeCancelAndKeepsItWhileBrowsing)
{
    auto descriptor = UI::makeTextEditElement("ABCDE\nFGHIJ\nKLMNO");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {.enabled = true, .maximumVisualLines = 3, .wheelStep = 30.0F};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(15.0F, 15.0F)));
    focusWithTab(edit);
    const auto expectOrigin = [&](float x) {
        publishLayout();
        const auto entries = context->publication().committedPaint().entries();
        ASSERT_FALSE(entries.empty());
        for (const auto& entry : entries) { EXPECT_FLOAT_EQ(entry.glyphRunOrigin.x, x); }
    };
    assertOk(updater.setTextSelection(edit, {4, 4}));
    expectOrigin(-5.0F);
    assertOk(updater.setTextSelection(edit, {2, 2}));
    expectOrigin(-5.0F);
    const auto before = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(before);
    const auto started = context->text().routeTextComposition(
        window, Platform::PlatformFrameId{1}, 1, "中文输入", 4, Platform::TextCompositionStage::Started);
    ASSERT_TRUE(started && started->applied);
    expectOrigin(-15.0F);
    ASSERT_TRUE(context->publication().committedTextInputCaretRect());
    const auto cancelled = context->text().routeTextComposition(
        window, Platform::PlatformFrameId{2}, 2, "", 0, Platform::TextCompositionStage::Cancelled);
    ASSERT_TRUE(cancelled && cancelled->applied);
    expectOrigin(-5.0F);
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), before);

    auto wheel = makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 3, 1.0F, 2.0F);
    wheel.delta.y = -1.0F;
    const auto scrolled = context->input().routePointerInput(wheel);
    ASSERT_TRUE(scrolled && scrolled->consumed);
    expectOrigin(-5.0F);
    EXPECT_FALSE(context->publication().committedTextInputCaretRect());
    const auto down = context->input().routePointerInput(makePrimaryPointerDown(window, 4, 1.0F, 2.0F));
    ASSERT_TRUE(down && down->consumed);
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{13, 13}));
    assertOk(context->input().clearFocus());
    expectOrigin(0.0F);
}

TEST_F(UITextEditTest, MultilineCaretIncludesContentAlignmentWhenRevealingTheLastRow)
{
    auto descriptor = UI::makeTextEditElement("A中CDZ");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::End};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 4,
    };
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit.has_value());
    assertOk(updater.setLayoutStyle(*edit, fixedSize(12.0F, 45.0F)));
    focusWithTab(*edit);
    assertOk(updater.setTextSelection(*edit, {5, 5}));
    publishLayout();
    const auto last = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(last.has_value());
    EXPECT_FLOAT_EQ(last->y, 30.0F);
    const auto clicked = context->input().routePointerInput(makePrimaryPointerDown(window, 1, 1.0F, 17.0F));
    ASSERT_TRUE(clicked && clicked->consumed);
    const auto selection = updater.textSelection(*edit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection, (UI::UITextSelection{2, 2}));
    assertOk(updater.setLayoutStyle(*edit, fixedSize(12.0F, 9.0F)));
    publishLayout();
    const auto shortBox = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(shortBox.has_value());
    EXPECT_FLOAT_EQ(shortBox->y, 0.0F);
}

TEST_F(UITextEditTest, MultilinePreeditRevealsWrappedCaretAndRestoresCommittedRowOnCancel)
{
    auto descriptor = UI::makeTextEditElement("A");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textEditMultiline = {
        .enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap, .maximumVisualLines = 4,
    };
    const auto edit = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(edit.has_value());
    assertOk(updater.setLayoutStyle(*edit, fixedSize(12.0F, 15.0F)));
    assertOk(updater.setTextSelection(*edit, {1, 1}));
    focusWithTab(*edit);
    const auto started = context->text().routeTextComposition(
        window, Platform::PlatformFrameId{1}, 1, "zhong", 4, Platform::TextCompositionStage::Started);
    ASSERT_TRUE(started && started->applied);
    publishLayout();
    const auto composing = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(composing.has_value());
    EXPECT_FLOAT_EQ(composing->x, 5.0F);
    EXPECT_FLOAT_EQ(composing->y, 0.0F);
    const auto cancelled = context->text().routeTextComposition(
        window, Platform::PlatformFrameId{2}, 2, "", 0, Platform::TextCompositionStage::Cancelled);
    ASSERT_TRUE(cancelled && cancelled->applied);
    publishLayout();
    const auto restored = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(*restored, *composing);
    EXPECT_EQ(*updater.text(*edit), "A");
}

TEST_F(UITextEditTest, SoftWrapHorizontalNavigationPublishesBothBoundarySides)
{
    UI::UIElementDescriptor descriptor = UI::makeTextEditElement("ABCD");
    descriptor.contentAlignment = {
        .horizontal = UI::UIAxisAlignment::Start,
        .vertical = UI::UIAxisAlignment::Start,
    };
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 32,
        .maximumVisualLines = 4,
    };
    auto result = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const UI::UINodeId textEdit = *result;
    assertOk(updater.setLayoutStyle(textEdit, fixedSize(20.0F, 60.0F)));
    publishLayout();
    assertOk(context->input().requestFocus(textEdit));
    assertOk(updater.setTextSelection(
        textEdit, {.anchorCodepoint = 1U, .caretCodepoint = 1U}));

    const auto route = [&](u64 sequence, UI::UITextEditCommand command) {
        auto routed = context->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{sequence}, sequence, command, false);
        EXPECT_TRUE(routed.has_value()) << (routed ? "" : routed.error().message);
        if (routed)
        {
            EXPECT_TRUE(routed->consumed);
            EXPECT_TRUE(routed->applied);
        }
        return routed;
    };

    ASSERT_TRUE(route(1U, UI::UITextEditCommand::MoveRight).has_value());
    publishLayout();
    const auto upstreamCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(upstreamCaret.has_value());
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));

    ASSERT_TRUE(route(2U, UI::UITextEditCommand::MoveRight).has_value());
    publishLayout();
    const auto downstreamCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(downstreamCaret.has_value());
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));
    EXPECT_GT(downstreamCaret->y, upstreamCaret->y);

    ASSERT_TRUE(route(3U, UI::UITextEditCommand::MoveLeft).has_value());
    publishLayout();
    const auto returnedUpstreamCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(returnedUpstreamCaret.has_value());
    EXPECT_FLOAT_EQ(returnedUpstreamCaret->y, upstreamCaret->y);

    ASSERT_TRUE(route(4U, UI::UITextEditCommand::MoveLeft).has_value());
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 1U, .caretCodepoint = 1U}));
}

TEST_F(UITextEditTest, MultilineReusesVisualRowsForHitCaretAndWheelUntilResize)
{
    auto rasterizer = std::make_unique<VariableAdvanceTextRasterizer>();
    auto* probe = rasterizer.get();
    auto created = UI::UIContext::Create(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 16,
            .routePathCapacity = 8,
            .textByteCapacity = 64,
            .textEditVisualLineCapacity = 4,
            .applyDefaultProductChrome = false,
        },
        std::move(rasterizer));
    ASSERT_TRUE(created.has_value()) << created.error().message;
    auto localContext = std::move(*created);
    auto localRoot = createRoot(*localContext);
    auto edit = createUpdater(*localContext, localRoot);
    assertOk(edit.setLayoutStyle(localRoot.rootNodeId(), fixedSize(100.0F, 40.0F)));
    constexpr std::string_view Text = "abcdef";
    auto descriptor = UI::makeTextEditElement(Text);
    descriptor.layout = fixedSize(10.0F, 24.0F);
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 12.0F, .lineHeightScale = 1.5F};
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumVisualLines = 4,
        .verticalScrollEnabled = true,
        .wheelStep = 6.0F,
    };
    auto result = edit.createElement(localRoot.rootNodeId(), descriptor);
    ASSERT_TRUE(result.has_value()) << result.error().message;
    const UI::UINodeId field = *result;
    const auto commit = [&] {
        assertOk(localContext->publication().commitLayout({.width = 100.0F, .height = 40.0F}));
    };
    probe->shapeCalls = 0;
    commit();
    EXPECT_EQ(probe->shapeCalls, 1U); // Build the visual rows once for this layout.
    EXPECT_EQ(probe->longestShapedTextBytes, Text.size());
    const auto layoutRevision = localContext->publication().committedLayout().layoutRevision();

    probe->longestShapedTextBytes = 0;
    assertOk(edit.setPointerHitPolicy(field, UI::UIPointerHitPolicy::Ignore));
    commit();
    EXPECT_EQ(localContext->statistics().lastHitRebuildCount, 1U);
    EXPECT_EQ(probe->longestShapedTextBytes, 0U);
    assertOk(edit.setPointerHitPolicy(field, UI::UIPointerHitPolicy::Targetable));
    commit();
    assertOk(localContext->input().requestFocus(field));
    commit();

    // Four-unit advances fit two letters per row. Paint may shape individual
    // rows, but must not shape all six letters to calculate the breaks again.
    const auto warmed = localContext->statistics();
    for (u32 frame = 0; frame < 64; ++frame)
    {
        const u32 position = frame % 2 == 0 ? 1U : 3U;
        assertOk(edit.setTextSelection(field, {position, position}));
        commit();
        const auto caret = localContext->publication().committedTextInputCaretRect();
        ASSERT_TRUE(caret.has_value());
        // Following the second 18 px row inside a 24 px box scrolls by 12 px.
        EXPECT_FLOAT_EQ(caret->y, position == 1U ? 0.0F : 6.0F);
    }
    const auto afterMoves = localContext->statistics();
    EXPECT_EQ(afterMoves.pmrAllocationCount, warmed.pmrAllocationCount);
    EXPECT_EQ(afterMoves.pmrCurrentBytes, warmed.pmrCurrentBytes);

    auto wheel = makePrimaryPointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 1, 5.0F, 5.0F);
    wheel.delta.y = -1.0F;
    auto scrolled = localContext->input().routePointerInput(wheel);
    ASSERT_TRUE(scrolled.has_value() && scrolled->consumed);
    commit();
    const auto scrolledCaret = localContext->publication().committedTextInputCaretRect();
    ASSERT_TRUE(scrolledCaret.has_value());
    EXPECT_FLOAT_EQ(scrolledCaret->y, 0.0F);
    EXPECT_EQ(localContext->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_LE(probe->longestShapedTextBytes, 2U);

    assertOk(edit.setLayoutStyle(field, fixedSize(30.0F, 24.0F)));
    commit();
    EXPECT_EQ(probe->longestShapedTextBytes, Text.size());
    const auto resizedCaret = localContext->publication().committedTextInputCaretRect();
    ASSERT_TRUE(resizedCaret.has_value());
    EXPECT_FLOAT_EQ(resizedCaret->x, 12.0F);
    EXPECT_FLOAT_EQ(resizedCaret->y, 0.0F);
}

TEST_F(UITextEditTest, FailedPaintCommitKeepsCommittedVisualRowsLayoutAndScroll)
{
    auto localContext = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 5,
            .routePathCapacity = 8,
            .textByteCapacity = 64,
            .textEditVisualLineCapacity = 4,
        });
    ASSERT_NE(localContext, nullptr);
    auto localRoot = createRoot(*localContext);
    ASSERT_TRUE(localRoot.hasValue());
    auto localUpdater = createUpdater(*localContext, localRoot);
    assertOk(localUpdater.setLayoutStyle(
        localRoot.rootNodeId(), fixedSize(100.0F, 40.0F)));

    UI::UIElementDescriptor descriptor = UI::makeTextEditElement("ABCD");
    descriptor.contentAlignment = {
        .horizontal = UI::UIAxisAlignment::Start,
        .vertical = UI::UIAxisAlignment::Start,
    };
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::SoftWrap,
        .maximumBytes = 16,
        .maximumVisualLines = 4,
        .verticalScrollEnabled = true,
        .wheelStep = 10.0F,
    };
    auto textEditResult = localUpdater.createElement(
        localRoot.rootNodeId(), descriptor);
    ASSERT_TRUE(textEditResult.has_value())
        << (textEditResult ? "" : textEditResult.error().message);
    const UI::UINodeId textEdit = *textEditResult;
    assertOk(localUpdater.setLayoutStyle(textEdit, fixedSize(20.0F, 20.0F)));
    assertOk(localContext->publication().commitLayout({.width = 100.0F, .height = 40.0F}));
    assertOk(localContext->input().requestFocus(textEdit));
    assertOk(localContext->publication().commitLayout({.width = 100.0F, .height = 40.0F}));

    UI::UIPointerInputEvent scrollDown = makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Wheel, 1, 5.0F, 5.0F);
    scrollDown.delta.y = -1.0F;
    auto scrolled = localContext->input().routePointerInput(scrollDown);
    ASSERT_TRUE(scrolled.has_value())
        << (scrolled ? "" : scrolled.error().message);
    ASSERT_TRUE(scrolled->consumed);

    const u64 committedLayoutRevision =
        localContext->publication().committedLayout().layoutRevision();
    assertOk(localUpdater.setLayoutStyle(textEdit, fixedSize(80.0F, 20.0F)));
    assertOk(localUpdater.setBoxPaint(
        textEdit, UI::makeSolidBox(UI::rgb(0x102030))));

    const Core::Status failedCommit =
        localContext->publication().commitLayout({.width = 100.0F, .height = 40.0F});
    ASSERT_FALSE(failedCommit.has_value());
    EXPECT_EQ(failedCommit.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(
        localContext->publication().committedLayout().layoutRevision(), committedLayoutRevision);

    const UI::UICommittedLayoutEntry* committedTextEditLayout = nullptr;
    for (const UI::UICommittedLayoutEntry& entry :
         localContext->publication().committedLayout().entries())
    {
        if (entry.node == textEdit)
        {
            committedTextEditLayout = &entry;
            break;
        }
    }
    ASSERT_NE(committedTextEditLayout, nullptr);
    EXPECT_FLOAT_EQ(committedTextEditLayout->worldRect.width, 20.0F);

    UI::UIPointerInputEvent scrollUp = makePrimaryPointerInput(
        window, UI::UIRoutedPointerEventKind::Wheel, 2, 5.0F, 5.0F);
    scrollUp.delta.y = 1.0F;
    auto restoredScroll = localContext->input().routePointerInput(scrollUp);
    ASSERT_TRUE(restoredScroll.has_value())
        << (restoredScroll ? "" : restoredScroll.error().message);
    EXPECT_TRUE(restoredScroll->consumed);

    auto selectSecondCommittedRow = localContext->input().routePointerInput(
        makePrimaryPointerDown(window, 3, 1.0F, 19.5F));
    ASSERT_TRUE(selectSecondCommittedRow.has_value())
        << (selectSecondCommittedRow ? ""
                                     : selectSecondCommittedRow.error().message);
    auto selection = localUpdater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value())
        << (selection ? "" : selection.error().message);
    EXPECT_EQ(selection->anchorCodepoint, 2U);
    EXPECT_EQ(selection->caretCodepoint, 2U);
}

TEST_F(UITextEditTest, EnforcesSingleLineUtf8AndCodepointSelectionBounds)
{
    constexpr std::string_view MixedUtf8 = "A" "\xE4\xBD\xA0" "B";
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());

    assertOk(updater.setText(textEdit, MixedUtf8));
    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, MixedUtf8);

    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 2}));
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 1, .caretCodepoint = 2}));

    const Core::Status pastEnd = updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 4});
    ASSERT_FALSE(pastEnd.has_value());
    EXPECT_EQ(pastEnd.error().code, UI::UIErrorCode::InvalidText);

    for (const std::string_view invalid : {std::string_view{"A\nB"}, std::string_view{"A\rB"}}) {
        const Core::Status status = updater.setText(textEdit, invalid);
        ASSERT_FALSE(status.has_value());
        EXPECT_EQ(status.error().code, UI::UIErrorCode::InvalidText);
    }
    text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, MixedUtf8);

    assertOk(updater.setText(textEdit, "A"));
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 1, .caretCodepoint = 1}));
}

TEST_F(UITextEditTest, InvalidTextInputAndCompositionLeaveActivePreeditUnchanged)
{
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, "AB"));
    focusWithTab(textEdit);

    auto started = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{1},
        1,
        "old",
        2,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(started.has_value())
        << (started ? "" : started.error().message);

    const auto expectCompositionStateUnchanged = [&] {
        EXPECT_TRUE(context->text().imeCompositionActive());
        EXPECT_EQ(context->text().imePreeditUtf8(), "old");
        EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 2U);
    };
    const auto expectInvalidComposition = [&](u64 sequence,
                                              std::string_view preedit,
                                              Platform::TextCompositionStage stage,
                                              Core::ErrorCode expectedError) {
        auto result = context->text().routeTextComposition(
            window,
            Platform::PlatformFrameId{sequence},
            sequence,
            preedit,
            0,
            stage);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, expectedError);
        expectCompositionStateUnchanged();
    };

    expectInvalidComposition(
        2,
        "new",
        static_cast<Platform::TextCompositionStage>(255),
        UI::UIErrorCode::InvalidText);
    expectInvalidComposition(
        3,
        std::string_view{"\xC3\x28", 2},
        Platform::TextCompositionStage::Updated,
        UI::UIErrorCode::InvalidText);
    expectInvalidComposition(
        4,
        std::string_view{"A\0B", 3},
        Platform::TextCompositionStage::Updated,
        UI::UIErrorCode::InvalidText);

    const std::string oversizedPreedit(513, 'x');
    expectInvalidComposition(
        5,
        oversizedPreedit,
        Platform::TextCompositionStage::Updated,
        UI::UIErrorCode::CapacityExceeded);

    for (const auto& [sequence, invalidInput] : {
             std::pair{6ULL, std::string_view{"\xE2\x82", 2}},
             std::pair{7ULL, std::string_view{"A\0B", 3}},
         }) {
        auto input = context->text().routeTextInput(
            window,
            Platform::PlatformFrameId{sequence},
            sequence,
            invalidInput);
        ASSERT_FALSE(input.has_value());
        EXPECT_EQ(input.error().code, UI::UIErrorCode::InvalidText);
        expectCompositionStateUnchanged();
    }
}

TEST_F(UITextEditTest, CompositionByteLimitAndProgrammaticTextClampState)
{
    constexpr std::string_view InitialUtf8 = "A" "\xE4\xBD\xA0" "BC";
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, InitialUtf8));
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 4}));
    focusWithTab(textEdit);

    const std::string maximumPreedit(512, 'x');
    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{1},
        1,
        maximumPreedit,
        999,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value())
        << (composition ? "" : composition.error().message);
    EXPECT_TRUE(composition->consumed);
    EXPECT_TRUE(composition->applied);
    EXPECT_EQ(context->text().imePreeditUtf8(), maximumPreedit);
    EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 512U);

    const Core::Status invalidReplacement = updater.setText(
        textEdit,
        std::string_view{"\xED\xA0\x80", 3});
    ASSERT_FALSE(invalidReplacement.has_value());
    EXPECT_EQ(invalidReplacement.error().code, UI::UIErrorCode::InvalidText);
    EXPECT_TRUE(context->text().imeCompositionActive());
    EXPECT_EQ(context->text().imePreeditUtf8(), maximumPreedit);

    assertOk(updater.setText(textEdit, "X"));
    EXPECT_FALSE(context->text().imeCompositionActive());
    EXPECT_TRUE(context->text().imePreeditUtf8().empty());
    EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 0U);
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value())
        << (selection ? "" : selection.error().message);
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 1, .caretCodepoint = 1}));

    composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{2},
        2,
        "again",
        5,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value())
        << (composition ? "" : composition.error().message);
    ASSERT_TRUE(context->text().imeCompositionActive());

    assertOk(updater.setText(textEdit, "X"));
    EXPECT_FALSE(context->text().imeCompositionActive());
    EXPECT_TRUE(context->text().imePreeditUtf8().empty());
    EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 0U);
}

TEST_F(UITextEditTest, TextInputAndImeCommitReplaceUnicodeSelection)
{
    constexpr std::string_view InitialUtf8 = "A" "\xE4\xBD\xA0" "B";
    constexpr std::string_view ReplacedUtf8 = "A" "\xE5\xA5\xBD" "B";
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, InitialUtf8));
    focusWithTab(textEdit);
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 2}));

    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{1},
        1,
        "ni",
        1,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value()) << (composition ? "" : composition.error().message);
    EXPECT_TRUE(composition->consumed);
    EXPECT_TRUE(composition->applied);
    EXPECT_TRUE(context->text().imeCompositionActive());
    EXPECT_EQ(context->text().imePreeditUtf8(), "ni");
    EXPECT_EQ(context->text().imePreeditCursorCodepoint(), 1U);

    auto beforeCommit = updater.text(textEdit);
    ASSERT_TRUE(beforeCommit.has_value());
    EXPECT_EQ(*beforeCommit, InitialUtf8);

    auto commit = context->text().routeTextInput(
        window,
        Platform::PlatformFrameId{2},
        2,
        "\xE5\xA5\xBD");
    ASSERT_TRUE(commit.has_value()) << (commit ? "" : commit.error().message);
    EXPECT_TRUE(commit->consumed);
    EXPECT_TRUE(commit->applied);
    EXPECT_FALSE(context->text().imeCompositionActive());

    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, ReplacedUtf8);
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 2, .caretCodepoint = 2}));

    auto lineBreak = context->text().routeTextInput(
        window,
        Platform::PlatformFrameId{3},
        3,
        "\n");
    ASSERT_TRUE(lineBreak.has_value());
    EXPECT_TRUE(lineBreak->consumed);
    EXPECT_FALSE(lineBreak->applied);
    text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, ReplacedUtf8);
}

TEST_F(UITextEditTest, SameTextReplacementCollapsesSelectionAndRepublishesPaint)
{
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, "ABA"));
    focusWithTab(textEdit);
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 2}));
    publishLayout();

    const UI::UICommittedPaintView selectedPaint = context->publication().committedPaint();
    const u64 selectedPaintRevision = selectedPaint.paintRevision();
    const UI::UICommittedPaintEntry* selectionHighlight = nullptr;
    const UI::UICommittedPaintEntry* selectedCaret = nullptr;
    for (const UI::UICommittedPaintEntry& entry : selectedPaint.entries()) {
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill.alpha == 190) {
            selectionHighlight = &entry;
        }
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill.red == 255
            && entry.solidFill.green == 255 && entry.solidFill.blue == 255
            && entry.worldRect.width == 2.0F) {
            selectedCaret = &entry;
        }
    }
    ASSERT_NE(selectionHighlight, nullptr);
    ASSERT_NE(selectedCaret, nullptr);
    EXPECT_FLOAT_EQ(
        selectedCaret->worldRect.x,
        selectionHighlight->worldRect.x + selectionHighlight->worldRect.width);
    const float expectedCaretX = selectedCaret->worldRect.x;

    auto replacement = context->text().routeTextInput(
        window,
        Platform::PlatformFrameId{1},
        1,
        "B");
    ASSERT_TRUE(replacement.has_value())
        << (replacement ? "" : replacement.error().message);
    EXPECT_TRUE(replacement->consumed);
    EXPECT_TRUE(replacement->applied);

    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value()) << (text ? "" : text.error().message);
    EXPECT_EQ(*text, "ABA");
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value())
        << (selection ? "" : selection.error().message);
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 2, .caretCodepoint = 2}));

    publishLayout();
    const UI::UICommittedPaintView collapsedPaint = context->publication().committedPaint();
    EXPECT_EQ(collapsedPaint.paintRevision(), selectedPaintRevision + 1U);
    const UI::UICommittedPaintEntry* collapsedCaret = nullptr;
    for (const UI::UICommittedPaintEntry& entry : collapsedPaint.entries()) {
        EXPECT_FALSE(entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill.alpha == 190);
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill.red == 255
            && entry.solidFill.green == 255 && entry.solidFill.blue == 255
            && entry.worldRect.width == 2.0F) {
            collapsedCaret = &entry;
        }
    }
    ASSERT_NE(collapsedCaret, nullptr);
    EXPECT_FLOAT_EQ(collapsedCaret->worldRect.x, expectedCaretX);
}

TEST_F(UITextEditTest, AuthoredSelectionAndReplacementStayOnGraphemeBoundaries)
{
    constexpr std::string_view Combined = "A" "\xCC\x81" "B";
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, "AB"));
    assertOk(updater.setTextSelection(
        textEdit, {.anchorCodepoint = 1U, .caretCodepoint = 1U}));

    assertOk(updater.setText(textEdit, Combined));
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value())
        << (selection ? "" : selection.error().message);
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));

    const Core::Status splitCluster = updater.setTextSelection(
        textEdit, {.anchorCodepoint = 1U, .caretCodepoint = 1U});
    ASSERT_FALSE(splitCluster.has_value());
    EXPECT_EQ(splitCluster.error().code, UI::UIErrorCode::InvalidText);
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));
}

TEST_F(UITextEditTest, CommandsNavigateAndDeleteWholeGraphemeClusters)
{
    constexpr std::string_view Initial =
        "A"
        "e\xCC\x81"
        "\xF0\x9F\x91\xA9" "\xE2\x80\x8D" "\xF0\x9F\x92\xBB"
        "B";
    constexpr std::string_view WithoutEmoji = "A" "e\xCC\x81" "B";
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, Initial));
    focusWithTab(textEdit);
    assertOk(updater.setTextSelection(
        textEdit, {.anchorCodepoint = 7U, .caretCodepoint = 7U}));

    const auto routeCommand = [&](u64 sequence, UI::UITextEditCommand command) {
        auto result = context->text().routeTextEditCommand(
            window, Platform::PlatformFrameId{sequence}, sequence, command, false);
        EXPECT_TRUE(result.has_value())
            << (result ? "" : result.error().message);
        if (result)
        {
            EXPECT_TRUE(result->consumed);
        }
        return result;
    };

    auto moveLeft = routeCommand(1U, UI::UITextEditCommand::MoveLeft);
    ASSERT_TRUE(moveLeft.has_value());
    EXPECT_TRUE(moveLeft->applied);
    auto selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 6U, .caretCodepoint = 6U}));

    auto backspace = routeCommand(2U, UI::UITextEditCommand::Backspace);
    ASSERT_TRUE(backspace.has_value());
    EXPECT_TRUE(backspace->applied);
    auto text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, WithoutEmoji);
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 3U, .caretCodepoint = 3U}));

    assertOk(updater.setTextSelection(
        textEdit, {.anchorCodepoint = 1U, .caretCodepoint = 1U}));
    auto erase = routeCommand(3U, UI::UITextEditCommand::Delete);
    ASSERT_TRUE(erase.has_value());
    EXPECT_TRUE(erase->applied);
    text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "AB");
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 1U, .caretCodepoint = 1U}));

    auto selectAll = routeCommand(4U, UI::UITextEditCommand::SelectAll);
    ASSERT_TRUE(selectAll.has_value());
    EXPECT_TRUE(selectAll->applied);
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 0U, .caretCodepoint = 2U}));

    auto replaceAll = context->text().routeTextInput(
        window, Platform::PlatformFrameId{5U}, 5U, "Z");
    ASSERT_TRUE(replaceAll.has_value());
    EXPECT_TRUE(replaceAll->consumed);
    EXPECT_TRUE(replaceAll->applied);
    text = updater.text(textEdit);
    ASSERT_TRUE(text.has_value());
    EXPECT_EQ(*text, "Z");
    selection = updater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value());
    EXPECT_EQ(*selection,
              (UI::UITextSelection{.anchorCodepoint = 1U, .caretCodepoint = 1U}));
}

TEST_F(UITextEditTest, PaintPublishesSelectionPreeditAndCaretAtTheEditPosition)
{
    constexpr UI::UITextEditPaint Paint{
        .selectionBackgroundColor = {.red = 18, .green = 102, .blue = 170, .alpha = 210},
        .caretColor = UI::rgb(0xF2C94C),
    };
    const UI::UIPremultipliedRgba8Color expectedSelection = UI::premultiply(Paint.selectionBackgroundColor);
    const UI::UIPremultipliedRgba8Color expectedCaret = UI::premultiply(Paint.caretColor);
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setTextEditPaint(textEdit, Paint));
    assertOk(updater.setText(textEdit, "ABC"));
    focusWithTab(textEdit);
    assertOk(updater.setTextSelection(
        textEdit,
        {.anchorCodepoint = 1, .caretCodepoint = 2}));
    publishLayout();

    const UI::UICommittedPaintView selectedPaint = context->publication().committedPaint();
    ASSERT_EQ(selectedPaint.size(), 5U);
    const UI::UICommittedPaintEntry* selectionPaint = nullptr;
    const UI::UICommittedPaintEntry* selectedCaret = nullptr;
    for (const UI::UICommittedPaintEntry& entry : selectedPaint.entries()) {
        EXPECT_EQ(entry.node, textEdit);
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill == expectedSelection) {
            selectionPaint = &entry;
        }
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill == expectedCaret) {
            selectedCaret = &entry;
        }
    }
    ASSERT_NE(selectionPaint, nullptr);
    EXPECT_GT(selectionPaint->worldRect.width, 2.0F);
    ASSERT_NE(selectedCaret, nullptr);
    EXPECT_FLOAT_EQ(selectedCaret->worldRect.width, 2.0F);
    EXPECT_GT(selectedCaret->worldRect.x, selectionPaint->worldRect.x);
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());
    EXPECT_EQ(*context->publication().committedTextInputCaretRect(), selectedCaret->worldRect);

    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{1},
        1,
        "XY",
        1,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value());
    publishLayout();

    const UI::UICommittedPaintView preeditPaint = context->publication().committedPaint();
    ASSERT_EQ(preeditPaint.size(), 5U);
    usize preeditGlyphCount = 0;
    float firstPreeditX = 0.0F;
    float secondPreeditX = 0.0F;
    const UI::UICommittedPaintEntry* preeditCaret = nullptr;
    for (const UI::UICommittedPaintEntry& entry : preeditPaint.entries()) {
        if (entry.kind == UI::UICommittedPaintKind::Glyph && entry.solidFill.red == 0
            && entry.solidFill.green == 180 && entry.solidFill.blue == 255) {
            if (preeditGlyphCount == 0) {
                firstPreeditX = entry.worldRect.x;
            } else if (preeditGlyphCount == 1) {
                secondPreeditX = entry.worldRect.x;
            }
            ++preeditGlyphCount;
        }
        if (entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill == expectedCaret) {
            preeditCaret = &entry;
        }
        EXPECT_FALSE(entry.kind != UI::UICommittedPaintKind::Glyph && entry.solidFill == expectedSelection);
    }
    EXPECT_EQ(preeditGlyphCount, 2U);
    EXPECT_GT(secondPreeditX, firstPreeditX);
    ASSERT_NE(preeditCaret, nullptr);
    EXPECT_FLOAT_EQ(preeditCaret->worldRect.x, secondPreeditX);
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());
    EXPECT_EQ(*context->publication().committedTextInputCaretRect(), preeditCaret->worldRect);
}

TEST_F(UITextEditTest, SingleLineImeRestoresViewportOnCancelAndKeepsPreviewPositionOnCommit)
{
    auto descriptor = UI::makeTextEditElement("ABCDE");
    descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F, .lineHeightScale = 1.5F};
    descriptor.contentAlignment = {UI::UIAxisAlignment::Start, UI::UIAxisAlignment::Start};
    const auto edit = updater.createElement(root.rootNodeId(), descriptor).value();
    assertOk(updater.setLayoutStyle(edit, fixedSize(15.0F, 15.0F)));
    focusWithTab(edit);

    const auto expectFirstGlyphX = [&](usize glyphCount, float x) {
        const auto entries = context->publication().committedPaint().entries();
        ASSERT_EQ(entries.size(), glyphCount + 1); // Text and the caret.
        EXPECT_EQ(entries.front().node, edit);
        EXPECT_FLOAT_EQ(entries.front().worldRect.x, x);
    };
    // Start with a scrolled document and a caret that still fits after moving left.
    assertOk(updater.setTextSelection(edit, {4, 4}));
    publishLayout();
    assertOk(updater.setTextSelection(edit, {2, 2}));
    publishLayout();
    expectFirstGlyphX(5, -7.0F);
    const auto originalCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(originalCaret);

    using Stage = Platform::TextCompositionStage;
    constexpr Platform::PlatformFrameId Frame{2};
    const auto compose = [&](u64 sequence, std::string_view text, u32 cursor, Stage stage) {
        const auto result = context->text().routeTextComposition(window, Frame, sequence, text, cursor, stage);
        ASSERT_TRUE(result && result->applied);
    };
    compose(1, "xyz", 3, Stage::Started);
    publishLayout();
    expectFirstGlyphX(8, -12.0F);
    EXPECT_EQ(updater.text(edit).value(), "ABCDE");

    compose(2, "", 0, Stage::Cancelled);
    publishLayout();
    expectFirstGlyphX(5, -7.0F);
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), originalCaret);
    EXPECT_EQ(updater.text(edit).value(), "ABCDE");
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{2, 2}));

    compose(3, "xyz", 3, Stage::Started);
    publishLayout();
    expectFirstGlyphX(8, -12.0F);
    const auto previewCaret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(previewCaret);
    // Windows emits Ended before the committed input in the same frame.
    compose(4, "", 0, Stage::Ended);
    const auto committed = context->text().routeTextInput(window, Frame, 5, "xyz");
    ASSERT_TRUE(committed && committed->applied);
    publishLayout();
    expectFirstGlyphX(8, -12.0F);
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), previewCaret);
    EXPECT_EQ(updater.text(edit).value(), "ABxyzCDE");
    EXPECT_EQ(updater.textSelection(edit).value(), (UI::UITextSelection{5, 5}));
}

TEST_F(UITextEditTest, EmptyFieldKeepsBackgroundCaretAndPreeditAcrossFocusChanges)
{
    const UI::UINodeId field = createTextEdit();
    ASSERT_TRUE(field.hasValue());
    constexpr auto background = UI::rgb(0x203040);
    assertOk(updater.setBoxPaint(field, UI::makeSolidBox(background)));
    assertOk(updater.setTextStyle(field, {.color = UI::rgb(0xFFFFFF, 0)}));
    publishLayout();
    ASSERT_EQ(context->publication().committedPaint().size(), 1U);
    EXPECT_FALSE(context->publication().committedTextInputCaretRect());

    assertOk(context->input().requestFocus(field));
    publishLayout();
    ASSERT_EQ(context->publication().committedPaint().size(), 2U);
    const auto caret = context->publication().committedTextInputCaretRect();
    ASSERT_TRUE(caret);
    EXPECT_EQ(context->publication().committedPaint().entries().back().worldRect, *caret);

    ASSERT_TRUE(context->text().routeTextComposition(
        window, Platform::PlatformFrameId{1}, 1, "X", 1, Platform::TextCompositionStage::Started));
    publishLayout();
    const auto entries = context->publication().committedPaint().entries();
    ASSERT_EQ(entries.size(), 3U);
    EXPECT_EQ(entries[0].solidFill, UI::premultiply(background));
    EXPECT_EQ(entries[1].kind, UI::UICommittedPaintKind::Glyph);
    EXPECT_EQ(entries[1].solidFill, UI::premultiply(UI::rgb(0x00B4FF)));
    EXPECT_GT(entries[2].worldRect.x, caret->x);
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), entries[2].worldRect);

    ASSERT_TRUE(context->text().routeTextComposition(
        window, Platform::PlatformFrameId{2}, 2, "", 0, Platform::TextCompositionStage::Cancelled));
    publishLayout();
    EXPECT_EQ(context->publication().committedPaint().size(), 2U);
    EXPECT_EQ(context->publication().committedTextInputCaretRect(), caret);

    assertOk(context->input().clearFocus());
    publishLayout();
    ASSERT_EQ(context->publication().committedPaint().size(), 1U);
    EXPECT_EQ(context->publication().committedPaint().entries().front().solidFill, UI::premultiply(background));
    EXPECT_FALSE(context->publication().committedTextInputCaretRect());
}

TEST_F(UITextEditTest, CommittedCaretClearsForFocusVisibilityCollapseAndFullClip)
{
    const UI::UINodeId textEdit = createTextEdit(80.0F, 24.0F);
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, "AB"));
    focusWithTab(textEdit);
    assertOk(updater.setTextSelection(textEdit, {.anchorCodepoint = 2, .caretCodepoint = 2}));
    publishLayout();
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());

    assertOk(context->input().clearFocus());
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());

    assertOk(context->input().requestFocus(textEdit));
    publishLayout();
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());

    UI::UILayoutStyle textEditStyle = fixedSize(80.0F, 24.0F);
    textEditStyle.visibility = UI::UIVisibility::Hidden;
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());

    textEditStyle.visibility = UI::UIVisibility::Visible;
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    publishLayout();
    assertOk(context->input().requestFocus(textEdit));
    publishLayout();
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());

    textEditStyle.visibility = UI::UIVisibility::Collapsed;
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());

    textEditStyle.visibility = UI::UIVisibility::Visible;
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    UI::UILayoutStyle rootStyle = fixedSize(100.0F, 40.0F);
    rootStyle.clipDescendants = true;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));
    publishLayout();
    assertOk(context->input().requestFocus(textEdit));
    publishLayout();
    ASSERT_TRUE(context->publication().committedTextInputCaretRect().has_value());

    textEditStyle.placement = UI::UILayoutPlacement::Overlay;
    textEditStyle.overlay.offset.x = UI::UILayoutLength::Px(200.0F);
    assertOk(updater.setLayoutStyle(textEdit, textEditStyle));
    publishLayout();
    EXPECT_FALSE(context->publication().committedTextInputCaretRect().has_value());
}

TEST_F(UITextEditTest, PointerSelectionUsesRasterizedVariableGlyphAdvances)
{
    auto localContextResult = UI::UIContext::Create(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 8,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 8,
            .routePathCapacity = 8,
            .textByteCapacity = 64,
        },
        std::make_unique<VariableAdvanceTextRasterizer>());
    ASSERT_TRUE(localContextResult.has_value())
        << (localContextResult ? "" : localContextResult.error().message);
    auto localContext = std::move(*localContextResult);
    auto localRoot = createRoot(*localContext);
    ASSERT_TRUE(localRoot.hasValue());
    auto localUpdater = createUpdater(*localContext, localRoot);
    assertOk(localUpdater.setLayoutStyle(
        localRoot.rootNodeId(),
        fixedSize(120.0F, 40.0F)));
    auto textEditResult = localUpdater.createElement(localRoot.rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEditResult.has_value())
        << (textEditResult ? "" : textEditResult.error().message);
    const UI::UINodeId textEdit = *textEditResult;
    UI::UILayoutStyle textEditStyle = fixedSize(120.0F, 32.0F);
    textEditStyle.padding.left = 12.0F;
    assertOk(localUpdater.setLayoutStyle(textEdit, textEditStyle));
    assertOk(localUpdater.setText(textEdit, "Wi"));
    assertOk(localContext->publication().commitLayout({.width = 120.0F, .height = 40.0F}));

    auto down = localContext->input().routePointerInput(
        makePrimaryPointerDown(window, 1, 30.0F, 10.0F));
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    EXPECT_TRUE(down->consumed);
    auto selection = localUpdater.textSelection(textEdit);
    ASSERT_TRUE(selection.has_value())
        << (selection ? "" : selection.error().message);
    EXPECT_EQ(selection->anchorCodepoint, 1U);
    EXPECT_EQ(selection->caretCodepoint, 1U);
}

TEST_F(UITextEditTest, RejectsUnknownCommandWithoutClearingComposition)
{
    const UI::UINodeId textEdit = createTextEdit();
    ASSERT_TRUE(textEdit.hasValue());
    assertOk(updater.setText(textEdit, "AB"));
    focusWithTab(textEdit);
    auto composition = context->text().routeTextComposition(
        window,
        Platform::PlatformFrameId{1},
        1,
        "x",
        1,
        Platform::TextCompositionStage::Started);
    ASSERT_TRUE(composition.has_value())
        << (composition ? "" : composition.error().message);
    ASSERT_TRUE(context->text().imeCompositionActive());

    auto command = context->text().routeTextEditCommand(
        window,
        Platform::PlatformFrameId{2},
        2,
        static_cast<UI::UITextEditCommand>(255),
        false);
    ASSERT_FALSE(command.has_value());
    EXPECT_EQ(command.error().code, UI::UIErrorCode::InvalidText);
    EXPECT_TRUE(context->text().imeCompositionActive());
    EXPECT_EQ(context->text().imePreeditUtf8(), "x");
}

} // namespace
} // namespace Tina::Tests
