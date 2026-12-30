#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/color/BlendMode.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/render/FrameResource.hpp>

#include <compare>
#include <memory_resource>
#include <optional>
#include <span>

namespace Tina::Render {

struct UIPixelRect final {
    i32 x = 0;
    i32 y = 0;
    u32 width = 0;
    u32 height = 0;

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return width == 0 || height == 0;
    }

    auto operator<=>(const UIPixelRect&) const = default;
};

struct UIPremultipliedRgba8 final {
    u8 red = 0;
    u8 green = 0;
    u8 blue = 0;
    u8 alpha = 0;

    [[nodiscard]] constexpr bool isValid() const noexcept
    {
        return red <= alpha && green <= alpha && blue <= alpha;
    }

    [[nodiscard]] constexpr bool transparent() const noexcept
    {
        return alpha == 0;
    }

    auto operator<=>(const UIPremultipliedRgba8&) const = default;
};

struct UISubpixelPoint final {
    float x = 0.0F;
    float y = 0.0F;

    auto operator<=>(const UISubpixelPoint&) const = default;
};

// Framebuffer-space corners in authored winding order. The names describe the
// source quad before projection; anisotropic projection may produce a general
// parallelogram rather than a screen-space rotated rectangle.
struct UISolidQuadVertices final {
    UISubpixelPoint topLeft{};
    UISubpixelPoint topRight{};
    UISubpixelPoint bottomRight{};
    UISubpixelPoint bottomLeft{};

    auto operator<=>(const UISolidQuadVertices&) const = default;
};

class UIClipId final {
  public:
    constexpr UIClipId() noexcept = default;

    [[nodiscard]] constexpr bool hasClip() const noexcept
    {
        return m_value != 0;
    }

    explicit constexpr operator bool() const noexcept
    {
        return hasClip();
    }

    auto operator<=>(const UIClipId&) const = default;

  private:
    friend class UIDisplayListBuilder;
    friend class UIDisplayListView;

    explicit constexpr UIClipId(u32 value) noexcept : m_value(value)
    {
    }

    u32 m_value = 0;
};

enum class UIDrawCommandKind : u8 {
    SolidQuad = 0,
    SolidEllipse,
    // Glyph draws a textured quad from a CPU atlas page. Backend upload and
    // textured UI pass remain a later slice; builder/batch/checksum support
    // Glyph now so UI can emit placements without forcing GPU support.
    Glyph,
    ImageQuad,
};

enum class UITextureSampling : u8 {
    Linear = 0,
    Nearest,
};

enum class UIGlyphImageKind : u8 { Coverage, Msdf, Color, BitmapCoverage, BitmapColor };

struct UINormalizedUvRect final {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;

    auto operator<=>(const UINormalizedUvRect&) const = default;
};

struct UIPixelCornerRadii final {
    float topLeft = 0.0F;
    float topRight = 0.0F;
    float bottomRight = 0.0F;
    float bottomLeft = 0.0F;

    [[nodiscard]] static constexpr UIPixelCornerRadii uniform(float radius) noexcept
    {
        return {
            .topLeft = radius,
            .topRight = radius,
            .bottomRight = radius,
            .bottomLeft = radius,
        };
    }

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return topLeft == 0.0F && topRight == 0.0F &&
               bottomRight == 0.0F && bottomLeft == 0.0F;
    }

    auto operator<=>(const UIPixelCornerRadii&) const = default;
};

