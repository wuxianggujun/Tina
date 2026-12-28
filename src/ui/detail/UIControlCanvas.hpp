#pragma once

#include <tina/ui/UIAuthoring.hpp>
#include <tina/ui/UIErrors.hpp>

#include <array>
#include <cmath>

namespace Tina::UI::Detail {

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

template<usize N>
struct ControlCanvas final {
    std::array<UICanvasCommand, N> commands;
    usize count = 0;

    void add(UICanvasCommand command) noexcept
    {
        if (count < N) commands[count] = command;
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
        if (count > N) return Core::failure(UIErrorCode::CapacityExceeded, "Control canvas overflow");
        return tree.setCanvasCommands(node, {commands.data(), count});
    }
};

} // namespace Tina::UI::Detail
