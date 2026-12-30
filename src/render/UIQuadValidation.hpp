#pragma once

#include <tina/render/UIDisplayList.hpp>

#include <array>
#include <cmath>

namespace Tina::Render::Detail {

[[nodiscard]] constexpr std::array<UISubpixelPoint, 4> quadPoints(
    const UISolidQuadVertices& vertices) noexcept
{
    return {
        vertices.topLeft,
        vertices.topRight,
        vertices.bottomRight,
        vertices.bottomLeft,
    };
}

[[nodiscard]] inline bool validSolidQuadVertices(
    const UISolidQuadVertices& vertices,
    const UIPixelRect& bounds) noexcept
{
    const double left = static_cast<double>(bounds.x);
    const double top = static_cast<double>(bounds.y);
    const double right = left + static_cast<double>(bounds.width);
    const double bottom = top + static_cast<double>(bounds.height);

    // Projected glyphs share exact edge coordinates. Strict ordering proves
    // convexity, and the finite bounds enclose all four points via one diagonal.
    const auto& a = vertices.topLeft;
    const auto& b = vertices.topRight;
    const auto& c = vertices.bottomRight;
    const auto& d = vertices.bottomLeft;
    if (a.y == b.y && b.x == c.x && c.y == d.y && d.x == a.x &&
        a.x < c.x && a.y < c.y)
    {
        return a.x >= left && a.y >= top && c.x <= right && c.y <= bottom;
    }

    const std::array points = quadPoints(vertices);
    for (const UISubpixelPoint point : points)
    {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
            static_cast<double>(point.x) < left ||
            static_cast<double>(point.x) > right ||
            static_cast<double>(point.y) < top ||
            static_cast<double>(point.y) > bottom)
        {
            return false;
        }
    }

    int winding = 0;
    for (usize index = 0; index < points.size(); ++index)
    {
        const UISubpixelPoint current = points[index];
        const UISubpixelPoint next = points[(index + 1U) % points.size()];
        const UISubpixelPoint following = points[(index + 2U) % points.size()];
        const double firstX = static_cast<double>(next.x) - current.x;
        const double firstY = static_cast<double>(next.y) - current.y;
        const double secondX = static_cast<double>(following.x) - next.x;
        const double secondY = static_cast<double>(following.y) - next.y;
        const double cross = firstX * secondY - firstY * secondX;
        if (!std::isfinite(cross) || cross == 0.0)
        {
            return false;
        }
        const int edgeWinding = cross > 0.0 ? 1 : -1;
        if (winding == 0)
        {
            winding = edgeWinding;
        }
        else if (winding != edgeWinding)
        {
            return false;
        }
    }
    return true;
}

} // namespace Tina::Render::Detail
