#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIContext.hpp>
#include <tina/ui/UIPublicationPipeline.hpp>
#include <tina/ui/UIStyleController.hpp>
#include <tina/ui/UITheme.hpp>

#include <array>
#include <limits>
#include <memory>
#include <thread>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

[[nodiscard]] Platform::WindowId makeTestWindow()
{
    static auto windows = [] {
        auto pool = WindowPool::Create(32);
        EXPECT_TRUE(pool.has_value());
        return std::make_unique<WindowPool>(std::move(*pool));
    }();
    auto id = windows->tryEmplace(1);
    EXPECT_TRUE(id.has_value());
    return id ? *id : Platform::WindowId{};
}

// Product default: applyDefaultProductChrome remains true.
[[nodiscard]] std::unique_ptr<UI::UIContext> createProductContext(Platform::WindowId window)
{
    auto contextResult = UI::UIContext::Create(window);
    EXPECT_TRUE(contextResult.has_value())
        << (contextResult ? "" : contextResult.error().message);
    return contextResult ? std::move(*contextResult) : nullptr;
}

TEST(UIThemeTest, DefaultTokensAreDistinctSurfacesAndTextTiers)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    EXPECT_NE(theme.colors.background, theme.colors.surface);
    EXPECT_NE(theme.colors.surface, theme.colors.surfaceContainer);
    EXPECT_NE(theme.colors.onSurface, theme.colors.onSurfaceVariant);
    EXPECT_NE(theme.colors.primary, theme.colors.warning);
    EXPECT_GT(theme.controls.panelBorderWidth, 0.0F);
    EXPECT_GT(theme.controls.panelCornerRadius, 0.0F);
    EXPECT_GT(theme.controls.controlCornerRadius, 0.0F);
    EXPECT_EQ(theme.density, UI::UIDensity::Compact);
}

TEST(UIThemeTest, PanelBoxPaintIncludesBorderAndOptionalShadow)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UIBoxPaint flat =
        UI::makePanelBoxPaint(theme, theme.colors.surface, UI::UIElevation::Flat);
    ASSERT_TRUE(flat.solidFill.has_value());
    EXPECT_EQ(flat.solidFill->color, theme.colors.surface);
    EXPECT_EQ(flat.borderLight, theme.colors.outline);
    EXPECT_EQ(flat.borderDark, theme.colors.outlineVariant);
    EXPECT_EQ(flat.borderWidth, theme.controls.panelBorderWidth);
    EXPECT_EQ(flat.cornerRadii, UI::UILogicalCornerRadii::uniform(theme.controls.panelCornerRadius));
    EXPECT_EQ(flat.shadow.alpha, 0);

    constexpr UI::UIBoxPaint elevated =
        UI::makePanelBoxPaint(theme, theme.colors.background, UI::UIElevation::Raised);
    EXPECT_EQ(elevated.shadow, theme.colors.shadow);
    EXPECT_EQ(elevated.shadowOffsetX, theme.controls.panelShadowOffsetX);
    EXPECT_EQ(elevated.shadowOffsetY, theme.elevations.raisedOffsetY);
}

