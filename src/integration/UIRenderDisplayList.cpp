#include <tina/integration/UIRenderDisplayList.hpp>

#include <tina/core/trace/Trace.hpp>

#include <tina/core/base/ScopeExit.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace Tina::Integration {
namespace {

struct PixelProjection final {
    double scaleX = 1.0;
    double scaleY = 1.0;
    double viewportLeft = 0.0;
    double viewportTop = 0.0;
    double viewportRight = 0.0;
    double viewportBottom = 0.0;
};

[[nodiscard]] Core::Status invalidInput(const char* message)
{
    return Core::failure(Core::CoreErrorCode::InvalidArgument, message);
}

[[nodiscard]] bool validLogicalRect(const UI::UILogicalRect& rect) noexcept
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width >= 0.0F && rect.height >= 0.0F;
}

[[nodiscard]] bool validPremultipliedColor(
    const UI::UIPremultipliedRgba8Color& color) noexcept
{
    return color.red <= color.alpha && color.green <= color.alpha &&
           color.blue <= color.alpha;
}

[[nodiscard]] bool zeroPoint(const UI::UILogicalPoint& point) noexcept
{
    return point.x == 0.0F && point.y == 0.0F;
}

[[nodiscard]] UI::UILogicalRect translatedRect(
    UI::UILogicalRect rect, UI::UILogicalPoint offset) noexcept
{
    rect.x += offset.x;
    rect.y += offset.y;
    return rect;
}

// Layout intersects in float, storing (right - left, bottom - top). When the
// clip spans the box on an axis, use that same extent before projecting in
// double. Otherwise ceil can put the last border pixel outside its own clip.
// A real ancestor cut must still clip the border at its original position.
[[nodiscard]] UI::UILogicalRect boxProjectionRect(
    UI::UILogicalRect box, const UI::UILogicalRect& clip) noexcept
{
    if (box.width > clip.width && box.x == clip.x && box.right() - box.x == clip.width)
    {
        box.width = clip.width;
    }
    if (box.height > clip.height && box.y == clip.y && box.bottom() - box.y == clip.height)
    {
        box.height = clip.height;
    }
    return box;
}

struct TransientTransformRange final {
    u32 begin = 0;
    u32 end = (std::numeric_limits<u32>::max)();
    UI::UILogicalRect viewportClip{};
    bool hasViewportClip = false;
    bool valid = false;
};

struct LayoutDebugOutlines final {
    const UI::UILayoutDebugEntry* selected = nullptr;
    const UI::UILayoutDebugEntry* excludedRoot = nullptr;
    u64 excludedEnd = (std::numeric_limits<u64>::max)();

    [[nodiscard]] bool excludes(const UI::UILayoutDebugEntry& entry) const noexcept
    {
        return excludedRoot != nullptr && entry.preorder >= excludedRoot->preorder &&
               entry.preorder < excludedEnd;
    }
};

[[nodiscard]] bool validLogicalCornerRadii(
    const UI::UILogicalCornerRadii& radii) noexcept
{
    return std::isfinite(radii.topLeft) && radii.topLeft >= 0.0F &&
           std::isfinite(radii.topRight) && radii.topRight >= 0.0F &&
           std::isfinite(radii.bottomRight) && radii.bottomRight >= 0.0F &&
           std::isfinite(radii.bottomLeft) && radii.bottomLeft >= 0.0F;
}

[[nodiscard]] bool validLinePaint(const UI::UICommittedPaintEntry& entry) noexcept
{
    if (entry.kind != UI::UICommittedPaintKind::SolidLine)
    {
        return zeroPoint(entry.lineStart) && zeroPoint(entry.lineEnd) &&
               entry.lineThickness == 0.0F;
    }
    if (!entry.cornerRadii.isZero() || entry.ellipseStrokeWidth != 0.0F ||
        !std::isfinite(entry.lineStart.x) || !std::isfinite(entry.lineStart.y) ||
        !std::isfinite(entry.lineEnd.x) || !std::isfinite(entry.lineEnd.y) ||
        !std::isfinite(entry.lineThickness) || entry.lineThickness <= 0.0F ||
        (entry.lineStart.x == entry.lineEnd.x && entry.lineStart.y == entry.lineEnd.y) ||
        entry.worldRect.width <= 0.0F || entry.worldRect.height <= 0.0F)
    {
        return false;
    }

    const double deltaX = static_cast<double>(entry.lineEnd.x) - entry.lineStart.x;
    const double deltaY = static_cast<double>(entry.lineEnd.y) - entry.lineStart.y;
    const double length = std::hypot(deltaX, deltaY);
    if (!std::isfinite(length) || length <= 0.0)
    {
        return false;
    }
    const double halfThickness = static_cast<double>(entry.lineThickness) * 0.5;
    const double extentX = std::abs(deltaY / length) * halfThickness;
    const double extentY = std::abs(deltaX / length) * halfThickness;
    const double requiredLeft =
        (std::min)(static_cast<double>(entry.lineStart.x),
                   static_cast<double>(entry.lineEnd.x)) - extentX;
    const double requiredTop =
        (std::min)(static_cast<double>(entry.lineStart.y),
                   static_cast<double>(entry.lineEnd.y)) - extentY;
    const double requiredRight =
        (std::max)(static_cast<double>(entry.lineStart.x),
                   static_cast<double>(entry.lineEnd.x)) + extentX;
    const double requiredBottom =
        (std::max)(static_cast<double>(entry.lineStart.y),
                   static_cast<double>(entry.lineEnd.y)) + extentY;
    const double envelopeRight = static_cast<double>(entry.worldRect.x) +
                                 static_cast<double>(entry.worldRect.width);
    const double envelopeBottom = static_cast<double>(entry.worldRect.y) +
                                  static_cast<double>(entry.worldRect.height);
    const double tolerance = (std::max)(
        1.0,
        (std::max)(static_cast<double>(entry.worldRect.width),
                   static_cast<double>(entry.worldRect.height))) * 1.0e-5;
    return std::isfinite(requiredLeft) && std::isfinite(requiredTop) &&
           std::isfinite(requiredRight) && std::isfinite(requiredBottom) &&
           requiredLeft >= static_cast<double>(entry.worldRect.x) - tolerance &&
           requiredTop >= static_cast<double>(entry.worldRect.y) - tolerance &&
           requiredRight <= envelopeRight + tolerance &&
           requiredBottom <= envelopeBottom + tolerance;
}

[[nodiscard]] bool validEllipsePaint(
    const UI::UICommittedPaintEntry& entry) noexcept
{
    if (entry.kind != UI::UICommittedPaintKind::SolidEllipse)
    {
        return entry.ellipseStrokeWidth == 0.0F;
    }
    return entry.cornerRadii.isZero() &&
           std::isfinite(entry.ellipseStrokeWidth) &&
           entry.ellipseStrokeWidth >= 0.0F;
}

[[nodiscard]] bool validImagePaint(const UI::UICommittedPaintEntry& entry) noexcept
{
    const UI::UIImageSource& source = entry.imageSource;
    const UI::UIImagePixelRect& sourcePixels = source.sourcePixels;
    const UI::UIImagePixelExtent& textureExtent = source.texturePixelExtent;
    const bool validSourceRect = textureExtent.width != 0 && textureExtent.height != 0 &&
                                 sourcePixels.width != 0 && sourcePixels.height != 0 &&
                                 sourcePixels.x <= textureExtent.width &&
                                 sourcePixels.y <= textureExtent.height &&
                                 sourcePixels.width <= textureExtent.width - sourcePixels.x &&
                                 sourcePixels.height <= textureExtent.height - sourcePixels.y;
    const bool validIntrinsicSize = std::isfinite(source.intrinsicLogicalSize.width) &&
                                    std::isfinite(source.intrinsicLogicalSize.height) &&
                                    source.intrinsicLogicalSize.width > 0.0F &&
                                    source.intrinsicLogicalSize.height > 0.0F;
    const bool validSampling = entry.imageSampling == UI::UIImageSampling::Linear ||
                               entry.imageSampling == UI::UIImageSampling::Nearest;
    const bool validProjection = [&entry]() noexcept {
        if (entry.imageBoundsProjection == UI::UICommittedImageBoundsProjection::Cover)
        {
            return entry.imageProjectionEnd.x == 0.0F && entry.imageProjectionEnd.y == 0.0F;
        }
        if (entry.imageBoundsProjection != UI::UICommittedImageBoundsProjection::SharedBoundary ||
            !std::isfinite(entry.imageProjectionEnd.x) || !std::isfinite(entry.imageProjectionEnd.y) ||
            entry.imageProjectionEnd.x < entry.worldRect.x || entry.imageProjectionEnd.y < entry.worldRect.y)
        {
            return false;
        }
        return entry.worldRect.width == entry.imageProjectionEnd.x - entry.worldRect.x &&
               entry.worldRect.height == entry.imageProjectionEnd.y - entry.worldRect.y;
    }();
    return entry.root.hasValue() && source.texture.hasValue() && validSourceRect &&
           validIntrinsicSize && validSampling && validProjection;
}

