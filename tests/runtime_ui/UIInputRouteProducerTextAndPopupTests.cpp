#include "UIInputRouteProducerTestSupport.hpp"
#include "../../src/runtime/ui/PrimaryWindowUICapabilityState.hpp"

#include <string_view>

namespace Tina::Tests {
namespace {

TEST_F(UIInputRouteProducerTest, ShortcutRecordsModifiersAndConsumesReleaseInSameFrame)
{
    auto producer = createProducer();
    ASSERT_NE(producer, nullptr);
    auto tree = createRouteTree(window, {.nodeCapacity = 8, .rootCapacity = 1,
        .paintSnapshotCapacity = 32, .routePathCapacity = 8, .routedPointerListenerCapacity = 16});
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.updater.setLayoutStyle(tree.root.rootNodeId(), fixedSize(300, 280)));
    auto field = tree.updater.buildShortcutField(tree.root.rootNodeId(), {}, fixedSize(140, 30));
    ASSERT_TRUE(field) << field.error().message;
    const auto committed = tree.context->publication().commitLayout({300, 280});
    ASSERT_TRUE(committed) << committed.error().message;
    ASSERT_TRUE(tree.updater.requestFocus(*field));
    auto frame = buildFrame(*builder, window, {
        .frameId = {10},
        .transitions = {keyDown(window, Platform::Key::LeftControl), keyDown(window, Platform::Key::S),
                        keyUp(window, Platform::Key::S), keyUp(window, Platform::Key::LeftControl)},
    });
    ASSERT_TRUE(frame) << frame.error().message;
    auto result = producer->produce(tree.context.get(), *frame, nullptr);
    ASSERT_TRUE(result) << result.error().message;
    for (usize i = 0; i < 4; ++i) EXPECT_TRUE(result->consumption.isConsumed(i));
    EXPECT_EQ(tree.updater.text(*field).value(), "Ctrl+S");
    EXPECT_TRUE(tree.updater.shortcutValue(*field)->modifiers.control);
}

TEST_F(UIInputRouteProducerTest, TextEditUsesModifiersAtEachEdgeIncludingReleaseBeforeFrameEnd)
{
    auto producer = createProducer();
    ASSERT_NE(producer, nullptr);
    auto tree = createTextEditRouteTree(window);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.updater.setText(tree.target, "Initial"));
    ASSERT_TRUE(tree.updater.requestFocus(tree.target));
    auto frame = buildFrame(*builder, window, {
        .frameId = {10},
        .transitions = {keyDown(window, Platform::Key::RightControl), keyDown(window, Platform::Key::A),
                        keyUp(window, Platform::Key::A), keyUp(window, Platform::Key::RightControl),
                        Platform::TextInputTransition{.window = window, .committedUtf8 = "New"}},
    });
    ASSERT_TRUE(frame) << frame.error().message;
    auto result = producer->produce(tree.context.get(), *frame, nullptr);
    ASSERT_TRUE(result) << result.error().message;
    for (usize i = 0; i < 5; ++i) EXPECT_TRUE(result->consumption.isConsumed(i));
    EXPECT_EQ(tree.updater.text(tree.target).value(), "New");
}

TEST_F(UIInputRouteProducerTest, FocusedTextShortcutSurvivesSameFrameReleaseWithoutActivatingGameplay)
{
    using Key = Platform::Key;
    constexpr auto phase = Runtime::Detail::PrimaryWindowUIPhase::UIUpdate;
    constexpr UI::UIShortcut save{Key::S, {.control = true}};
    constexpr UI::UIShortcut saveAs{Key::S, {.control = true, .shift = true}};
    auto tree = createTextEditRouteTree(window);
    auto producer = createProducer();
    auto mapper = createKeyMapper(Key::S);
    ASSERT_TRUE(tree.context && producer && mapper);
    ASSERT_TRUE(tree.updater.requestFocus(tree.target));
    Runtime::Detail::PrimaryWindowUICapabilityState state;

    auto frame = buildFrame(*builder, window, {
        .frameId = {10},
        .transitions = {Platform::TextInputTransition{.window = window, .committedUtf8 = "2.5"},
                        keyDown(window, Key::RightControl), keyDown(window, Key::LeftShift),
                        keyDown(window, Key::S), keyUp(window, Key::LeftShift),
                        keyUp(window, Key::S), keyUp(window, Key::RightControl)},
    });
    ASSERT_TRUE(frame) << frame.error().message;
    auto routed = producer->produce(tree.context.get(), *frame, nullptr);
    ASSERT_TRUE(routed) << routed.error().message;
    for (usize i = 0; i < 7; ++i) EXPECT_TRUE(routed->consumption.isConsumed(i));
    ASSERT_TRUE(mapper->mapFrame(*frame, routed->consumption, routed->claims, 0, 0, &lastPresentedCamera2D));
    auto actions = mapper->simulationActionsForTick(0);
    ASSERT_TRUE(actions);
    EXPECT_TRUE(actions->transitions.empty());
    EXPECT_FALSE(actions->isActive(NavigationAction));
    ASSERT_TRUE(mapper->completeSimulationTick(0));

    auto epoch = state.beginUIUpdatePhase(tree.context.get(), routed->textShortcuts);
    ASSERT_TRUE(epoch);
    auto updater = state.treeUpdater(*epoch, phase, tree.root);
    ASSERT_TRUE(updater);
    EXPECT_EQ(updater->text(tree.target), "2.5");
    EXPECT_EQ(updater->focusedTextShortcutPressed(save), false);
    EXPECT_EQ(updater->focusedTextShortcutPressed(saveAs), true);
    EXPECT_EQ(updater->focusedTextShortcutPressed(saveAs), true);
    ASSERT_TRUE(state.finishPhase(*epoch, phase));
    EXPECT_FALSE(updater->focusedTextShortcutPressed(saveAs).has_value());

    auto next = state.beginUIUpdatePhase(tree.context.get());
    ASSERT_TRUE(next);
    auto nextTree = state.treeUpdater(*next, phase, tree.root);
    ASSERT_TRUE(nextTree);
    EXPECT_EQ(nextTree->focusedTextShortcutPressed(saveAs), false);
    ASSERT_TRUE(state.finishPhase(*next, phase));
}