TEST(UIThemeTest, PrimitiveAuthoringHelpersPopulateGeometry)
{
    constexpr UI::UIStraightSrgba8Color color = UI::rgb(0x336699);
    constexpr UI::UIBoxPaint ellipse = UI::makeSolidEllipse(color, 2.0F);
    constexpr UI::UIBoxPaint outline = UI::makeEllipseOutline(color, 3.0F);
    constexpr UI::UIBoxPaint line = UI::makeSolidLine(
        color, {.x = 1.0F, .y = 2.0F}, {.x = 9.0F, .y = 6.0F}, 4.0F);

    EXPECT_EQ(ellipse.primitive, UI::UIBoxPrimitiveKind::Ellipse);
    ASSERT_TRUE(ellipse.solidFill.has_value());
    EXPECT_EQ(ellipse.solidFill->color, color);
    EXPECT_FLOAT_EQ(ellipse.ellipseStrokeWidth, 2.0F);
    EXPECT_EQ(outline.primitive, UI::UIBoxPrimitiveKind::Ellipse);
    EXPECT_FLOAT_EQ(outline.ellipseStrokeWidth, 3.0F);
    EXPECT_EQ(line.primitive, UI::UIBoxPrimitiveKind::Line);
    EXPECT_EQ(line.line.start,
              (UI::UILogicalPoint{.x = 1.0F, .y = 2.0F}));
    EXPECT_EQ(line.line.end,
              (UI::UILogicalPoint{.x = 9.0F, .y = 6.0F}));
    EXPECT_FLOAT_EQ(line.line.thickness, 4.0F);

    constexpr UI::UICanvasCommand canvasEllipse = UI::makeCanvasEllipse(
        {.x = 2.0F, .y = 3.0F, .width = 10.0F, .height = 8.0F},
        color, 1.5F);
    constexpr UI::UICanvasCommand canvasLine = UI::makeCanvasLine(
        {.x = 3.0F, .y = 4.0F}, {.x = 11.0F, .y = 8.0F}, 2.5F,
        color);
    EXPECT_EQ(canvasEllipse.kind, UI::UICanvasCommandKind::SolidEllipse);
    EXPECT_FLOAT_EQ(canvasEllipse.ellipseStrokeWidth, 1.5F);
    EXPECT_EQ(canvasLine.kind, UI::UICanvasCommandKind::SolidLine);
    EXPECT_EQ(canvasLine.lineStart,
              (UI::UILogicalPoint{.x = 3.0F, .y = 4.0F}));
    EXPECT_EQ(canvasLine.lineEnd,
              (UI::UILogicalPoint{.x = 11.0F, .y = 8.0F}));
    EXPECT_FLOAT_EQ(canvasLine.lineThickness, 2.5F);
}

TEST(UIThemeTest, CanvasLineAndEllipsePublishCommittedGeometry)
{
    const Platform::WindowId window = makeTestWindow();
    auto contextResult = UI::UIContext::Create(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 4,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 4,
            .canvasCommandCapacity = 2,
            .applyDefaultProductChrome = false,
        });
    ASSERT_TRUE(contextResult.has_value())
        << (contextResult ? "" : contextResult.error().message);
    auto context = std::move(*contextResult);
    ASSERT_NE(context, nullptr);

    auto rootResult = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(rootResult.has_value())
        << (rootResult ? "" : rootResult.error().message);
    UI::UIRootOwner root = std::move(*rootResult);

    const std::array commands{
        UI::makeCanvasLine(
            {.x = 2.0F, .y = 3.0F}, {.x = 12.0F, .y = 3.0F}, 4.0F,
            UI::rgb(0xCC8844)),
        UI::makeCanvasEllipse(
            {.x = 14.0F, .y = 5.0F, .width = 10.0F, .height = 8.0F},
            UI::rgb(0x336699), 2.0F),
    };
    UI::UILayoutStyle layout{};
    layout.size = {
        .width = UI::UILayoutLength::Px(40.0F),
        .height = UI::UILayoutLength::Px(30.0F),
    };
    UI::UIElementDescriptor descriptor = UI::makePanelElement(layout);
    descriptor.visual.canvas = commands;
    auto element = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), descriptor);
    ASSERT_TRUE(element.has_value())
        << (element ? "" : element.error().message);
    ASSERT_TRUE(context->publication().commitLayout({.width = 100.0F, .height = 80.0F})
                    .has_value());

    std::array<const UI::UICommittedPaintEntry*, 2> paints{};
    usize paintCount = 0;
    for (const UI::UICommittedPaintEntry& entry : context->publication().committedPaint())
    {
        if (entry.node == *element)
        {
            if (paintCount < paints.size())
            {
                paints[paintCount] = &entry;
            }
            ++paintCount;
        }
    }
    ASSERT_EQ(paintCount, paints.size());
    ASSERT_NE(paints[0], nullptr);
    ASSERT_NE(paints[1], nullptr);

    EXPECT_EQ(paints[0]->kind, UI::UICommittedPaintKind::SolidLine);
    EXPECT_EQ(paints[0]->root, root.rootNodeId());
    EXPECT_EQ(paints[0]->lineStart,
              (UI::UILogicalPoint{.x = 2.0F, .y = 3.0F}));
    EXPECT_EQ(paints[0]->lineEnd,
              (UI::UILogicalPoint{.x = 12.0F, .y = 3.0F}));
    EXPECT_FLOAT_EQ(paints[0]->lineThickness, 4.0F);
    EXPECT_EQ(paints[0]->worldRect,
              (UI::UILogicalRect{
                  .x = 2.0F,
                  .y = 1.0F,
                  .width = 10.0F,
                  .height = 4.0F,
              }));
    EXPECT_EQ(paints[0]->solidFill,
              UI::premultiply(commands[0].color));

    EXPECT_EQ(paints[1]->kind, UI::UICommittedPaintKind::SolidEllipse);
    EXPECT_EQ(paints[1]->root, root.rootNodeId());
    EXPECT_EQ(paints[1]->worldRect,
              (UI::UILogicalRect{
                  .x = 14.0F,
                  .y = 5.0F,
                  .width = 10.0F,
                  .height = 8.0F,
              }));
    EXPECT_FLOAT_EQ(paints[1]->ellipseStrokeWidth, 2.0F);
    EXPECT_EQ(paints[1]->solidFill,
              UI::premultiply(commands[1].color));
    EXPECT_LT(paints[0]->paintOrdinal, paints[1]->paintOrdinal);
}

