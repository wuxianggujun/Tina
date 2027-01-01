#pragma once

#include <tina/asset/CatalogCook.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/error/Result.hpp>

#include <string_view>

namespace Tina::Asset {

// BC1 requires fully opaque input. Automatic keeps the RGBA8/BC3 policy.
enum class TextureImportCompression : Core::u8 { Rgba8, Bc3, Automatic, Bc1 };

// A 1x1 grid is a standalone image. A larger grid must divide the image
// exactly. Its cells have no gutters, so its sampler must disable mipmaps.
struct TextureImportSettings final {
    AssetFormat::Texture2DColorSpace colorSpace = AssetFormat::Texture2DColorSpace::Srgb;
    AssetFormat::Texture2DFilterMode filter = AssetFormat::Texture2DFilterMode::Linear;
    AssetFormat::Texture2DWrapMode wrap = AssetFormat::Texture2DWrapMode::Clamp;
    bool mipmaps = true;
    TextureImportCompression compression = TextureImportCompression::Rgba8;
    Core::u16 columns = 1;
    Core::u16 rows = 1;
    static constexpr Core::u32 MaxCells = 1024;
    [[nodiscard]] constexpr bool sheet() const noexcept { return columns > 1 || rows > 1; }
    bool operator==(const TextureImportSettings&) const = default;
};

// One-step media importers for the source import pipeline.
//
// PNG/JPEG produces a Texture2D (sRGB RGBA8 with a full mip chain by default)
// and optionally one Sprite per grid cell. Sprite2D accepts either kind.
// The AssetId is derived deterministically from the canonical source-root-
// relative path unless a valid stableAssetId override is supplied.
//
// cookAudioFileToCatalogSourceResult: WAV, FLAC, MP3, Ogg Vorbis/Opus source bytes
// cook into one AudioClip v2. MemoryPcm stores float32; EncodedStream transcodes
// to 48 kHz Ogg Opus. Identity rule is unchanged. MemoryPcm over 16 MiB fails.
// See AudioDecode.hpp for source/PCM byte budgets.
[[nodiscard]] Core::Result<Core::AssetId>
deriveTextureMediaAssetId(std::string_view normalizedSourcePath) noexcept;

[[nodiscard]] Core::Result<Core::AssetId>
deriveAudioMediaAssetId(std::string_view normalizedSourcePath) noexcept;

[[nodiscard]] Core::Result<CatalogCookSourceResult>
cookTextureFileToCatalogSourceResult(std::string_view imageUtf8Path,
                                     AssetFormat::TargetPlatform targetPlatform,
                                     SourceImportCaptureConfig captureConfig,
                                     Core::AssetId stableAssetId = {},
                                     TextureImportSettings settings = {}) noexcept;

[[nodiscard]] Core::Result<CatalogCookSourceResult>
cookAudioFileToCatalogSourceResult(std::string_view audioUtf8Path,
                                   AssetFormat::TargetPlatform targetPlatform,
                                   SourceImportCaptureConfig captureConfig,
                                   Core::AssetId stableAssetId = {},
                                   AssetFormat::AudioClipStorage storage =
                                       AssetFormat::AudioClipStorage::MemoryPcm) noexcept;

} // namespace Tina::Asset
