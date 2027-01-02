#pragma once

#include <tina/ui/UIElement.hpp>
#include <tina/ui/UIPanel.hpp>
#include <tina/ui/UISurface.hpp>

#include <string_view>

namespace Tina::UI {

// Named authoring profiles for common desktop/game UI types. Each profile
// resolves to the existing retained Element, Flex/Grid, Image, and behavior
// pipelines. They do not create parallel storage or input state machines.

[[nodiscard]] constexpr UIElementDescriptor
makeHBoxContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Flex;
    layout.flexContainer.direction = UIFlexDirection::Row;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeVBoxContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Flex;
    layout.flexContainer.direction = UIFlexDirection::Column;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeHFlowContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Flex;
    layout.flexContainer.direction = UIFlexDirection::Row;
    layout.flexContainer.wrap = UIFlexWrap::Wrap;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeVFlowContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Flex;
    layout.flexContainer.direction = UIFlexDirection::Column;
    layout.flexContainer.wrap = UIFlexWrap::Wrap;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeCenterContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Flex;
    layout.flexContainer.justifyContent = UIJustifyContent::Center;
    layout.flexContainer.alignItems = UIAxisAlignment::Center;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeMarginContainerElement(UIEdgeSpacing padding = UIEdgeSpacing::All(8.0F),
                           UILayoutStyle layout = {}) noexcept
{
    layout.padding = padding;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeAspectRatioContainerElement(float aspectRatio, UILayoutStyle layout = {}) noexcept
{
    layout.aspectRatio = aspectRatio;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeGridContainerElement(UIGridTrackList columns, UIGridTrackList rows = {},
                         UILayoutStyle layout = {}) noexcept
{
    layout.containerLayout = UIContainerLayout::Grid;
    layout.gridContainer.columns = columns;
    layout.gridContainer.rows = rows;
    return makePanelElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makePanelContainerElement(UISurfaceVariant variant = UISurfaceVariant::Filled,
                          UILayoutStyle layout = {}) noexcept
{
    return makeSurfaceElement(UISurfaceConfig{.variant = variant}, layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeScrollContainerElement(UILayoutStyle layout = {}) noexcept
{
    layout.clipDescendants = true;
    return makeScrollViewElement(layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeColorRectElement(UIStraightSrgba8Color color, UILayoutStyle layout = {}) noexcept
{
    return UIElementDescriptor{
        .layout = layout,
        .visual = {.boxPaint = makeSolidBox(color)},
        .semantics = {.mode = UISemanticsMode::Exclude},
        .pointerHitPolicy = UIPointerHitPolicy::Ignore,
    };
}

[[nodiscard]] constexpr UIElementDescriptor
makeTextureRectElement(UIImageContent image, std::string_view accessibleName = {},
                       UILayoutStyle layout = {}) noexcept
{
    UIElementDescriptor descriptor = makeImageElement(image, accessibleName, layout);
    if (accessibleName.empty())
    {
        descriptor.semantics = {.mode = UISemanticsMode::Exclude};
        descriptor.pointerHitPolicy = UIPointerHitPolicy::Ignore;
    }
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeNinePatchRectElement(UIImageSource image, UIImagePixelInsets sourceInsets,
                         UIEdgeSpacing destinationInsets,
                         UIStraightSrgba8Color tint = rgba8(255, 255, 255),
                         UILayoutStyle layout = {}) noexcept
{
    UIPanel panel{};
    panel.texture = image;
    panel.tint = tint;
    panel.nineSlice = UINineSlice{
        .sourceInsets = sourceInsets,
        .destinationInsets = destinationInsets,
    };
    return UIElementDescriptor{
        .layout = layout,
        .visual = {.panel = panel},
        .semantics = {.mode = UISemanticsMode::Exclude},
        .pointerHitPolicy = UIPointerHitPolicy::Ignore,
    };
}

[[nodiscard]] constexpr UIElementDescriptor
makeTextureButtonElement(UIImageContent image, std::string_view accessibleName,
                         UILayoutStyle layout = {}) noexcept
{
    UIElementDescriptor descriptor = makeButtonElement({}, layout);
    descriptor.text.reset();
    descriptor.image = image;
    descriptor.semantics.name = accessibleName;
    descriptor.semantics.useContentAsName = false;
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeHSliderElement(UILayoutStyle layout = {}) noexcept
{
    if (layout.size.width.isAuto())
    {
        layout.size.width = UILayoutLength::Px(160.0F);
    }
    if (layout.size.height.isAuto())
    {
        layout.size.height = UILayoutLength::Px(20.0F);
    }
    UIElementDescriptor descriptor = makeSliderElement(layout);
    descriptor.sliderOrientation = UISliderOrientation::Horizontal;
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeVSliderElement(UILayoutStyle layout = {}) noexcept
{
    if (layout.size.width.isAuto())
    {
        layout.size.width = UILayoutLength::Px(20.0F);
    }
    if (layout.size.height.isAuto())
    {
        layout.size.height = UILayoutLength::Px(160.0F);
    }
    UIElementDescriptor descriptor = makeSliderElement(layout);
    descriptor.sliderOrientation = UISliderOrientation::Vertical;
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeHScrollBarElement(UIScrollBarConfig config = {}, UILayoutStyle layout = {}) noexcept
{
    UIElementDescriptor descriptor = makeHSliderElement(layout);
    descriptor.scrollBar = config;
    descriptor.semantics.role = UISemanticsRole::ScrollBar;
    if (layout.size.height.isAuto())
    {
        descriptor.layout.size.height = UILayoutLength::Px(16.0F);
    }
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeVScrollBarElement(UIScrollBarConfig config = {}, UILayoutStyle layout = {}) noexcept
{
    UIElementDescriptor descriptor = makeVSliderElement(layout);
    descriptor.scrollBar = config;
    descriptor.semantics.role = UISemanticsRole::ScrollBar;
    if (layout.size.width.isAuto())
    {
        descriptor.layout.size.width = UILayoutLength::Px(16.0F);
    }
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeVProgressBarElement(UILayoutStyle layout = {}) noexcept
{
    if (layout.size.width.isAuto())
    {
        layout.size.width = UILayoutLength::Px(20.0F);
    }
    if (layout.size.height.isAuto())
    {
        layout.size.height = UILayoutLength::Px(160.0F);
    }
    UIElementDescriptor descriptor = makeProgressBarElement(layout);
    descriptor.progressBarOrientation = UIProgressBarOrientation::Vertical;
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeHSeparatorElement(UIDividerTone tone = UIDividerTone::Subtle,
                      float thickness = 1.0F, UILayoutStyle layout = {}) noexcept
{
    return makeDividerElement(
        UIDividerConfig{.orientation = UIDividerOrientation::Horizontal,
                        .tone = tone, .thickness = thickness}, layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeVSeparatorElement(UIDividerTone tone = UIDividerTone::Subtle,
                      float thickness = 1.0F, UILayoutStyle layout = {}) noexcept
{
    return makeDividerElement(
        UIDividerConfig{.orientation = UIDividerOrientation::Vertical,
                        .tone = tone, .thickness = thickness}, layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeLineEditElement(std::string_view text = {}, UILayoutStyle layout = {}) noexcept
{
    return makeTextEditElement(text, layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeMultilineTextEditElement(std::string_view text,
                             UITextEditMultilineConfig config = {},
                             UILayoutStyle layout = {}) noexcept
{
    config.enabled = true;
    if (config.maximumVisualLines == 0)
    {
        config.maximumVisualLines = 8;
    }
    UIElementDescriptor descriptor = makeTextEditElement(text, layout);
    descriptor.textEditMultiline = config;
    return descriptor;
}

[[nodiscard]] constexpr UIElementDescriptor
makeCheckButtonElement(std::string_view accessibleName = {},
                       UILayoutStyle layout = {}) noexcept
{
    return makeSwitchElement(UISwitchConfig{.accessibleName = accessibleName}, layout);
}

[[nodiscard]] constexpr UIElementDescriptor
makeOptionButtonElement(std::string_view text = {}, UILayoutStyle layout = {}) noexcept
{
    return makeDropdownElement(text, layout);
}

} // namespace Tina::UI