TEST(UIThemeTest, PressedAndDisabledHelpersAreDeterministic)
{
    constexpr UI::UIStraightSrgba8Color base = UI::rgb(0x40A070, 230);
    constexpr UI::UIStraightSrgba8Color pressed = UI::stateLayer(base, UI::rgb(0x000000), 31);
    constexpr UI::UIStraightSrgba8Color hovered = UI::stateLayer(base, UI::rgb(0xFFFFFF), 20);
    EXPECT_LT(pressed.red, base.red);
    EXPECT_GT(hovered.red, base.red);
    EXPECT_EQ(pressed.alpha, base.alpha);
    EXPECT_EQ(UI::scaleColorAlpha(base, 100).alpha, 100);
}

TEST(UIThemeTest, TextStyleHelpersUseTokenColors)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    EXPECT_EQ(UI::makeTitleTextStyle(theme).color, theme.colors.onSurface);
    EXPECT_EQ(UI::makeBodyTextStyle(theme).color, theme.colors.onSurface);
    EXPECT_EQ(UI::makeSecondaryTextStyle(theme).color, theme.colors.onSurfaceVariant);
    EXPECT_EQ(UI::makeAccentTextStyle(theme).color, theme.colors.warning);
}

TEST(UIThemeTest, FilledButtonChromeUsesFlatThemeTokens)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UIButtonChrome chrome = UI::makeButtonChrome(theme);
    ASSERT_TRUE(chrome.box.solidFill.has_value());
    EXPECT_EQ(chrome.box.solidFill->color.alpha, 230);
    EXPECT_NE(chrome.states.focusedBackgroundColor.alpha, 0);
    EXPECT_EQ(chrome.states.disabledBackgroundColor,
              UI::stateLayer(chrome.box.solidFill->color, theme.colors.onSurface,
                             theme.states.disabledContainerAlpha));
    EXPECT_EQ(chrome.states.focusedBorderColor, theme.colors.focusRing);
    EXPECT_EQ(chrome.label.color, theme.colors.onPrimary);
    EXPECT_EQ(chrome.box.shadow, theme.colors.shadow);
    EXPECT_FLOAT_EQ(chrome.box.borderWidth, 0.0F);
    EXPECT_EQ(chrome.box.cornerRadii, UI::UILogicalCornerRadii::uniform(theme.controls.controlCornerRadius));
}

TEST(UIThemeTest, SelectionControlsUseThemeInteractionStateTokens)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UICheckboxChrome checkbox = UI::makeCheckboxChrome(theme);
    constexpr UI::UIRadioButtonChrome radio = UI::makeRadioButtonChrome(theme);

    EXPECT_NE(checkbox.indicator.hoveredIndicatorColor.alpha, 0);
    EXPECT_EQ(checkbox.indicator.focusedIndicatorColor, theme.colors.focusRing);
    EXPECT_NE(checkbox.indicator.pressedIndicatorColor.alpha, 0);
    EXPECT_NE(radio.radio.hoveredIndicatorColor.alpha, 0);
    EXPECT_EQ(radio.radio.focusedIndicatorColor, theme.colors.focusRing);
    EXPECT_NE(radio.radio.pressedIndicatorColor.alpha, 0);
}

