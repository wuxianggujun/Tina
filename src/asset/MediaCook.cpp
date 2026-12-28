#include <tina/asset/MediaCook.hpp>
#include <tina/core/base/Types.hpp>

#include "AudioCook.hpp"
#include "DerivedAssetId.hpp"
#include "SourceImportCook.hpp"
#include "TextureImport.hpp"
#include "stb_image.h"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/core/io/PackageFile.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/text/Utf8.hpp>

#include "GltfFileSnapshot.hpp"
#include "core/io/PathUtil.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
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

// Only derived payloads live here. Source capture, the output identity and
// dependency graph are always rebuilt from the current request. A missing,
// damaged or unwritable cache must have the same behavior as a cold cook.
class MediaPayloadCache final {
public:
    MediaPayloadCache(std::string_view root, const MediaSourceCapture& source,
                      const SourceImportUnitContract& contract)
    {
        if (root.empty()) return;
        const auto& imports = source.result.sourceImports;
        key_ = std::to_string(static_cast<Core::u32>(contract.importerKind)) + "-" +
               std::to_string(contract.importerVersion) + "-" +
               std::to_string(static_cast<Core::u16>(imports.targetPlatform)) + "-";
        constexpr char hex[] = "0123456789abcdef";
        for (const auto& hash : {imports.sources[source.primarySourceIndex].contentHash, contract.settingsHash}) {
            for (const auto b : hash.bytes()) {
                const auto n = static_cast<Core::u8>(b);
                key_ += hex[n >> 4U];
                key_ += hex[n & 15U];
            }
        }
        path_ = Core::Detail::pathToUtf8(Core::Detail::pathFromUtf8Bytes(root) / (key_ + ".pck"));
    }

    template<class Validate, class Cook>
    Core::Result<std::vector<std::byte>> obtain(Validate validate, Cook cook,
                                               Core::CancellationToken cancellation) const
    {
        if (auto status = Detail::checkStopped(cancellation); !status)
            return Core::failure(std::move(status.error()));
        if (path_.empty()) return cook();
        {
            auto reader = Core::PackageReader::Open(path_, {.maxMetadataBytes = 4096});
            if (reader) {
                auto file = reader->viewFile(key_, 128ULL * 1024ULL * 1024ULL);
                if (file && validate(file->bytes())) {
                    if (auto status = Detail::checkStopped(cancellation); !status)
                        return Core::failure(std::move(status.error()));
                    const auto bytes = file->bytes();
                    return std::vector<std::byte>(bytes.begin(), bytes.end());
                }
            }
        }
        if (auto status = Detail::checkStopped(cancellation); !status)
            return Core::failure(std::move(status.error()));
        auto payload = cook();
        if (payload) {
            if (auto status = Detail::checkStopped(cancellation); !status)
                return Core::failure(std::move(status.error()));
            const Core::PackageWriteEntry entry{key_, *payload};
            (void)Core::writePackageFile(path_, std::span{&entry, 1U}, {.createParents = false});
        }
        return payload;
    }
private:
    std::string key_, path_;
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
    auto snapshot = GltfDetail::readMediaFileSnapshot(requestedPath, containmentRoot, maxFileBytes,
                                                      cancellation);
    if (!snapshot)
    {
        return Core::failure(std::move(snapshot.error()).withContext(
            "captureMediaPrimarySource", "readSource"));
    }
    if (auto status = Detail::checkStopped(cancellation); !status)
        return Core::failure(std::move(status.error()));
    auto sourceIndex = Detail::captureMediaSnapshot(capture.result.sourceImports, captureConfig,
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
                              const SourceImportUnitContract& contract)
try
{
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
        unit.outputs.push_back(SourceImportCapturedOutput{
            .assetId = asset.assetId,
            .assetKind = asset.assetKind,
        });
    }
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

    const auto& idSeed = capture->result.sourceImports.sources[capture->primarySourceIndex].path;
    auto contract = currentTextureSourceImportContract(idSeed, stableAssetId, settings);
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
    const MediaPayloadCache cache{captureConfig.derivedCacheRootUtf8, *capture, *contract};
    auto texturePayload = cache.obtain([&](auto bytes) {
        auto view = AssetFormat::parseTexture2DPayload(bytes);
        return view && view->width == headerWidth && view->height == headerHeight &&
               view->colorSpace == settings.colorSpace && view->sampler.minFilter == settings.filter &&
               view->sampler.magFilter == settings.filter && view->sampler.wrapU == settings.wrap &&
               view->sampler.wrapV == settings.wrap &&
               (view->levelCount > 1) == (settings.mipmaps && (headerWidth > 1 || headerHeight > 1)) &&
               view->pixelFormat == (settings.compression == TextureImportCompression::Bc3 ? AssetFormat::Texture2DPixelFormat::Bc3Rgba :
                                                           AssetFormat::Texture2DPixelFormat::Rgba8Unorm);
    }, [&]() -> Core::Result<std::vector<std::byte>> {
        int width = 0, height = 0, components = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
            stbi_load_from_memory(encoded, encodedSize, &width, &height, &components, 4), &stbi_image_free};
        if (!pixels || width != headerWidth || height != headerHeight) {
            return Core::failure(AssetErrorCode::InvalidCatalogConfig, "image decode failed");
        }
        return Detail::encodeImportedTexture(static_cast<Core::u16>(width), static_cast<Core::u16>(height),
            {reinterpret_cast<const std::byte*>(pixels.get()), static_cast<Core::usize>(pixelBytes64)},
            settings, cancellation);
    }, cancellation);
    if (!texturePayload)
    {
        return Core::failure(std::move(texturePayload.error()).withContext(
            "cookTextureFileToCatalogSourceResult", "texturePayload"));
    }

    if (auto status = checkStopped(cancellation); !status) return Core::failure(std::move(status.error()));
    auto derivedTextureId = deriveTextureMediaAssetId(idSeed);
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

    if (auto s = Detail::appendSheetCells(capture->result.request, textureId, settings); !s)
        return Core::failure(std::move(s.error()));
    if (auto status = finalizeMediaSourceImportUnit(capture->result,
                                                    capture->primarySourceIndex, *contract);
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
    const auto& idSeed = capture->result.sourceImports.sources[capture->primarySourceIndex].path;
    auto contract = currentAudioSourceImportContract(idSeed, stableAssetId, storage);
    if (!contract) return Core::failure(std::move(contract.error()));
    const MediaPayloadCache cache{captureConfig.derivedCacheRootUtf8, *capture, *contract};
    auto clipPayload = cache.obtain([&](auto bytes) {
        auto view = AssetFormat::parseAudioClipPayload(bytes);
        return view && view->storage == storage;
    }, [&]() { return cookAudioClipPayload(capture->sourceBytes, storage, cancellation); }, cancellation);
    if (!clipPayload)
    {
        return Core::failure(std::move(clipPayload.error()).withContext(
            "cookAudioFileToCatalogSourceResult", "clipPayload"));
    }

    auto derivedAudioId = deriveAudioMediaAssetId(idSeed);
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
                                                    capture->primarySourceIndex, *contract);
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
