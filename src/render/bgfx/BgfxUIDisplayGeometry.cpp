#include "BgfxUIDisplayGeometry.hpp"

#include <tina/core/base/ScopeExit.hpp>
#include <tina/render/RenderErrors.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace Tina::Render::Bgfx {
namespace {

inline constexpr usize VerticesPerQuad = 4;
inline constexpr usize IndicesPerQuad = 6;

[[nodiscard]] Core::Result<BgfxUIDisplayGeometryRequirements>
geometryCapacityFailure(const char* message)
{
    return Core::failure(Core::CoreErrorCode::CapacityExceeded, message);
}

[[nodiscard]] constexpr u32 packAbgr(UIPremultipliedRgba8 color) noexcept
{
    return (static_cast<u32>(color.alpha) << 24U) |
           (static_cast<u32>(color.blue) << 16U) |
           (static_cast<u32>(color.green) << 8U) |
           static_cast<u32>(color.red);
}

[[nodiscard]] Core::Result<UIAtlasPageSize> resolvePage(
    const BgfxUIAtlasPageTable& pages,
    u32 atlasPage) noexcept
{
    if (atlasPage >= pages.pageCount || atlasPage >= BgfxUIAtlasPageTable::MaxPages)
    {
        return Core::failure(Core::CoreErrorCode::Unsupported,
                             "UI Glyph command references an unknown atlas page");
    }
    const UIAtlasPageSize size = pages.pages[atlasPage];
    if (size.width == 0 || size.height == 0)
    {
        return Core::failure(Core::CoreErrorCode::Unsupported,
                             "UI Glyph atlas page size is zero");
    }
    return size;
}

[[nodiscard]] bool isSupportedCommandKind(UIDrawCommandKind kind) noexcept
{
    return kind == UIDrawCommandKind::SolidQuad || kind == UIDrawCommandKind::SolidEllipse ||
           kind == UIDrawCommandKind::Glyph ||
           kind == UIDrawCommandKind::ImageQuad;
}

[[nodiscard]] bool validCornerRadii(const UIPixelCornerRadii& radii,
                                    float maximumRadius) noexcept
{
    const std::array values{
        radii.topLeft,
        radii.topRight,
        radii.bottomRight,
        radii.bottomLeft,
    };
    return std::ranges::all_of(values, [maximumRadius](float radius) noexcept {
        return std::isfinite(radius) && radius >= 0.0F && radius <= maximumRadius;
    });
}

[[nodiscard]] constexpr float largestCornerRadius(
    const UIPixelCornerRadii& radii) noexcept
{
    return (std::max)(
        (std::max)(radii.topLeft, radii.topRight),
        (std::max)(radii.bottomRight, radii.bottomLeft));
}

[[nodiscard]] constexpr std::array<UISubpixelPoint, VerticesPerQuad> quadPoints(
    const UISolidQuadVertices& vertices) noexcept
{
    return {
        vertices.topLeft,
        vertices.topRight,
        vertices.bottomRight,
        vertices.bottomLeft,
    };
}

[[nodiscard]] bool validSolidQuadVertices(
    const UISolidQuadVertices& vertices,
    const UIPixelRect& bounds) noexcept
{
    const std::array points = quadPoints(vertices);
    const double left = static_cast<double>(bounds.x);
    const double top = static_cast<double>(bounds.y);
    const double right = left + static_cast<double>(bounds.width);
    const double bottom = top + static_cast<double>(bounds.height);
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

[[nodiscard]] Core::Status validateCommand(const UIDrawCommand& command, const BgfxUIAtlasPageTable* pages)
{
    if (!isSupportedCommandKind(command.kind))
    {
        return Core::failure(Core::CoreErrorCode::Unsupported,
                             "The UI DisplayList contains an unsupported draw command kind");
    }
    const float maximumCornerRadius =
        static_cast<float>((std::min)(command.bounds.width, command.bounds.height)) * 0.5F;
    if (!validCornerRadii(command.cornerRadii, maximumCornerRadius) ||
        (command.kind != UIDrawCommandKind::SolidQuad && !command.cornerRadii.empty()))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "The UI DisplayList contains invalid corner radii");
    }
    const float maximumStrokeWidth = maximumCornerRadius;
    if (!std::isfinite(command.strokeWidth) || command.strokeWidth < 0.0F ||
        command.strokeWidth > maximumStrokeWidth ||
        (command.kind != UIDrawCommandKind::SolidEllipse && command.strokeWidth != 0.0F))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "The UI DisplayList contains an invalid ellipse stroke width");
    }
    if (!Core::isSupportedBlendMode(command.blendMode))
        return Core::failure(RenderErrorCode::InvalidDrawCommand, "Unsupported UI blend mode");
    if (command.lineCoverage && (command.kind != UIDrawCommandKind::SolidQuad || !command.vertices))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "UI line coverage requires an explicit solid quad");
    }
    if (command.vertices.has_value() &&
        (command.kind == UIDrawCommandKind::SolidEllipse ||
         !command.cornerRadii.empty() ||
         command.strokeWidth != 0.0F ||
         !validSolidQuadVertices(*command.vertices, command.bounds)))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "The UI DisplayList contains invalid explicit quad vertices");
    }
    if (command.glyphImageKind > UIGlyphImageKind::BitmapColor || !std::isfinite(command.glyphDistanceRange) ||
        (command.glyphImageKind == UIGlyphImageKind::Msdf ?
            (command.glyphDistanceRange <= 0.0F || command.glyphDistanceRange > 128.0F) :
            command.glyphDistanceRange != 0.0F) ||
        (command.kind != UIDrawCommandKind::Glyph && command.glyphImageKind != UIGlyphImageKind::Coverage) ||
        (command.kind == UIDrawCommandKind::Glyph && command.sampling !=
            (command.glyphImageKind >= UIGlyphImageKind::BitmapCoverage ? UITextureSampling::Nearest : UITextureSampling::Linear)))
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Invalid glyph distance-field interpretation");
    }
    if (command.kind == UIDrawCommandKind::ImageQuad)
    {
        const UINormalizedUvRect uv = command.uv;
        if (!command.texture.hasValue() || !std::isfinite(uv.u0) || !std::isfinite(uv.v0) ||
            !std::isfinite(uv.u1) || !std::isfinite(uv.v1) || uv.u0 < 0.0F || uv.v0 < 0.0F ||
            uv.u1 > 1.0F || uv.v1 > 1.0F || uv.u0 >= uv.u1 || uv.v0 >= uv.v1)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "UI ImageQuad command has an invalid texture or normalized UV");
        }
    }
    if (command.kind == UIDrawCommandKind::Glyph && pages)
    {
        auto page = resolvePage(*pages, command.atlasPage);
        if (!page) return Core::failure(std::move(page.error()));
        const auto& uv = command.atlasUv;
        if (!uv.width || !uv.height || uv.x < 0 || uv.y < 0 ||
            static_cast<u64>(uv.x) + uv.width > page->width || static_cast<u64>(uv.y) + uv.height > page->height)
            return Core::failure(Core::CoreErrorCode::Unsupported, "UI Glyph UV is outside its atlas page");
    }
    return Core::success();
}