TEST_F(UIInputRouteProducerTest, FocusedTextShortcutExcludesEditingKeysRepeatsAltGrAndPreedit)
{
    using Key = Platform::Key;
    auto tree = createTextEditRouteTree(window);
    auto producer = createProducer();
    ASSERT_TRUE(tree.context && producer);
    ASSERT_TRUE(tree.updater.requestFocus(tree.target));
    auto frame = buildFrame(*builder, window, {
        .frameId = {10},
        .transitions = {keyDown(window, Key::S), keyUp(window, Key::S),
                        keyDown(window, Key::LeftControl), keyDown(window, Key::A), keyUp(window, Key::A),
                        keyDown(window, Key::V), keyUp(window, Key::V),
                        keyDown(window, Key::RightAlt), keyDown(window, Key::S), keyUp(window, Key::RightAlt),
                        Platform::KeyTransition{.window = window, .key = Key::S, .repeat = true},
                        keyUp(window, Key::S),
                        Platform::TextCompositionTransition{.window = window, .preeditUtf8 = "ni",
                            .cursorCodepoint = 2, .stage = Platform::TextCompositionStage::Started},
                        keyDown(window, Key::S), keyUp(window, Key::S), keyUp(window, Key::LeftControl)},
    });
    ASSERT_TRUE(frame) << frame.error().message;
    auto routed = producer->produce(tree.context.get(), *frame, nullptr);
    ASSERT_TRUE(routed) << routed.error().message;
    EXPECT_FALSE(routed->textShortcuts.source.hasValue());
    EXPECT_TRUE(tree.context->text().imeCompositionActive());
    EXPECT_EQ(tree.context->text().imePreeditUtf8(), "ni");
}

TEST_F(UIInputRouteProducerTest, FocusedTextShortcutStaysWithItsFieldAndClearsOnWindowCancel)
{
    using Key = Platform::Key;
    constexpr UI::UIShortcut save{Key::S, {.control = true}};
    auto tree = createTextEditRouteTree(window);
    auto producer = createProducer();
    ASSERT_TRUE(tree.context && producer);
    ASSERT_TRUE(tree.updater.requestFocus(tree.target));
    auto frame = buildFrame(*builder, window, {
        .frameId = {10},
        .transitions = {keyDown(window, Key::LeftControl), keyDown(window, Key::S), keyUp(window, Key::S),
                        keyDown(window, Key::P), keyUp(window, Key::P), keyUp(window, Key::LeftControl)},
    });
    ASSERT_TRUE(frame) << frame.error().message;
    auto routed = producer->produce(tree.context.get(), *frame, nullptr);
    ASSERT_TRUE(routed) << routed.error().message;
    EXPECT_TRUE(routed->textShortcuts.matches(save));
    EXPECT_TRUE(routed->textShortcuts.matches({Key::P, {.control = true}}));
    constexpr auto phase = Runtime::Detail::PrimaryWindowUIPhase::UIUpdate;
    Runtime::Detail::PrimaryWindowUICapabilityState state;
    auto epoch = state.beginUIUpdatePhase(tree.context.get(), routed->textShortcuts);
    ASSERT_TRUE(epoch);
    auto updater = state.treeUpdater(*epoch, phase, tree.root);
    ASSERT_TRUE(updater);
    EXPECT_EQ(updater->focusedTextShortcutPressed(save), true);
    ASSERT_TRUE(updater->clearFocus());
    EXPECT_EQ(updater->focusedTextShortcutPressed(save), false);
    ASSERT_TRUE(state.finishPhase(*epoch, phase));

    ASSERT_TRUE(tree.updater.requestFocus(tree.target));
    auto cancel = buildFrame(*builder, window, {
        .frameId = {11},
        .transitions = {keyDown(window, Key::LeftControl), keyDown(window, Key::S),
                        Platform::InputCancelTransition{.routedWindow = window}},
    });
    ASSERT_TRUE(cancel) << cancel.error().message;
    auto cancelled = producer->produce(tree.context.get(), *cancel, nullptr);
    ASSERT_TRUE(cancelled) << cancelled.error().message;
    EXPECT_FALSE(cancelled->textShortcuts.matches(save));
}

