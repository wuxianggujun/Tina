#pragma once

#include "UITextStorage.hpp"

#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIErrors.hpp>

#include <array>
#include <cmath>
#include <span>

namespace Tina::UI::Detail {

// Private, non-interactive overlay labels. The canvas owns the source strings
// and slots. Text and geometry are staged together before changing the tree.
struct UICanvasLabel final {
    UINodeId id{};
    std::string_view title{};
    UIOverlayOffset offset{};
    UILayoutSizeSpec size{};
    UITextStorage::Allocation replacement{};
    bool textChanged = false;
    bool resized = false;
};

[[nodiscard]] inline bool validCanvasSize(UILogicalSize size) noexcept
{
    return std::isfinite(size.width) && std::isfinite(size.height) && size.width >= 32 && size.height >= 32;
}

[[nodiscard]] inline UIElementDescriptor controlCanvas(UILogicalSize size, std::string_view name)
{
    UILayoutStyle layout;
    layout.size = {UILayoutLength::Px(size.width), UILayoutLength::Px(size.height)};
    layout.clipDescendants = true;
    auto descriptor = makePanelElement(layout);
    descriptor.visual.boxPaint = makeSolidBox(rgb(0x171d29));
    descriptor.pointerHitPolicy = UIPointerHitPolicy::Targetable;
    descriptor.semantics = {.mode = UISemanticsMode::Publish, .role = UISemanticsRole::Group, .name = name};
    return descriptor;
}

template<class Storage>
struct BasicControlCanvas final {
    Storage commands;
    usize count = 0;

    void add(UICanvasCommand command) noexcept
    {
        if (count < commands.size()) commands[count] = command;
        ++count;
    }
    void rect(UILogicalRect bounds, UIStraightSrgba8Color color) noexcept
    {
        add({.bounds = bounds, .color = color});
    }
    void line(UILogicalPoint a, UILogicalPoint b, UIStraightSrgba8Color color, float thickness = 1) noexcept
    {
        if (a != b) add(makeCanvasLine(a, b, thickness, color));
    }
    void dot(UILogicalPoint p, float radius, UIStraightSrgba8Color color) noexcept
    {
        add(makeCanvasEllipse({p.x - radius, p.y - radius, radius * 2, radius * 2}, color));
    }
    Core::Status publish(UITreeUpdater& tree, UINodeId node) const
    {
        if (count > commands.size()) return Core::failure(UIErrorCode::CapacityExceeded, "Control canvas overflow");
        return tree.setCanvasCommands(node, {commands.data(), count});
    }
};

template<usize N>
using ControlCanvas = BasicControlCanvas<std::array<UICanvasCommand, N>>;
using ControlCanvasView = BasicControlCanvas<std::span<UICanvasCommand>>;

} // namespace Tina::UI::Detail
