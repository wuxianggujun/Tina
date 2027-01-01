#include <tina/asset/MediaCook.hpp>
#include <tina/core/base/Types.hpp>

#include "AudioCook.hpp"
#include "DerivedAssetId.hpp"
#include "MediaPayloadCache.hpp"
#include "SourceImportCook.hpp"
#include "TextureDecode.hpp"
#include "TextureImport.hpp"
#include "stb_image.h"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/text/Utf8.hpp>

#include "GltfFileSnapshot.hpp"
#include "asset_format/AudioClipVerification.hpp"
#include "core/io/PathUtil.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <new>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

inline constexpr Core::u64 MaxImageSourceFileBytes = 64ULL * 1024ULL * 1024ULL;
inline constexpr Core::u64 MaxImageDecodedBytes = 64ULL * 1024ULL * 1024ULL;

[[nodiscard]] bool checkedMultiply(Core::u64 left, Core::u64 right,
                                   Core::u64& result) noexcept
{
    if (left != 0U && right > (std::numeric_limits<Core::u64>::max)() / left)
    {
        return false;
    }
    result = left * right;
    return true;
}

[[nodiscard]] Core::AssetId deriveMediaAssetIdUnchecked(std::string_view seed, Core::u8 tag)
{
    const auto kind = tag == Detail::AudioMediaAssetIdTag
                          ? AssetFormat::AssetKind::AudioClip
                          : AssetFormat::AssetKind::Texture2D;
    return Detail::deriveVersionedAssetId(seed, kind, tag, 0U);
}

struct MediaSourceCapture final {
    CatalogCookSourceResult result{};
    Core::u32 primarySourceIndex = 0;
    std::vector<std::byte> sourceBytes{};
};

[[nodiscard]] Core::Result<MediaSourceCapture>
captureMediaPrimarySource(std::string_view sourceUtf8Path,
                          AssetFormat::TargetPlatform targetPlatform,
                          const SourceImportCaptureConfig& captureConfig,
                          Core::u64 maxFileBytes, Core::CancellationToken cancellation)
{
    if (auto status = Detail::checkStopped(cancellation); !status)
        return Core::failure(std::move(status.error()));
    if (sourceUtf8Path.empty() || !Core::isStrictUtf8WithoutNul(sourceUtf8Path))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "media source path must be strict UTF-8 without NUL");
    }
    if (targetPlatform == AssetFormat::TargetPlatform::Invalid)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "media cook target platform must be valid");
    }
    if (captureConfig.sourceRootUtf8.empty() ||
        !Core::isStrictUtf8WithoutNul(captureConfig.sourceRootUtf8))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "media source root must be strict UTF-8 without NUL");
    }

    const auto requestedPath = Core::Detail::pathFromUtf8Bytes(sourceUtf8Path);
    const auto requestedRoot = Core::Detail::pathFromUtf8Bytes(captureConfig.sourceRootUtf8);
    std::error_code errorCode;
    auto containmentRoot = std::filesystem::canonical(requestedRoot, errorCode);
    if (errorCode || !std::filesystem::is_directory(containmentRoot, errorCode) || errorCode)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "media source root must resolve to a directory");
    }
    containmentRoot = GltfDetail::snapshotContainmentPath(std::move(containmentRoot));

    MediaSourceCapture capture{};
    capture.result.sourceImports.targetPlatform = targetPlatform;
    if (auto status = Detail::checkStopped(cancellation); !status)
        return Core::failure(std::move(status.error()));
    Core::Detail::HashCheckpoint checkpoint = [cancellation](std::string_view) {
        return Detail::checkStopped(cancellation);
    };
    auto snapshot = GltfDetail::readCapturedFileSnapshot(
        requestedPath, containmentRoot, maxFileBytes, GltfDetail::CapturedFileKind::Primary, checkpoint);
    if (!snapshot)
    {
        return Core::failure(std::move(snapshot.error()).withContext(
            "captureMediaPrimarySource", "readSource"));
    }
    if (auto status = Detail::checkStopped(cancellation); !status)
        return Core::failure(std::move(status.error()));
    auto sourceIndex = Detail::captureWholeFileSnapshot(capture.result.sourceImports, captureConfig,
                                                       sourceUtf8Path, *snapshot);
    if (!sourceIndex)
    {
        return Core::failure(std::move(sourceIndex.error()).withContext(
            "captureMediaPrimarySource", "capturePrimary"));
    }
    capture.sourceBytes = std::move(snapshot->bytes);
    capture.primarySourceIndex = *sourceIndex;
    return capture;
}

