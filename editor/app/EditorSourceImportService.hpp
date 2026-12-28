#pragma once

#include "EditorSourceImportIngress.hpp"
#include "EditorSourceImportLimits.hpp"

#include <tina/asset/SourceImportPipeline.hpp>
#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/editor/ProjectAssetBrowser.hpp>

#include <functional>
#include <memory>
#include <memory_resource>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace Tina::EditorApp::Detail {

class EditorSourceImportTransaction;

struct EditorAssetMetadataRecord final {
    Core::AssetId assetId{};
    std::string displayName{};
    std::string folderPathUtf8{};
};

// Sorted by AssetId. The index refers only to the unitOutputs it travels with.
// Active entries share one workspace status for the whole batch.
struct EditorAssetImportHistoryEntry final {
    Core::AssetId assetId{};
    Core::u32 mappingIndex = 0;
    bool active = true;
};

enum class EditorSourceImportUnitKind : Core::u8 {
    CatalogRecipe = 0,
    Gltf = 1,
    Texture = 2,
    Audio = 3,
};

struct EditorSourceImportUnit final {
    EditorSourceImportUnitKind kind = EditorSourceImportUnitKind::CatalogRecipe;
    std::string sourcePathUtf8{};
    Asset::GltfCookIds gltfIds{};
    // Set only when a renamed media source must retain its existing
    // Catalog identity. Invalid keeps the normal path-derived identity.
    Core::AssetId mediaAssetId{};
    AssetFormat::AudioClipStorage audioStorage = AssetFormat::AudioClipStorage::MemoryPcm;
    Asset::TextureImportSettings texture{};
};

[[nodiscard]] Core::Result<Asset::TextureImportSettings> readTextureImportSettings(
    const Asset::CatalogSnapshot& catalog, Core::AssetId texture, Core::AssetId cell, Core::u32 cellCount);
[[nodiscard]] std::string sheetCellLabel(const Asset::CatalogSnapshot& catalog, Core::AssetId cell);

// units is the currently intended set or an explicit replacement set. selectedPathsUtf8 is an
// optional user selection which the worker ingresses and merges before cooking. Both collections
// are owned so no UI or file-dialog storage crosses the worker boundary.
struct EditorSourceImportRequest final {
    std::string sourceRootUtf8{};
    std::string baselineCatalogRootUtf8{};
    std::string baselineStatePathUtf8{};
    std::string freshStageRootUtf8{};
    std::string freshStageStatePathUtf8{};
    AssetFormat::TargetPlatform targetPlatform = AssetFormat::TargetPlatform::Invalid;
    std::vector<EditorSourceImportUnit> units{};
    std::vector<std::string> selectedPathsUtf8{};
    // Empty selects storage by duration for new audio and retains existing settings.
    std::vector<AssetFormat::AudioClipStorage> selectedAudioStorage{};
    // Only populated for a project with a published editing snapshot. The
    // importer state stays bound to the separate, source-only package.
    std::string previousAuthoringRootUtf8{};
    std::string freshAuthoringRootUtf8{};
    std::string derivedCacheRootUtf8{};
    // Owned names and folders for authored entries in the merged snapshot.
    std::vector<EditorAssetMetadataRecord> assetMetadata{};
};

enum class EditorSourceImportMode : Core::u8 {
    CleanReuse = 0,
    FullRecook = 1,
    IncrementalRecook = 2,
};

struct EditorSourceImportStatistics final {
    EditorSourceImportMode mode = EditorSourceImportMode::FullRecook;
    Core::u32 unitsTotal = 0;
    Core::u32 unitsRecooked = 0;
    Core::u32 unitsRemoved = 0;
    Core::u32 objectsReused = 0;
    Core::u32 objectsCooked = 0;
    Core::u64 cookedPayloadBytes = 0;
    Core::u64 transientMemoryPeakBytes = 0;
    Core::u64 transientMemoryBytesAfterRelease = 0;
    Core::u32 authoredObjectsPreserved = 0;
};

struct EditorImportStageFiles final {
    EditorSourceFileStamp sourcePackage{};
    EditorSourceFileStamp state{};
    EditorSourceFileStamp editingPackage{};
};

// A successful worker result means the requested fresh stage and state file have completed
// current-schema package validation. The service publishes their request-owned paths only after
// the worker has stopped.
struct EditorSourceImportWorkResult final {
    Asset::CatalogSnapshot catalog{};
    EditorSourceImportStatistics statistics{};
    bool stageCreated = true;
    std::vector<EditorSourceImportUnit> intendedUnits{};
    std::optional<EditorSourceImportIngress> ingress{};
    Core::u32 selectedPathCount = 0;
    Core::u32 addedUnitCount = 0;
    Core::u32 copiedFileCount = 0;
    Core::u32 reusedFileCount = 0;
    std::vector<Asset::SourceImportPipelineUnitOutput> unitOutputs{};
    std::vector<EditorAssetImportHistoryEntry> history{};
    EditorImportStageFiles files{};
    // Only a replacement Catalog needs a new Project Assets model.
    std::optional<Editor::ProjectAssetBrowserModel> browser{};
};