TEST_F(UIInputRouteProducerTest, FocusedTextEditConsumesEditingKeysAndSubmitsEnterExactlyOnce)
{
    constexpr std::string_view InitialUtf8 = "A" "\xE4\xBD\xA0" "B";
    auto producer = createProducer();
    RouteTree tree = createTextEditRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.target.hasValue());
    expectOk(tree.updater.setText(tree.target, InitialUtf8));
    expectOk(tree.context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    auto tabFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {10},
            .transitions = {keyDown(window, Platform::Key::Tab)},
            .heldKeys = {Platform::Key::Tab},
        });
    ASSERT_TRUE(tabFrame.has_value()) << (tabFrame ? "" : tabFrame.error().message);
    auto tabOutput = producer->produce(tree.context.get(), *tabFrame, nullptr);
    ASSERT_TRUE(tabOutput.has_value()) << (tabOutput ? "" : tabOutput.error().message);
    EXPECT_TRUE(tabOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.target);
    EXPECT_EQ(tree.context->text().imeFocus(), tree.target);

    auto compositionFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {11},
            .transitions = {Platform::TextCompositionTransition{
                .window = window,
                .preeditUtf8 = "ni",
                .cursorCodepoint = 1,
                .stage = Platform::TextCompositionStage::Started,
            }},
        });
    ASSERT_TRUE(compositionFrame.has_value())
        << (compositionFrame ? "" : compositionFrame.error().message);
    auto compositionOutput = producer->produce(tree.context.get(), *compositionFrame, nullptr);
    ASSERT_TRUE(compositionOutput.has_value())
        << (compositionOutput ? "" : compositionOutput.error().message);
    EXPECT_TRUE(compositionOutput->consumption.isConsumed(0));
    EXPECT_TRUE(tree.context->text().imeCompositionActive());
    EXPECT_EQ(tree.context->text().imePreeditUtf8(), "ni");

    auto selectAllFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {12},
            .transitions = {keyDown(window, Platform::Key::A)},
            .heldKeys = {Platform::Key::A, Platform::Key::LeftControl},
        });
    ASSERT_TRUE(selectAllFrame.has_value())
        << (selectAllFrame ? "" : selectAllFrame.error().message);
    auto selectAllOutput = producer->produce(tree.context.get(), *selectAllFrame, nullptr);
    ASSERT_TRUE(selectAllOutput.has_value())
        << (selectAllOutput ? "" : selectAllOutput.error().message);
    EXPECT_TRUE(selectAllOutput->consumption.isConsumed(0));
    auto selection = tree.updater.textSelection(tree.target);
    ASSERT_TRUE(selection.has_value()) << (selection ? "" : selection.error().message);
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 0, .caretCodepoint = 3}));
    EXPECT_FALSE(tree.context->text().imeCompositionActive());

    auto textFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {13},
            .transitions = {Platform::TextInputTransition{
                .window = window,
                .committedUtf8 = "Z",
            }},
        });
    ASSERT_TRUE(textFrame.has_value()) << (textFrame ? "" : textFrame.error().message);
    auto textOutput = producer->produce(tree.context.get(), *textFrame, nullptr);
    ASSERT_TRUE(textOutput.has_value()) << (textOutput ? "" : textOutput.error().message);
    EXPECT_TRUE(textOutput->consumption.isConsumed(0));
    auto text = tree.updater.text(tree.target);
    ASSERT_TRUE(text.has_value()) << (text ? "" : text.error().message);
    EXPECT_EQ(*text, "Z");

    auto backspaceFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {14},
            .transitions = {keyDown(window, Platform::Key::Backspace)},
            .heldKeys = {Platform::Key::Backspace},
        });
    ASSERT_TRUE(backspaceFrame.has_value())
        << (backspaceFrame ? "" : backspaceFrame.error().message);
    auto backspaceOutput = producer->produce(tree.context.get(), *backspaceFrame, nullptr);
    ASSERT_TRUE(backspaceOutput.has_value())
        << (backspaceOutput ? "" : backspaceOutput.error().message);
    EXPECT_TRUE(backspaceOutput->consumption.isConsumed(0));
    text = tree.updater.text(tree.target);
    ASSERT_TRUE(text.has_value());
    EXPECT_TRUE(text->empty());

    u32 submitted = 0;
    ASSERT_TRUE(tree.updater.setTextSubmitCallback(tree.target, UI::UITextSubmitCallback{
        [&submitted](const UI::UITextSubmitEvent& event) noexcept {
            ++submitted;
            EXPECT_TRUE(event.text.empty());
        }}));
    auto acceptFrame = buildFrame(
        *builder,
        window,
        {
            .frameId = {15},
            .transitions = {
                keyDown(window, Platform::Key::Enter),
                keyDown(window, Platform::Key::Space),
            },
            .heldKeys = {Platform::Key::Enter, Platform::Key::Space},
        });
    ASSERT_TRUE(acceptFrame.has_value()) << (acceptFrame ? "" : acceptFrame.error().message);
    auto acceptOutput = producer->produce(tree.context.get(), *acceptFrame, nullptr);
    ASSERT_TRUE(acceptOutput.has_value())
        << (acceptOutput ? "" : acceptOutput.error().message);
    EXPECT_TRUE(acceptOutput->consumption.isConsumed(0));
    EXPECT_TRUE(acceptOutput->consumption.isConsumed(1));
    EXPECT_EQ(submitted, 1U);
    text = tree.updater.text(tree.target);
    ASSERT_TRUE(text.has_value());
    EXPECT_TRUE(text->empty());
}