[[nodiscard]] Core::Status
finalizeMediaSourceImportUnit(CatalogCookSourceResult& result, Core::u32 primarySourceIndex,
                              const SourceImportUnitContract& contract,
                              Core::CancellationToken cancellation)
try
{
    if (auto status = Detail::checkStopped(cancellation); !status) return status;
    if (primarySourceIndex >= result.sourceImports.sources.size() ||
        result.request.assets.size() > AssetFormat::SourceImportWire::MaxOutputs)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "media source import contract exceeds current metadata limits");
    }
    SourceImportCapturedUnit unit{
        .unitId = contract.unitId,
        .importerKind = contract.importerKind,
        .importerVersion = contract.importerVersion,
        .settingsHash = contract.settingsHash,
    };
    unit.inputs.reserve(result.sourceImports.sources.size());
    for (Core::u32 sourceIndex = 0; sourceIndex < result.sourceImports.sources.size(); ++sourceIndex)
    {
        unit.inputs.push_back(SourceImportCapturedInput{
            .sourceIndex = sourceIndex,
            .flags = sourceIndex == primarySourceIndex
                         ? AssetFormat::SourceImportInputFlags::Primary
                         : AssetFormat::SourceImportInputFlags::None,
        });
    }
    unit.outputs.reserve(result.request.assets.size());
    for (const auto& asset : result.request.assets)
    {
        if (auto status = Detail::checkStopped(cancellation); !status) return status;
        unit.outputs.push_back(SourceImportCapturedOutput{
            .assetId = asset.assetId,
            .assetKind = asset.assetKind,
        });
    }
    if (auto status = Detail::checkStopped(cancellation); !status) return status;
    result.sourceImports.units.push_back(std::move(unit));
    return Core::success();
}
catch (const std::bad_alloc&)
{
    return Core::failure(AssetErrorCode::AllocationFailed,
                         "media source import unit allocation failed");
}

} // namespace

Core::Result<Core::AssetId>
deriveTextureMediaAssetId(std::string_view normalizedSourcePath) noexcept
{
    if (normalizedSourcePath.empty() ||
        !Core::isStrictUtf8WithoutNul(normalizedSourcePath))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "texture media identity path must be strict UTF-8 without NUL");
    }
    return deriveMediaAssetIdUnchecked(normalizedSourcePath, Detail::TextureMediaAssetIdTag);
}

Core::Result<Core::AssetId>
deriveAudioMediaAssetId(std::string_view normalizedSourcePath) noexcept
{
    if (normalizedSourcePath.empty() ||
        !Core::isStrictUtf8WithoutNul(normalizedSourcePath))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "audio media identity path must be strict UTF-8 without NUL");
    }
    return deriveMediaAssetIdUnchecked(normalizedSourcePath, Detail::AudioMediaAssetIdTag);
}

Core::Result<CatalogCookSourceResult>
cookTextureFileToCatalogSourceResult(std::string_view imageUtf8Path,
                                     AssetFormat::TargetPlatform targetPlatform,
                                     SourceImportCaptureConfig captureConfig,
                                     Core::AssetId stableAssetId, TextureImportSettings settings) noexcept
{
    return Detail::cookTextureSource(imageUtf8Path, targetPlatform, captureConfig, stableAssetId, settings, {});
}

Core::Result<CatalogCookSourceResult> Detail::cookTextureSource(
    std::string_view imageUtf8Path, AssetFormat::TargetPlatform targetPlatform,
    SourceImportCaptureConfig captureConfig, Core::AssetId stableAssetId,
    TextureImportSettings settings, Core::CancellationToken cancellation) noexcept