struct EditorSourceImportReadyStage final {
    Asset::CatalogSnapshot catalog{};
    std::string stageRootUtf8{};
    std::string statePathUtf8{};
    EditorSourceImportStatistics statistics{};
    // False means the validated baseline was already current; no Catalog reload is required.
    bool stageCreated = true;
    std::vector<EditorSourceImportUnit> intendedUnits{};
    std::optional<EditorSourceImportIngress> ingress{};
    Core::u32 selectedPathCount = 0;
    Core::u32 addedUnitCount = 0;
    Core::u32 copiedFileCount = 0;
    Core::u32 reusedFileCount = 0;
    std::vector<Asset::SourceImportPipelineUnitOutput> unitOutputs{};
    std::vector<EditorAssetImportHistoryEntry> history{};
    EditorImportStageFiles files{};
    std::optional<Editor::ProjectAssetBrowserModel> browser{};
};

struct EditorSourceImportServiceConfig final {
    Core::u32 maxUnits = EditorSourceImportUnitCapacity;
    Core::usize maxPathBytes = 4096;
    Core::usize maxAggregatePathBytes = 4U * 1024U * 1024U;
    Core::usize maxErrorMessageBytes = 1024;
    Core::u32 maxErrorContexts = 8;
    Core::usize maxErrorContextBytes = 512;
};

using EditorSourceImportWorker = std::function<Core::Result<EditorSourceImportWorkResult>(
    const EditorSourceImportRequest&, std::stop_token)>;

// These are validation ceilings. The snapshot allocates only the entries present.
inline void applyEditorCatalogLimits(Asset::CatalogConfig& catalog) noexcept
{
    catalog.maxEntries = 4096U;
    catalog.maxDependencies = 16384U;
    catalog.maxDependenciesPerAsset = AssetFormat::Wire::MaxDependenciesPerAsset;
}

[[nodiscard]] Asset::CatalogPackageStageConfig
makeEditorSourceImportStageConfig(std::pmr::memory_resource& transientMemory) noexcept;

// Each request owns a worker-local validation pool. No request-sized block is
// retained by the service after the worker publishes its value-only result.
[[nodiscard]] EditorSourceImportWorker makeEditorSourceImportPipelineWorker();

enum class EditorSourceImportServiceState : Core::u8 {
    Idle = 0,
    Running = 1,
    Ready = 2,
    Failed = 3,
    Cancelling = 4,
};

enum class EditorSourceImportPhase : Core::u8 {
    Idle = 0,
    Preparing = 1,
    Copying = 2,
    Cooking = 3,
    ReadyToCommit = 4,
    Failed = 5,
    Cancelling = 6,
};

// Owner-thread state machine. The worker receives one immutable owned request and must not touch
// AssetSystem, Render, or UI. Ready retains the ingress rollback transaction until commitReady(),
// so a CatalogReloadBusy result can be retried against the same stage on a later safe frame.
class EditorSourceImportService final {
public:
    EditorSourceImportService(EditorSourceImportWorker worker,
                              EditorSourceImportServiceConfig config = {});
    ~EditorSourceImportService() noexcept;

    EditorSourceImportService(const EditorSourceImportService&) = delete;
    EditorSourceImportService& operator=(const EditorSourceImportService&) = delete;
    EditorSourceImportService(EditorSourceImportService&&) = delete;
    EditorSourceImportService& operator=(EditorSourceImportService&&) = delete;

    // Validation reads only the immutable service limits. It can run during
    // staging, before the owner starts the worker, even for a full batch.
    class PreparedRequest final {
        friend class EditorSourceImportService;
        PreparedRequest(const EditorSourceImportService& service, EditorSourceImportRequest request)
            : service_(&service), request_(std::move(request)) {}
        const EditorSourceImportService* service_;
        EditorSourceImportRequest request_;
    public:
        PreparedRequest(PreparedRequest&& other) noexcept
            : service_(std::exchange(other.service_, nullptr)), request_(std::move(other.request_)) {}
    };
    [[nodiscard]] Core::Result<PreparedRequest> prepare(EditorSourceImportRequest request) const;
    [[nodiscard]] Core::Status start(PreparedRequest request);
    [[nodiscard]] Core::Status start(EditorSourceImportRequest request);
    [[nodiscard]] Core::Status poll();
    // For interactive cancellation, lend the transaction exclusively until Idle.
    // An Idle service may also take a transaction cancelled before launch.
    // poll() discards the batch and rolls back its files in the background. A
    // rollback error returns with Idle so the owner can retain the lock and retry.
    // Shutdown can omit the transaction and roll it back after releasing live assets.
    [[nodiscard]] Core::Status requestCancel(EditorSourceImportTransaction* transaction = nullptr);
    // Shutdown only. Interactive callers continue polling on subsequent frames.
    [[nodiscard]] Core::Status joinCancelled();
    [[nodiscard]] Core::Result<std::vector<EditorSourceImportUnit>> commitReady();
    [[nodiscard]] Core::Status discardReady();
    [[nodiscard]] Core::Status dismissFailure();

    [[nodiscard]] EditorSourceImportServiceState state() const noexcept;
    [[nodiscard]] bool workerActive() const noexcept;
    [[nodiscard]] EditorSourceImportPhase phase() const noexcept;
    [[nodiscard]] EditorSourceImportReadyStage* readyStage() noexcept;
    [[nodiscard]] const EditorSourceImportReadyStage* readyStage() const noexcept;
    [[nodiscard]] const Core::Error* failure() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Tina::EditorApp::Detail
