#pragma once

#include <tina/ui/UIPaint.hpp>

#include <compare>

namespace Tina::UI {

enum class UIProgressBarOrientation : u8 {
    Horizontal = 0,
    Vertical,
};

[[nodiscard]] constexpr bool
isValidUIProgressBarOrientation(UIProgressBarOrientation orientation) noexcept
{
    return orientation >= UIProgressBarOrientation::Horizontal &&
           orientation <= UIProgressBarOrientation::Vertical;
}

// Determinate progress fill. The node's UIBoxPaint remains the track; this
// paint controls the value-derived foreground fill on either orientation.
struct UIProgressBarPaint final {
    UIStraightSrgba8Color fillColor{};

    auto operator<=>(const UIProgressBarPaint&) const = default;
};

} // namespace Tina::UI