try
{
    auto capture = captureMediaPrimarySource(imageUtf8Path, targetPlatform, captureConfig,
                                             MaxImageSourceFileBytes, cancellation);
    if (!capture)
    {
        return Core::failure(std::move(capture.error()).withContext(
            "cookTextureFileToCatalogSourceResult", "primarySource"));
    }
    if (auto status = checkStopped(cancellation); !status) return Core::failure(std::move(status.error()));
    const auto& encodedBytes = capture->sourceBytes;
    if (encodedBytes.size() > static_cast<Core::u64>((std::numeric_limits<int>::max)()))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "image file too large to decode");
    }
    const auto* encoded = reinterpret_cast<const stbi_uc*>(encodedBytes.data());
    const int encodedSize = static_cast<int>(encodedBytes.size());
    int headerWidth = 0;
    int headerHeight = 0;
    int headerComponents = 0;
    if (stbi_info_from_memory(encoded, encodedSize, &headerWidth, &headerHeight,
                              &headerComponents) == 0 ||
        headerWidth <= 0 || headerHeight <= 0 ||
        headerWidth > static_cast<int>(AssetFormat::Texture2DWire::MaxDimension) ||
        headerHeight > static_cast<int>(AssetFormat::Texture2DWire::MaxDimension))
    {
        // Bounded by the wire limit rather than by what fits in u16: an oversized image
        // would otherwise decode and build a whole mip chain before the payload writer
        // rejected it, and report a wire-layer error that never names the real limit.
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "image is not a decodable Texture2D source or exceeds size limits");
    }
    Core::u64 pixelBytes64 = 0;
    if (!checkedMultiply(static_cast<Core::u64>(headerWidth),
                         static_cast<Core::u64>(headerHeight), pixelBytes64) ||
        !checkedMultiply(pixelBytes64, 4U, pixelBytes64) ||
        pixelBytes64 > MaxImageDecodedBytes ||
        pixelBytes64 > static_cast<Core::u64>((std::numeric_limits<Tina::Core::usize>::max)()))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "decoded image exceeds the configured pixel byte budget");
    }

    const auto& primary = capture->result.sourceImports.sources[capture->primarySourceIndex];
    auto contract = currentTextureSourceImportContract(primary.path, stableAssetId, settings);
    if (!contract) return Core::failure(std::move(contract.error()));
    if (headerWidth % settings.columns != 0 || headerHeight % settings.rows != 0) {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "Sprite grid must divide image dimensions exactly");
    }
    // Preserve small artwork, pixel art and gutterless atlas cells. The
    // automatic preference remains part of the contract across image edits.
    if (settings.compression == TextureImportCompression::Automatic) {
        const bool desktop = targetPlatform == AssetFormat::TargetPlatform::WindowsX64 ||
                             targetPlatform == AssetFormat::TargetPlatform::LinuxX64;
        const bool compress = desktop && !settings.sheet() && settings.filter == AssetFormat::Texture2DFilterMode::Linear &&
                              settings.colorSpace == AssetFormat::Texture2DColorSpace::Srgb &&
                              headerWidth >= 64 && headerHeight >= 64 && pixelBytes64 >= 256U * 256U * 4U;
        settings.compression = compress ? TextureImportCompression::Bc3 : TextureImportCompression::Rgba8;
    }
    const auto pixelFormat = settings.compression == TextureImportCompression::Bc1 ? AssetFormat::Texture2DPixelFormat::Bc1Rgba :
                             settings.compression == TextureImportCompression::Bc3 ? AssetFormat::Texture2DPixelFormat::Bc3Rgba :
                                                                                   AssetFormat::Texture2DPixelFormat::Rgba8Unorm;
    const MediaPayloadCache cache{captureConfig.derivedCacheRootUtf8, primary.contentHash, targetPlatform, *contract};
    auto texturePayload = cache.obtain([&](auto bytes, auto&) {
        auto view = AssetFormat::parseTexture2DPayload(bytes);
        return view && view->width == headerWidth && view->height == headerHeight &&
               view->colorSpace == settings.colorSpace && view->sampler.minFilter == settings.filter &&
               view->sampler.magFilter == settings.filter && view->sampler.wrapU == settings.wrap &&
               view->sampler.wrapV == settings.wrap &&
               (view->levelCount > 1) == (settings.mipmaps && (headerWidth > 1 || headerHeight > 1)) &&
               view->pixelFormat == pixelFormat;
    }, [&]() -> Core::Result<std::vector<std::byte>> {
        auto pixels = decodeTextureRgba8(encodedBytes, headerWidth, headerHeight,
            [cancellation](std::string_view) noexcept { return cancellation.cancellationRequested(); });
        if (!pixels) return Core::failure(std::move(pixels.error()));
        // The decoder owns its pixels and the source record already has its digest.
        // Release the encoded snapshot before allocating mips or compressed blocks.
        std::vector<std::byte>{}.swap(capture->sourceBytes);
        return Detail::encodeImportedTexture(static_cast<Core::u16>(headerWidth), static_cast<Core::u16>(headerHeight),
            {pixels->get(), static_cast<Core::usize>(pixelBytes64)},
            settings, cancellation);
    }, mediaCacheCheckpoint(cancellation));
    if (!texturePayload)
    {
        return Core::failure(std::move(texturePayload.error()).withContext(
            "cookTextureFileToCatalogSourceResult", "texturePayload"));
    }

    if (auto status = checkStopped(cancellation); !status) return Core::failure(std::move(status.error()));
    auto derivedTextureId = deriveTextureMediaAssetId(primary.path);
    if (!derivedTextureId)
    {
        return Core::failure(std::move(derivedTextureId.error()));
    }
    const Core::AssetId textureId = stableAssetId ? stableAssetId : *derivedTextureId;

    capture->result.request.targetPlatform = targetPlatform;
    capture->result.request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::Texture2D,
        .assetId = textureId,
        .assetTypeVersion = AssetFormat::Texture2DWire::SchemaVersion,
        .payload = std::move(*texturePayload),
    });

    if (settings.sheet()) {
        TextureCheckpoint checkpoint = [cancellation](std::string_view phase) -> Core::Status {
            if (auto status = checkStopped(cancellation); !status)
                return Core::failure(std::move(status.error()).withContext("appendSheetCells", phase));
            return Core::success();
        };
        if (auto status = appendSheetCells(capture->result.request, textureId, settings, checkpoint); !status)
            return Core::failure(std::move(status.error()));
    }
    if (auto status = finalizeMediaSourceImportUnit(capture->result,
                                                    capture->primarySourceIndex, *contract, cancellation);
        !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return std::move(capture->result);
}
catch (const std::bad_alloc&)
{
    return Core::failure(AssetErrorCode::AllocationFailed, "texture media cook allocation failed");
}
catch (const std::filesystem::filesystem_error&)
{
    return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                         "texture media cook filesystem operation failed");
}
catch (const std::system_error&)
{
    return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                         "texture media cook system path operation failed");
}
catch (...)
{
    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                         "unexpected texture media cook failure");
}