[[nodiscard]] bool validRoundedInset(const UI::UICommittedPaintEntry& fill,
                                     const UI::UICommittedPaintEntry* border) noexcept
{
    const float inset = fill.roundedBorderInset;
    if (!border || !(inset > 0.0F) || !std::isfinite(inset) ||
        border->kind != UI::UICommittedPaintKind::SolidQuad || border->cornerRadii.isZero() ||
        border->roundedBorderInset != 0.0F || fill.kind != UI::UICommittedPaintKind::SolidQuad ||
        border->rotationRadians != 0.0F || fill.rotationRadians != 0.0F ||
        border->gridPart != fill.gridPart || border->node != fill.node || border->root != fill.root ||
        border->layoutOrdinal != fill.layoutOrdinal || border->effectiveClip != fill.effectiveClip)
    {
        return false;
    }
    const auto& outer = border->worldRect;
    return outer.width > 2.0F * inset && outer.height > 2.0F * inset &&
           fill.worldRect == UI::UILogicalRect{outer.x + inset, outer.y + inset,
                                               outer.width - 2.0F * inset, outer.height - 2.0F * inset};
}

[[nodiscard]] Core::Status validatePaintView(UI::UICommittedPaintView paintView, usize& imageCount)
{
    imageCount = 0;
    const UI::UILogicalSize viewport = paintView.viewportSize();
    if (!std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
        viewport.width < 0.0F || viewport.height < 0.0F)
    {
        return invalidInput(
            "The committed UI logical viewport must be finite and non-negative");
    }

    const UI::UICommittedPaintEntry* previous = nullptr;
    for (const UI::UICommittedPaintEntry& entry : paintView.entries())
    {
        if (previous && entry.paintOrdinal <= previous->paintOrdinal)
        {
            return invalidInput(
                "Committed UI paint ordinals must be strictly increasing");
        }
        if (entry.gridPart != UI::UICommittedGridPart::None &&
            (entry.gridPart > UI::UICommittedGridPart::Bottom ||
             entry.kind != UI::UICommittedPaintKind::SolidQuad ||
             entry.rotationRadians != 0.0F ||
             (entry.gridPart != UI::UICommittedGridPart::Background &&
              (!entry.cornerRadii.isZero() || entry.roundedBorderInset != 0.0F ||
               entry.borderEdge != UI::UICommittedBorderEdge::None || entry.borderWidth != 0.0F))))
        {
            return invalidInput("UI grid parts require unrotated quads and only backgrounds may have borders or radii");
        }
        if (entry.borderEdge != UI::UICommittedBorderEdge::None || entry.borderWidth != 0.0F)
        {
            if (entry.borderEdge < UI::UICommittedBorderEdge::Top ||
                entry.borderEdge > UI::UICommittedBorderEdge::Right ||
                entry.kind != UI::UICommittedPaintKind::SolidQuad || !entry.cornerRadii.isZero() ||
                entry.rotationRadians != 0.0F || entry.roundedBorderInset != 0.0F ||
                !(entry.borderWidth > 0.0F) || entry.worldRect.width <= 2.0F * entry.borderWidth ||
                entry.worldRect.height <= 2.0F * entry.borderWidth)
            {
                return invalidInput("A UI border edge requires an unrotated square-cornered box with room for its inset");
            }
        }
        if (entry.roundedBorderInset != 0.0F && !validRoundedInset(entry, previous))
        {
            return invalidInput("A rounded UI fill must match the immediately preceding border");
        }
        previous = &entry;

        if (!validLogicalRect(entry.worldRect) ||
            !validLogicalRect(entry.effectiveClip))
        {
            return invalidInput(
                "Committed UI paint rectangles must be finite with non-negative extents");
        }
        if (!validPremultipliedColor(entry.solidFill))
        {
            return invalidInput(
                "Committed UI paint colors must use premultiplied RGBA8 channels");
        }
        const bool validKind = entry.kind == UI::UICommittedPaintKind::SolidQuad ||
                               entry.kind == UI::UICommittedPaintKind::SolidEllipse ||
                               entry.kind == UI::UICommittedPaintKind::SolidLine ||
                               entry.kind == UI::UICommittedPaintKind::Glyph ||
                               entry.kind == UI::UICommittedPaintKind::Image;
        if (!validKind || !validLogicalCornerRadii(entry.cornerRadii) ||
            (entry.kind != UI::UICommittedPaintKind::SolidQuad && !entry.cornerRadii.isZero()))
        {
            return invalidInput(
                "Committed UI paint kind and corner radii must be valid");
        }
        if (entry.followsGlyphRun &&
            (entry.kind != UI::UICommittedPaintKind::SolidQuad || !entry.cornerRadii.isZero() ||
             entry.rotationRadians != 0.0F || entry.borderEdge != UI::UICommittedBorderEdge::None ||
             entry.gridPart != UI::UICommittedGridPart::None || entry.roundedBorderInset != 0.0F ||
             !std::isfinite(entry.glyphRunOrigin.x) ||
             !std::isfinite(entry.glyphRunOrigin.y) || entry.glyphPixelSnap > UI::UITextPixelSnap::RunOrigin))
        {
            return invalidInput("Text decorations require a valid run and a square-cornered, axis-aligned solid quad");
        }
        if (!validLinePaint(entry))
        {
            return invalidInput(
                "Committed UI line geometry must be finite, non-degenerate, positive-width, and covered by its logical envelope");
        }
        if (!validEllipsePaint(entry))
        {
            return invalidInput(
                "Committed UI ellipse geometry and stroke width must be finite, non-negative, and exclusive to SolidEllipse paint");
        }
        if (entry.kind == UI::UICommittedPaintKind::Image)
        {
            if (!validImagePaint(entry))
            {
                return invalidInput(
                    "Committed UI image paint requires valid root, source geometry, intrinsic size, sampling, and bounds projection");
            }
            ++imageCount;
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateFramebufferViewport(
    const Render::UIPixelRect& viewport)
{
    if (viewport.x < 0 || viewport.y < 0)
    {
        return invalidInput(
            "The UI framebuffer viewport origin must be non-negative");
    }

    constexpr i64 MaxSignedExclusive =
        static_cast<i64>((std::numeric_limits<i32>::max)()) + 1;
    const i64 right = static_cast<i64>(viewport.x) + viewport.width;
    const i64 bottom = static_cast<i64>(viewport.y) + viewport.height;
    if (right > MaxSignedExclusive || bottom > MaxSignedExclusive)
    {
        return invalidInput(
            "The UI framebuffer viewport exceeds representable pixel coordinates");
    }
    return Core::success();
}

[[nodiscard]] Core::Result<PixelProjection> makeProjection(
    UI::UILogicalSize logicalViewport,
    const Render::UIPixelRect& framebufferViewport)
{
    PixelProjection projection{
        .scaleX = static_cast<double>(framebufferViewport.width) /
                  static_cast<double>(logicalViewport.width),
        .scaleY = static_cast<double>(framebufferViewport.height) /
                  static_cast<double>(logicalViewport.height),
        .viewportLeft = static_cast<double>(framebufferViewport.x),
        .viewportTop = static_cast<double>(framebufferViewport.y),
        .viewportRight = static_cast<double>(framebufferViewport.x) +
                         static_cast<double>(framebufferViewport.width),
        .viewportBottom = static_cast<double>(framebufferViewport.y) +
                          static_cast<double>(framebufferViewport.height),
    };
    if (!std::isfinite(projection.scaleX) ||
        !std::isfinite(projection.scaleY))
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "The UI logical-to-framebuffer scale is not finite");
    }
    return projection;
}

struct ProjectedAxis final {
    i32 origin = 0;
    u32 extent = 0;
};

struct ProjectedQuad final {
    Render::UIPixelRect bounds{};
    Render::UISolidQuadVertices vertices{};
};

[[nodiscard]] Core::Result<ProjectedAxis> projectAxis(
    float logicalOrigin,
    float logicalExtent,
    double scale,
    double pixelViewportStart,
    double pixelViewportEnd,
    bool clampToViewport,
    std::optional<float> sharedLogicalEnd = std::nullopt)
{
    const double logicalStart = static_cast<double>(logicalOrigin);
    // NineSlice patches carry their authored half-open end explicitly because
    // float(end - start) cannot always be reversed exactly by start + extent.
    const double logicalEnd = sharedLogicalEnd.has_value()
                                ? static_cast<double>(*sharedLogicalEnd)
                                : logicalStart + static_cast<double>(logicalExtent);
    const double projectedStart = pixelViewportStart + logicalStart * scale;
    const double projectedEnd = pixelViewportStart + logicalEnd * scale;
    if (!std::isfinite(projectedStart) || !std::isfinite(projectedEnd))
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A committed UI rectangle cannot be represented in framebuffer coordinates");
    }

    double roundedStart = sharedLogicalEnd.has_value()
                            ? std::round(projectedStart)
                            : std::floor(projectedStart);
    double roundedEnd = logicalExtent == 0.0F
                            ? roundedStart
                            : sharedLogicalEnd.has_value()
                                ? std::round(projectedEnd)
                                : std::ceil(projectedEnd);
    if (clampToViewport)
    {
        roundedStart = std::clamp(
            roundedStart, pixelViewportStart, pixelViewportEnd);
        roundedEnd = std::clamp(
            roundedEnd, pixelViewportStart, pixelViewportEnd);
    }
    if (roundedEnd < roundedStart)
    {
        roundedEnd = roundedStart;
    }

    constexpr double MinimumCoordinate =
        static_cast<double>((std::numeric_limits<i32>::min)());
    constexpr double MaximumCoordinateExclusive =
        static_cast<double>((std::numeric_limits<i32>::max)()) + 1.0;
    if (roundedStart < MinimumCoordinate || roundedStart > MaximumCoordinateExclusive ||
        roundedEnd < MinimumCoordinate || roundedEnd > MaximumCoordinateExclusive)
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A projected UI rectangle exceeds representable pixel coordinates");
    }
    const i64 integerStart = static_cast<i64>(roundedStart);
    const i64 integerEnd = static_cast<i64>(roundedEnd);
    const i64 integerExtent = integerEnd - integerStart;
    if (integerExtent < 0 ||
        integerExtent > static_cast<i64>((std::numeric_limits<u32>::max)()))
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A projected UI rectangle extent exceeds the pixel representation");
    }

    // The half-open viewport endpoint may be INT32_MAX + 1. It can only be the
    // origin of an empty interval, whose coordinate does not affect rendering.
    const i64 storedStart =
        integerStart > static_cast<i64>((std::numeric_limits<i32>::max)())
            ? static_cast<i64>((std::numeric_limits<i32>::max)())
            : integerStart;
    if (storedStart < static_cast<i64>((std::numeric_limits<i32>::min)()))
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A projected UI rectangle origin exceeds the pixel representation");
    }

    return ProjectedAxis{
        .origin = static_cast<i32>(storedStart),
        .extent = static_cast<u32>(integerExtent),
    };
}

