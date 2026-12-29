#pragma once

#include <tina/asset/MediaCook.hpp>
#include <tina/core/base/CancellationSignal.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace Tina::Asset::Detail {
using TextureLevels = std::array<AssetFormat::Texture2DLevelDesc, AssetFormat::Texture2DWire::MaxLevelCount>;
enum class MipBaseStorage { Copy, Borrow };

// The returned count covers the populated prefix of levels. Its spans borrow storage
// and, for Borrow, the caller's base pixels. The input must not alias storage.
[[nodiscard]] Core::Result<Core::u8> buildRgba8MipLevels(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    MipBaseStorage baseStorage, std::vector<std::byte>& storage, TextureLevels& levels,
    Core::CancellationToken cancellation);
// A mip filter requests a complete chain. A 1x1 base always disables the filter.
[[nodiscard]] Core::Result<std::vector<std::byte>> writeRgba8TexturePayload(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    AssetFormat::Texture2DSamplerDesc sampler, Core::CancellationToken cancellation);
[[nodiscard]] Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels,
    TextureImportSettings settings, Core::CancellationToken cancellation);
[[nodiscard]] Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture,
                                             TextureImportSettings settings);
} // namespace Tina::Asset::Detail