TEST(UIThemeTest, VisualComponentAndSwitchChromeUseThemeTokens)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UICheckboxChrome switchChrome = UI::makeSwitchChrome(theme);
    ASSERT_TRUE(switchChrome.box.solidFill.has_value());
    EXPECT_EQ(switchChrome.box.solidFill->color,
              UI::scaleColorAlpha(theme.colors.surfaceContainer, 245));
    EXPECT_EQ(switchChrome.box.cornerRadii,
              UI::UILogicalCornerRadii::uniform(theme.controls.switchCornerRadius));
    EXPECT_EQ(switchChrome.indicator.presentation,
              UI::UIToggleIndicatorPresentation::Switch);
    EXPECT_EQ(switchChrome.indicator.checkedBackgroundColor, theme.colors.primary);
    EXPECT_EQ(switchChrome.indicator.uncheckedIndicatorColor,
              theme.colors.onSurfaceVariant);

    constexpr UI::UIDividerChrome divider =
        UI::makeDividerChrome(theme, UI::UIDividerTone::Accent);
    ASSERT_TRUE(divider.line.solidFill.has_value());
    EXPECT_EQ(divider.line.solidFill->color,
              UI::scaleColorAlpha(theme.colors.primary, 190));

    constexpr UI::UIBadgeChrome badge =
        UI::makeBadgeChrome(theme, UI::UIBadgeTone::Danger);
    ASSERT_TRUE(badge.box.solidFill.has_value());
    EXPECT_EQ(badge.box.solidFill->color,
              UI::scaleColorAlpha(theme.colors.errorContainer, 230));
    EXPECT_EQ(badge.label.color, theme.colors.onErrorContainer);
}

TEST(UIThemeTest, TextEditChromeUsesThemeInteractionAndEditingTokens)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UITextEditChrome textEdit = UI::makeTextEditChrome(theme);

    EXPECT_NE(textEdit.paint.hoveredBackgroundColor.alpha, 0);
    EXPECT_NE(textEdit.paint.pressedBackgroundColor.alpha, 0);
    EXPECT_NE(textEdit.paint.focusedBackgroundColor.alpha, 0);
    EXPECT_EQ(textEdit.paint.disabledBackgroundColor,
              UI::stateLayer(textEdit.box.solidFill->color, theme.colors.onSurface,
                             theme.states.disabledContainerAlpha));
    EXPECT_EQ(textEdit.paint.selectionBackgroundColor, UI::scaleColorAlpha(theme.colors.focusRing, 190));
    EXPECT_EQ(textEdit.paint.caretColor, theme.colors.onSurface);
}