[[nodiscard]] Core::Result<Render::UIPixelRect> projectRect(
    const UI::UILogicalRect& logicalRect,
    const PixelProjection& projection,
    std::optional<UI::UILogicalPoint> sharedLogicalEnd = std::nullopt,
    bool clampToViewport = true)
{
    auto horizontal = projectAxis(
        logicalRect.x,
        logicalRect.width,
        projection.scaleX,
        projection.viewportLeft,
        projection.viewportRight,
        clampToViewport,
        sharedLogicalEnd.has_value() ? std::optional<float>{sharedLogicalEnd->x} : std::nullopt);
    if (!horizontal)
    {
        return Core::failure(std::move(horizontal.error()));
    }
    auto vertical = projectAxis(
        logicalRect.y,
        logicalRect.height,
        projection.scaleY,
        projection.viewportTop,
        projection.viewportBottom,
        clampToViewport,
        sharedLogicalEnd.has_value() ? std::optional<float>{sharedLogicalEnd->y} : std::nullopt);
    if (!vertical)
    {
        return Core::failure(std::move(vertical.error()));
    }
    return Render::UIPixelRect{
        .x = horizontal->origin,
        .y = vertical->origin,
        .width = horizontal->extent,
        .height = vertical->extent,
    };
}

[[nodiscard]] UI::UILogicalPoint rotateLogicalPoint(
    UI::UILogicalPoint point, UI::UILogicalPoint pivot, float radians) noexcept
{
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    const float dx = point.x - pivot.x;
    const float dy = point.y - pivot.y;
    return {
        .x = pivot.x + cosine * dx - sine * dy,
        .y = pivot.y + sine * dx + cosine * dy,
    };
}

[[nodiscard]] Core::Result<ProjectedQuad> projectOrientedRect(
    const UI::UILogicalRect& rect,
    UI::UILogicalPoint pivot,
    float radians,
    const PixelProjection& projection)
{
    const std::array corners{
        rotateLogicalPoint({rect.x, rect.y}, pivot, radians),
        rotateLogicalPoint({rect.x + rect.width, rect.y}, pivot, radians),
        rotateLogicalPoint({rect.x + rect.width, rect.y + rect.height}, pivot, radians),
        rotateLogicalPoint({rect.x, rect.y + rect.height}, pivot, radians),
    };
    std::array<Render::UISubpixelPoint, 4> projected{};
    double minX = 0.0;
    double minY = 0.0;
    double maxX = 0.0;
    double maxY = 0.0;
    constexpr double minimum = static_cast<double>((std::numeric_limits<i32>::min)());
    constexpr double maximum = static_cast<double>((std::numeric_limits<i32>::max)());
    for (Core::usize index = 0; index < corners.size(); ++index)
    {
        const double x = projection.viewportLeft + static_cast<double>(corners[index].x) * projection.scaleX;
        const double y = projection.viewportTop + static_cast<double>(corners[index].y) * projection.scaleY;
        if (!std::isfinite(x) || !std::isfinite(y) || x < minimum || y < minimum || x >= maximum || y >= maximum)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Rotated UI geometry exceeds finite framebuffer coordinates");
        }
        projected[index] = {static_cast<float>(x), static_cast<float>(y)};
        if (index == 0)
        {
            minX = x;
            minY = y;
            maxX = x;
            maxY = y;
        }
        else
        {
            minX = (std::min)(minX, x);
            minY = (std::min)(minY, y);
            maxX = (std::max)(maxX, x);
            maxY = (std::max)(maxY, y);
        }
    }
    const double boundsLeft = std::floor(minX);
    const double boundsTop = std::floor(minY);
    const double boundsRight = std::ceil(maxX);
    const double boundsBottom = std::ceil(maxY);
    if (boundsRight > maximum || boundsBottom > maximum || boundsLeft < minimum || boundsTop < minimum)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Rotated UI AABB exceeds framebuffer coordinate representation");
    }
    return ProjectedQuad{
        {
            static_cast<i32>(boundsLeft),
            static_cast<i32>(boundsTop),
            static_cast<u32>(boundsRight - boundsLeft),
            static_cast<u32>(boundsBottom - boundsTop),
        },
        {projected[0], projected[1], projected[2], projected[3]},
    };
}

[[nodiscard]] Core::Result<ProjectedQuad> projectTextQuad(
    const UI::UILogicalRect& rect, UI::UILogicalPoint runOrigin,
    UI::UITextPixelSnap snap, const PixelProjection& projection)
{
    const double originX = projection.viewportLeft + runOrigin.x * projection.scaleX;
    const double originY = projection.viewportTop + runOrigin.y * projection.scaleY;
    const double offsetX = snap == UI::UITextPixelSnap::RunOrigin ? std::round(originX) - originX : 0.0;
    const double offsetY = snap != UI::UITextPixelSnap::None ? std::round(originY) - originY : 0.0;
    const double x0 = projection.viewportLeft + rect.x * projection.scaleX + offsetX;
    const double y0 = projection.viewportTop + rect.y * projection.scaleY + offsetY;
    const double x1 = x0 + rect.width * projection.scaleX;
    const double y1 = y0 + rect.height * projection.scaleY;
    constexpr double minimum = static_cast<double>((std::numeric_limits<i32>::min)());
    constexpr double maximum = static_cast<double>((std::numeric_limits<i32>::max)());
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1) ||
        x0 < minimum || y0 < minimum || x1 >= maximum || y1 >= maximum)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Text projection exceeds finite framebuffer coordinates");
    }
    // The integer AABB encloses the FLOAT vertices actually sent to the GPU.
    // It must never replace those vertices (floor/ceil used to stretch glyphs).
    const float left = static_cast<float>(x0);
    const float top = static_cast<float>(y0);
    const float right = static_cast<float>(x1);
    const float bottom = static_cast<float>(y1);
    if (right > maximum || bottom > maximum || left < minimum || top < minimum)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Text AABB exceeds framebuffer coordinate representation");
    }
    // The checked float edges truncate to exactly representable integers.
    // Adjust outward only on the fractional side, including below zero.
    const auto lower = [](float value) noexcept {
        const i32 pixel = static_cast<i32>(value);
        return pixel - (value < static_cast<float>(pixel));
    };
    const auto upper = [](float value) noexcept {
        const i32 pixel = static_cast<i32>(value);
        return pixel + (value > static_cast<float>(pixel));
    };
    const i32 boundsLeft = lower(left);
    const i32 boundsTop = lower(top);
    return ProjectedQuad{{boundsLeft, boundsTop,
                          static_cast<u32>(static_cast<i64>(upper(right)) - boundsLeft),
                          static_cast<u32>(static_cast<i64>(upper(bottom)) - boundsTop)},
                         {{left, top}, {right, top}, {right, bottom}, {left, bottom}}};
}

