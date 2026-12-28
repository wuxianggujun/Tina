#include <tina/ui/UITilePalette.hpp>

#include "detail/UIPropertyNormalization.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>

namespace Tina::UI {
namespace {

// Require a whole number of tiles. Widen before adding margins or strides,
// including for single cells with a large (unused) inter-tile gap.
[[nodiscard]] u32 tileAxisCount(u32 pixels, u32 before, u32 after, u32 tile, u32 gap) noexcept
{
    const u64 required = static_cast<u64>(before) + after + tile;
    if (tile == 0 || required > pixels)
    {
        return 0;
    }
    const u64 remainder = pixels - required;
    const u64 stride = static_cast<u64>(tile) + gap;
    return remainder % stride == 0 ? static_cast<u32>(1 + remainder / stride) : 0;
}

} // namespace

std::optional<UIVirtualGridViewItemKey> UITileStamp::keyAt(u32 column, u32 row) const noexcept
{
    if (column >= columns_ || row >= rows_)
    {
        return std::nullopt;
    }
    const u64 index = static_cast<u64>(firstRow_ + row) * stride_ + firstColumn_ + column;
    if (!items_.empty() && !items_[static_cast<usize>(index)].enabled)
    {
        return std::nullopt;
    }
    return index + 1;
}

bool UITileStamp::contains(UIVirtualGridViewItemKey key) const noexcept
{
    if (key == InvalidUIVirtualGridViewItemKey)
    {
        return false;
    }
    const u64 index = key - 1;
    const u64 row = index / stride_;
    const u32 column = static_cast<u32>(index % stride_);
    return row >= firstRow_ && row - firstRow_ < rows_ &&
           column >= firstColumn_ && column - firstColumn_ < columns_ &&
           (items_.empty() || items_[static_cast<usize>(index)].enabled);
}

Core::Result<UITilePalette> UITilePalette::Create(const UITilePaletteConfig& config) noexcept
{
    if (!Detail::isValidImageSource(config.atlas) || !Detail::isValidImageSampling(config.sampling))
    {
        return Core::failure(UIErrorCode::InvalidControlValue, "UI tile palette requires a valid atlas and sampling");
    }
    const auto& rect = config.atlas.sourcePixels;
    const auto& margins = config.margins;
    const u32 columns = tileAxisCount(rect.width, margins.left, margins.right,
                                      config.tilePixels.width, config.spacing.width);
    const u32 rows = tileAxisCount(rect.height, margins.top, margins.bottom,
                                   config.tilePixels.height, config.spacing.height);
    if (columns == 0 || rows == 0)
    {
        return Core::failure(UIErrorCode::InvalidControlValue, "UI tile palette must contain complete tiles");
    }
    if (!config.items.empty() && config.items.size() != static_cast<u64>(columns) * rows)
    {
        return Core::failure(UIErrorCode::InvalidControlValue, "UI tile palette metadata count does not match the atlas");
    }
    return UITilePalette(config, columns, rows);
}

std::optional<UITilePaletteTile> UITilePalette::tileAt(u32 column, u32 row) const noexcept
{
    if (column >= columns_ || row >= rows_)
    {
        return std::nullopt;
    }
    const u64 index = static_cast<u64>(row) * columns_ + column;
    const auto& tile = config_.tilePixels;
    const auto& rect = config_.atlas.sourcePixels;
    const u64 x = rect.x + config_.margins.left + column * (static_cast<u64>(tile.width) + config_.spacing.width);
    const u64 y = rect.y + config_.margins.top + row * (static_cast<u64>(tile.height) + config_.spacing.height);
    // The checked atlas bounds and exact strides guarantee both endpoints fit.
    UIImageSource image = config_.atlas;
    image.sourcePixels = {static_cast<u32>(x), static_cast<u32>(y), tile.width, tile.height};
    image.intrinsicLogicalSize = {static_cast<float>(tile.width), static_cast<float>(tile.height)};
    return UITilePaletteTile{
        .key = index + 1,
        .column = column,
        .row = row,
        .image = image,
        .item = config_.items.empty() ? UITilePaletteItem{} : config_.items[static_cast<usize>(index)],
    };
}

std::optional<UITilePaletteTile> UITilePalette::tileForKey(UIVirtualGridViewItemKey key) const noexcept
{
    if (key == InvalidUIVirtualGridViewItemKey || key > tileCount())
    {
        return std::nullopt;
    }
    return tileAt(static_cast<u32>((key - 1) % columns_), static_cast<u32>((key - 1) / columns_));
}

bool UITilePalette::selectable(UIVirtualGridViewItemKey key) const noexcept
{
    return key != InvalidUIVirtualGridViewItemKey && key <= tileCount() &&
           (config_.items.empty() || config_.items[static_cast<usize>(key - 1)].enabled);
}

Core::Status UITilePalette::setStampAnchor(UIVirtualGridViewItemKey key) noexcept
{
    if (!selectable(key))
    {
        return Core::failure(UIErrorCode::InvalidControlValue, "UI tile stamp requires an enabled anchor");
    }
    anchor_ = key;
    return Core::success();
}

std::optional<UITileStamp> UITilePalette::stampForKey(UIVirtualGridViewItemKey primary) const noexcept
{
    if (!selectable(primary) || (anchor_ != InvalidUIVirtualGridViewItemKey && !selectable(anchor_)))
    {
        return std::nullopt;
    }
    const u64 start = (anchor_ == InvalidUIVirtualGridViewItemKey ? primary : anchor_) - 1;
    const u64 end = primary - 1;
    const auto [left, right] = std::minmax({static_cast<u32>(start % columns_), static_cast<u32>(end % columns_)});
    const auto [top, bottom] = std::minmax({static_cast<u32>(start / columns_), static_cast<u32>(end / columns_)});
    return UITileStamp(left, top, right - left + 1, bottom - top + 1, columns_, config_.items);
}

UIVirtualGridViewDataSource UITilePalette::dataSource() const & noexcept
{
    return {
        .state = this,
        .itemCount = [](const void* state) noexcept { return static_cast<const UITilePalette*>(state)->tileCount(); },
        .resolveItem = [](const void* state, u64 index, UIVirtualGridViewItemDescriptor& output) noexcept {
            const auto& palette = *static_cast<const UITilePalette*>(state);
            if (index >= palette.tileCount())
            {
                return false;
            }
            const auto tile = palette.tileForKey(index + 1);
            output = {
                .key = tile->key,
                .enabled = tile->item.enabled,
                .presentation = {
                    .preview = tile->image,
                    .sampling = palette.config_.sampling,
                    .imageAccessibleName = tile->item.accessibleName,
                },
            };
            return true;
        },
        .isSelectionMember = [](const void* state, UIVirtualGridViewItemKey primary,
                                UIVirtualGridViewItemKey candidate) noexcept {
            const auto& palette = *static_cast<const UITilePalette*>(state);
            if (palette.anchor_ == InvalidUIVirtualGridViewItemKey || palette.anchor_ == primary)
            {
                return false;
            }
            const auto stamp = palette.stampForKey(primary);
            return stamp && stamp->contains(candidate);
        },
    };
}

} // namespace Tina::UI