TEST(UIThemeTest, CollectionPaintUsesThemeSelectionStateTokens)
{
    constexpr UI::UITheme theme = UI::makeModernDesktopTheme();
    constexpr UI::UIListViewPaint list = UI::makeListViewPaint(theme);
    constexpr UI::UITreeViewPaint tree = UI::makeTreeViewPaint(theme);

    EXPECT_NE(list.selectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(list.hoveredSelectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(list.focusedSelectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(list.pressedSelectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(tree.selectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(tree.hoveredSelectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(tree.focusedSelectedItemBackgroundColor.alpha, 0);
    EXPECT_NE(tree.pressedSelectedItemBackgroundColor.alpha, 0);
}

TEST(UIThemeTest, LightThemeDiffersFromDefault)
{
    constexpr UI::UITheme dark = UI::makeModernDesktopTheme(UI::UIColorScheme::Dark);
    constexpr UI::UITheme light = UI::makeModernDesktopTheme(UI::UIColorScheme::Light);
    EXPECT_NE(dark.colors.background, light.colors.background);
    EXPECT_NE(dark.colors.onSurface, light.colors.onSurface);
    const auto darkChrome = UI::makeButtonChrome(dark);
    const auto lightChrome = UI::makeButtonChrome(light);
    ASSERT_TRUE(darkChrome.box.solidFill.has_value());
    ASSERT_TRUE(lightChrome.box.solidFill.has_value());
    EXPECT_NE(darkChrome.box.solidFill->color, lightChrome.box.solidFill->color);
}

TEST(UIThemeTest, CreateAppliesDefaultButtonChrome)
{
    const Platform::WindowId window = makeTestWindow();
    ASSERT_TRUE(window.hasValue());
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    EXPECT_TRUE(context->style().productTheme() == UI::makeModernDesktopTheme());

    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value()) << (root ? "" : root.error().message);
    auto button = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(button.has_value()) << (button ? "" : button.error().message);

    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value()) << (updater ? "" : updater.error().message);
    auto buttonPaint = updater->buttonPaint(*button);
    ASSERT_TRUE(buttonPaint.has_value()) << (buttonPaint ? "" : buttonPaint.error().message);

    const UI::UIButtonChrome expected = UI::makeTonalButtonChrome(context->style().productTheme());
    EXPECT_EQ(*buttonPaint, expected.states);

    auto textStyle = updater->textStyle(*button);
    ASSERT_TRUE(textStyle.has_value()) << (textStyle ? "" : textStyle.error().message);
    EXPECT_EQ(*textStyle, expected.label);
}

TEST(UIThemeTest, SetProductThemeUpdatesExistingAndSubsequentControls)
{
    const Platform::WindowId window = makeTestWindow();
    ASSERT_TRUE(window.hasValue());
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);

    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto darkButton = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(darkButton.has_value());

    ASSERT_TRUE(context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).has_value());
    EXPECT_TRUE(context->style().productTheme() == UI::makeModernDesktopTheme(UI::UIColorScheme::Light));

    auto lightButton = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(lightButton.has_value());

    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    auto darkPaint = updater->buttonPaint(*darkButton);
    auto lightPaint = updater->buttonPaint(*lightButton);
    ASSERT_TRUE(darkPaint.has_value());
    ASSERT_TRUE(lightPaint.has_value());
    EXPECT_EQ(*darkPaint, UI::makeTonalButtonChrome(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).states);
    EXPECT_EQ(*lightPaint, UI::makeTonalButtonChrome(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).states);
    EXPECT_EQ(*darkPaint, *lightPaint);
}

TEST(UIThemeTest, LocalPaintOverrideDoesNotClearButtonStateChrome)
{
    const Platform::WindowId window = makeTestWindow();
    ASSERT_TRUE(window.hasValue());
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto button = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(button.has_value());

    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    const UI::UIBoxPaint overridePaint = UI::makeSolidBox(UI::rgb(0xFF0000, 255));
    ASSERT_TRUE(updater->setBoxPaint(*button, overridePaint).has_value());

    auto buttonPaint = updater->buttonPaint(*button);
    ASSERT_TRUE(buttonPaint.has_value());
    EXPECT_EQ(*buttonPaint, UI::makeTonalButtonChrome(UI::makeModernDesktopTheme()).states);
}

TEST(UIThemeTest, LocalOverridesDetachOnlyTheirCorrespondingThemeProperties)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto button = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(button.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());

    const UI::UIButtonPaint localStates{
        .hoveredBackgroundColor = UI::rgb(0xAA2200),
        .pressedBackgroundColor = UI::rgb(0x771100),
        .focusedBackgroundColor = UI::rgb(0xCC4400),
        .disabledBackgroundColor = UI::rgb(0x555555),
        .focusedBorderColor = UI::rgb(0xFFFFFF),
    };
    ASSERT_TRUE(updater->setButtonPaint(*button, localStates).has_value());
    ASSERT_TRUE(context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).has_value());

    auto states = updater->buttonPaint(*button);
    auto textStyle = updater->textStyle(*button);
    ASSERT_TRUE(states.has_value());
    ASSERT_TRUE(textStyle.has_value());
    EXPECT_EQ(*states, localStates);
    EXPECT_EQ(*textStyle, UI::makeTonalButtonChrome(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).label);
}

TEST(UIThemeTest, ExplicitSameValueSetterStillDetachesThatProperty)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto button = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(button.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());

    const UI::UIButtonPaint darkStates = updater->buttonPaint(*button).value();
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 80.0F}).has_value());
    const auto initial = context->statistics();
    ASSERT_TRUE(updater->setButtonPaint(*button, darkStates).has_value());
    EXPECT_TRUE(context->statistics().paintDirty);
    EXPECT_FALSE(context->statistics().semanticsDirty);
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 80.0F}).has_value());
    EXPECT_EQ(context->statistics().semanticsRevision, initial.semanticsRevision);
    EXPECT_EQ(context->statistics().paintRevision, initial.paintRevision + 1U);

    ASSERT_TRUE(updater->setButtonPaint(*button, darkStates).has_value());
    EXPECT_FALSE(context->statistics().paintDirty);
    EXPECT_FALSE(context->statistics().semanticsDirty);
    ASSERT_TRUE(context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).has_value());
    EXPECT_EQ(updater->buttonPaint(*button).value(), darkStates);
}