TEST_F(UIInputRouteProducerTest, FocusedSingleLineTextEditConsumesVerticalCommandsAsNoOps)
{
    auto producer = createProducer();
    RouteTree tree = createTextEditRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.target.hasValue());
    expectOk(tree.updater.setText(tree.target, "ABC"));
    expectOk(tree.updater.setTextSelection(
        tree.target, {.anchorCodepoint = 1U, .caretCodepoint = 1U}));
    expectOk(tree.context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectOk(tree.context->input().requestFocus(tree.target));

    u64 nextFrame = 16;
    for (const Platform::Key key : {Platform::Key::Up, Platform::Key::Down})
    {
        auto frame = buildFrame(
            *builder,
            window,
            {
                .frameId = {nextFrame++},
                .transitions = {keyDown(window, key), keyUp(window, key)},
            });
        ASSERT_TRUE(frame.has_value()) << (frame ? "" : frame.error().message);
        auto output = producer->produce(tree.context.get(), *frame, nullptr);
        ASSERT_TRUE(output.has_value()) << (output ? "" : output.error().message);
        EXPECT_TRUE(output->consumption.isConsumed(0));
        EXPECT_TRUE(output->consumption.isConsumed(1));
        EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.target);
        EXPECT_EQ(tree.context->text().imeFocus(), tree.target);

        const auto selection = tree.updater.textSelection(tree.target);
        ASSERT_TRUE(selection.has_value())
            << (selection ? "" : selection.error().message);
        EXPECT_EQ(
            *selection,
            (UI::UITextSelection{.anchorCodepoint = 1U, .caretCodepoint = 1U}));
    }
}