Core::Result<CatalogCookSourceResult>
cookAudioFileToCatalogSourceResult(std::string_view audioUtf8Path,
                                   AssetFormat::TargetPlatform targetPlatform,
                                   SourceImportCaptureConfig captureConfig,
                                   Core::AssetId stableAssetId,
                                   AssetFormat::AudioClipStorage storage) noexcept
{
    return Detail::cookAudioSource(audioUtf8Path, targetPlatform, captureConfig, stableAssetId, storage, {});
}

Core::Result<CatalogCookSourceResult> Detail::cookAudioSource(
    std::string_view audioUtf8Path, AssetFormat::TargetPlatform targetPlatform,
    SourceImportCaptureConfig captureConfig, Core::AssetId stableAssetId,
    AssetFormat::AudioClipStorage storage, Core::CancellationToken cancellation) noexcept
try
{
    auto capture = captureMediaPrimarySource(audioUtf8Path, targetPlatform, captureConfig,
                                             Detail::MaxAudioSourceFileBytes, cancellation);
    if (!capture)
    {
        return Core::failure(std::move(capture.error()).withContext(
            "cookAudioFileToCatalogSourceResult", "primarySource"));
    }
    if (auto status = checkStopped(cancellation); !status) return Core::failure(std::move(status.error()));
    const auto& primary = capture->result.sourceImports.sources[capture->primarySourceIndex];
    auto contract = currentAudioSourceImportContract(primary.path, stableAssetId, storage);
    if (!contract) return Core::failure(std::move(contract.error()));
    const MediaPayloadCache cache{captureConfig.derivedCacheRootUtf8, primary.contentHash, targetPlatform, *contract};
    auto clipPayload = cache.obtain([storage](auto bytes, auto& checkpoint) -> Core::Result<bool> {
        auto view = AssetFormat::Detail::parseAudioClipPayload(bytes, &checkpoint);
        if (!view) return Core::failure(std::move(view.error()));
        return view->storage == storage;
    }, [&]() { return cookAudioClipPayload(capture->sourceBytes, storage, cancellation); },
        mediaCacheCheckpoint(cancellation));
    if (!clipPayload)
    {
        return Core::failure(std::move(clipPayload.error()).withContext(
            "cookAudioFileToCatalogSourceResult", "clipPayload"));
    }

    auto derivedAudioId = deriveAudioMediaAssetId(primary.path);
    if (!derivedAudioId)
    {
        return Core::failure(std::move(derivedAudioId.error()));
    }
    capture->result.request.targetPlatform = targetPlatform;
    capture->result.request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::AudioClip,
        .assetId = stableAssetId ? stableAssetId : *derivedAudioId,
        .assetTypeVersion = AssetFormat::AudioClipWire::SchemaVersion,
        .payload = std::move(*clipPayload),
    });

    if (auto status = finalizeMediaSourceImportUnit(capture->result,
                                                    capture->primarySourceIndex, *contract, cancellation);
        !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return std::move(capture->result);
}
catch (const std::bad_alloc&)
{
    return Core::failure(AssetErrorCode::AllocationFailed, "audio media cook allocation failed");
}
catch (const std::filesystem::filesystem_error&)
{
    return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                         "audio media cook filesystem operation failed");
}
catch (const std::system_error&)
{
    return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                         "audio media cook system path operation failed");
}
catch (...)
{
    return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                         "unexpected audio media cook failure");
}

} // namespace Tina::Asset