TEST(UIThemeTest, TextEditPaintOverrideDetachesOnlyPaintAndCanRestoreThemeRecipe)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto textEdit = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeTextEditElement());
    ASSERT_TRUE(textEdit.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());

    UI::UITextEditPaint localPaint = updater->textEditPaint(*textEdit).value();
    localPaint.hoveredBackgroundColor = UI::rgb(0xAA2200);
    ASSERT_TRUE(updater->setTextEditPaint(*textEdit, localPaint).has_value());

    const UI::UITheme light = UI::makeModernDesktopTheme(UI::UIColorScheme::Light);
    ASSERT_TRUE(context->style().setProductTheme(light).has_value());
    const UI::UITextEditChrome lightChrome = UI::makeTextEditChrome(light);
    EXPECT_EQ(updater->textEditPaint(*textEdit).value(), localPaint);
    EXPECT_EQ(updater->textStyle(*textEdit).value(), lightChrome.text);

    ASSERT_TRUE(updater->clearOverride(*textEdit, UI::UIStyleOverride::TextEditPaint).has_value());
    EXPECT_EQ(updater->textEditPaint(*textEdit).value(), lightChrome.paint);
}

TEST(UIThemeTest, SetProductThemeUpdatesEveryManagedControlProperty)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto builder = context->authoring().rootBuilder();
    auto label = builder.createElement(root->rootNodeId(), UI::makeLabelElement());
    auto checkbox = builder.createElement(root->rootNodeId(), UI::makeCheckboxElement());
    auto switchElement = builder.createElement(
        root->rootNodeId(),
        UI::makeSwitchElement({.accessibleName = "Live preview"}));
    auto slider = builder.createElement(root->rootNodeId(), UI::makeSliderElement());
    auto textEdit = builder.createElement(root->rootNodeId(), UI::makeTextEditElement());
    auto progress = builder.createElement(root->rootNodeId(), UI::makeProgressBarElement());
    auto radio = builder.createElement(root->rootNodeId(), UI::makeRadioButtonElement());
    auto tabView = builder.createElement(root->rootNodeId(), UI::makeTabViewElement());
    ASSERT_TRUE(tabView);
    auto tab = builder.createElement(*tabView, UI::makeTabElement("Tab"));
    ASSERT_TRUE(label && checkbox && switchElement && slider && textEdit && progress && radio && tab);
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    ASSERT_TRUE(context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light)).has_value());

    const UI::UITheme light = UI::makeModernDesktopTheme(UI::UIColorScheme::Light);
    EXPECT_EQ(updater->textStyle(*label).value(), UI::makeBodyTextStyle(light));
    EXPECT_EQ(updater->checkboxPaint(*checkbox).value(), UI::makeCheckboxChrome(light).indicator);
    EXPECT_EQ(updater->checkboxPaint(*switchElement).value(),
              UI::makeSwitchChrome(light).indicator);
    EXPECT_EQ(updater->sliderPaint(*slider).value(), UI::makeSliderChrome(light).slider);
    EXPECT_EQ(updater->textEditPaint(*textEdit).value(), UI::makeTextEditChrome(light).paint);
    EXPECT_EQ(updater->textStyle(*textEdit).value(), UI::makeTextEditChrome(light).text);
    EXPECT_EQ(updater->progressBarPaint(*progress).value(), UI::makeProgressBarChrome(light).bar);
    EXPECT_EQ(updater->radioButtonPaint(*radio).value(), UI::makeRadioButtonChrome(light).radio);
    EXPECT_EQ(updater->textStyle(*radio).value(), UI::makeRadioButtonChrome(light).label);
    EXPECT_EQ(updater->tabPaint(*tab).value(), UI::makeTabChrome(light).tab);
    EXPECT_EQ(updater->textStyle(*tab).value(), UI::makeTabChrome(light).label);
}

TEST(UIThemeTest, CanonicalFactoriesBindSchemeAndDensityMetrics)
{
    constexpr UI::UITheme darkCompact = UI::makeModernDesktopTheme(
        UI::UIColorScheme::Dark, UI::UIDensity::Compact);
    constexpr UI::UITheme lightCompact = UI::makeModernDesktopTheme(
        UI::UIColorScheme::Light, UI::UIDensity::Compact);
    constexpr UI::UITheme darkComfortable = UI::makeModernDesktopTheme(
        UI::UIColorScheme::Dark, UI::UIDensity::Comfortable);
    constexpr UI::UITheme lightComfortable = UI::makeModernDesktopTheme(
        UI::UIColorScheme::Light, UI::UIDensity::Comfortable);

    EXPECT_EQ(darkCompact.controls, lightCompact.controls);
    EXPECT_EQ(darkCompact.typography, lightCompact.typography);
    EXPECT_EQ(darkComfortable.controls, lightComfortable.controls);
    EXPECT_EQ(darkComfortable.typography, lightComfortable.typography);
    EXPECT_LT(darkCompact.controls.buttonHeight, darkComfortable.controls.buttonHeight);
    EXPECT_LT(darkCompact.controls.listRowHeight, darkComfortable.controls.listRowHeight);
    EXPECT_LT(darkCompact.typography.body, darkComfortable.typography.body);
    EXPECT_NE(darkCompact.colors.background, lightCompact.colors.background);
}

