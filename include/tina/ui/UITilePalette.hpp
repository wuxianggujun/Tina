#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/ui/UIVirtualGridView.hpp>

#include <optional>
#include <span>
#include <string_view>

namespace Tina::UI {

struct UITilePaletteItem final {
    std::string_view accessibleName{};
    bool enabled = true;
};

struct UITilePaletteConfig final {
    // The atlas may itself be a subrectangle of a larger texture. All pixel
    // bounds, margins and inter-tile gaps are relative to its source rectangle.
    UIImageSource atlas{};
    UIImagePixelExtent tilePixels{};
    UIImagePixelInsets margins{};
    UIImagePixelExtent spacing{};
    UIImageSampling sampling = UIImageSampling::Nearest;
    // Optional row-major metadata. When supplied, exactly one entry per tile.
    std::span<const UITilePaletteItem> items{};
};

struct UITilePaletteTile final {
    UIVirtualGridViewItemKey key = InvalidUIVirtualGridViewItemKey;
    u32 column = 0;
    u32 row = 0;
    UIImageSource image{};
    UITilePaletteItem item{};
};

// A rectangular view in atlas coordinates. The bounds are captured by value,
// even when the palette anchor changes. Keep the optional metadata alive.
class UITileStamp final {
  public:
    [[nodiscard]] constexpr u32 firstColumn() const noexcept { return firstColumn_; }
    [[nodiscard]] constexpr u32 firstRow() const noexcept { return firstRow_; }
    [[nodiscard]] constexpr u32 columns() const noexcept { return columns_; }
    [[nodiscard]] constexpr u32 rows() const noexcept { return rows_; }

    // Local zero-based offsets. Disabled cells are holes and retain their space.
    [[nodiscard]] std::optional<UIVirtualGridViewItemKey> keyAt(u32 column, u32 row) const noexcept;
    [[nodiscard]] bool contains(UIVirtualGridViewItemKey key) const noexcept;

  private:
    friend class UITilePalette;
    UITileStamp(u32 firstColumn, u32 firstRow, u32 columns, u32 rows, u32 stride,
                std::span<const UITilePaletteItem> items) noexcept
        : firstColumn_(firstColumn), firstRow_(firstRow), columns_(columns), rows_(rows),
          stride_(stride), items_(items) {}

    u32 firstColumn_;
    u32 firstRow_;
    u32 columns_;
    u32 rows_;
    u32 stride_;
    std::span<const UITilePaletteItem> items_;
};

// A virtualized atlas palette. Bind dataSource() to a VirtualGridView and use
// the selection or activation key to recover atlas coordinates. Screen columns
// can change independently. Keep this object, metadata and names alive at the
// same addresses until the grid source is cleared or replaced.
class UITilePalette final {
  public:
    [[nodiscard]] static Core::Result<UITilePalette> Create(const UITilePaletteConfig& config) noexcept;

    [[nodiscard]] constexpr u32 columns() const noexcept { return columns_; }
    [[nodiscard]] constexpr u32 rows() const noexcept { return rows_; }
    [[nodiscard]] constexpr u64 tileCount() const noexcept { return static_cast<u64>(columns_) * rows_; }

    // Keys are one-based row-major ordinals within this atlas binding.
    [[nodiscard]] std::optional<UITilePaletteTile> tileAt(u32 column, u32 row) const noexcept;
    [[nodiscard]] std::optional<UITilePaletteTile> tileForKey(UIVirtualGridViewItemKey key) const noexcept;
    // Pin a corner to extend the grid's primary selection into a rectangle.
    // Invalidate the bound grid after changing the anchor. With no anchor a
    // valid primary key yields a single tile. Invalid changes preserve the anchor.
    [[nodiscard]] Core::Status setStampAnchor(UIVirtualGridViewItemKey key) noexcept;
    void clearStampAnchor() noexcept { anchor_ = InvalidUIVirtualGridViewItemKey; }
    [[nodiscard]] std::optional<UITileStamp> stampForKey(UIVirtualGridViewItemKey primary) const noexcept;
    [[nodiscard]] UIVirtualGridViewDataSource dataSource() const & noexcept;
    UIVirtualGridViewDataSource dataSource() const && = delete;

    [[nodiscard]] static constexpr UIVirtualGridViewStyle gridStyle(float extent = 48.0F) noexcept
    {
        return {.minimumItemWidth = extent, .itemHeight = extent, .columnGap = 2.0F, .rowGap = 2.0F,
                .stretchLastRow = false, .overscanRows = 1, .wheelStep = extent + 2.0F};
    }

  private:
    UITilePalette(const UITilePaletteConfig& config, u32 columns, u32 rows) noexcept
        : config_(config), columns_(columns), rows_(rows) {}

    [[nodiscard]] bool selectable(UIVirtualGridViewItemKey key) const noexcept;
    UITilePaletteConfig config_;
    u32 columns_;
    u32 rows_;
    UIVirtualGridViewItemKey anchor_ = InvalidUIVirtualGridViewItemKey;
};

} // namespace Tina::UI