[[nodiscard]] BgfxScissorRect clampScissorToSurface(const UIPixelRect& clip, RenderSurfaceExtent surfaceExtent) noexcept
{
    const i64 surfaceRight = static_cast<i64>(surfaceExtent.width);
    const i64 surfaceBottom = static_cast<i64>(surfaceExtent.height);
    const i64 clipLeft = std::clamp(static_cast<i64>(clip.x), i64{0}, surfaceRight);
    const i64 clipTop = std::clamp(static_cast<i64>(clip.y), i64{0}, surfaceBottom);
    const i64 clipRight = std::clamp(static_cast<i64>(clip.x) + static_cast<i64>(clip.width), i64{0}, surfaceRight);
    const i64 clipBottom = std::clamp(static_cast<i64>(clip.y) + static_cast<i64>(clip.height), i64{0}, surfaceBottom);
    if (clipRight <= clipLeft || clipBottom <= clipTop)
    {
        return {};
    }

    return BgfxScissorRect{
        .x = static_cast<u16>(clipLeft),
        .y = static_cast<u16>(clipTop),
        .width = static_cast<u16>(clipRight - clipLeft),
        .height = static_cast<u16>(clipBottom - clipTop),
    };
}

[[nodiscard]] bool intersects(const UIPixelRect& rect, const BgfxScissorRect& clip) noexcept
{
    return !clip.empty() && rect.width && rect.height &&
           rect.x < static_cast<i64>(clip.x) + clip.width && rect.y < static_cast<i64>(clip.y) + clip.height &&
           static_cast<i64>(rect.x) + rect.width > clip.x && static_cast<i64>(rect.y) + rect.height > clip.y;
}