[[nodiscard]] Core::Result<ProjectedQuad> projectLine(
    UI::UILogicalPoint start, UI::UILogicalPoint end,
    float thickness, const PixelProjection& projection)
{
    struct DoublePoint final {
        double x = 0.0;
        double y = 0.0;
    };

    const double startX = static_cast<double>(start.x);
    const double startY = static_cast<double>(start.y);
    const double endX = static_cast<double>(end.x);
    const double endY = static_cast<double>(end.y);
    const double deltaX = endX - startX;
    const double deltaY = endY - startY;
    // Recognize the authored one-pixel width before rounding the two edges
    // independently to float. Their difference can otherwise miss 1 by an
    // ulp of the position. Snap only the normal, preserving cap positions
    // and the winding for either direction of travel.
    std::array<DoublePoint, 4> projected;
    if (deltaY == 0.0 && deltaX != 0.0 && thickness == static_cast<float>(1.0 / projection.scaleY))
    {
        const double x0 = projection.viewportLeft + startX * projection.scaleX;
        const double x1 = projection.viewportLeft + endX * projection.scaleX;
        const double row = std::floor(projection.viewportTop + startY * projection.scaleY);
        const double y0 = deltaX > 0.0 ? row : row + 1.0;
        const double y1 = deltaX > 0.0 ? row + 1.0 : row;
        projected = {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
    }
    else if (deltaX == 0.0 && deltaY != 0.0 && thickness == static_cast<float>(1.0 / projection.scaleX))
    {
        const double y0 = projection.viewportTop + startY * projection.scaleY;
        const double y1 = projection.viewportTop + endY * projection.scaleY;
        const double column = std::floor(projection.viewportLeft + startX * projection.scaleX);
        const double x0 = deltaY > 0.0 ? column + 1.0 : column;
        const double x1 = deltaY > 0.0 ? column : column + 1.0;
        projected = {{{x0, y0}, {x0, y1}, {x1, y1}, {x1, y0}}};
    }
    else
    {
        const double length = std::hypot(deltaX, deltaY);
        if (!std::isfinite(length) || length <= 0.0)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "A committed UI line is degenerate");
        }
        const double halfThickness = static_cast<double>(thickness) * 0.5;
        const double normalX = -deltaY / length * halfThickness;
        const double normalY = deltaX / length * halfThickness;
        const auto projectCorner = [&](double logicalX, double logicalY) noexcept {
            return DoublePoint{
                .x = projection.viewportLeft + logicalX * projection.scaleX,
                .y = projection.viewportTop + logicalY * projection.scaleY,
            };
        };
        projected = {projectCorner(startX - normalX, startY - normalY),
                     projectCorner(endX - normalX, endY - normalY),
                     projectCorner(endX + normalX, endY + normalY),
                     projectCorner(startX + normalX, startY + normalY)};
    }

    constexpr double MinimumCoordinate =
        static_cast<double>((std::numeric_limits<i32>::min)());
    constexpr double MaximumCoordinateExclusive =
        static_cast<double>((std::numeric_limits<i32>::max)()) + 1.0;
    std::array<Render::UISubpixelPoint, 4> points{};
    for (usize index = 0; index < projected.size(); ++index)
    {
        if (!std::isfinite(projected[index].x) ||
            !std::isfinite(projected[index].y) ||
            projected[index].x < MinimumCoordinate ||
            projected[index].x > MaximumCoordinateExclusive ||
            projected[index].y < MinimumCoordinate ||
            projected[index].y > MaximumCoordinateExclusive)
        {
            return Core::failure(
                Core::CoreErrorCode::InvalidArgument,
                "A UI line vertex exceeds representable framebuffer coordinates");
        }
        points[index] = Render::UISubpixelPoint{
            .x = projected[index].x == 0.0
                     ? 0.0F
                     : static_cast<float>(projected[index].x),
            .y = projected[index].y == 0.0
                     ? 0.0F
                     : static_cast<float>(projected[index].y),
        };
    }

    float minimumX = points[0].x;
    float minimumY = points[0].y;
    float maximumX = points[0].x;
    float maximumY = points[0].y;
    for (usize index = 1; index < points.size(); ++index)
    {
        minimumX = (std::min)(minimumX, points[index].x);
        minimumY = (std::min)(minimumY, points[index].y);
        maximumX = (std::max)(maximumX, points[index].x);
        maximumY = (std::max)(maximumY, points[index].y);
    }
    const double roundedLeft = std::floor(static_cast<double>(minimumX));
    const double roundedTop = std::floor(static_cast<double>(minimumY));
    const double roundedRight = std::ceil(static_cast<double>(maximumX));
    const double roundedBottom = std::ceil(static_cast<double>(maximumY));
    if (roundedLeft < MinimumCoordinate ||
        roundedTop < MinimumCoordinate ||
        roundedLeft > static_cast<double>((std::numeric_limits<i32>::max)()) ||
        roundedTop > static_cast<double>((std::numeric_limits<i32>::max)()) ||
        roundedRight > MaximumCoordinateExclusive ||
        roundedBottom > MaximumCoordinateExclusive ||
        roundedRight <= roundedLeft || roundedBottom <= roundedTop)
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A UI line AABB exceeds the pixel representation");
    }

    const i64 integerLeft = static_cast<i64>(roundedLeft);
    const i64 integerTop = static_cast<i64>(roundedTop);
    const i64 integerRight = static_cast<i64>(roundedRight);
    const i64 integerBottom = static_cast<i64>(roundedBottom);
    const i64 integerWidth = integerRight - integerLeft;
    const i64 integerHeight = integerBottom - integerTop;
    if (integerWidth > static_cast<i64>((std::numeric_limits<u32>::max)()) ||
        integerHeight > static_cast<i64>((std::numeric_limits<u32>::max)()))
    {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "A UI line extent exceeds the pixel representation");
    }

    return ProjectedQuad{
        .bounds =
            Render::UIPixelRect{
                .x = static_cast<i32>(integerLeft),
                .y = static_cast<i32>(integerTop),
                .width = static_cast<u32>(integerWidth),
                .height = static_cast<u32>(integerHeight),
            },
        .vertices =
            Render::UISolidQuadVertices{
                .topLeft = points[0],
                .topRight = points[1],
                .bottomRight = points[2],
                .bottomLeft = points[3],
            },
    };
}

[[nodiscard]] bool covers(
    const Render::UIPixelRect& outer,
    const Render::UIPixelRect& inner) noexcept
{
    const i64 outerRight = static_cast<i64>(outer.x) + outer.width;
    const i64 outerBottom = static_cast<i64>(outer.y) + outer.height;
    const i64 innerRight = static_cast<i64>(inner.x) + inner.width;
    const i64 innerBottom = static_cast<i64>(inner.y) + inner.height;
    return outer.x <= inner.x && outer.y <= inner.y &&
           outerRight >= innerRight && outerBottom >= innerBottom;
}

[[nodiscard]] u64 imageCacheHash(UI::UINodeId root, Core::AssetId asset) noexcept
{
    u64 hash = 14695981039346656037ULL;
    const auto append = [&hash](u8 byte) noexcept {
        hash ^= byte;
        hash *= 1099511628211ULL;
    };
    const auto appendU32 = [&append](u32 value) noexcept {
        for (u32 shift = 0; shift < 32; shift += 8)
        {
            append(static_cast<u8>((value >> shift) & 0xFFU));
        }
    };
    appendU32(root.ownerWindow().index());
    appendU32(root.ownerWindow().generation());
    appendU32(root.index());
    appendU32(root.generation());
    for (std::byte byte : asset.bytes())
    {
        append(std::to_integer<u8>(byte));
    }
    return hash;
}

[[nodiscard]] Core::Result<UIRenderImageResolutionCacheEntry*> resolveImageResource(
    const UI::UICommittedPaintEntry& entry, UIRenderImageBuildContext& context,
    u32& nextResourceOrdinal, UIRenderDisplayListBuildStatistics& statistics)
{
    if (!entry.root.hasValue() || !entry.imageSource.texture.hasValue())
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Committed UI image paint requires valid root and asset identities");
    }
    if (context.cache.empty())
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "UI image resolution cache capacity has been exhausted");
    }

    usize slot = static_cast<usize>(imageCacheHash(entry.root, entry.imageSource.texture) % context.cache.size());
    UIRenderImageResolutionCacheEntry* cacheEntry = nullptr;
    for (usize probe = 0; probe < context.cache.size(); ++probe)
    {
        UIRenderImageResolutionCacheEntry& candidate = context.cache[slot];
        if (candidate.state == UIRenderImageResolutionState::Empty)
        {
            cacheEntry = &candidate;
            candidate.root = entry.root;
            candidate.asset = entry.imageSource.texture;
            candidate.resourceOrdinal = nextResourceOrdinal++;
            break;
        }
        if (candidate.root == entry.root && candidate.asset == entry.imageSource.texture)
        {
            cacheEntry = &candidate;
            break;
        }
        if (++slot == context.cache.size())
        {
            slot = 0;
        }
    }
    if (cacheEntry == nullptr)
    {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "UI image resolution cache capacity has been exhausted");
    }
    if (cacheEntry->state != UIRenderImageResolutionState::Empty)
    {
        return cacheEntry;
    }

    const Render::Texture2DFrameResourceResolver* resolver =
        context.resolverLookup.find != nullptr
            ? context.resolverLookup.find(context.resolverLookup.userData, entry.root)
            : nullptr;
    if (resolver == nullptr || !resolver->hasValue() || context.resourceSink == nullptr)
    {
        cacheEntry->state = UIRenderImageResolutionState::MissingResolver;
        ++statistics.skippedImageMissingResolverCount;
        return cacheEntry;
    }
    auto resolution = resolver->resolve(resolver->userData, entry.imageSource.texture, *context.resourceSink);
    if (!resolution)
    {
        return Core::failure(std::move(resolution.error()));
    }
    if (!resolution->has_value())
    {
        cacheEntry->state = UIRenderImageResolutionState::Unavailable;
        ++statistics.skippedImageUnavailableCount;
        return cacheEntry;
    }
    if (!(**resolution).resource.hasValue() || (**resolution).pixelWidth == 0 || (**resolution).pixelHeight == 0)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "UI image resolver returned an invalid Texture2D frame resource");
    }
    cacheEntry->resolution = **resolution;
    cacheEntry->state = UIRenderImageResolutionState::Ready;
    ++statistics.resolvedImageResourceCount;
    return cacheEntry;
}

