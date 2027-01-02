#pragma once

#include <compare>

namespace Tina::UI {

// Standalone scrollbar settings, independent of theme colors. The shared
// RangeInput min/max describe the minimum/maximum scroll OFFSET. For content
// extent C and viewport P, use range [0, max(0, C - P)] and pageSize P.
struct UIScrollBarConfig final {
    // Non-negative logical/content units, independent of the control dimensions.
    float pageSize = 1.0F;
    // Positive logical pixels, clamped to the actual track length.
    float minimumThumbExtent = 16.0F;

    auto operator<=>(const UIScrollBarConfig&) const = default;
};

} // namespace Tina::UI