Core::Result<BgfxUIDisplayGeometryRequirements>
checkedGeometryRequirements(UIDisplayListView displayList, const BgfxUIAtlasPageTable* pages)
{
    const usize commandCount = displayList.commands().size();
    constexpr usize MaxUsize = (std::numeric_limits<usize>::max)();
    if (commandCount > MaxUsize / VerticesPerQuad ||
        commandCount > MaxUsize / IndicesPerQuad)
    {
        return geometryCapacityFailure(
            "UI DisplayList geometry requirements exceed addressable output counts");
    }

    const usize vertexCount = commandCount * VerticesPerQuad;
    const usize indexCount = commandCount * IndicesPerQuad;
    if constexpr ((std::numeric_limits<usize>::max)() >
                  static_cast<usize>((std::numeric_limits<u32>::max)()))
    {
        constexpr usize MaximumAbsoluteIndexVertexCount =
            static_cast<usize>((std::numeric_limits<u32>::max)()) + usize{1};
        if (vertexCount > MaximumAbsoluteIndexVertexCount)
        {
            return geometryCapacityFailure(
                "UI DisplayList geometry exceeds absolute u32 index limits");
        }
    }

    for (const UIDrawCommand& command : displayList.commands())
    {
        if (auto status = validateCommand(command, pages); !status)
            return Core::failure(std::move(status.error()));
    }
    return BgfxUIDisplayGeometryRequirements{
        .vertexCount = vertexCount,
        .indexCount = indexCount,
    };
}

