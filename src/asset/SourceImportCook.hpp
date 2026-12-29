#pragma once

#include "../core/hash/ContentHashStream.hpp"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/GltfCook.hpp>
#include <tina/asset/MediaCook.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/core/base/CancellationSignal.hpp>
#include <tina/core/base/MoveOnlyFunction.hpp>

#include <span>
#include <string_view>
#include <utility>

namespace Tina::Asset::GltfDetail {
struct ExternalBufferSnapshot;
struct FileSnapshot;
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

// Only for a complete, unmodified snapshot returned by readCapturedFileSnapshot.
[[nodiscard]] Core::Result<Core::u32> captureWholeFileSnapshot(
    SourceImportCandidate& candidate, const SourceImportCaptureConfig& config,
    std::string_view sourceUtf8Path, const GltfDetail::FileSnapshot& snapshot);

// Only the declared prefix read into the cooker's buffer participates in source identity.
[[nodiscard]] Core::Result<Core::u32> captureGltfBufferSnapshot(
    SourceImportCandidate& candidate, const SourceImportCaptureConfig& config,
    std::string_view sourceUtf8Path, const GltfDetail::ExternalBufferSnapshot& snapshot);

// The recipe parser retains the input until its whole-file digest is complete.
[[nodiscard]] Core::Result<Core::u32> captureRecipeSource(
    SourceImportCandidate& candidate, const SourceImportCaptureConfig& config,
    std::string_view sourceUtf8Path, std::span<const std::byte> bytes,
    Core::Detail::HashCheckpoint& checkpoint);

// Also polled inside the synchronous image decoder. Never allocate or throw
// from this predicate. Standalone cookers pass an empty predicate.
using GltfCookStop = Core::MoveOnlyFunction<bool(std::string_view phase)>;
[[nodiscard]] Core::Result<CatalogCookSourceResult> cookGltfSource(
    std::string_view gltfUtf8Path, AssetFormat::TargetPlatform targetPlatform,
    const SourceImportCaptureConfig* captureConfig, GltfCookIds ids, GltfCookStop stop) noexcept;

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

// Public cookers borrow a caller-owned request. The import pipeline transfers its
// private request so that the payloads can be dropped before mapping the new file.
class StageCookInput final {
  public:
    explicit StageCookInput(const CatalogCookRequest& borrowed) noexcept : m_borrowed(&borrowed) {}
    explicit StageCookInput(CatalogCookRequest&& owned) noexcept : m_owned(std::move(owned)) {}
    StageCookInput(const StageCookInput&) = delete;
    StageCookInput& operator=(const StageCookInput&) = delete;

    [[nodiscard]] const CatalogCookRequest& request() const noexcept { return m_borrowed ? *m_borrowed : m_owned; }
    void releaseOwnedAssets() noexcept { m_owned.assets.clear(); }

  private:
    const CatalogCookRequest* m_borrowed = nullptr;
    CatalogCookRequest m_owned{};
};

// Borrow the token only for this synchronous stage. Direct cooker calls pass an empty token.
[[nodiscard]] Core::Result<CatalogSnapshot> cookAndStageCatalogPackage(
    std::string_view stagingRootUtf8, StageCookInput input,
    CatalogPackageStageConfig config, Core::CancellationToken cancellation);

[[nodiscard]] Core::Result<CatalogSnapshot> cookAndStageIncrementalCatalogPackage(
    std::string_view stagingRootUtf8, std::string_view baselineRootUtf8,
    const CatalogSnapshot& baseline, std::span<const Core::AssetId> cleanAssetIds,
    StageCookInput input, CatalogPackageStageConfig config,
    Core::CancellationToken cancellation);

} // namespace Tina::Asset::Detail