TEST(UIThemeTest, LiveRootRejectsDensityChangeAndPreservesCurrentTheme)
{
    auto context = createProductContext(makeTestWindow());
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value()) << root.error().message;
    const UI::UITheme original = context->style().productTheme();

    Core::Status status = context->style().setProductTheme(UI::makeModernDesktopTheme(
        UI::UIColorScheme::Dark, UI::UIDensity::Comfortable));
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, UI::UIErrorCode::InvalidTheme);
    EXPECT_EQ(context->style().productTheme(), original);

    root->reset();
    ASSERT_TRUE(context->style().setProductTheme(UI::makeModernDesktopTheme(
        UI::UIColorScheme::Dark, UI::UIDensity::Comfortable)));
    EXPECT_EQ(context->style().productTheme().density, UI::UIDensity::Comfortable);
}

// A density rebuild releases the outgoing populated root before the replacement
// builds, so the density is staged at zero live roots and the replacement root
// is created afterwards. This is the ordering products must follow; staging the
// density after createRoot() is rejected even for the very first root.
TEST(UIThemeTest, DensityRebuildStagesThemeBeforeCreatingTheReplacementRoot)
{
    auto context = createProductContext(makeTestWindow());
    ASSERT_NE(context, nullptr);

    ASSERT_TRUE(context->style().setProductTheme(
        UI::makeModernDesktopTheme(UI::UIColorScheme::Dark, UI::UIDensity::Compact)));
    auto outgoing = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(outgoing.has_value()) << (outgoing ? "" : outgoing.error().message);
    auto populated =
        context->authoring().rootBuilder().createElement(outgoing->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(populated.has_value()) << (populated ? "" : populated.error().message);

    const UI::UITheme compact = context->style().productTheme();
    const UI::UITheme comfortable =
        UI::makeModernDesktopTheme(UI::UIColorScheme::Dark, UI::UIDensity::Comfortable);

    // Populated outgoing root still blocks the density change.
    Core::Status blocked = context->style().setProductTheme(comfortable);
    ASSERT_FALSE(blocked.has_value());
    EXPECT_EQ(blocked.error().code, UI::UIErrorCode::InvalidTheme);
    EXPECT_EQ(context->style().productTheme(), compact);

    // Release the outgoing root, then stage the new density before the
    // replacement root exists.
    outgoing->reset();
    ASSERT_TRUE(context->style().setProductTheme(comfortable));
    EXPECT_EQ(context->style().productTheme().density, UI::UIDensity::Comfortable);

    auto replacement = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(replacement.has_value()) << (replacement ? "" : replacement.error().message);
    auto rebuilt =
        context->authoring().rootBuilder().createElement(replacement->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(rebuilt.has_value()) << (rebuilt ? "" : rebuilt.error().message);

    // The replacement tree resolved its chrome from the Comfortable metrics.
    auto replacementTree = context->authoring().treeUpdater(*replacement);
    ASSERT_TRUE(replacementTree.has_value()) << (replacementTree ? "" : replacementTree.error().message);
    auto rebuiltPaint = replacementTree->buttonPaint(*rebuilt);
    ASSERT_TRUE(rebuiltPaint.has_value()) << (rebuiltPaint ? "" : rebuiltPaint.error().message);
    EXPECT_EQ(*rebuiltPaint, UI::makeTonalButtonChrome(comfortable).states);

    // Staging a density after the replacement root exists stays rejected.
    Core::Status late = context->style().setProductTheme(compact);
    ASSERT_FALSE(late.has_value());
    EXPECT_EQ(late.error().code, UI::UIErrorCode::InvalidTheme);
    EXPECT_EQ(context->style().productTheme().density, UI::UIDensity::Comfortable);
}

TEST(UIThemeTest, InvalidThemeAndWrongThreadAreRejectedWithoutMutation)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    const UI::UITheme original = context->style().productTheme();

    UI::UITheme invalid = UI::makeModernDesktopTheme(UI::UIColorScheme::Light);
    invalid.typography.control = (std::numeric_limits<float>::quiet_NaN)();
    Core::Status invalidStatus = context->style().setProductTheme(invalid);
    ASSERT_FALSE(invalidStatus.has_value());
    EXPECT_EQ(invalidStatus.error().code, UI::UIErrorCode::InvalidTheme);
    EXPECT_EQ(context->style().productTheme(), original);

    Core::Status threadedStatus = Core::success();
    std::thread worker([&] {
        threadedStatus = context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light));
    });
    worker.join();
    ASSERT_FALSE(threadedStatus.has_value());
    EXPECT_EQ(threadedStatus.error().code, UI::UIErrorCode::WrongOwnerThread);
    EXPECT_EQ(context->style().productTheme(), original);
}