void writeQuads(std::span<const UIDrawCommand> commands, usize firstQuad,
                std::span<BgfxUIDisplayVertex> vertices, std::span<u32> indices,
                const BgfxUIAtlasPageTable& atlasPages) noexcept
{
    usize commandIndex = firstQuad;
    for (const auto& command : commands)
    {
        const i64 left = static_cast<i64>(command.bounds.x);
        const i64 top = static_cast<i64>(command.bounds.y);
        const i64 right = left + static_cast<i64>(command.bounds.width);
        const i64 bottom = top + static_cast<i64>(command.bounds.height);
        const u32 color = packAbgr(command.color);
        float shapeWidth = static_cast<float>(command.bounds.width);
        float shapeHeight = static_cast<float>(command.bounds.height);
        float shapeParameter =
            command.kind == UIDrawCommandKind::SolidEllipse
                ? -(command.strokeWidth + 1.0F)
                : largestCornerRadius(command.cornerRadii);

        float u0 = 0.0F;
        float v0 = 0.0F;
        float u1 = 1.0F;
        float v1 = 1.0F;
        if (command.kind == UIDrawCommandKind::Glyph)
        {
            const auto& page = atlasPages.pages[command.atlasPage];
            const float pageW = static_cast<float>(page.width);
            const float pageH = static_cast<float>(page.height);
            u0 = static_cast<float>(command.atlasUv.x) / pageW;
            v0 = static_cast<float>(command.atlasUv.y) / pageH;
            u1 = static_cast<float>(static_cast<u32>(command.atlasUv.x) + command.atlasUv.width)
                / pageW;
            v1 = static_cast<float>(static_cast<u32>(command.atlasUv.y) + command.atlasUv.height)
                / pageH;
        }
        else if (command.kind == UIDrawCommandKind::ImageQuad)
        {
            u0 = command.uv.u0;
            v0 = command.uv.v0;
            u1 = command.uv.u1;
            v1 = command.uv.v1;
        }

        std::array<std::array<float, 2>, VerticesPerQuad> positions{};
        if (command.vertices.has_value())
        {
            const std::array points = quadPoints(*command.vertices);
            for (usize pointIndex = 0; pointIndex < points.size(); ++pointIndex)
            {
                positions[pointIndex] = {points[pointIndex].x, points[pointIndex].y};
            }
            shapeWidth = std::hypot(
                points[1U].x - points[0U].x,
                points[1U].y - points[0U].y);
            shapeHeight = std::hypot(
                points[3U].x - points[0U].x,
                points[3U].y - points[0U].y);
            if (command.lineCoverage)
            {
                // Projection can shear the line. Opposite-edge distances are
                // area / edge length, not the lengths of the adjacent sides.
                const float ax = points[1].x - points[0].x;
                const float ay = points[1].y - points[0].y;
                const float bx = points[3].x - points[0].x;
                const float by = points[3].y - points[0].y;
                const bool horizontal = ay == 0.0F && bx == 0.0F;
                const bool vertical = ax == 0.0F && by == 0.0F;
                const float area = std::abs(ax * by - ay * bx);
                // Keep a one-pixel rule on a single pixel row/column. Only
                // snap across the stroke. Fractional end caps still need AA.
                if ((horizontal || vertical) && shapeHeight == 1.0F)
                {
                    const usize axis = horizontal ? 1U : 0U;
                    const float center = (positions[0][axis] + positions[3][axis]) * 0.5F;
                    const float shift = std::floor(center) + 0.5F - center;
                    for (auto& position : positions) { position[axis] += shift; }
                }
                const bool aligned = (horizontal || vertical) &&
                    std::floor(positions[0][0]) == positions[0][0] &&
                    std::floor(positions[0][1]) == positions[0][1] &&
                    std::floor(positions[2][0]) == positions[2][0] &&
                    std::floor(positions[2][1]) == positions[2][1];
                // Bound the padded quad for near-parallel axes at extreme scales.
                if (!aligned && area > 0.001F * shapeWidth * shapeHeight)
                {
                    const float width = area / shapeHeight;
                    const float height = area / shapeWidth;
                    // Support of a square pixel projected onto each edge normal.
                    const float radiusX = 0.5F * (std::abs(bx) + std::abs(by)) / shapeHeight;
                    const float radiusY = 0.5F * (std::abs(ax) + std::abs(ay)) / shapeWidth;
                    const float padX = radiusX / width;
                    const float padY = radiusY / height;
                    for (usize i = 0; i < positions.size(); ++i)
                    {
                        const float du = i == 0 || i == 3 ? -padX : padX;
                        const float dv = i < 2 ? -padY : padY;
                        positions[i][0] += du * ax + dv * bx;
                        positions[i][1] += du * ay + dv * by;
                    }
                    // Encode signed edge distances in physical pixels. Ellipses
                    // use <= -1, so this needs no new vertex field or batch.
                    shapeParameter = -0.5F;
                    shapeWidth = width;
                    shapeHeight = height;
                    u0 = -radiusX;
                    v0 = -radiusY;
                    u1 = width + radiusX;
                    v1 = height + radiusY;
                }
            }
        }
        else
        {
            positions = {
                std::array<float, 2>{static_cast<float>(left), static_cast<float>(top)},
                std::array<float, 2>{static_cast<float>(right), static_cast<float>(top)},
                std::array<float, 2>{static_cast<float>(right), static_cast<float>(bottom)},
                std::array<float, 2>{static_cast<float>(left), static_cast<float>(bottom)},
            };
        }

        auto cornerData = command.cornerRadii;
        if (command.kind == UIDrawCommandKind::ImageQuad && command.uv != UINormalizedUvRect{})
        {
            // Keep the original interpolation. Only the final sample is clamped,
            // so a 1:1 image still lands exactly on the source texel centers.
            cornerData = {u0, v0, u1, v1};
        }
        else if (command.kind == UIDrawCommandKind::Glyph && command.glyphImageKind == UIGlyphImageKind::Msdf)
        {
            const auto& page = atlasPages.pages[command.atlasPage];
            const float texelU = 1.0F / static_cast<float>(page.width);
            const float texelV = 1.0F / static_cast<float>(page.height);
            shapeWidth = command.glyphDistanceRange * texelU;
            shapeHeight = command.glyphDistanceRange * texelV;
            const auto& slot = command.atlasUv;
            cornerData = {
                (static_cast<float>(slot.x) + 0.5F) * texelU,
                (static_cast<float>(slot.y) + 0.5F) * texelV,
                (static_cast<float>(slot.x) + static_cast<float>(slot.width) - 0.5F) * texelU,
                (static_cast<float>(slot.y) + static_cast<float>(slot.height) - 0.5F) * texelV,
            };
        }
        const usize vertexOffset = commandIndex * VerticesPerQuad;
        vertices[vertexOffset + 0U] = {
            .x = positions[0U][0],
            .y = positions[0U][1],
            .abgr = color,
            .u = u0,
            .v = v0,
            .shapeWidth = shapeWidth,
            .shapeHeight = shapeHeight,
            .shapeParameter = shapeParameter,
            .glyphImageKind = static_cast<float>(command.glyphImageKind),
            .cornerRadiusTopLeft = cornerData.topLeft,
            .cornerRadiusTopRight = cornerData.topRight,
            .cornerRadiusBottomRight = cornerData.bottomRight,
            .cornerRadiusBottomLeft = cornerData.bottomLeft,
        };
        vertices[vertexOffset + 1U] = {
            .x = positions[1U][0],
            .y = positions[1U][1],
            .abgr = color,
            .u = u1,
            .v = v0,
            .shapeWidth = shapeWidth,
            .shapeHeight = shapeHeight,
            .shapeParameter = shapeParameter,
            .glyphImageKind = static_cast<float>(command.glyphImageKind),
            .cornerRadiusTopLeft = cornerData.topLeft,
            .cornerRadiusTopRight = cornerData.topRight,
            .cornerRadiusBottomRight = cornerData.bottomRight,
            .cornerRadiusBottomLeft = cornerData.bottomLeft,
        };
        vertices[vertexOffset + 2U] = {
            .x = positions[2U][0],
            .y = positions[2U][1],
            .abgr = color,
            .u = u1,
            .v = v1,
            .shapeWidth = shapeWidth,
            .shapeHeight = shapeHeight,
            .shapeParameter = shapeParameter,
            .glyphImageKind = static_cast<float>(command.glyphImageKind),
            .cornerRadiusTopLeft = cornerData.topLeft,
            .cornerRadiusTopRight = cornerData.topRight,
            .cornerRadiusBottomRight = cornerData.bottomRight,
            .cornerRadiusBottomLeft = cornerData.bottomLeft,
        };
        vertices[vertexOffset + 3U] = {
            .x = positions[3U][0],
            .y = positions[3U][1],
            .abgr = color,
            .u = u0,
            .v = v1,
            .shapeWidth = shapeWidth,
            .shapeHeight = shapeHeight,
            .shapeParameter = shapeParameter,
            .glyphImageKind = static_cast<float>(command.glyphImageKind),
            .cornerRadiusTopLeft = cornerData.topLeft,
            .cornerRadiusTopRight = cornerData.topRight,
            .cornerRadiusBottomRight = cornerData.bottomRight,
            .cornerRadiusBottomLeft = cornerData.bottomLeft,
        };

        const u32 absoluteVertex = static_cast<u32>(vertexOffset);
        const usize indexOffset = commandIndex * IndicesPerQuad;
        indices[indexOffset + 0U] = absoluteVertex + 0U;
        indices[indexOffset + 1U] = absoluteVertex + 1U;
        indices[indexOffset + 2U] = absoluteVertex + 2U;
        indices[indexOffset + 3U] = absoluteVertex + 0U;
        indices[indexOffset + 4U] = absoluteVertex + 2U;
        indices[indexOffset + 5U] = absoluteVertex + 3U;
        ++commandIndex;
    }
}

} // namespace