[[nodiscard]] float projectCornerRadius(
    float logicalRadius,
    const PixelProjection& projection,
    const Render::UIPixelRect& bounds) noexcept
{
    if (!(logicalRadius > 0.0F) || bounds.empty())
    {
        return 0.0F;
    }
    const double projected = static_cast<double>(logicalRadius) *
                             (std::min)(projection.scaleX, projection.scaleY);
    const float maximum = static_cast<float>((std::min)(bounds.width, bounds.height)) * 0.5F;
    return (std::min)(static_cast<float>(projected), maximum);
}

[[nodiscard]] Render::UIPixelCornerRadii projectCornerRadii(
    const UI::UILogicalCornerRadii& logicalRadii,
    const PixelProjection& projection,
    const Render::UIPixelRect& bounds) noexcept
{
    return {
        .topLeft = projectCornerRadius(logicalRadii.topLeft, projection, bounds),
        .topRight = projectCornerRadius(logicalRadii.topRight, projection, bounds),
        .bottomRight = projectCornerRadius(logicalRadii.bottomRight, projection, bounds),
        .bottomLeft = projectCornerRadius(logicalRadii.bottomLeft, projection, bounds),
    };
}

// The outer box has already been projected, including any transient offset.
// Snap the thickness once per axis, keeping at least one interior pixel.
[[nodiscard]] u32 borderPixels(float inset, u32 extent, double scale) noexcept
{
    if (extent < 3) { return 0; }
    return static_cast<u32>(std::clamp(std::round(inset * scale), 1.0,
                                       static_cast<double>((extent - 1) / 2)));
}

struct ProjectedBorder final {
    UI::UILogicalRect box{};
    float width = 0.0F;
    Render::UIPixelRect outer{};
    u32 dx = 0;
    u32 dy = 0;

    void setThickness(float inset, const PixelProjection& projection) noexcept
    {
        width = inset;
        dx = borderPixels(inset, outer.width, projection.scaleX);
        dy = borderPixels(inset, outer.height, projection.scaleY);
    }

    [[nodiscard]] Render::UIPixelRect edge(UI::UICommittedBorderEdge side) const noexcept
    {
        // Preserve the authored bevel: top/left first, then bottom/right.
        // The half-open far edge may be INT32_MAX + 1. Offset in i64.
        const auto offset = [](i32 start, u32 distance) {
            return static_cast<i32>(static_cast<i64>(start) + distance);
        };
        using enum UI::UICommittedBorderEdge;
        switch (side)
        {
        case Top: return {outer.x, outer.y, outer.width, dy};
        case Left: return {outer.x, offset(outer.y, dy), dx, outer.height - dy};
        case Bottom:
            if (dy == 0) { return {}; }
            return {outer.x, offset(outer.y, outer.height - dy), outer.width, dy};
        case Right:
            if (dx == 0) { return {}; }
            return {offset(outer.x, outer.width - dx), outer.y, dx, outer.height - dy};
        case None: return {};
        }
        return {};
    }
};

// Translate the committed far edge just like the next cell's origin. Adding
// the extent after translation can put the two sides of a cut a pixel apart.
[[nodiscard]] UI::UILogicalPoint gridEnd(
    const UI::UILogicalRect& rect, bool moved, UI::UILogicalPoint offset) noexcept
{
    const UI::UILogicalPoint end{rect.right(), rect.bottom()};
    return moved ? UI::UILogicalPoint{end.x + offset.x, end.y + offset.y} : end;
}

// A grid has one trailing rule per axis, so it can use the whole extent
// of a narrow cell. Only the bottom rule paints the bottom-right corner.
[[nodiscard]] u32 gridRulePixels(u32 extent, double scale) noexcept
{
    return extent == 0 ? 0 : static_cast<u32>(std::clamp(std::round(scale), 1.0, static_cast<double>(extent)));
}

void insetRoundedBox(Render::UIPixelRect& bounds, Render::UIPixelCornerRadii& radii,
                     float inset, const PixelProjection& projection) noexcept
{
    const u32 dx = borderPixels(inset, bounds.width, projection.scaleX);
    const u32 dy = borderPixels(inset, bounds.height, projection.scaleY);
    bounds.x += static_cast<i32>(dx);
    bounds.y += static_cast<i32>(dy);
    bounds.width -= 2 * dx;
    bounds.height -= 2 * dy;

    const float radiusInset = static_cast<float>((std::min)(dx, dy));
    const float maximum = static_cast<float>((std::min)(bounds.width, bounds.height)) * 0.5F;
    const auto inner = [=](float radius) { return std::clamp(radius - radiusInset, 0.0F, maximum); };
    radii = {inner(radii.topLeft), inner(radii.topRight), inner(radii.bottomRight), inner(radii.bottomLeft)};
}

[[nodiscard]] float projectEllipseStrokeWidth(
    float logicalStrokeWidth,
    const PixelProjection& projection,
    const Render::UIPixelRect& bounds) noexcept
{
    if (!(logicalStrokeWidth > 0.0F) || bounds.empty())
    {
        return 0.0F;
    }
    const double projected = static_cast<double>(logicalStrokeWidth) *
                             (std::min)(projection.scaleX, projection.scaleY);
    const float maximum =
        static_cast<float>((std::min)(bounds.width, bounds.height)) * 0.5F;
    return (std::min)(static_cast<float>(projected), maximum);
}