TEST_F(UIInputRouteProducerTest, FocusedMultilineTextEditRoutesVerticalCommandsBeforeSpatialFocus)
{
    constexpr std::string_view MultilineText = "AB\nX\nAB";
    auto producer = createProducer();
    RouteTree tree = createTextEditRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.target.hasValue());

    Core::Status destroyDefaultTextEdit = tree.updater.destroy(tree.target);
    ASSERT_TRUE(destroyDefaultTextEdit.has_value())
        << (destroyDefaultTextEdit ? "" : destroyDefaultTextEdit.error().message);

    UI::UIElementDescriptor descriptor = UI::makeTextEditElement();
    descriptor.textEditMultiline = {
        .enabled = true,
        .wrapMode = UI::UITextEditWrapMode::NoWrap,
        .maximumBytes = 64,
        .maximumVisualLines = 8,
    };
    auto textEdit = tree.updater.createElement(tree.panel, descriptor);
    auto adjacentButton = tree.updater.createElement(tree.panel, UI::makeButtonElement());
    ASSERT_TRUE(textEdit.has_value()) << (textEdit ? "" : textEdit.error().message);
    ASSERT_TRUE(adjacentButton.has_value())
        << (adjacentButton ? "" : adjacentButton.error().message);
    tree.target = *textEdit;

    expectOk(tree.updater.setLayoutStyle(tree.target, fixedSize(80.0F, 56.0F)));
    expectOk(tree.updater.setLayoutStyle(*adjacentButton, fixedSize(80.0F, 20.0F)));
    expectOk(tree.updater.setText(tree.target, MultilineText));
    expectOk(tree.updater.setTextSelection(
        tree.target, {.anchorCodepoint = 2U, .caretCodepoint = 2U}));
    expectOk(tree.context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectOk(tree.context->input().requestFocus(tree.target));
    ASSERT_EQ(tree.context->input().defaultActionFocus(), tree.target);
    ASSERT_EQ(tree.context->text().imeFocus(), tree.target);

    u64 nextFrame = 20;
    const auto routeKeyPair = [&](Platform::Key key) -> bool {
        auto frame = buildFrame(
            *builder,
            window,
            {
                .frameId = {nextFrame++},
                .transitions = {keyDown(window, key), keyUp(window, key)},
            });
        if (!frame)
        {
            ADD_FAILURE() << frame.error().message;
            return false;
        }
        auto output = producer->produce(tree.context.get(), *frame, nullptr);
        if (!output)
        {
            ADD_FAILURE() << output.error().message;
            return false;
        }
        if (!output->consumption.isConsumed(0) || !output->consumption.isConsumed(1))
        {
            ADD_FAILURE() << "TextEdit did not consume a vertical keyboard Down/Up pair";
            return false;
        }
        return true;
    };

    ASSERT_TRUE(routeKeyPair(Platform::Key::Down));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.target);
    EXPECT_EQ(tree.context->text().imeFocus(), tree.target);
    auto selection = tree.updater.textSelection(tree.target);
    ASSERT_TRUE(selection.has_value()) << (selection ? "" : selection.error().message);
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 4U, .caretCodepoint = 4U}));

    ASSERT_TRUE(routeKeyPair(Platform::Key::Up));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.target);
    EXPECT_EQ(tree.context->text().imeFocus(), tree.target);
    selection = tree.updater.textSelection(tree.target);
    ASSERT_TRUE(selection.has_value()) << (selection ? "" : selection.error().message);
    EXPECT_EQ(
        *selection,
        (UI::UITextSelection{.anchorCodepoint = 2U, .caretCodepoint = 2U}));
}

