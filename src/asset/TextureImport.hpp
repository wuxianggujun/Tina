#pragma once

#include <tina/asset/MediaCook.hpp>
#include <tina/asset/TextureMipChain.hpp>
#include <tina/core/base/CancellationSignal.hpp>

namespace Tina::Asset::Detail {
[[nodiscard]] Core::Result<Texture2DMipChainRgba8> buildTexture2DMipChainRgba8(
    Core::u16 width, Core::u16 height, std::span<const std::byte> rgba8BasePixels,
    AssetFormat::Texture2DColorSpace colorSpace, Core::CancellationToken cancellation);
[[nodiscard]] Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels,
    TextureImportSettings settings, Core::CancellationToken cancellation);
[[nodiscard]] Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture,
                                             TextureImportSettings settings);
} // namespace Tina::Asset::Detail