Core::Result<BgfxUIFramePlan> prepareUIBatches(
    UIDisplayListView displayList, RenderSurfaceExtent extent, const BgfxUIAtlasPageTable& atlasPages,
    std::vector<BgfxUIBatch>& batches)
{
    BgfxUIFramePlan plan{.firstBatch = batches.size()};
    auto rollback = Core::makeScopeExit([&]() noexcept { batches.resize(plan.firstBatch); });
    constexpr u32 Max = (std::numeric_limits<u32>::max)();
    if (extent.width > (std::numeric_limits<u16>::max)() || extent.height > (std::numeric_limits<u16>::max)() ||
        displayList.batches().size() > Max)
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "UI surface or batch count exceeds device limits");
    const BgfxScissorRect surface{0, 0, static_cast<u16>(extent.width), static_cast<u16>(extent.height)};
    usize nextCommand = 0;
    for (usize i = 0; i < displayList.batches().size(); ++i)
    {
        const auto& batch = displayList.batches()[i];
        if (!batch.commandCount || batch.firstCommand != nextCommand ||
            batch.commandCount > displayList.commands().size() - nextCommand)
            return Core::failure(RenderErrorCode::InvalidDrawCommand, "UI batch range is invalid or out of order");
        if ((batch.kind == UIDrawCommandKind::ImageQuad || batch.kind == UIDrawCommandKind::Glyph) &&
            batch.sampling != UITextureSampling::Linear && batch.sampling != UITextureSampling::Nearest)
            return Core::failure(RenderErrorCode::InvalidDrawCommand, "UI batch has invalid sampling");
        auto scissor = surface;
        if (batch.clip.hasClip())
        {
            const auto* clip = displayList.resolveClip(batch.clip);
            if (!clip) return Core::failure(RenderErrorCode::InvalidDrawCommand, "Invalid UI clip");
            scissor = clampScissorToSurface(*clip, extent);
        }
        bool visible = false;
        const usize batchEnd = nextCommand + static_cast<usize>(batch.commandCount);
        for (; nextCommand < batchEnd; ++nextCommand)
        {
            const UIDrawCommand& command = displayList.commands()[nextCommand];
            if (command.kind != batch.kind || command.clip != batch.clip || command.blendMode != batch.blendMode ||
                (batch.kind == UIDrawCommandKind::Glyph &&
                 (command.atlasPage != batch.atlasPage || command.sampling != batch.sampling)) ||
                (batch.kind == UIDrawCommandKind::ImageQuad &&
                 (command.texture != batch.texture || command.sampling != batch.sampling)))
            {
                return Core::failure(RenderErrorCode::InvalidDrawCommand,
                                     "A UI draw batch does not match its command range");
            }
            if (auto status = validateCommand(command, &atlasPages); !status)
                return Core::failure(std::move(status.error()));
            visible = visible || intersects(command.bounds, scissor);
        }
        if (!visible) continue;
        if (batch.commandCount > (Max - plan.indexCount) / IndicesPerQuad)
            return Core::failure(Core::CoreErrorCode::CapacityExceeded, "Visible UI geometry exceeds index limits");
        try
        {
            batches.push_back({static_cast<u32>(i), static_cast<u32>(plan.vertexCount / VerticesPerQuad), scissor});
        }
        catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
        plan.vertexCount += batch.commandCount * static_cast<u32>(VerticesPerQuad);
        plan.indexCount += batch.commandCount * static_cast<u32>(IndicesPerQuad);
        ++plan.batchCount;
    }
    if (nextCommand != displayList.commands().size())
        return Core::failure(RenderErrorCode::InvalidDrawCommand, "UI batches must cover all commands");
    rollback.release();
    return plan;
}