TEST(UIThemeTest, DirtyCapacityFailureLeavesThemeAndManagedPropertiesUntouched)
{
    const Platform::WindowId window = makeTestWindow();
    auto contextResult = UI::UIContext::Create(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 16,
            .rootCapacity = 1,
            .dirtyQueueCapacity = 1,
            .paintSnapshotCapacity = 16,
        });
    ASSERT_TRUE(contextResult.has_value());
    auto& context = *contextResult;
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto first = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    auto second = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(first && second);
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    const UI::UIButtonPaint original = updater->buttonPaint(*first).value();

    Core::Status status = context->style().setProductTheme(UI::makeModernDesktopTheme(UI::UIColorScheme::Light));
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->style().productTheme(), UI::makeModernDesktopTheme());
    EXPECT_EQ(updater->buttonPaint(*first).value(), original);
    EXPECT_EQ(updater->buttonPaint(*second).value(), original);
}

TEST(UIThemeTest, ReapplyingCurrentThemeIsANoOp)
{
    const Platform::WindowId window = makeTestWindow();
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    const UI::UIContextStatistics before = context->statistics();
    ASSERT_TRUE(context->style().setProductTheme(context->style().productTheme()).has_value());
    const UI::UIContextStatistics after = context->statistics();
    EXPECT_EQ(after.dirtyQueuePendingCount, before.dirtyQueuePendingCount);
    EXPECT_EQ(after.paintRevision, before.paintRevision);
    EXPECT_EQ(after.layoutRevision, before.layoutRevision);
}

TEST(UIThemeTest, CreateAppliesDefaultSliderAndProgressChrome)
{
    const Platform::WindowId window = makeTestWindow();
    ASSERT_TRUE(window.hasValue());
    auto context = createProductContext(window);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());

    auto slider = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeSliderElement());
    auto progress = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeProgressBarElement());
    ASSERT_TRUE(slider.has_value());
    ASSERT_TRUE(progress.has_value());

    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    auto sliderPaint = updater->sliderPaint(*slider);
    auto progressPaint = updater->progressBarPaint(*progress);
    ASSERT_TRUE(sliderPaint.has_value());
    ASSERT_TRUE(progressPaint.has_value());
    EXPECT_EQ(*sliderPaint, UI::makeSliderChrome(UI::makeModernDesktopTheme()).slider);
    EXPECT_EQ(*progressPaint, UI::makeProgressBarChrome(UI::makeModernDesktopTheme()).bar);
}

TEST(UIThemeTest, ConfigCanDisableDefaultChromeForTests)
{
    const Platform::WindowId window = makeTestWindow();
    ASSERT_TRUE(window.hasValue());
    UI::UIContextCapacityConfig capacities{};
    capacities.applyDefaultProductChrome = false;
    auto contextResult = UI::UIContext::Create(window, capacities);
    ASSERT_TRUE(contextResult.has_value());
    auto& context = *contextResult;
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value());
    auto button = context->authoring().rootBuilder().createElement(root->rootNodeId(), UI::makeButtonElement());
    ASSERT_TRUE(button.has_value());
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value());
    auto buttonPaint = updater->buttonPaint(*button);
    ASSERT_TRUE(buttonPaint.has_value());
    EXPECT_EQ(*buttonPaint, UI::UIButtonPaint{});
}

} // namespace
} // namespace Tina::Tests
