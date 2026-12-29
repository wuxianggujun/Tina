#pragma once

#include <tina/asset/MediaCook.hpp>
#include <tina/core/base/CancellationSignal.hpp>
#include <tina/core/base/MoveOnlyFunction.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace Tina::Asset::Detail {
using TextureLevels = std::array<AssetFormat::Texture2DLevelDesc, AssetFormat::Texture2DWire::MaxLevelCount>;
using TextureCheckpoint = Core::MoveOnlyFunction<Core::Status(std::string_view phase)>;
enum class MipBaseStorage { Copy, Borrow };
enum class Rgba8Alpha { Preserve, Opaque };

// The returned count covers the populated prefix of levels. Its spans borrow storage
// and, for Borrow, the caller's base pixels. The input must not alias storage.
[[nodiscard]] Core::Result<Core::u8> buildRgba8MipLevels(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    MipBaseStorage baseStorage, std::vector<std::byte>& storage, TextureLevels& levels,
    TextureCheckpoint* checkpoint);
// Describe the complete chain without allocating pixel storage.
[[nodiscard]] Core::Result<Core::u8> describeRgba8MipLevels(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace, TextureLevels& levels);
// The destination extents come from the validated layout. Source must not alias output.
[[nodiscard]] Core::Status buildNextRgba8MipLevel(
    AssetFormat::Texture2DLevelDesc source, Core::u16 width, Core::u16 height,
    AssetFormat::Texture2DColorSpace colorSpace,
    std::vector<std::byte>& output, TextureCheckpoint* checkpoint);
// A mip filter requests a complete chain. A 1x1 base always disables the filter.
// Opaque replaces coverage in the output base and its mips, never in the caller's pixels.
[[nodiscard]] Core::Result<std::vector<std::byte>> writeRgba8TexturePayload(
    AssetFormat::Texture2DLevelDesc base, AssetFormat::Texture2DColorSpace colorSpace,
    AssetFormat::Texture2DSamplerDesc sampler, TextureCheckpoint* checkpoint,
    Rgba8Alpha alpha = Rgba8Alpha::Preserve);
[[nodiscard]] Core::Result<std::vector<std::byte>> encodeImportedTexture(
    Core::u16 width, Core::u16 height, std::span<const std::byte> pixels,
    TextureImportSettings settings, Core::CancellationToken cancellation);
// Requires a validated sheet grid. On failure the caller discards the unpublished request.
[[nodiscard]] Core::Status appendSheetCells(CatalogCookRequest& request, Core::AssetId texture,
                                            TextureImportSettings settings, TextureCheckpoint& checkpoint);
} // namespace Tina::Asset::Detail