void writePreparedUIGeometry(UIDisplayListView displayList, std::span<const BgfxUIBatch> batches,
                             std::span<BgfxUIDisplayVertex> vertices, std::span<u32> indices,
                             const BgfxUIAtlasPageTable& atlasPages) noexcept
{
    for (const auto& draw : batches)
    {
        const auto& batch = displayList.batches()[draw.sourceBatch];
        writeQuads(displayList.commands().subspan(batch.firstCommand, batch.commandCount), draw.firstQuad,
                   vertices, indices, atlasPages);
    }
}

Core::Result<BgfxUIDisplayGeometryRequirements>
checkedGeometryRequirements(UIDisplayListView displayList)
{
    return checkedGeometryRequirements(displayList, nullptr);
}

Core::Result<BgfxUIDisplayGeometryRequirements>
writeGeometry(UIDisplayListView displayList, std::span<BgfxUIDisplayVertex> vertices,
              std::span<u32> indices, BgfxUIAtlasPageTable atlasPages)
{
    auto requirements = checkedGeometryRequirements(displayList, &atlasPages);
    if (!requirements)
    {
        return Core::failure(std::move(requirements.error()));
    }
    if (vertices.size() < requirements->vertexCount ||
        indices.size() < requirements->indexCount)
    {
        return geometryCapacityFailure(
            "UI DisplayList geometry output spans do not have enough capacity");
    }
    writeQuads(displayList.commands(), 0, vertices, indices, atlasPages);
    return *requirements;
}

} // namespace Tina::Render::Bgfx