TEST_F(UIInputRouteProducerTest, DropdownConsumesArrowEscapeAndTabDownUpPairs)
{
    auto producer = createProducer();
    DropdownRouteTree tree = createDropdownRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_TRUE(tree.dropdown.hasValue());
    ASSERT_EQ(tree.context->input().activePopup(), tree.popup);

    auto down = buildFrame(*builder, window,
                           {
                               .frameId = {60},
                               .transitions = {keyDown(window, Platform::Key::Down)},
                               .heldKeys = {Platform::Key::Down},
                           });
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    auto downOutput = producer->produce(tree.context.get(), *down, nullptr);
    ASSERT_TRUE(downOutput.has_value()) << (downOutput ? "" : downOutput.error().message);
    EXPECT_TRUE(downOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);

    auto downRelease = buildFrame(*builder, window,
                                  {
                                      .frameId = {61},
                                      .transitions = {keyUp(window, Platform::Key::Down)},
                                  });
    ASSERT_TRUE(downRelease.has_value()) << (downRelease ? "" : downRelease.error().message);
    auto downReleaseOutput = producer->produce(tree.context.get(), *downRelease, nullptr);
    ASSERT_TRUE(downReleaseOutput.has_value())
        << (downReleaseOutput ? "" : downReleaseOutput.error().message);
    EXPECT_TRUE(downReleaseOutput->consumption.isConsumed(0));

    auto up = buildFrame(*builder, window,
                         {
                             .frameId = {62},
                             .transitions = {keyDown(window, Platform::Key::Up)},
                             .heldKeys = {Platform::Key::Up},
                         });
    ASSERT_TRUE(up.has_value()) << (up ? "" : up.error().message);
    auto upOutput = producer->produce(tree.context.get(), *up, nullptr);
    ASSERT_TRUE(upOutput.has_value()) << (upOutput ? "" : upOutput.error().message);
    EXPECT_TRUE(upOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);

    auto upRelease = buildFrame(*builder, window,
                                {
                                    .frameId = {63},
                                    .transitions = {keyUp(window, Platform::Key::Up)},
                                });
    ASSERT_TRUE(upRelease.has_value()) << (upRelease ? "" : upRelease.error().message);
    auto upReleaseOutput = producer->produce(tree.context.get(), *upRelease, nullptr);
    ASSERT_TRUE(upReleaseOutput.has_value()) << (upReleaseOutput ? "" : upReleaseOutput.error().message);
    EXPECT_TRUE(upReleaseOutput->consumption.isConsumed(0));

    auto tab = buildFrame(*builder, window,
                          {
                              .frameId = {64},
                              .transitions = {keyDown(window, Platform::Key::Tab)},
                              .heldKeys = {Platform::Key::Tab},
                          });
    ASSERT_TRUE(tab.has_value()) << (tab ? "" : tab.error().message);
    auto tabOutput = producer->produce(tree.context.get(), *tab, nullptr);
    ASSERT_TRUE(tabOutput.has_value()) << (tabOutput ? "" : tabOutput.error().message);
    EXPECT_TRUE(tabOutput->consumption.isConsumed(0));
    EXPECT_FALSE(tree.context->input().activePopup().hasValue());
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.after);

    auto tabRelease = buildFrame(*builder, window,
                                 {
                                     .frameId = {65},
                                     .transitions = {keyUp(window, Platform::Key::Tab)},
                                 });
    ASSERT_TRUE(tabRelease.has_value()) << (tabRelease ? "" : tabRelease.error().message);
    auto tabReleaseOutput = producer->produce(tree.context.get(), *tabRelease, nullptr);
    ASSERT_TRUE(tabReleaseOutput.has_value()) << (tabReleaseOutput ? "" : tabReleaseOutput.error().message);
    EXPECT_TRUE(tabReleaseOutput->consumption.isConsumed(0));

    expectOk(tree.updater.setDropdownOpen(tree.dropdown, true));
    expectOk(tree.context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    auto escape = buildFrame(*builder, window,
                             {
                                 .frameId = {66},
                                 .transitions = {keyDown(window, Platform::Key::Escape)},
                                 .heldKeys = {Platform::Key::Escape},
                             });
    ASSERT_TRUE(escape.has_value()) << (escape ? "" : escape.error().message);
    auto escapeOutput = producer->produce(tree.context.get(), *escape, nullptr);
    ASSERT_TRUE(escapeOutput.has_value()) << (escapeOutput ? "" : escapeOutput.error().message);
    EXPECT_TRUE(escapeOutput->consumption.isConsumed(0));
    EXPECT_FALSE(tree.context->input().activePopup().hasValue());

    auto escapeRelease = buildFrame(*builder, window,
                                    {
                                        .frameId = {67},
                                        .transitions = {keyUp(window, Platform::Key::Escape)},
                                    });
    ASSERT_TRUE(escapeRelease.has_value()) << (escapeRelease ? "" : escapeRelease.error().message);
    auto escapeReleaseOutput = producer->produce(tree.context.get(), *escapeRelease, nullptr);
    ASSERT_TRUE(escapeReleaseOutput.has_value())
        << (escapeReleaseOutput ? "" : escapeReleaseOutput.error().message);
    EXPECT_TRUE(escapeReleaseOutput->consumption.isConsumed(0));
}
TEST_F(UIInputRouteProducerTest, DropdownCommandsTakePriorityThenClosedStateUsesSpatialNavigation)
{
    auto producer = createProducer();
    DropdownRouteTree tree = createDropdownRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);

    auto shiftTab = buildFrame(*builder, window,
                               {
                                   .frameId = {80},
                                   .transitions = {keyDown(window, Platform::Key::Tab)},
                                   .heldKeys = {Platform::Key::Tab, Platform::Key::LeftShift},
                               });
    ASSERT_TRUE(shiftTab.has_value()) << (shiftTab ? "" : shiftTab.error().message);
    auto shiftTabOutput = producer->produce(tree.context.get(), *shiftTab, nullptr);
    ASSERT_TRUE(shiftTabOutput.has_value()) << (shiftTabOutput ? "" : shiftTabOutput.error().message);
    EXPECT_TRUE(shiftTabOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.before);
    EXPECT_FALSE(tree.context->input().activePopup().hasValue());

    // Shift is already released in this snapshot. Tab Up must still release the
    // ExitPrevious command selected by the original key-down.
    auto shiftTabRelease = buildFrame(*builder, window,
                                      {
                                          .frameId = {81},
                                          .transitions = {keyUp(window, Platform::Key::Tab)},
                                      });
    ASSERT_TRUE(shiftTabRelease.has_value())
        << (shiftTabRelease ? "" : shiftTabRelease.error().message);
    auto shiftTabReleaseOutput = producer->produce(tree.context.get(), *shiftTabRelease, nullptr);
    ASSERT_TRUE(shiftTabReleaseOutput.has_value())
        << (shiftTabReleaseOutput ? "" : shiftTabReleaseOutput.error().message);
    EXPECT_TRUE(shiftTabReleaseOutput->consumption.isConsumed(0));

    expectOk(tree.updater.setDropdownOpen(tree.dropdown, true));
    expectOk(tree.context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    Platform::GamepadSnapshot dpadHeld{
        .gamepad = gamepad,
        .revision = 82,
    };
    dpadHeld.heldButtons.set(static_cast<usize>(Platform::GamepadButton::DpadDown));
    auto dpadDown = buildFrame(
        *builder, window,
        {
            .frameId = {82},
            .transitions =
                {Platform::GamepadButtonTransition{
                    .routedWindow = window,
                    .gamepad = gamepad,
                    .button = Platform::GamepadButton::DpadDown,
                    .state = Platform::DigitalTransition::Down,
                }},
            .gamepadSnapshots = {dpadHeld},
        });
    ASSERT_TRUE(dpadDown.has_value()) << (dpadDown ? "" : dpadDown.error().message);
    auto dpadDownOutput = producer->produce(tree.context.get(), *dpadDown, nullptr);
    ASSERT_TRUE(dpadDownOutput.has_value()) << (dpadDownOutput ? "" : dpadDownOutput.error().message);
    EXPECT_TRUE(dpadDownOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);

    auto dpadRelease = buildFrame(
        *builder, window,
        {
            .frameId = {83},
            .transitions =
                {Platform::GamepadButtonTransition{
                    .routedWindow = window,
                    .gamepad = gamepad,
                    .button = Platform::GamepadButton::DpadDown,
                    .state = Platform::DigitalTransition::Up,
                }},
            .gamepadSnapshots = {Platform::GamepadSnapshot{.gamepad = gamepad, .revision = 83}},
        });
    ASSERT_TRUE(dpadRelease.has_value()) << (dpadRelease ? "" : dpadRelease.error().message);
    auto dpadReleaseOutput = producer->produce(tree.context.get(), *dpadRelease, nullptr);
    ASSERT_TRUE(dpadReleaseOutput.has_value())
        << (dpadReleaseOutput ? "" : dpadReleaseOutput.error().message);
    EXPECT_TRUE(dpadReleaseOutput->consumption.isConsumed(0));

    Platform::GamepadSnapshot eastHeld{
        .gamepad = gamepad,
        .revision = 84,
    };
    eastHeld.heldButtons.set(static_cast<usize>(Platform::GamepadButton::East));
    auto cancel = buildFrame(
        *builder, window,
        {
            .frameId = {84},
            .transitions =
                {Platform::GamepadButtonTransition{
                    .routedWindow = window,
                    .gamepad = gamepad,
                    .button = Platform::GamepadButton::East,
                    .state = Platform::DigitalTransition::Down,
                }},
            .gamepadSnapshots = {eastHeld},
        });
    ASSERT_TRUE(cancel.has_value()) << (cancel ? "" : cancel.error().message);
    auto cancelOutput = producer->produce(tree.context.get(), *cancel, nullptr);
    ASSERT_TRUE(cancelOutput.has_value()) << (cancelOutput ? "" : cancelOutput.error().message);
    EXPECT_TRUE(cancelOutput->consumption.isConsumed(0));
    EXPECT_FALSE(tree.context->input().activePopup().hasValue());

    auto cancelRelease = buildFrame(
        *builder, window,
        {
            .frameId = {85},
            .transitions =
                {Platform::GamepadButtonTransition{
                    .routedWindow = window,
                    .gamepad = gamepad,
                    .button = Platform::GamepadButton::East,
                    .state = Platform::DigitalTransition::Up,
                }},
            .gamepadSnapshots = {Platform::GamepadSnapshot{.gamepad = gamepad, .revision = 85}},
        });
    ASSERT_TRUE(cancelRelease.has_value()) << (cancelRelease ? "" : cancelRelease.error().message);
    auto cancelReleaseOutput = producer->produce(tree.context.get(), *cancelRelease, nullptr);
    ASSERT_TRUE(cancelReleaseOutput.has_value())
        << (cancelReleaseOutput ? "" : cancelReleaseOutput.error().message);
    EXPECT_TRUE(cancelReleaseOutput->consumption.isConsumed(0));

    auto closedArrow = buildFrame(*builder, window,
                                  {
                                      .frameId = {86},
                                      .transitions = {keyDown(window, Platform::Key::Down)},
                                      .heldKeys = {Platform::Key::Down},
                                  });
    ASSERT_TRUE(closedArrow.has_value()) << (closedArrow ? "" : closedArrow.error().message);
    auto closedArrowOutput = producer->produce(tree.context.get(), *closedArrow, nullptr);
    ASSERT_TRUE(closedArrowOutput.has_value())
        << (closedArrowOutput ? "" : closedArrowOutput.error().message);
    EXPECT_TRUE(closedArrowOutput->consumption.isConsumed(0));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.dropdown);
}

