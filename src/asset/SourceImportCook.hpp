#pragma once

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/MediaCook.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/core/base/CancellationSignal.hpp>

#include <span>

namespace Tina::Asset::GltfDetail {
struct MediaFileSnapshot;
}

namespace Tina::Asset::Detail {

[[nodiscard]] inline Core::Status checkStopped(Core::CancellationToken cancellation)
{
    if (cancellation.cancellationRequested())
    {
        return Core::failure(AssetErrorCode::SourceImportCancelled,
                             "source import pipeline was cancelled");
    }
    return Core::success();
}

// Requires a validated baseline and revision. Descriptions must come straight from
// the probe factories or pass validateProbeDesc first. Never trust a caller's locator.
[[nodiscard]] Core::Result<SourceImportBatchProbeResult> probePreparedSourceImportUnits(
    const AssetFormat::SourceImportMetadataView& baseline,
    AssetFormat::SourceImportManifestRevision currentCatalogRevision,
    std::span<const SourceImportUnitProbeDesc> descs, Core::CancellationToken cancellation);

// Only for a complete, unmodified snapshot returned by readMediaFileSnapshot.
[[nodiscard]] Core::Result<Core::u32> captureMediaSnapshot(
    SourceImportCandidate& candidate, const SourceImportCaptureConfig& config,
    std::string_view sourceUtf8Path, const GltfDetail::MediaFileSnapshot& snapshot);

[[nodiscard]] Core::Result<CatalogCookSourceResult> cookTextureSource(
    std::string_view imageUtf8Path, AssetFormat::TargetPlatform targetPlatform,
    SourceImportCaptureConfig captureConfig, Core::AssetId stableAssetId,
    TextureImportSettings settings, Core::CancellationToken cancellation) noexcept;

[[nodiscard]] Core::Result<CatalogCookSourceResult> cookAudioSource(
    std::string_view audioUtf8Path, AssetFormat::TargetPlatform targetPlatform,
    SourceImportCaptureConfig captureConfig, Core::AssetId stableAssetId,
    AssetFormat::AudioClipStorage storage, Core::CancellationToken cancellation) noexcept;

[[nodiscard]] Core::Result<CatalogCookSourceResult> loadCatalogCookRecipeFileInternal(
    std::string_view recipeUtf8Path, const SourceImportCaptureConfig* captureConfig,
    Core::CancellationToken cancellation);

} // namespace Tina::Asset::Detail
