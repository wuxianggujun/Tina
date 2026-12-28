#pragma once

#include <tina/asset/MediaCook.hpp>

namespace Tina::Asset::Detail {
[[nodiscard]] Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels, TextureImportSettings settings);
[[nodiscard]] Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture,
                                             TextureImportSettings settings);
} // namespace Tina::Asset::Detail