TEST_F(UIInputRouteProducerTest, MenuConsumesKeyboardNavigationAndDismissalDownUpPairs)
{
    auto producer = createProducer();
    MenuRouteTree tree = createMenuRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);
    ASSERT_EQ(tree.context->input().activeMenu(), tree.menu);
    ASSERT_EQ(tree.context->input().defaultActionFocus(), tree.anchor);

    Platform::PlatformFrameId frameId{100};
    const auto routeKeyPair = [&](Platform::Key key) {
        auto down = buildFrame(*builder, window,
                               {
                                   .frameId = frameId,
                                   .transitions = {keyDown(window, key)},
                                   .heldKeys = {key},
                               });
        ++frameId.value;
        EXPECT_TRUE(down.has_value()) << (down ? "" : down.error().message);
        if (!down)
        {
            return false;
        }
        auto downOutput = producer->produce(tree.context.get(), *down, nullptr);
        EXPECT_TRUE(downOutput.has_value())
            << (downOutput ? "" : downOutput.error().message);
        if (!downOutput)
        {
            return false;
        }
        EXPECT_TRUE(downOutput->consumption.isConsumed(0));

        auto up = buildFrame(*builder, window,
                             {
                                 .frameId = frameId,
                                 .transitions = {keyUp(window, key)},
                             });
        ++frameId.value;
        EXPECT_TRUE(up.has_value()) << (up ? "" : up.error().message);
        if (!up)
        {
            return false;
        }
        auto upOutput = producer->produce(tree.context.get(), *up, nullptr);
        EXPECT_TRUE(upOutput.has_value()) << (upOutput ? "" : upOutput.error().message);
        if (!upOutput)
        {
            return false;
        }
        EXPECT_TRUE(upOutput->consumption.isConsumed(0));
        return true;
    };

    ASSERT_TRUE(routeKeyPair(Platform::Key::Down));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);
    ASSERT_TRUE(routeKeyPair(Platform::Key::End));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.secondItem);
    ASSERT_TRUE(routeKeyPair(Platform::Key::Home));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);
    ASSERT_TRUE(routeKeyPair(Platform::Key::Up));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.secondItem);
    ASSERT_TRUE(routeKeyPair(Platform::Key::Escape));
    EXPECT_FALSE(tree.context->input().activeMenu().hasValue());
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.anchor);
}