struct UISolidQuadInput final {
    u32 paintOrdinal = 0;
    UIPixelRect bounds{};
    UIPremultipliedRgba8 color{};
    // Radii in framebuffer pixels. Each value must be finite, non-negative,
    // and no greater than half the smallest bounds extent.
    UIPixelCornerRadii cornerRadii{};
    // Optional exact subpixel geometry. bounds remains a conservative integer
    // AABB for culling/clip decisions. Explicit vertices are SolidQuad-only,
    // must form a finite strictly-convex quad covered by bounds, and cannot be
    // combined with non-zero corner radii.
    std::optional<UISolidQuadVertices> vertices{};
    std::optional<UIPixelRect> effectiveClip{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    // Explicit projected line parallelogram. Apply coverage at both edges and caps.
    bool lineCoverage = false;
};

struct UISolidEllipseInput final {
    u32 paintOrdinal = 0;
    UIPixelRect bounds{};
    UIPremultipliedRgba8 color{};
    // Stroke width in framebuffer pixels. Zero draws a filled ellipse; a
    // positive value draws an inward ring and must fit within the bounds.
    float strokeWidth = 0.0F;
    std::optional<UIPixelRect> effectiveClip{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
};

// atlasUv is in atlas-page texel space (top-left origin). atlasPage indexes the
// owning atlas page (0 for the single-page CPU atlas of M7-D7).
struct UIGlyphQuadInput final {
    u32 paintOrdinal = 0;
    UIPixelRect bounds{};
    UIPremultipliedRgba8 color{};
    UIPixelRect atlasUv{};
    u32 atlasPage = 0;
    UIGlyphImageKind imageKind = UIGlyphImageKind::Coverage;
    float distanceRange = 0.0F;
    // Exact glyph edges; integer bounds are ONLY a conservative culling AABB.
    std::optional<UISolidQuadVertices> vertices{};
    std::optional<UIPixelRect> effectiveClip{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
};

struct UIImageQuadInput final {
    u32 paintOrdinal = 0;
    UIPixelRect bounds{};
    UIPremultipliedRgba8 color{};
    FrameResourceRef texture{};
    u32 resourceOrdinal = 0;
    UINormalizedUvRect uv{};
    UITextureSampling sampling = UITextureSampling::Linear;
    std::optional<UISolidQuadVertices> vertices{};
    std::optional<UIPixelRect> effectiveClip{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
};

struct UIDrawCommand final {
    UIDrawCommandKind kind = UIDrawCommandKind::SolidQuad;
    u32 paintOrdinal = 0;
    UIPixelRect bounds{};
    UIPremultipliedRgba8 color{};
    UIPixelCornerRadii cornerRadii{};
    // SolidQuad / Glyph exact geometry; absent commands use bounds corners.
    std::optional<UISolidQuadVertices> vertices{};
    // SolidEllipse-only stroke width in framebuffer pixels. Zero means filled.
    float strokeWidth = 0.0F;
    UIClipId clip{};
    UIPixelRect atlasUv{};
    u32 atlasPage = 0;
    UIGlyphImageKind glyphImageKind = UIGlyphImageKind::Coverage;
    float glyphDistanceRange = 0.0F;
    FrameResourceRef texture{};
    u32 resourceOrdinal = 0;
    UINormalizedUvRect uv{};
    UITextureSampling sampling = UITextureSampling::Linear;
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    bool lineCoverage = false;
};

struct UIDrawBatch final {
    UIDrawCommandKind kind = UIDrawCommandKind::SolidQuad;
    UIClipId clip{};
    u32 atlasPage = 0;
    FrameResourceRef texture{};
    UITextureSampling sampling = UITextureSampling::Linear;
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    u32 firstCommand = 0;
    u32 commandCount = 0;
};

struct UIDisplayListCapacity final {
    u32 commandCount = 0;
    u32 clipCount = 0;
    u32 batchCount = 0;
};

struct UIDisplayListStatistics final {
    u32 solidQuadCommandCount = 0;
    u32 solidEllipseCommandCount = 0;
    u32 glyphCommandCount = 0;
    u32 imageQuadCommandCount = 0;
    u32 clipCount = 0;
    u32 batchCount = 0;
    u32 prunedEmptyBoundsCount = 0;
    u32 prunedTransparentCount = 0;
    u32 prunedEmptyClipCount = 0;
    u32 prunedOutsideClipCount = 0;
    u64 paintOrderChecksum = 0;
};

struct UIDisplayListBuilderStatistics final {
    u64 begunBuildCount = 0;
    u64 committedBuildCount = 0;
    u64 rolledBackBuildCount = 0;
    u64 capacityFailureCount = 0;
    u64 invalidInputFailureCount = 0;
};

// Borrowed, frame-local view. beginFrame() immediately invalidates the previous
// published view because the builder owns one fixed storage buffer. A failed
// replacement build publishes neither the old view nor a truncated new view.
// Moving or destroying the builder also invalidates every borrowed view.
class UIDisplayListView final {
  public:
    constexpr UIDisplayListView() noexcept = default;

    [[nodiscard]] constexpr std::span<const UIDrawCommand> commands() const noexcept
    {
        return m_commands;
    }

    [[nodiscard]] constexpr std::span<const UIPixelRect> clips() const noexcept
    {
        return m_clips;
    }

    [[nodiscard]] constexpr std::span<const UIDrawBatch> batches() const noexcept
    {
        return m_batches;
    }