[[nodiscard]] Core::Status addDebugOutline(
    Render::UIDisplayListBuilder& builder,
    const UI::UILogicalRect& logicalRect,
    const PixelProjection& projection,
    Render::UIPremultipliedRgba8 color,
    float logicalThickness,
    u64& nextPaintOrdinal,
    const std::optional<Render::UIPixelRect>& exclusion,
    UIRenderDisplayListBuildStatistics& statistics)
{
    if (!validLogicalRect(logicalRect) || logicalRect.width <= 0.0F || logicalRect.height <= 0.0F)
    {
        return Core::success();
    }
    auto projected = projectRect(logicalRect, projection);
    if (!projected || projected->empty())
    {
        return projected ? Core::success() : Core::failure(std::move(projected.error()));
    }

    const Render::UIPixelRect outer = *projected;
    const auto submitPart = [&](const Render::UIPixelRect& part) -> Core::Status {
        if (part.empty())
        {
            return Core::success();
        }
        if (nextPaintOrdinal > (std::numeric_limits<u32>::max)())
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "UI layout debug overlay paint ordinal capacity was exceeded");
        }
        Core::Status status = builder.addSolidQuad({
            .paintOrdinal = static_cast<u32>(nextPaintOrdinal++),
            .bounds = part,
            .color = color,
        });
        if (status)
        {
            ++statistics.submittedLayoutDebugQuadCount;
        }
        return status;
    };
    // Overlay quads carry the highest paint ordinals and no clip, so without an
    // explicit exclusion they would paint across the debugger window that owns
    // them. Split along the part's longer axis, which yields at most two pieces
    // and stays exact for outline strips: a strip is 1-2px on its short axis
    // while the excluded window is hundreds of px, so the excluded band always
    // spans the strip completely on that axis.
    const auto addPart = [&](const Render::UIPixelRect& part) -> Core::Status {
        if (part.empty())
        {
            return Core::success();
        }
        if (!exclusion.has_value() || exclusion->empty())
        {
            return submitPart(part);
        }
        const i64 partLeft = part.x;
        const i64 partTop = part.y;
        const i64 partRight = partLeft + part.width;
        const i64 partBottom = partTop + part.height;
        const i64 blockLeft = exclusion->x;
        const i64 blockTop = exclusion->y;
        const i64 blockRight = blockLeft + exclusion->width;
        const i64 blockBottom = blockTop + exclusion->height;
        if (partRight <= blockLeft || partLeft >= blockRight ||
            partBottom <= blockTop || partTop >= blockBottom)
        {
            return submitPart(part);
        }
        if (part.width >= part.height)
        {
            const Render::UIPixelRect before{
                .x = part.x,
                .y = part.y,
                .width = static_cast<u32>((std::max)(i64{0}, blockLeft - partLeft)),
                .height = part.height,
            };
            const Render::UIPixelRect after{
                .x = static_cast<i32>((std::max)(partLeft, blockRight)),
                .y = part.y,
                .width = static_cast<u32>((std::max)(i64{0}, partRight - (std::max)(partLeft, blockRight))),
                .height = part.height,
            };
            if (Core::Status status = submitPart(before); !status)
            {
                return status;
            }
            return submitPart(after);
        }
        const Render::UIPixelRect above{
            .x = part.x,
            .y = part.y,
            .width = part.width,
            .height = static_cast<u32>((std::max)(i64{0}, blockTop - partTop)),
        };
        const Render::UIPixelRect below{
            .x = part.x,
            .y = static_cast<i32>((std::max)(partTop, blockBottom)),
            .width = part.width,
            .height = static_cast<u32>((std::max)(i64{0}, partBottom - (std::max)(partTop, blockBottom))),
        };
        if (Core::Status status = submitPart(above); !status)
        {
            return status;
        }
        return submitPart(below);
    };
    const double projectedThickness = static_cast<double>(logicalThickness) *
                                      (std::min)(projection.scaleX, projection.scaleY);
    const double maximumThickness = static_cast<double>((std::min)(outer.width, outer.height));
    const u32 thickness = static_cast<u32>(
        (std::min)(maximumThickness, (std::max)(1.0, std::ceil(projectedThickness))));
    if (static_cast<u64>(outer.width) <= static_cast<u64>(thickness) * 2U ||
        static_cast<u64>(outer.height) <= static_cast<u64>(thickness) * 2U)
    {
        return addPart(outer);
    }

    const Render::UIPixelRect innerRect{
        .x = static_cast<i32>(static_cast<i64>(outer.x) + thickness),
        .y = static_cast<i32>(static_cast<i64>(outer.y) + thickness),
        .width = outer.width - thickness * 2U,
        .height = outer.height - thickness * 2U,
    };
    const i64 outerRight = static_cast<i64>(outer.x) + outer.width;
    const i64 outerBottom = static_cast<i64>(outer.y) + outer.height;
    const i64 innerRight = static_cast<i64>(innerRect.x) + innerRect.width;
    const i64 innerBottom = static_cast<i64>(innerRect.y) + innerRect.height;
    const std::array<Render::UIPixelRect, 4> parts{
        Render::UIPixelRect{.x = outer.x, .y = outer.y, .width = outer.width,
                            .height = static_cast<u32>((std::max)(i64{0},
                                static_cast<i64>(innerRect.y) - static_cast<i64>(outer.y)))},
        Render::UIPixelRect{.x = outer.x, .y = static_cast<i32>(innerBottom),
                            .width = outer.width,
                            .height = static_cast<u32>((std::max)(i64{0}, outerBottom - innerBottom))},
        Render::UIPixelRect{.x = outer.x, .y = innerRect.y,
                            .width = static_cast<u32>((std::max)(i64{0},
                                static_cast<i64>(innerRect.x) - static_cast<i64>(outer.x))),
                            .height = innerRect.height},
        Render::UIPixelRect{.x = static_cast<i32>(innerRight), .y = innerRect.y,
                            .width = static_cast<u32>((std::max)(i64{0}, outerRight - innerRight)),
                            .height = innerRect.height},
    };
    for (const Render::UIPixelRect& part : parts)
    {
        Core::Status status = addPart(part);
        if (!status)
        {
            return status;
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateLayoutDebugOverlay(
    UI::UICommittedPaintView paintView,
    const UIRenderLayoutDebugOverlay& overlay,
    TransientTransformRange& transformRange,
    LayoutDebugOutlines& outlines)
{
    transformRange = {};
    outlines = {};
    const bool hasTransientTransform =
        overlay.options.transientTransformRoot.hasValue();
    if (!std::isfinite(overlay.options.transientTransformOffset.x) ||
        !std::isfinite(overlay.options.transientTransformOffset.y))
    {
        return invalidInput(
            "The UI layout debug transient transform offset must be finite");
    }
    if (!hasTransientTransform &&
        (overlay.options.transientTransformOffset.x != 0.0F ||
         overlay.options.transientTransformOffset.y != 0.0F))
    {
        return invalidInput(
            "The UI layout debug transient transform offset requires a root node");
    }
    if (hasTransientTransform && !overlay.options.enabled)
    {
        return invalidInput(
            "The UI layout debug transient transform requires an enabled overlay");
    }
    if (!overlay.options.enabled)
    {
        return Core::success();
    }
    if (overlay.snapshot.viewportSize() != paintView.viewportSize() ||
        overlay.snapshot.structureRevision() != paintView.structureRevision() ||
        overlay.snapshot.layoutRevision() != paintView.layoutRevision())
    {
        return invalidInput(
            "The UI layout debug snapshot must match the committed paint revision and viewport");
    }
    const auto entries = overlay.snapshot.entries();
    const auto validEntry = [](const UI::UILayoutDebugEntry& entry) noexcept {
        return entry.node.hasValue() && validLogicalRect(entry.localRect) &&
               validLogicalRect(entry.worldRect) && validLogicalRect(entry.effectiveClip) &&
               validLogicalRect(entry.contentPlacement.contentBox);
    };
    const auto invalidGeometry = [] {
        return invalidInput(
            "UI layout debug entries require valid node identities and finite non-negative geometry");
    };
    const auto findRoot = [entries](UI::UINodeId node) -> const UI::UILayoutDebugEntry* {
        if (!node.hasValue())
        {
            return nullptr;
        }
        const auto it = std::ranges::find(entries, node, &UI::UILayoutDebugEntry::node);
        return it == entries.end() ? nullptr : &*it;
    };
    const auto* root = findRoot(overlay.options.transientTransformRoot);
    const auto* excluded = overlay.options.excludedSubtreeRoot == overlay.options.transientTransformRoot
        ? root : findRoot(overlay.options.excludedSubtreeRoot);
    outlines.excludedRoot = excluded;
    if (root == nullptr && excluded == nullptr && !overlay.options.selectedNode.hasValue())
    {
        if (!std::ranges::all_of(entries, validEntry))
        {
            return invalidGeometry();
        }
    }
    else
    {
        // A sibling ending either subtree can precede its root in borrowed storage.
        // Resolve both ranges and the selection while validating the entire view.
        for (const UI::UILayoutDebugEntry& entry : entries)
        {
            if (!validEntry(entry))
            {
                return invalidGeometry();
            }
            if (entry.node == overlay.options.selectedNode)
            {
                outlines.selected = &entry;
            }
            if (excluded != nullptr && entry.preorder > excluded->preorder && entry.depth <= excluded->depth)
            {
                outlines.excludedEnd = (std::min)(outlines.excludedEnd, static_cast<u64>(entry.preorder));
            }
            if (root == nullptr)
            {
                continue;
            }
            if (!transformRange.hasViewportClip && entry.depth == 0U)
            {
                // All top-level roots share the fixed window clip.
                transformRange.viewportClip = entry.effectiveClip;
                transformRange.hasViewportClip = true;
            }
            if (entry.preorder > root->preorder && entry.depth <= root->depth)
            {
                transformRange.end = (std::min)(transformRange.end, entry.preorder);
            }
        }
    }
    if (hasTransientTransform)
    {
        if (root == nullptr)
        {
            return invalidInput(
                "The UI layout debug transient transform root must exist in the committed snapshot");
        }
        transformRange.begin = root->preorder;
        transformRange.valid = true;
    }
    return Core::success();
}

[[nodiscard]] Core::Status appendLayoutDebugOverlay(
    Render::UIDisplayListBuilder& builder,
    const PixelProjection& projection,
    const UIRenderLayoutDebugOverlay& overlay,
    const LayoutDebugOutlines& outlines,
    const UI::UICommittedPaintView& paintView,
    UIRenderDisplayListBuildStatistics& statistics)
{
    if (!overlay.options.enabled || overlay.snapshot.empty())
    {
        return Core::success();
    }

    // validatePaintView guarantees strict order, including pruned or unresolved
    // entries. Widen before adding so an exhausted ordinal cannot wrap to zero.
    const auto paint = paintView.entries();
    u64 nextPaintOrdinal = paint.empty() ? 0 : static_cast<u64>(paint.back().paintOrdinal) + 1U;
    const auto* excludedRoot = outlines.excludedRoot;
    // Keep every outline out of the excluded window's screen area. Subtree
    // exclusion alone only suppresses that subtree's own outlines; other nodes
    // would still draw across it because overlay quads are unclipped.
    std::optional<Render::UIPixelRect> exclusionArea{};
    if (excludedRoot != nullptr &&
        excludedRoot->effectiveVisibility == UI::UIVisibility::Visible &&
        validLogicalRect(excludedRoot->worldRect) && excludedRoot->worldRect.width > 0.0F &&
        excludedRoot->worldRect.height > 0.0F)
    {
        auto projectedExclusion = projectRect(excludedRoot->worldRect, projection);
        if (!projectedExclusion)
        {
            return Core::failure(std::move(projectedExclusion.error()));
        }
        if (!projectedExclusion->empty())
        {
            exclusionArea = *projectedExclusion;
        }
    }
    if (overlay.options.showAllVisibleBounds)
    {
        for (const UI::UILayoutDebugEntry& entry : overlay.snapshot.entries())
        {
            if (outlines.excludes(entry) || entry.effectiveVisibility != UI::UIVisibility::Visible)
            {
                continue;
            }
            Core::Status status = addDebugOutline(
                builder, entry.worldRect, projection,
                Render::UIPremultipliedRgba8{
                    .red = 29, .green = 54, .blue = 92, .alpha = 92},
                1.0F, nextPaintOrdinal, exclusionArea, statistics);
            if (!status)
            {
                return status;
            }
        }
    }
    const auto* selected = outlines.selected;
    if (selected == nullptr || outlines.excludes(*selected))
    {
        return Core::success();
    }
    ++statistics.layoutDebugSelectedEntryCount;

    Core::Status status = addDebugOutline(
        builder, selected->worldRect, projection,
        Render::UIPremultipliedRgba8{.red = 40, .green = 235, .blue = 255, .alpha = 255},
        2.0F, nextPaintOrdinal, exclusionArea, statistics);
    if (!status)
    {
        return status;
    }
    status = addDebugOutline(
        builder, selected->contentPlacement.contentBox, projection,
        Render::UIPremultipliedRgba8{.red = 63, .green = 216, .blue = 108, .alpha = 230},
        1.0F, nextPaintOrdinal, exclusionArea, statistics);
    if (!status)
    {
        return status;
    }
    return addDebugOutline(
        builder, selected->effectiveClip, projection,
        Render::UIPremultipliedRgba8{.red = 230, .green = 171, .blue = 45, .alpha = 230},
        1.0F, nextPaintOrdinal, exclusionArea, statistics);
}

} // namespace

Core::Result<UIRenderDisplayListBuild> buildUIDisplayList(
    Render::UIDisplayListBuilder& builder,
    UI::UICommittedPaintView paintView,
    UIRenderViewportMapping mapping,
    UIRenderImageBuildContext imageContext,
    UIRenderLayoutDebugOverlay layoutDebugOverlay)
{
    TINA_TRACE_ZONE("Runtime.UI.BuildDisplayList.Convert");
    Core::Status beginStatus = builder.beginFrame();
    if (!beginStatus)
    {
        return Core::failure(std::move(beginStatus.error()));
    }
    auto rollback = Core::makeScopeExit(
        [&builder]() noexcept { builder.rollback(); });

    usize imageCount = 0;
    Core::Status paintStatus = validatePaintView(paintView, imageCount);
    if (!paintStatus)
    {
        return Core::failure(std::move(paintStatus.error()));
    }
    Core::Status framebufferStatus =
        validateFramebufferViewport(mapping.framebufferViewport);
    if (!framebufferStatus)
    {
        return Core::failure(std::move(framebufferStatus.error()));
    }
    TransientTransformRange transformRange;
    LayoutDebugOutlines outlines;
    Core::Status layoutDebugStatus = validateLayoutDebugOverlay(
        paintView, layoutDebugOverlay, transformRange, outlines);
    if (!layoutDebugStatus)
    {
        return Core::failure(std::move(layoutDebugStatus.error()));
    }

    UIRenderDisplayListBuildStatistics statistics{
        .sourcePaintEntryCount = paintView.size(),
        .sourceLayoutDebugEntryCount = layoutDebugOverlay.snapshot.size(),
    };
    const UI::UILogicalSize logicalViewport = paintView.viewportSize();
    if (logicalViewport.width == 0.0F || logicalViewport.height == 0.0F ||
        mapping.framebufferViewport.empty())
    {
        auto committed = builder.commit();
        if (!committed)
        {
            return Core::failure(std::move(committed.error()));
        }
        rollback.release();
        return UIRenderDisplayListBuild{
            .displayList = *committed,
            .statistics = statistics,
        };
    }

    auto projection = makeProjection(logicalViewport, mapping.framebufferViewport);
    if (!projection)
    {
        return Core::failure(std::move(projection.error()));
    }

    // Each image contributes at most one key. Keep the load at or below 50%
    // when capacity permits, and probe only slots reset for this build.
    if (imageCount <= imageContext.cache.size() / 2)
    {
        imageContext.cache = imageContext.cache.first(imageCount * 2);
    }
    for (UIRenderImageResolutionCacheEntry& entry : imageContext.cache)
    {
        // Probes check state before keys, and only Ready exposes a resolution.
        entry.state = UIRenderImageResolutionState::Empty;
    }
    u32 nextImageResourceOrdinal = 0;
    std::optional<UI::UILogicalRect> previousClip;
    bool previousGridClip = false;
    bool previousClipMoved = false;
    Render::UIPixelRect projectedClip{};
    // Fixed cache slots stay put until this build ends. NineSlice patches can
    // reuse the last lookup (including misses) without hashing the key again.
    const UIRenderImageResolutionCacheEntry* lastImage = nullptr;
    ProjectedBorder lastBorder;
    ProjectedBorder lastCell;
    ProjectedBorder cellBorder;
    bool lastCellMoved = false;
    // Only a validated border/fill pair may reuse the preceding projection.
    Render::UIPixelRect boundsValue{};
    Render::UIPixelCornerRadii cornerRadii{};
    for (const UI::UICommittedPaintEntry& entry : paintView.entries())
    {
        const bool transientTransform =
            transformRange.valid && entry.layoutOrdinal >= transformRange.begin &&
            entry.layoutOrdinal < transformRange.end;
        // Keep the committed entry borrowed. Only transform geometry used by this primitive.
        const auto offset = layoutDebugOverlay.options.transientTransformOffset;
        const auto transformPoint = [transientTransform, offset](UI::UILogicalPoint point) noexcept {
            return transientTransform ? UI::UILogicalPoint{point.x + offset.x, point.y + offset.y} : point;
        };
        const bool solidLine = entry.kind == UI::UICommittedPaintKind::SolidLine;
        const bool grid = entry.gridPart != UI::UICommittedGridPart::None;
        auto worldRect = entry.worldRect;
        if (entry.kind == UI::UICommittedPaintKind::SolidQuad && !grid &&
            !entry.followsGlyphRun && entry.rotationRadians == 0.0F)
        {
            // Compare in the original layout space, before moving either origin.
            worldRect = boxProjectionRect(worldRect, entry.effectiveClip);
        }
        if (transientTransform) { worldRect = translatedRect(worldRect, offset); }
        std::optional<Render::UISolidQuadVertices> explicitVertices;
        if ((entry.kind == UI::UICommittedPaintKind::Glyph || entry.followsGlyphRun) &&
            entry.worldRect.width > 0.0F && entry.worldRect.height > 0.0F)
        {
            auto projected = projectTextQuad(
                worldRect, transformPoint(entry.glyphRunOrigin), entry.glyphPixelSnap, *projection);
            if (!projected) { return Core::failure(projected.error()); }
            // A very narrow selection can collapse at float precision. Submit
            // empty bounds for pruning instead of a degenerate explicit quad.
            boundsValue = {};
            const auto& vertices = projected->vertices;
            if (!entry.followsGlyphRun || (vertices.topLeft.x < vertices.topRight.x &&
                                          vertices.topLeft.y < vertices.bottomLeft.y))
            {
                boundsValue = projected->bounds;
                explicitVertices = vertices;
            }
        }
        else if (solidLine)
        {
            auto start = transformPoint(entry.lineStart);
            auto end = transformPoint(entry.lineEnd);
            if (entry.rotationRadians != 0.0F)
            {
                const auto pivot = transformPoint(entry.rotationPivot);
                start = rotateLogicalPoint(start, pivot, entry.rotationRadians);
                end = rotateLogicalPoint(end, pivot, entry.rotationRadians);
            }
            auto projected = projectLine(start, end, entry.lineThickness, *projection);
            if (!projected)
            {
                return Core::failure(std::move(projected.error()));
            }
            boundsValue = projected->bounds;
            explicitVertices = projected->vertices;
        }
        else if (entry.rotationRadians != 0.0F &&
                 (entry.kind == UI::UICommittedPaintKind::SolidQuad ||
                  entry.kind == UI::UICommittedPaintKind::Image))
        {
            auto projected = projectOrientedRect(
                worldRect, transformPoint(entry.rotationPivot), entry.rotationRadians, *projection);
            if (!projected)
            {
                return Core::failure(std::move(projected.error()));
            }
            boundsValue = projected->bounds;
            explicitVertices = projected->vertices;
        }
        else if (entry.roundedBorderInset > 0.0F)
        {
            // A validated pair shares the outer projection, including on a grid.
            insetRoundedBox(boundsValue, cornerRadii, entry.roundedBorderInset, *projection);
        }
        else if (grid)
        {
            // Equal translated origins and extents need not have equal far edges.
            if (lastCell.box != entry.worldRect || lastCellMoved != transientTransform)
            {
                auto cell = projectRect(worldRect, *projection, gridEnd(entry.worldRect, transientTransform, offset), false);
                if (!cell) { return Core::failure(std::move(cell.error())); }
                lastCellMoved = transientTransform;
                lastCell = {.box = entry.worldRect, .outer = *cell,
                            .dx = gridRulePixels(cell->width, projection->scaleX),
                            .dy = gridRulePixels(cell->height, projection->scaleY)};
            }
            if (entry.borderEdge != UI::UICommittedBorderEdge::None)
            {
                // The bevel and the trailing rules can have different thicknesses.
                if (cellBorder.outer != lastCell.outer || cellBorder.width != entry.borderWidth)
                {
                    cellBorder.outer = lastCell.outer;
                    cellBorder.setThickness(entry.borderWidth, *projection);
                }
                boundsValue = cellBorder.edge(entry.borderEdge);
            }
            else if (entry.gridPart == UI::UICommittedGridPart::Background)
            {
                boundsValue = lastCell.outer;
            }
            else
            {
                boundsValue = lastCell.edge(entry.gridPart == UI::UICommittedGridPart::Right
                                                ? UI::UICommittedBorderEdge::Right
                                                : UI::UICommittedBorderEdge::Bottom);
            }
        }
        else if (entry.borderEdge != UI::UICommittedBorderEdge::None)
        {
            // Key on transformed geometry only. Each edge retains its own color and scissor.
            if (lastBorder.width != entry.borderWidth || lastBorder.box != worldRect)
            {
                auto outer = projectRect(worldRect, *projection, std::nullopt, false);
                if (!outer) { return Core::failure(std::move(outer.error())); }
                lastBorder = {.box = worldRect, .outer = *outer};
                lastBorder.setThickness(entry.borderWidth, *projection);
            }
            boundsValue = lastBorder.edge(entry.borderEdge);
        }
        else
        {
            std::optional<UI::UILogicalPoint> sharedBoundsEnd;
            if (entry.kind == UI::UICommittedPaintKind::Image &&
                entry.imageBoundsProjection == UI::UICommittedImageBoundsProjection::SharedBoundary)
            {
                sharedBoundsEnd = transformPoint(entry.imageProjectionEnd);
            }
            auto bounds = projectRect(worldRect, *projection, sharedBoundsEnd, false);
            if (!bounds)
            {
                return Core::failure(std::move(bounds.error()));
            }
            boundsValue = *bounds;
        }
        // Local clips move with the subtree, but the window viewport stays fixed.
        const bool moveClip = transientTransform &&
            (!transformRange.hasViewportClip || entry.effectiveClip != transformRange.viewportClip);
        // Glyph runs and NineSlice patches often share a clip. Only the
        // projection is shared; coverage still depends on this command's bounds.
        // The fixed header and scrolling body must meet at the same pixel.
        if (previousClip != entry.effectiveClip || previousGridClip != grid || previousClipMoved != moveClip)
        {
            const auto effectiveClip = moveClip ? translatedRect(entry.effectiveClip, offset) : entry.effectiveClip;
            auto clip = grid ? projectRect(effectiveClip, *projection, gridEnd(entry.effectiveClip, moveClip, offset))
                             : projectRect(effectiveClip, *projection);
            if (!clip)
            {
                return Core::failure(std::move(clip.error()));
            }
            previousClip = entry.effectiveClip;
            previousGridClip = grid;
            previousClipMoved = moveClip;
            projectedClip = *clip;
        }

        std::optional<Render::UIPixelRect> submittedClip;
        if (!boundsValue.empty() && covers(projectedClip, boundsValue))
        {
            ++statistics.redundantClipElisionCount;
        } else if (!boundsValue.empty())
        {
            submittedClip = projectedClip;
        }

        const Render::UIPremultipliedRgba8 color{
            .red = entry.solidFill.red,
            .green = entry.solidFill.green,
            .blue = entry.solidFill.blue,
            .alpha = entry.solidFill.alpha,
        };
        if (entry.kind == UI::UICommittedPaintKind::Glyph && entry.atlasWidth > 0 && entry.atlasHeight > 0)
        {
            Core::Status addStatus = builder.addGlyphQuad({
                .paintOrdinal = entry.paintOrdinal,
                .bounds = boundsValue,
                .color = color,
                .atlasUv =
                    Render::UIPixelRect{
                        .x = static_cast<i32>(entry.atlasX),
                        .y = static_cast<i32>(entry.atlasY),
                        .width = entry.atlasWidth,
                        .height = entry.atlasHeight,
                    },
                .atlasPage = entry.atlasPage,
                .imageKind = static_cast<Render::UIGlyphImageKind>(entry.glyphImageKind),
                .distanceRange = entry.glyphDistanceRange,
                .vertices = explicitVertices,
                .effectiveClip = submittedClip,
                .blendMode = entry.blendMode,
            });
            if (!addStatus)
            {
                return Core::failure(std::move(addStatus.error()));
            }
            ++statistics.submittedGlyphCount;
        }
        else if (entry.kind == UI::UICommittedPaintKind::Image)
        {
            if (lastImage == nullptr || lastImage->asset != entry.imageSource.texture ||
                lastImage->root != entry.root)
            {
                auto cached = resolveImageResource(entry, imageContext, nextImageResourceOrdinal, statistics);
                if (!cached)
                {
                    return Core::failure(std::move(cached.error()));
                }
                lastImage = *cached;
            }
            if (lastImage->state != UIRenderImageResolutionState::Ready)
            {
                continue;
            }
            const auto& resolution = lastImage->resolution;
            if (resolution.pixelWidth != entry.imageSource.texturePixelExtent.width ||
                resolution.pixelHeight != entry.imageSource.texturePixelExtent.height)
            {
                ++statistics.skippedImageExtentMismatchCount;
                continue;
            }
            const float inverseWidth = 1.0F / static_cast<float>(resolution.pixelWidth);
            const float inverseHeight = 1.0F / static_cast<float>(resolution.pixelHeight);
            const UI::UIImagePixelRect source = entry.imageSource.sourcePixels;
            // Exact page endpoints select the full-texture mip path even when
            // extent * (1 / extent) rounds down (for example, 41 texels).
            const u32 right = source.x + source.width;
            const u32 bottom = source.y + source.height;
            Core::Status addStatus = builder.addImageQuad({
                .paintOrdinal = entry.paintOrdinal,
                .bounds = boundsValue,
                .color = color,
                .texture = resolution.resource,
                .resourceOrdinal = lastImage->resourceOrdinal,
                .uv = {
                    .u0 = static_cast<float>(source.x) * inverseWidth,
                    .v0 = static_cast<float>(source.y) * inverseHeight,
                    .u1 = right == resolution.pixelWidth ? 1.0F : static_cast<float>(right) * inverseWidth,
                    .v1 = bottom == resolution.pixelHeight ? 1.0F : static_cast<float>(bottom) * inverseHeight,
                },
                .sampling = entry.imageSampling == UI::UIImageSampling::Nearest
                                ? Render::UITextureSampling::Nearest
                                : Render::UITextureSampling::Linear,
                .vertices = explicitVertices,
                .effectiveClip = submittedClip,
                .blendMode = entry.blendMode,
            });
            if (!addStatus)
            {
                return Core::failure(std::move(addStatus.error()));
            }
            ++statistics.submittedImageQuadCount;
        }
        else if (entry.kind == UI::UICommittedPaintKind::SolidEllipse)
        {
            Core::Status addStatus = builder.addSolidEllipse({
                .paintOrdinal = entry.paintOrdinal,
                .bounds = boundsValue,
                .color = color,
                .strokeWidth = projectEllipseStrokeWidth(
                    entry.ellipseStrokeWidth, *projection, boundsValue),
                .effectiveClip = submittedClip,
                .blendMode = entry.blendMode,
            });
            if (!addStatus)
            {
                return Core::failure(std::move(addStatus.error()));
            }
            ++statistics.submittedSolidEllipseCount;
        }
        else
        {
            if (entry.roundedBorderInset == 0.0F)
            {
                cornerRadii = projectCornerRadii(entry.cornerRadii, *projection, boundsValue);
            }
            Core::Status addStatus = builder.addSolidQuad({
                .paintOrdinal = entry.paintOrdinal,
                .bounds = boundsValue,
                .color = color,
                .cornerRadii = cornerRadii,
                .vertices = explicitVertices,
                .effectiveClip = submittedClip,
                .blendMode = entry.blendMode,
                .lineCoverage = solidLine,
            });
            if (!addStatus)
            {
                return Core::failure(std::move(addStatus.error()));
            }
            if (solidLine)
            {
                ++statistics.submittedSolidLineCount;
            }
            else
            {
                ++statistics.submittedSolidQuadCount;
            }
        }
    }

    Core::Status debugStatus = appendLayoutDebugOverlay(
        builder, *projection, layoutDebugOverlay, outlines, paintView, statistics);
    if (!debugStatus)
    {
        return Core::failure(std::move(debugStatus.error()));
    }

    auto committed = builder.commit();
    if (!committed)
    {
        return Core::failure(std::move(committed.error()));
    }
    rollback.release();
    return UIRenderDisplayListBuild{
        .displayList = *committed,
        .statistics = statistics,
    };
}

} // namespace Tina::Integration