TEST_F(UIInputRouteProducerTest, MenuConsumesGamepadDpadAndEastBeforeUnderlyingNavigation)
{
    auto producer = createProducer();
    MenuRouteTree tree = createMenuRouteTree(window);
    ASSERT_NE(producer, nullptr);
    ASSERT_NE(tree.context, nullptr);

    Platform::PlatformFrameId frameId{120};
    u64 revision = 120;
    const auto routeGamepadPair = [&](Platform::GamepadButton button) {
        Platform::GamepadSnapshot held{.gamepad = gamepad, .revision = revision++};
        held.heldButtons.set(static_cast<usize>(button));
        auto down = buildFrame(
            *builder, window,
            {
                .frameId = frameId,
                .transitions = {gamepadButton(
                    window, gamepad, button, Platform::DigitalTransition::Down)},
                .gamepadSnapshots = {held},
            });
        ++frameId.value;
        EXPECT_TRUE(down.has_value()) << (down ? "" : down.error().message);
        if (!down)
        {
            return false;
        }
        auto downOutput = producer->produce(tree.context.get(), *down, nullptr);
        EXPECT_TRUE(downOutput.has_value())
            << (downOutput ? "" : downOutput.error().message);
        if (!downOutput)
        {
            return false;
        }
        EXPECT_TRUE(downOutput->consumption.isConsumed(0));

        auto up = buildFrame(
            *builder, window,
            {
                .frameId = frameId,
                .transitions = {gamepadButton(
                    window, gamepad, button, Platform::DigitalTransition::Up)},
                .gamepadSnapshots = {
                    Platform::GamepadSnapshot{.gamepad = gamepad, .revision = revision++}},
            });
        ++frameId.value;
        EXPECT_TRUE(up.has_value()) << (up ? "" : up.error().message);
        if (!up)
        {
            return false;
        }
        auto upOutput = producer->produce(tree.context.get(), *up, nullptr);
        EXPECT_TRUE(upOutput.has_value()) << (upOutput ? "" : upOutput.error().message);
        if (!upOutput)
        {
            return false;
        }
        EXPECT_TRUE(upOutput->consumption.isConsumed(0));
        return true;
    };

    ASSERT_TRUE(routeGamepadPair(Platform::GamepadButton::DpadDown));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.firstItem);
    ASSERT_TRUE(routeGamepadPair(Platform::GamepadButton::DpadUp));
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.secondItem);
    ASSERT_TRUE(routeGamepadPair(Platform::GamepadButton::East));
    EXPECT_FALSE(tree.context->input().activeMenu().hasValue());
    EXPECT_EQ(tree.context->input().defaultActionFocus(), tree.anchor);
}

} // namespace
} // namespace Tina::Tests