    [[nodiscard]] constexpr const UIDisplayListStatistics& statistics() const noexcept
    {
        return m_statistics;
    }

    [[nodiscard]] constexpr u64 paintOrderChecksum() const noexcept
    {
        return m_statistics.paintOrderChecksum;
    }

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return m_commands.empty();
    }

    [[nodiscard]] const UIPixelRect* resolveClip(UIClipId clip) const noexcept;

  private:
    friend class UIDisplayListBuilder;

    constexpr UIDisplayListView(std::span<const UIDrawCommand> commands, std::span<const UIPixelRect> clips,
                                std::span<const UIDrawBatch> batches, UIDisplayListStatistics statistics) noexcept
        : m_commands(commands), m_clips(clips), m_batches(batches), m_statistics(statistics)
    {
    }

    std::span<const UIDrawCommand> m_commands{};
    std::span<const UIPixelRect> m_clips{};
    std::span<const UIDrawBatch> m_batches{};
    UIDisplayListStatistics m_statistics{};
};

class UIDisplayListBuilder final {
  public:
    // storage owns all fixed command/clip/batch blocks and must outlive the
    // builder and every borrowed view returned by it.
    [[nodiscard]] static Core::Result<UIDisplayListBuilder>
    Create(UIDisplayListCapacity capacity, std::pmr::memory_resource& storage = *std::pmr::get_default_resource());

    UIDisplayListBuilder(const UIDisplayListBuilder&) = delete;
    UIDisplayListBuilder& operator=(const UIDisplayListBuilder&) = delete;
    UIDisplayListBuilder(UIDisplayListBuilder&& other) noexcept;
    UIDisplayListBuilder& operator=(UIDisplayListBuilder&&) = delete;
    ~UIDisplayListBuilder();

    [[nodiscard]] Core::Status beginFrame();
    [[nodiscard]] Core::Status addSolidQuad(const UISolidQuadInput& input);
    [[nodiscard]] Core::Status addSolidEllipse(const UISolidEllipseInput& input);
    // Emits a Glyph command with atlas UV placement. Does not upload textures.
    [[nodiscard]] Core::Status addGlyphQuad(const UIGlyphQuadInput& input);
    [[nodiscard]] Core::Status addImageQuad(const UIImageQuadInput& input);
    [[nodiscard]] Core::Result<UIDisplayListView> commit();
    void rollback() noexcept;

    [[nodiscard]] UIDisplayListView publishedView() const noexcept;
    [[nodiscard]] UIDisplayListCapacity capacity() const noexcept;
    [[nodiscard]] UIDisplayListBuilderStatistics statistics() const noexcept;

  private:
    enum class State : u8 {
        Ready,
        Building,
        Published,
    };

    UIDisplayListBuilder(UIDisplayListCapacity capacity, std::pmr::memory_resource& storage, UIDrawCommand* commands,
                         UIPixelRect* clips, UIDrawBatch* batches) noexcept;

    [[nodiscard]] Core::Status failBuild(Core::ErrorCode code, const char* message);
    [[nodiscard]] static u64 calculatePaintOrderChecksum(std::span<const UIDrawCommand> commands,
                                                         std::span<const UIPixelRect> clips) noexcept;
    [[nodiscard]] UIClipId findClip(const UIPixelRect& clip) const noexcept;
    void appendClip(const UIPixelRect& clip) noexcept;
    [[nodiscard]] bool hasCapacityFor(bool needsClip, bool needsBatch) const noexcept;
    void clearCandidate() noexcept;
    void releaseStorage() noexcept;
    void rollbackBuilding() noexcept;

    UIDisplayListCapacity m_capacity{};
    std::pmr::memory_resource* m_storage = nullptr;
    UIDrawCommand* m_commands = nullptr;
    UIPixelRect* m_clips = nullptr;
    UIDrawBatch* m_batches = nullptr;
    u32 m_commandCount = 0;
    u32 m_clipCount = 0;
    u32 m_batchCount = 0;
    UIDisplayListStatistics m_candidateStatistics{};
    UIDisplayListStatistics m_publishedStatistics{};
    UIDisplayListBuilderStatistics m_statistics{};
    std::optional<Core::ErrorCode> m_stickyBuildError{};
    std::optional<u32> m_lastPaintOrdinal{};
    State m_state = State::Ready;
};

} // namespace Tina::Render
