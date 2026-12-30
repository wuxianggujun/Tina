#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/color/BlendMode.hpp>
#include <tina/ui/UILayout.hpp>
#include <tina/ui/UIImage.hpp>
#include <tina/ui/UINodeId.hpp>
#include <tina/ui/UIPaint.hpp>
#include <tina/ui/text/UITextRasterizer.hpp>

#include <span>

namespace Tina::UI {

enum class UICommittedPaintKind : u8 {
    SolidQuad = 0,
    SolidEllipse,
    SolidLine,
    Glyph,
    Image,
};

// Independent images retain cover projection. Adjacent image patches can
// carry their authored half-open end so the Render bridge projects a shared
// logical cut to one pixel boundary without reconstructing it from x + width.
enum class UICommittedImageBoundsProjection : u8 {
    Cover = 0,
    SharedBoundary,
};

// For a border edge, worldRect is the entire outer box. Projecting the
// original box avoids reconstructing its far edge from rounded float strips.
enum class UICommittedBorderEdge : u8 {
    None = 0,
    Top,
    Left,
    Bottom,
    Right,
};

// Grid backgrounds (including their borders) and rules share the cell box.
// A rounded inner fill retains its inset rect and follows its outer border.
// The bottom rule owns the intersection so translucent rules blend once.
enum class UICommittedGridPart : u8 {
    None = 0,
    Background,
    Right,
    Bottom,
};

struct UICommittedPaintEntry final {
    UINodeId node{};
    UINodeId root{};
    // Layout preorder identity used by frame-local render transforms. It is
    // assigned while the paint snapshot is built and remains stable until the
    // next successful layout publication.
    u32 layoutOrdinal = 0;
    UILogicalRect worldRect{};
    UILogicalRect effectiveClip{};
    u32 paintOrdinal = 0;
    // Premultiplied vertex/tint color for every paint kind.
    UIPremultipliedRgba8Color solidFill{};
    // Logical-pixel per-corner radii for SolidQuad paint. Integration projects
    // and clamps each value before publishing the backend-neutral DisplayList.
    UILogicalCornerRadii cornerRadii{};
    UICommittedPaintKind kind = UICommittedPaintKind::SolidQuad;
    // Glyph entries describe RGBA8 placement plus its sampling interpretation.
    u32 atlasX = 0;
    u32 atlasY = 0;
    u32 atlasWidth = 0;
    u32 atlasHeight = 0;
    u32 atlasPage = 0;
    UIGlyphImageKind glyphImageKind = UIGlyphImageKind::Coverage;
    UITextPixelSnap glyphPixelSnap = UITextPixelSnap::None;
    // Axis-aligned, square-cornered SolidQuad only. Keep subpixel edges even
    // when the run uses UITextPixelSnap::None.
    bool followsGlyphRun = false;
    float glyphDistanceRange = 0.0F;
    // Logical line origin at the baseline, shared by glyphs and TextEdit decorations.
    UILogicalPoint glyphRunOrigin{};
    // Image entries retain only authoring identity and source geometry. Asset
    // resolution and frame pinning occur at the Runtime/Render boundary.
    UIImageSource imageSource{};
    UIImageSampling imageSampling = UIImageSampling::Linear;
    UICommittedImageBoundsProjection imageBoundsProjection = UICommittedImageBoundsProjection::Cover;
    // Used only by SharedBoundary. worldRect width/height remain the logical
    // extents exposed to inspection; this point preserves their authored end
    // when float subtraction cannot be reversed exactly by addition.
    UILogicalPoint imageProjectionEnd{};
    // SolidLine geometry is in committed logical coordinates. worldRect is a
    // conservative envelope used for clipping and culling.
    UILogicalPoint lineStart{};
    UILogicalPoint lineEnd{};
    float lineThickness = 0.0F;
    // SolidEllipse stroke width in logical pixels; zero means filled.
    float ellipseStrokeWidth = 0.0F;
    float rotationRadians = 0.0F;
    UILogicalPoint rotationPivot{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    UICommittedBorderEdge borderEdge = UICommittedBorderEdge::None;
    UICommittedGridPart gridPart = UICommittedGridPart::None;
    // Logical thickness of a square border edge. Zero for all other paint.
    float borderWidth = 0.0F;
    // Positive only for the inner fill immediately following its rounded
    // border SolidQuad. Keep the authored inset even when worldRect lost
    // precision so the pair can share the same projected outer edges.
    float roundedBorderInset = 0.0F;
};

// Owner-thread borrowed paint/composite snapshot. It is invalidated by the
// next successful paint publication through commitLayout(), or by destruction
// of its UIContext. A successful no-op commit does not invalidate this view.
class UICommittedPaintView final {
public:
    constexpr UICommittedPaintView() noexcept = default;

    constexpr UICommittedPaintView(
        std::span<const UICommittedPaintEntry> entries,
        UILogicalSize viewportSize,
        u64 structureRevision,
        u64 layoutRevision,
        u64 paintOrderRevision,
        u64 paintRevision) noexcept
        : m_entries(entries),
          m_viewportSize(viewportSize),
          m_structureRevision(structureRevision),
          m_layoutRevision(layoutRevision),
          m_paintOrderRevision(paintOrderRevision),
          m_paintRevision(paintRevision)
    {
    }

    [[nodiscard]] constexpr std::span<const UICommittedPaintEntry> entries() const noexcept
    {
        return m_entries;
    }

    [[nodiscard]] constexpr UILogicalSize viewportSize() const noexcept
    {
        return m_viewportSize;
    }

    [[nodiscard]] constexpr u64 structureRevision() const noexcept
    {
        return m_structureRevision;
    }

    [[nodiscard]] constexpr u64 layoutRevision() const noexcept
    {
        return m_layoutRevision;
    }

    [[nodiscard]] constexpr u64 paintOrderRevision() const noexcept
    {
        return m_paintOrderRevision;
    }

    [[nodiscard]] constexpr u64 paintRevision() const noexcept
    {
        return m_paintRevision;
    }

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return m_entries.empty();
    }

    [[nodiscard]] constexpr usize size() const noexcept
    {
        return m_entries.size();
    }

    [[nodiscard]] constexpr auto begin() const noexcept
    {
        return m_entries.begin();
    }

    [[nodiscard]] constexpr auto end() const noexcept
    {
        return m_entries.end();
    }

private:
    std::span<const UICommittedPaintEntry> m_entries{};
    UILogicalSize m_viewportSize{};
    u64 m_structureRevision = 0;
    u64 m_layoutRevision = 0;
    u64 m_paintOrderRevision = 0;
    u64 m_paintRevision = 0;
};

} // namespace Tina::UI
