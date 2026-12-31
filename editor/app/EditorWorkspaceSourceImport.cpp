#include "EditorWorkspaceState.hpp"

#include "EditorDiagnosticReport.hpp"
#include "EditorSourceImportSelection.hpp"

#include <tina/render/RenderErrors.hpp>
#include <tina/runtime/RuntimeErrors.hpp>
#include <tina/ui/UIErrors.hpp>

namespace Tina::EditorApp::WorkspaceInternal {
using Tina::EditorApp::Detail::checkCatalogPointer;

bool EditorWorkspaceState::isFatalSourceImportError(
    const Tina::Core::Error& error) noexcept
{
    const bool lifecycleInvariant =
        error.code == Tina::Core::CoreErrorCode::InvalidArgument &&
        (error.message.find("owner thread") != std::string::npos ||
         error.message.find("requires Idle state") != std::string::npos ||
         error.message.find("requires Ready state") != std::string::npos ||
         error.message.find("requires Failed state") != std::string::npos ||
         error.message.find("requires Running or Ready state") != std::string::npos ||
         error.message.find("requires Cancelling state") != std::string::npos);
    return error.code == Tina::Core::CoreErrorCode::OutOfMemory ||
           error.code == Tina::Core::CoreErrorCode::Internal ||
           error.code == Tina::Asset::AssetErrorCode::AllocationFailed ||
           error.code == Tina::Asset::AssetErrorCode::WrongOwnerThread ||
           error.code == Tina::Render::RenderErrorCode::WrongOwnerThread ||
           error.code == Tina::RuntimeErrorCode::WrongOwnerThread ||
           error.code == Tina::UI::UIErrorCode::WrongOwnerThread ||
           lifecycleInvariant;
}

EditorAssetImportStatus EditorWorkspaceState::assetImportStatusForPhase(
    Tina::EditorApp::Detail::EditorSourceImportPhase phase) noexcept
{
    using Phase = Tina::EditorApp::Detail::EditorSourceImportPhase;
    switch (phase) {
    case Phase::Preparing:
        return EditorAssetImportStatus::Preparing;
    case Phase::Copying:
        return EditorAssetImportStatus::Copying;
    case Phase::Cooking:
        return EditorAssetImportStatus::Cooking;
    case Phase::Cancelling:
        return EditorAssetImportStatus::Cancelling;
    case Phase::ReadyToCommit:
        return EditorAssetImportStatus::ReadyToCommit;
    case Phase::Failed:
        return EditorAssetImportStatus::Error;
    case Phase::Idle:
    default:
        return EditorAssetImportStatus::Ready;
    }
}

const EditorAssetImportHistoryEntry* EditorWorkspaceState::findImportHistory(
    Tina::Core::AssetId assetId) const noexcept
{
    if (!assetId) return nullptr;
    const auto found = std::ranges::lower_bound(assetImportHistory_, assetId, {},
                                                &EditorAssetImportHistoryEntry::assetId);
    return found != assetImportHistory_.end() && found->assetId == assetId ? &*found : nullptr;
}

EditorAssetImportStatus EditorWorkspaceState::projectAssetImportStatus(
    Tina::Core::AssetId assetId) const noexcept
{
    const auto* entry = findImportHistory(assetId);
    if (!entry) return EditorAssetImportStatus::Ready;
    return entry->active ? activeImportStatus_ : EditorAssetImportStatus::Committed;
}

std::string_view EditorWorkspaceState::projectAssetImportStatusLabel(
    Tina::Core::AssetId assetId) const noexcept
{
    switch (projectAssetImportStatus(assetId)) {
    case EditorAssetImportStatus::Preparing:
        return "Preparing";
    case EditorAssetImportStatus::Copying:
        return "Copying";
    case EditorAssetImportStatus::Cooking:
        return "Cooking";
    case EditorAssetImportStatus::Cancelling:
        return "Cancelling";
    case EditorAssetImportStatus::ReadyToCommit:
        return "Ready";
    case EditorAssetImportStatus::Committed:
        return "Ready";
    case EditorAssetImportStatus::Error:
        return "Error";
    case EditorAssetImportStatus::Ready:
    default:
        return "Ready";
    }
}

std::vector<EditorAssetImportHistoryEntry> EditorWorkspaceState::buildAssetImportHistory(
    std::span<const Asset::SourceImportPipelineUnitOutput> outputs,
    const SourceImportRetry* preparing) noexcept
{
    std::vector<EditorAssetImportHistoryEntry> history;
    try {
        std::vector<std::string_view> paths;
        Core::AssetId renamed{};
        if (preparing) {
            renamed = preparing->renameAssetId;
            paths.reserve(preparing->units.size());
            for (const auto& unit : preparing->units) paths.emplace_back(unit.sourcePathUtf8);
            std::ranges::sort(paths);
        }
        Tina::Core::usize count = 0;
        for (const auto& unit : outputs) count += unit.outputs.size();
        history.reserve(count);
        for (u32 index = 0; index < outputs.size(); ++index) {
            const auto& unitOutput = outputs[index];
            const bool intended = !preparing || std::ranges::binary_search(
                paths, std::string_view{unitOutput.sourceUtf8Path});
            for (const auto& output : unitOutput.outputs) {
                const bool active = intended || output.assetId == renamed;
                history.push_back({output.assetId, index, active});
            }
        }
        std::ranges::sort(history, {}, &EditorAssetImportHistoryEntry::assetId);
    } catch (const std::bad_alloc&) {
        // History is a UI projection. A failed best-effort update must not
        // interrupt the transactional import that owns the Catalog snapshot.
        return {};
    }
    return history;
}

void EditorWorkspaceState::adoptSourceImportOutputs(
    Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired) noexcept
{
    retired.outputs.swap(sourceImportUnitOutputs_);
    sourceImportUnitOutputs_ = std::move(ready.unitOutputs);
    assetImportHistory_ = std::move(ready.history);
    activeImportStatus_ = EditorAssetImportStatus::ReadyToCommit;
}

void EditorWorkspaceState::releaseRetiredSourceImport(RetiredSourceImport&& retired) noexcept
{
    // Avoid dispatch for small collections. Never queue behind a previous
    // batch or wait for it on an interactive frame.
    constexpr Core::usize AsyncThreshold = 128;
    if ((!retired.browser || retired.browser->itemCount() < AsyncThreshold) &&
        retired.outputs.size() < AsyncThreshold && retired.units.size() < AsyncThreshold &&
        retired.retry.units.size() < AsyncThreshold && retired.retry.files.pathsUtf8.size() < AsyncThreshold) return;
    try {
        if (sourceImportRetirement_.valid() &&
            sourceImportRetirement_.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return;
        // Consume by value so destruction happens in the task even if the
        // future keeps its callable alive until the next import or shutdown.
        sourceImportRetirement_ = std::async(std::launch::async, [](RetiredSourceImport) noexcept {},
                                             std::move(retired));
    } catch (const std::system_error&) {
        // Launch failure leaves normal scope destruction as the fallback.
    } catch (const std::bad_alloc&) {
        // Releasing an old batch cannot invalidate a successful commit.
    }
}

void EditorWorkspaceState::clearAssetImportHistory() noexcept
{
    assetImportHistory_.clear();
}

void EditorWorkspaceState::pruneAssetImportHistoryToCatalog() noexcept
{
    if (!assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        clearAssetImportHistory();
        return;
    }
    const Tina::Asset::CatalogSnapshot& catalog =
        *assetResources_.system->catalog();
    assetImportHistory_.erase(
        std::remove_if(
            assetImportHistory_.begin(), assetImportHistory_.end(),
            [&catalog](const EditorAssetImportHistoryEntry& entry) {
                return !catalog.find(entry.assetId).has_value();
            }),
        assetImportHistory_.end());
}

// Path checking, staging, cooking, publication and cleanup never overlap. Present one operation
// to project switching, the Source watcher, queued drops and authoring commands.
Detail::EditorSourceImportServiceState EditorWorkspaceState::sourceImportState() const noexcept
{
    using State = Detail::EditorSourceImportServiceState;
    if (sourceImportPublication_.valid() || sourceImportCleanup_.valid()) return State::Running;
    if (!sourceImportPreflight_.valid() && !sourceImportStartup_.valid()) return sourceImportService_.state();
    return cancelSourceImportPending_ ? State::Cancelling : State::Running;
}

Detail::EditorSourceImportPhase EditorWorkspaceState::sourceImportPhase() const noexcept
{
    using Phase = Detail::EditorSourceImportPhase;
    if (sourceImportPublication_.valid() || sourceImportCleanup_.valid()) return Phase::ReadyToCommit;
    if (!sourceImportPreflight_.valid() && !sourceImportStartup_.valid()) return sourceImportService_.phase();
    return cancelSourceImportPending_ ? Phase::Cancelling : Phase::Preparing;
}

bool EditorWorkspaceState::sourceImportWorkerActive() const noexcept
{
    return sourceImportPreflight_.valid() || sourceImportStartup_.valid() ||
           sourceImportService_.workerActive() || sourceImportPublication_.valid() || sourceImportCleanup_.valid();
}

bool EditorWorkspaceState::sourceImportPathCheckPending() const noexcept
{
    // A temporary project must recheck its selection after activation. In
    // particular, do not write the recent-project list between the two checks.
    return sourceImportPreflight_.valid() || !pendingSourceImportFiles_.pathsUtf8.empty();
}

void EditorWorkspaceState::protectUnverifiedImportOutputs() noexcept
{
    counters_.editorSettingsPathConflict = true;
    if (!options_.rgbaOutputUtf8.empty() || !options_.reportOutputUtf8.empty()) {
        counters_.diagnosticOutputInputConflict = true;
    }
}

Core::Status EditorWorkspaceState::startSourceImportPreflight(SourceImportRetry request, bool temporaryProject)
{
    if (pendingProjectSwitch_ || catalogRefreshPending_ || catalogExport_.valid() || sourceImportTransaction_ ||
        sourceImportState() != Detail::EditorSourceImportServiceState::Idle) {
        authoringFeedback_ = "Source import is already running or awaiting Catalog commit";
        return Core::success();
    }
    try {
        sourceImportPreflightStop_ = std::stop_source{};
        sourceImportPreflight_ = std::async(std::launch::async,
            [batch = SourceImportPreflight{std::move(request), temporaryProject},
             rgba = options_.rgbaOutputUtf8, report = options_.reportOutputUtf8,
             stop = sourceImportPreflightStop_.get_token()]() mutable {
                batch.status = validateEditorSourceImportPaths(rgba, report, batch.request.units,
                    batch.request.files.pathsUtf8, batch.conflicts, stop);
                return std::move(batch);
            });
    } catch (const std::bad_alloc&) {
        protectUnverifiedImportOutputs();
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not allocate the source path check");
    } catch (const std::system_error& error) {
        protectUnverifiedImportOutputs();
        Core::Error failure{Core::CoreErrorCode::Internal, "Could not start the source path check"};
        failure.setNativeCode(error.code().value());
        return Core::failure(std::move(failure));
    }
    sourceImportDirtyGateReported_ = false;
    sourceImportRetry_ = {};
    sourceImportLastFailed_ = false;
    sourceImportFailureMessageUtf8_.clear();
    sourceImportObservedPhase_ = Detail::EditorSourceImportPhase::Preparing;
    sourceImportUiRefreshPending_ = true;
    counters_.sourceImportRunning = true;
    counters_.sourceImportReady = false;
    if (options_.profileUi) {
        const auto processMemory = queryEditorProcessMemory();
        if (!sourceImportProfileSeen_) {
            counters_.sourceImportProcessBefore = processMemory;
            counters_.sourceImportResidentCookedFileBytesBefore = assetResources_.system
                ? assetResources_.system->store().residentCookedFileBytes() : 0U;
        }
        recordEditorProcessMemory(counters_, processMemory);
        recordEditorProcessMemoryMaximum(counters_.sourceImportProcessPeak, processMemory);
        sourceImportProfileSeen_ = true;
        sourceImportProfileActive_ = true;
        sourceImportProfileWorkerSampled_ = false;
        sourceImportProfileDeactivatePending_ = false;
    }
    authoringFeedback_ = "Checking source paths in the background";
    return Core::success();
}

auto EditorWorkspaceState::collectSourceImportPreflight() -> SourceImportPreflight
{
    auto batch = sourceImportPreflight_.get();
    sourceImportPreflightStop_ = std::stop_source{std::nostopstate};
    counters_.diagnosticOutputInputConflict |= batch.conflicts.diagnosticOutput;
    counters_.editorSettingsPathConflict |= batch.conflicts.settings;
    counters_.sourceImportRunning = false;
    sourceImportUiRefreshPending_ = true;
    return batch;
}

Core::Status EditorWorkspaceState::pollSourceImportPreflight()
{
    // Interactive cancellation vetoes the handoff immediately. Finish checking
    // output aliases in the background so unrelated settings can still be saved.
    if (cancelSourceImportPending_) updateSourceImportProgress();
    if (sourceImportPreflight_.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
        return Core::success();

    SourceImportPreflight batch;
    try {
        batch = collectSourceImportPreflight();
    } catch (const std::bad_alloc&) {
        protectUnverifiedImportOutputs();
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not collect the source path check");
    } catch (...) {
        protectUnverifiedImportOutputs();
        return Core::failure(Core::CoreErrorCode::Internal, "Source path check failed unexpectedly");
    }
    if (std::exchange(cancelSourceImportPending_, false)) {
        return finishSourceImportCancellation(Core::success());
    }
    if (batch.temporaryProject) {
        finishSourceImportProfile();
        sourceImportObservedPhase_ = Detail::EditorSourceImportPhase::Idle;
        if (!batch.status) return reportAuthoringFailure("Temporary project import rejected: ", batch.status.error());
        return createTemporaryProjectForImport(std::move(batch.request.files));
    }
    sourceImportRetry_ = std::move(batch.request);
    if (!batch.status) {
        return recoverSourceImportStartFailure("Source import rejected: ", std::move(batch.status.error()));
    }
    return startSourceImportTransaction();
}

auto EditorWorkspaceState::startSourceImport(
    std::span<const Tina::EditorApp::Detail::EditorSourceImportUnit> intendedUnits,
    SourceImportFiles files, Tina::EditorApp::Detail::SourceRenameRequest rename) -> Tina::Core::Status
{
    if (!activeProjectWorkspace_) {
        authoringFeedback_ = "Source import requires an open Tina project";
        return Core::success();
    }
    SourceImportRetry retry;
    try {
        // Snapshot borrowed units and the rename before starting preflight.
        retry.units.assign(intendedUnits.begin(), intendedUnits.end());
        retry.renameAssetId = rename.assetId;
        retry.renameName.assign(rename.newName);
    } catch (const std::bad_alloc&) {
        protectUnverifiedImportOutputs();
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor could not retain the source-import request");
    }
    retry.files = std::move(files);
    return startSourceImportPreflight(std::move(retry), false);
}

Core::Status EditorWorkspaceState::recoverSourceImportStartFailure(std::string_view prefix, Core::Error error)
{
    // The original retry request stays pinned until the rename is restored.
    if (sourceImportTransaction_ && !sourceImportPublishPending_) {
        if (auto rollback = rollbackSourceImportTransaction(); !rollback) {
            if (isFatalSourceImportError(rollback.error())) return rollback;
            error.addContext("Import rollback pending", rollback.error().message);
        }
    }
    if (isFatalSourceImportError(error)) return Core::failure(std::move(error));
    if (auto feedback = reportAuthoringFailure(prefix, error); !feedback) return feedback;
    ++counters_.sourceImportFailures;
    importingPlacement_.reset();
    finishSourceImportProfile();
    counters_.sourceImportRunning = false;
    counters_.sourceImportReady = false;
    sourceImportObservedPhase_ = Detail::EditorSourceImportPhase::Failed;
    sourceImportPublishPending_ = false;
    sourceImportLastFailed_ = true;
    sourceImportUiRefreshPending_ = true;
    sourceImportFailureMessageUtf8_ = std::move(error.message);
    if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
        setFileDropFeedback(FileDropFeedbackState::Failed, sourceImportFailureMessageUtf8_.empty()
            ? std::string_view{"Source import could not start"} : std::string_view{sourceImportFailureMessageUtf8_});
    }
    return Core::success();
}

Detail::EditorSourceImportWorker EditorWorkspaceState::makeWorkspaceSourceImportWorker()
{
    // Build against the final merged snapshot, after the cooker's transient
    // pool has been released. No live project, UI or AssetSystem crosses here.
    return [cook = Detail::makeEditorSourceImportPipelineWorker()](
        const Detail::EditorSourceImportRequest& request, std::stop_token stop)
        -> Core::Result<Detail::EditorSourceImportWorkResult> {
        auto result = cook(request, stop);
        if (!result) return result;
        if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
        // Even clean reuse returns mappings in the requested unit order. Build
        // their reverse lookup before the owner can see either half of the pair.
        result->history = buildAssetImportHistory(result->unitOutputs);
        if (!result->stageCreated) return result;
        auto browser = createProjectAssetBrowser(result->catalog, result->unitOutputs,
                                                  request.assetMetadata, request.sourceRootUtf8, stop);
        if (!browser) return Core::failure(std::move(browser.error()).withContext(
            "SourceImport", "prepare Project Assets"));
        result->browser.emplace(std::move(*browser));
        return result;
    };
}

Core::Status EditorWorkspaceState::startSourceImportTransaction()
{
    if (!activeProjectWorkspace_ || pendingProjectSwitch_ || catalogRefreshPending_) {
        return recoverSourceImportStartFailure("Source import blocked: ", Core::Error{
            Tina::Asset::AssetErrorCode::CatalogReloadBusy,
            "Finish the current project or Catalog update before importing"});
    }
    try {
        Detail::EditorSourceImportRequest input;
        input.baselineCatalogRootUtf8 = assetResources_.sourceImportCatalogRootUtf8;
        input.baselineStatePathUtf8 = assetResources_.sourceImportStatePathUtf8;
        input.previousAuthoringRootUtf8 = assetResources_.authoringCatalogRootUtf8;
        sourceImportStartupStop_ = std::stop_source{};
        // Borrow only immutable project data pinned by the operation. Do not
        // capture this, the active AssetSystem, or any file-picker storage.
        sourceImportStartup_ = std::async(std::launch::async,
            [&workspace = std::as_const(*activeProjectWorkspace_), &retry = std::as_const(sourceImportRetry_),
             units = std::span{std::as_const(sourceImportUnits_)},
             outputs = std::span{std::as_const(sourceImportUnitOutputs_)},
             metadata = std::span{std::as_const(assetMetadata_)},
             &service = std::as_const(sourceImportService_), input = std::move(input),
             stop = sourceImportStartupStop_.get_token()]() mutable {
                auto startup = std::make_unique<SourceImportStartup>();
                startup->status = startup->prepare(workspace, retry, units, outputs, metadata,
                                                   service, std::move(input), stop);
                return startup;
            });
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not allocate source import staging");
    } catch (const std::system_error& error) {
        Core::Error failure{Core::CoreErrorCode::Internal, "Could not start source import staging"};
        failure.setNativeCode(error.code().value());
        return Core::failure(std::move(failure));
    }
    counters_.sourceImportRunning = true;
    authoringFeedback_ = "Preparing the project import transaction in the background";
    return Core::success();
}

Core::Status EditorWorkspaceState::SourceImportStartup::prepare(
    const Editor::EditorProjectWorkspace& workspace, const SourceImportRetry& retry,
    std::span<const Detail::EditorSourceImportUnit> units,
    std::span<const Asset::SourceImportPipelineUnitOutput> outputs,
    std::span<const EditorAssetMetadataRecord> metadata,
    const Detail::EditorSourceImportService& service, Detail::EditorSourceImportRequest input,
    std::stop_token stop)
try {
    if (auto checked = checkProjectCatalogPointers(workspace, input.baselineCatalogRootUtf8,
                                                   input.previousAuthoringRootUtf8); !checked) return checked;
    if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
    failurePrefix = "Source import staging failed: ";
    auto stagePaths = createSourceImportStagePaths(workspace);
    if (!stagePaths) return Core::failure(std::move(stagePaths.error()));
    auto stageReservation = Core::makeScopeExit([this, &stagePaths]() noexcept {
        // Only empty reservations belong to us before the transaction begins.
        const auto releaseEmpty = [](std::string_view root) noexcept {
            try {
                if (root.empty()) return;
                const auto stage = Tina::Core::Detail::pathFromUtf8Bytes(root).parent_path();
                if (std::filesystem::is_directory(std::filesystem::symlink_status(stage)) &&
                    std::filesystem::is_empty(stage)) std::filesystem::remove(stage);
            } catch (...) {}
        };
        releaseEmpty(stagePaths->catalogRootUtf8);
        releaseEmpty(authoringRootUtf8);
    });

    if (!input.previousAuthoringRootUtf8.empty()) {
        failurePrefix = "Editing stage reservation failed: ";
        auto reservation = createAuthoringStageRoot(workspace);
        if (!reservation) return Core::failure(std::move(reservation.error()));
        auto releaseEmptyDirectory = Core::makeScopeExit([&]() noexcept {
            std::error_code ignored;
            std::filesystem::remove(*reservation, ignored);
        });
        authoringRootUtf8 = pathToUtf8(*reservation / "catalog");
        releaseEmptyDirectory.release();
        input.freshAuthoringRootUtf8 = authoringRootUtf8;
    }
    if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
    input.sourceRootUtf8 = workspace.sourceRootUtf8();
    input.freshStageRootUtf8 = stagePaths->catalogRootUtf8;
    input.freshStageStatePathUtf8 = stagePaths->statePathUtf8;
    input.targetPlatform = workspace.targetPlatform();
    input.units = retry.units;
    input.selectedPathsUtf8 = retry.files.pathsUtf8;
    input.selectedAudioStorage = retry.files.audioStorage;
    input.assetMetadata.assign(metadata.begin(), metadata.end());
    history = buildAssetImportHistory(outputs, &retry);

    if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
    failurePrefix = "Source import transaction failed: ";
    const auto cache = sourceImportCachePaths(workspace);
    auto begun = Detail::EditorSourceImportTransaction::Begin({
        .cacheRoot = cache.root,
        .editingPointer = authoringCatalogPointer(workspace, input.baselineCatalogRootUtf8),
        .sourceRoot = input.sourceRootUtf8,
        .cookedCatalog = workspace.cookedCatalogRootUtf8(),
        .sourceCatalog = input.baselineCatalogRootUtf8,
        .editingCatalog = input.previousAuthoringRootUtf8,
        .units = units,
        .outputs = outputs,
    }, input.freshStageRootUtf8, input.freshAuthoringRootUtf8, {retry.renameAssetId, retry.renameName});
    if (!begun) return Core::failure(std::move(begun.error()));
    // From here on even a failed or cancelled launch must return the lock and
    // rename to the owner so an obstructed rollback can be retried.
    transaction.emplace(std::move(*begun));
    stageReservation.release();
    if (stop.stop_requested()) return Core::failure(Asset::AssetErrorCode::SourceImportCancelled);
    const auto derived = cache.root / "derived-media";
    std::error_code ignored;
    std::filesystem::create_directory(derived, ignored);
    if (!ignored && validatePhysicalProjectDirectory(derived, "derivedMedia")) {
        input.derivedCacheRootUtf8 = pathToUtf8(derived);
    }
    failurePrefix = "Source import could not start: ";
    auto prepared = service.prepare(std::move(input));
    if (!prepared) return Core::failure(std::move(prepared.error()));
    request.emplace(std::move(*prepared));
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not prepare the source-import request");
} catch (const std::system_error& error) {
    Core::Error failure{Core::CoreErrorCode::Io, "Could not stage the source import"};
    failure.setNativeCode(error.code().value());
    return Core::failure(std::move(failure));
}

auto EditorWorkspaceState::collectSourceImportTransaction() -> std::unique_ptr<SourceImportStartup>
{
    auto startup = sourceImportStartup_.get();
    sourceImportStartupStop_ = std::stop_source{std::nostopstate};
    if (startup->transaction) sourceImportTransaction_.emplace(std::move(*startup->transaction));
    return startup;
}

Core::Status EditorWorkspaceState::pollSourceImportTransaction()
try {
    if (cancelSourceImportPending_) {
        sourceImportStartupStop_.request_stop();
        updateSourceImportProgress();
    }
    if (sourceImportStartup_.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
        return Core::success();

    auto startup = collectSourceImportTransaction();
    if (std::exchange(cancelSourceImportPending_, false)) {
        if (!sourceImportTransaction_) return finishSourceImportCancellation(Core::success());
        return sourceImportService_.requestCancel(&*sourceImportTransaction_);
    }
    if (!startup->status) {
        return recoverSourceImportStartFailure(startup->failurePrefix, std::move(startup->status.error()));
    }
    if (auto status = sourceImportService_.start(std::move(*startup->request)); !status) {
        return recoverSourceImportStartFailure("Source import could not start: ", std::move(status.error()));
    }
    sourceImportPendingAuthoringRootUtf8_ = std::move(startup->authoringRootUtf8);
    assetImportHistory_ = std::move(startup->history);
    activeImportStatus_ = EditorAssetImportStatus::Preparing;
    sourceImportUiRefreshPending_ = true;
    sourceImportOverlayPrepared_ = false;
    counters_.sourceImportAuthoredObjectsPreserved = 0;
    sourceImportRetryAt_ = {};
    sourceImportPublishPending_ = false;
    previewAssetBindingsFailureFeedbackPending_ = false;
    counters_.sourceImportRunning = true;
    counters_.sourceImportStateCommitted = false;
    ++counters_.sourceImportStarts;
    authoringFeedback_ = !sourceImportRetry_.files.pathsUtf8.empty()
                              ? "Source import is preparing the selected files in the background"
                              : "Source import is preparing the intended resource set";
    return Tina::Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not collect source import staging");
} catch (...) {
    return Core::failure(Core::CoreErrorCode::Internal, "Source import staging failed unexpectedly");
}

const Detail::EditorSourceImportUnit* EditorWorkspaceState::selectedSourceImportUnit() const noexcept
{
    const auto& cell = sourceImportSelection_;
    if (!sourceImportExpanded_ || sourceImportSelectionSyncPending_ || !cell.hasValue() ||
        cell.logicalRow >= sourceImportUnits_.size() || cell.rowKey != firstSourceImportRowKey_ + cell.logicalRow) {
        return nullptr;
    }
    return &sourceImportUnits_[static_cast<Core::usize>(cell.logicalRow)];
}

void EditorWorkspaceState::swapSourceImportUnits(std::vector<Detail::EditorSourceImportUnit>& next) noexcept
{
    // Give each published set a disjoint range of keys. A press on a recycled
    // cell must not activate a different file which now occupies that slot.
    firstSourceImportRowKey_ += sourceImportUnits_.size();
    auto& cell = sourceImportSelection_;
    if (cell.hasValue() && cell.logicalRow < sourceImportUnits_.size()) {
        const auto index = static_cast<Core::usize>(cell.logicalRow);
        // Rename edits a copy of the old list in place. Only that unit follows
        // the new path. Never infer a rename from a matching filename or row.
        const bool renamed = sourceImportRetry_.renameAssetId && index < sourceImportRetry_.units.size() &&
            sourceImportRetry_.units[index].mediaAssetId == sourceImportRetry_.renameAssetId;
        const auto& selected = renamed ? sourceImportRetry_.units[index] : sourceImportUnits_[index];
        const auto matches = [&selected](const Detail::EditorSourceImportUnit& unit) {
            return unit.kind == selected.kind && unit.sourcePathUtf8 == selected.sourcePathUtf8;
        };
        if (index >= next.size() || !matches(next[index])) {
            const auto found = std::ranges::find_if(next, matches);
            if (found == next.end()) cell = {};
            else cell.logicalRow = static_cast<u64>(found - next.begin());
        }
        if (cell.hasValue()) cell.rowKey = firstSourceImportRowKey_ + cell.logicalRow;
    } else {
        cell = {};
    }
    sourceImportUnits_.swap(next);
    sourceImportSelectionSyncPending_ = true;
    sourceImportUiRefreshPending_ = true;
    if (commandPending(EditorCommand::RemoveSelectedSourceImport)) pendingEditorCommand_.reset();
}

auto EditorWorkspaceState::cleanupOwnedAuthoringStage(std::string_view catalogRootUtf8) noexcept -> void{
    if (catalogRootUtf8.empty() || !activeProjectWorkspace_.has_value()) {
        return;
    }
    try {
        const auto cache = authoringCachePaths(*activeProjectWorkspace_);
        const auto catalogRoot = std::filesystem::u8path(
            catalogRootUtf8.begin(), catalogRootUtf8.end());
        const auto stageRoot = catalogRoot.parent_path().lexically_normal();
        if (stageRoot.empty() ||
            !validatePhysicalProjectDirectory(cache.stages, "authoringStages") ||
            !validatePhysicalProjectDirectory(stageRoot, "authoringStage")) {
            return;
        }
        const auto projectRoot = std::filesystem::u8path(
            activeProjectWorkspace_->projectRootUtf8().begin(),
            activeProjectWorkspace_->projectRootUtf8().end());
        const auto physicalProject = std::filesystem::weakly_canonical(projectRoot);
        const auto physicalStages = std::filesystem::weakly_canonical(cache.stages);
        const auto physicalStage = std::filesystem::weakly_canonical(stageRoot);
        if (!pathIsSameOrDescendant(physicalStages, physicalProject) ||
            !pathsReferToSameLocation(physicalStage.parent_path(), physicalStages)) {
            return;
        }
        Tina::EditorApp::Detail::removeRetiredCatalogStage(stageRoot, false);
    } catch (...) {
    }
}

void EditorWorkspaceState::clearSourceImportCandidate() noexcept
{
    importingPlacement_.reset();
    sourceImportPendingAuthoringRootUtf8_.clear();
    sourceImportOverlayPrepared_ = false;
    sourceImportDirtyGateReported_ = false;
    sourceImportFileCursor_ = 0;
    sourceImportFilesCheckedAt_ = {};
}

void EditorWorkspaceState::finishSourceImportProfile() noexcept
{
    if (!sourceImportProfileActive_ || sourceImportProfileDeactivatePending_) return;
    const auto memory = queryEditorProcessMemory();
    counters_.sourceImportProcessAfterCommit = memory;
    counters_.sourceImportResidentCookedFileBytesAfterCommit = assetResources_.system
        ? assetResources_.system->store().residentCookedFileBytes() : 0U;
    recordEditorProcessMemory(counters_, memory);
    recordEditorProcessMemoryMaximum(counters_.sourceImportProcessPeak, memory);
    // The next realDelta still measures the frame which completed the batch.
    sourceImportProfileDeactivatePending_ = true;
}

// This marker belongs to a private source stage. Publishing the source pointer
// later selects both packages atomically. A busy reload reuses the same pair.
auto EditorWorkspaceState::prepareSourceImportOverlay(
    const Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready) -> Tina::Core::Status
try {
    if (sourceImportOverlayPrepared_) return Tina::Core::success();
    if (!sourceImportTransaction_) return Tina::Core::failure(
        Tina::Core::CoreErrorCode::Internal, "Missing transaction before staging edits");
    if (auto status = sourceImportTransaction_->validate(); !status) return status;
    const auto marker = authoringCatalogPointer(*activeProjectWorkspace_, ready.stageRootUtf8);
    if (auto status = checkCatalogPointer(marker, {}); !status) return status;
    if (ready.statistics.authoredObjectsPreserved == 0U) {
        // The unused reservation still holds a receipt needed by recovery.
        sourceImportPendingAuthoringRootUtf8_.clear();
    } else {
        const auto& root = sourceImportPendingAuthoringRootUtf8_;
        if (root.empty() || root.size() > 4096U) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Missing or oversized merged Catalog path");
        }
        if (auto written = Tina::Core::writeFile(pathToUtf8(marker), std::as_bytes(std::span{root}),
                                                 {.createParents = false}); !written) return written;
    }
    sourceImportOverlayPrepared_ = true;
    return Tina::Core::success();
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Editing marker allocation failed");
} catch (const std::filesystem::filesystem_error&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Could not stage the editing Catalog pointer");
}

auto EditorWorkspaceState::rollbackSourceImportTransaction() noexcept
    -> Tina::Core::Status
{
    if (!sourceImportTransaction_.has_value()) {
        return Tina::Core::success();
    }
    if (auto status = sourceImportTransaction_->rollback(); !status) {
        sourceImportRetryAt_ = std::chrono::steady_clock::now() + std::chrono::seconds{1};
        return status;
    }
    sourceImportTransaction_.reset();
    return Tina::Core::success();
}


auto EditorWorkspaceState::pendingSourceImport(const Detail::EditorSourceImportReadyStage& ready) const noexcept
    -> SourceImportPublication
{
    return {*activeProjectWorkspace_, *sourceImportTransaction_, ready, sourceImportPendingAuthoringRootUtf8_};
}

Core::Status EditorWorkspaceState::SourceImportPublication::validateStage() const
try {
    using Tina::Core::Detail::pathFromUtf8Bytes;
    if (auto status = transaction.validate(); !status) return status;
    using Tina::EditorApp::Detail::EditorSourceFileStamp;
    const auto checkFile = [](const std::filesystem::path& file, const EditorSourceFileStamp& expected)
        -> Tina::Core::Status {
        auto actual = Tina::EditorApp::Detail::sourceFileStamp(file);
        if (!actual) return Tina::Core::failure(std::move(actual.error()));
        if (*actual == expected) return Tina::Core::success();
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io,
                               "A validated file changed in the pending Catalog stage"};
        error.addContext("file", pathToUtf8(file));
        return Tina::Core::failure(std::move(error));
    };
    const auto checkPackage = [&](const std::filesystem::path& catalog, const EditorSourceFileStamp& expected)
        -> Tina::Core::Status {
        if (auto status = validatePhysicalProjectDirectory(catalog, "catalogRoot"); !status) return status;
        return checkFile(catalog / Tina::Asset::DefaultCatalogPackageRelativePath, expected);
    };
    if (auto status = checkPackage(pathFromUtf8Bytes(ready.stageRootUtf8), ready.files.sourcePackage); !status) return status;
    if (auto status = checkCatalogPointer(authoringCatalogPointer(workspace, ready.stageRootUtf8),
                                          authoringRoot); !status) return status;
    if (!authoringRoot.empty()) {
        if (auto status = checkPackage(pathFromUtf8Bytes(authoringRoot), ready.files.editingPackage);
            !status) return status;
    }
    return checkFile(pathFromUtf8Bytes(ready.statePathUtf8), ready.files.state);
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                               "Source import stage validation allocation failed");
} catch (const std::filesystem::filesystem_error& exception) {
    Tina::Core::Error error{
        Tina::Core::CoreErrorCode::Io,
        "Editor could not inspect the imported Catalog stage"};
    error.setNativeCode(exception.code().value());
    return Tina::Core::failure(std::move(error));
}

static bool sourceImportFilesFresh(std::chrono::steady_clock::time_point checkedAt) noexcept
{
    return checkedAt != std::chrono::steady_clock::time_point{} &&
           std::chrono::steady_clock::now() - checkedAt < std::chrono::seconds{1};
}

Core::Status EditorWorkspaceState::SourceImportPublication::publish(
    std::chrono::steady_clock::time_point filesCheckedAt) const
{
    try {
        // catalogInstalled() dropped original sources. Only project copies can
        // block a retry or a first save delayed beyond the last complete check.
        if (ready.ingress && !sourceImportFilesFresh(filesCheckedAt)) {
            if (auto checked = ready.ingress->validateFiles({}); !checked) return checked;
        }
        if (auto status = transaction.checkBaselinePointers(); !status) return status;
        if (auto status = validateStage(); !status) return status;
        const auto pointer = sourceImportCachePaths(workspace).activeCatalogPointer;
        return Tina::Core::writeFile(pathToUtf8(pointer), std::as_bytes(std::span{ready.stageRootUtf8}),
                                     {.createParents = false});
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Source import pointer allocation failed");
    } catch (const std::system_error& exception) {
        Tina::Core::Error error{
            Tina::Core::CoreErrorCode::Io,
            "Editor could not publish the imported Catalog pointer"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}

auto EditorWorkspaceState::recheckSourceImportFiles(
    const Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready) -> Tina::Core::Result<bool>
{
    if (sourceImportFilesFresh(sourceImportFilesCheckedAt_)) return true;
    sourceImportFilesCheckedAt_ = {};
    if (ready.ingress) {
        auto checked = ready.ingress->recheckFiles(sourceImportFileCursor_);
        if (!checked || !*checked) return checked;
    }
    sourceImportFileCursor_ = 0;
    sourceImportFilesCheckedAt_ = std::chrono::steady_clock::now();
    return true;
}

auto EditorWorkspaceState::commitSourceImportCatalog(
    Tina::EditorApp::Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired)
    -> Tina::Core::Result<bool>
{
    const auto recoverReadyFailure =
        [this](std::string_view prefix, Tina::Core::Error error)
        -> Tina::Core::Result<bool> {
        if (isFatalSourceImportError(error)) {
            return Tina::Core::failure(std::move(error));
        }
        if (auto status = reportAuthoringFailure(prefix, error); !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        activeImportStatus_ = EditorAssetImportStatus::Error;
        ++counters_.sourceImportFailures;
        counters_.sourceImportRunning = false;
        counters_.sourceImportReady = false;
        sourceImportLastFailed_ = true;
        sourceImportPublishPending_ = false;
        sourceImportUiRefreshPending_ = true;
        try {
            sourceImportFailureMessageUtf8_ = error.message;
        } catch (const std::bad_alloc&) {
            sourceImportFailureMessageUtf8_.clear();
        }
        if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
            setFileDropFeedback(
                FileDropFeedbackState::Failed,
                sourceImportFailureMessageUtf8_.empty()
                    ? std::string_view{"Source import could not be committed; previous Catalog preserved"}
                    : std::string_view{sourceImportFailureMessageUtf8_});
        }
        // Drop ingress while the project lock is still held. A subsequent
        // importer must not reuse a copy that is about to be rolled back.
        if (auto discard = sourceImportService_.discardReady(); !discard)
            return Tina::Core::failure(std::move(discard.error()));
        clearSourceImportCandidate();
        sourceImportObservedPhase_ = Tina::EditorApp::Detail::EditorSourceImportPhase::Failed;
        finishSourceImportProfile();
        if (auto rollback = rollbackSourceImportTransaction(); !rollback) {
            if (isFatalSourceImportError(rollback.error())) {
                return Tina::Core::failure(std::move(rollback.error()));
            }
            if (auto feedback = reportAuthoringFailure(
                    "Import rollback pending. ",
                    rollback.error()); !feedback) {
                return Tina::Core::failure(std::move(feedback.error()));
            }
        }
        return false;
    };
    if (!ready.stageCreated) {
        if (!sourceImportTransaction_ || sourceImportTransaction_->hasRename()) {
            return recoverReadyFailure("Source import reuse rejected: ", Tina::Core::Error{
                Tina::Core::CoreErrorCode::InvalidArgument, "A media rename requires updated import metadata"});
        }
        auto checked = recheckSourceImportFiles(ready);
        if (!checked) return recoverReadyFailure("Source import reuse rejected: ", std::move(checked.error()));
        if (!*checked) return false;
        if (auto status = sourceImportTransaction_->validate(); !status) {
            return recoverReadyFailure("Source import reuse rejected: ", std::move(status.error()));
        }
        if (auto status = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                      assetResources_.authoringCatalogRootUtf8); !status) {
            return recoverReadyFailure("Source import reuse rejected: ", std::move(status.error()));
        }
        return true;
    }
    // Publishing a new Catalog can replace the documents being offered for recovery.
    // Leave the staged import ready until the user resolves the recovery prompt.
    if (autosaveRecoveryPending()) return false;
    if (ready.stageRootUtf8.size() > 4096U) {
        return recoverReadyFailure("Source import rejected: ", Tina::Core::Error{
            Tina::Core::CoreErrorCode::CapacityExceeded, "Catalog path exceeds the project reopen limit"});
    }
    if (previewAssetBindingsHaveActiveFrameBorrows()) {
        ++counters_.sourceImportBusyRetries;
        authoringFeedback_ =
            "Source import is ready; waiting for the previous preview frame to finish";
        return false;
    }
    auto dirty = hasDirtyCatalogDocument();
    if (!dirty) return recoverReadyFailure("Cannot inspect the open documents. ", std::move(dirty.error()));
    if (*dirty) {
        if (sourceImportDirtyGateReported_) return false;
        sourceImportDirtyGateReported_ = true;
        sourceImportFileCursor_ = 0;
        sourceImportFilesCheckedAt_ = {};
        sourceImportUiRefreshPending_ = true;
        authoringFeedback_ = "Cancel import to save your edits, or discard the changes to continue importing";
        return false;
    }
    if (std::exchange(sourceImportDirtyGateReported_, false)) sourceImportUiRefreshPending_ = true;
    // The AssetSystem rejects migration while a GPU retirement is outstanding.
    // Wait before staging tabs and checking package files on each retry.
    if (assetResources_.system->retirement().liveCount() != 0U) {
        ++counters_.sourceImportBusyRetries;
        authoringFeedback_ = "Source import is ready; waiting for GPU resources to retire";
        return false;
    }
    auto checked = recheckSourceImportFiles(ready);
    if (!checked) return recoverReadyFailure("Source import rejected. ", std::move(checked.error()));
    if (!*checked) return false;
    if (auto stopped = stopAudioPreview(); !stopped) {
        if (stopped.error().code != Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
            return recoverReadyFailure("Could not stop audio preview: ", std::move(stopped.error()));
        }
        ++counters_.sourceImportBusyRetries;
        authoringFeedback_ = "Source import is waiting for audio preview to stop";
        return false;
    }
    // Stopping a live voice can span frames. Build the tab model only after it stops.
    auto candidateTabs = stageCleanDocumentTabs(CatalogDocumentChange::SameProject);
    if (!candidateTabs) {
        return recoverReadyFailure("Source import could not prepare Catalog documents. ",
                                   std::move(candidateTabs.error()));
    }
    if (auto status = prepareSourceImportOverlay(ready); !status) {
        return recoverReadyFailure("Could not stage local edits: ", std::move(status.error()));
    }
    if (auto status = pendingSourceImport(ready).validateStage(); !status) {
        return recoverReadyFailure("Source import rejected: ", std::move(status.error()));
    }

    const auto previousFilter = projectAssets_.typeFilter();
    const std::string_view previousSearchQuery = projectAssets_.searchQuery();
    const auto previousSelection = projectAssets_.selectedAssetId();
    std::string nextCatalogRoot;
    std::string nextAuthoringRoot;
    std::string nextSourceImportCatalogRoot;
    std::string nextStatePath;
    try {
        nextAuthoringRoot = sourceImportPendingAuthoringRootUtf8_;
        nextCatalogRoot = nextAuthoringRoot.empty() ? ready.stageRootUtf8 : nextAuthoringRoot;
        nextSourceImportCatalogRoot = ready.stageRootUtf8;
        nextStatePath = ready.statePathUtf8;
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor could not stage imported Catalog ownership");
    }

    auto& browser = ready.browser;
    if (!ready.catalog || !browser) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Source import worker did not retain the validated Catalog and Browser");
    }
    if (auto status = restoreProjectBrowserView(*browser, previousFilter, previousSelection, previousSearchQuery);
        !status) {
        return recoverReadyFailure("Source import Browser view failed. ", std::move(status.error()));
    }

    if (auto status = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                  assetResources_.authoringCatalogRootUtf8); !status) {
        return recoverReadyFailure("Source import rejected: ", std::move(status.error()));
    }
    const auto commitStart = std::chrono::steady_clock::now();
    auto reload = applyCatalogSnapshot(nextCatalogRoot, &ready.catalog);
    if (!reload) {
        if (reload.error().code == Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
            ++counters_.sourceImportBusyRetries;
            authoringFeedback_ = "Source import stage is ready; Catalog reload will retry on "
                                 "the next safe frame";
            return false;
        }
        if (isFatalSourceImportError(reload.error())) {
            return Tina::Core::failure(std::move(reload.error()));
        }
        return recoverReadyFailure(
            "Source import reload failed; previous Catalog preserved: ",
            std::move(reload.error()));
    }
    recordEditorFrameTiming(counters_.sourceImportCatalogCommitTiming,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - commitStart).count());
    counters_.sourceImportCatalogCommitFrame = counters_.frameUpdates;
    sourceImportPublishPending_ = true;
    if (ready.ingress) ready.ingress->catalogInstalled();

    const auto* committedCatalog = assetResources_.system->catalog();
    if (committedCatalog == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Source import committed without an AssetSystem Catalog snapshot");
    }
    ++counters_.sourceImportCatalogReloads;
    bool documentRefreshPending = false;
    if (auto status = refreshPinnedCatalogAuthoringDocuments(
            *browser, CatalogDocumentChange::SameProject); !status) {
        if (isFatalSourceImportError(status.error())) {
            return Tina::Core::failure(std::move(status.error()));
        }
        if (auto feedback = reportAuthoringFailure(
                "Catalog committed, but open document refresh failed: ",
                status.error()); !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        documentRefreshPending = true;
    }
    assetResources_.catalogRootUtf8.swap(nextCatalogRoot);
    assetResources_.sourceImportCatalogRootUtf8.swap(nextSourceImportCatalogRoot);
    assetResources_.sourceImportStatePathUtf8.swap(nextStatePath);
    assetResources_.authoringCatalogRootUtf8.swap(nextAuthoringRoot);
    navigationDocument_.markCatalogDirty();
    assetResources_.catalogEntryCount = static_cast<u32>(browser->itemCount());
    counters_.catalogEntryCount = assetResources_.catalogEntryCount;
    if (documentRefreshPending) {
        // The old tabs still own the documents needed for the retry. Do not
        // extract their preview against the newly published Catalog.
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
    } else if (auto status = rebuildLiveCatalogPreview(
            "Source import Catalog, Browser, documents, and previews committed");
        !status) {
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
        previewAssetBindingsFailureFeedbackPending_ = true;
        if (isFatalSourceImportError(status.error())) {
            return Tina::Core::failure(std::move(status.error()));
        }
        if (auto feedback = reportAuthoringFailure(
                "Catalog committed, but runtime preview refresh is pending: ",
                status.error()); !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        authoringFeedback_ += " The Editor remains usable; preview will retry.";
    }
    retired.browser.emplace(std::move(projectAssets_));
    projectAssets_ = std::move(*browser);
    ++inspectorTools_.catalog;
    browser.reset();
    adoptSourceImportOutputs(ready, retired);
    const bool keepAssetInspector = assetInspectorActive_ && previousSelection &&
                                    projectAssets_.selectedAssetId() == previousSelection;
    if (!documentRefreshPending) {
        commitProjectSwitchDocumentTabs(std::move(*candidateTabs));
        if (keepAssetInspector) {
            assetInspectorActive_ = true;
            synchronizeViewportSelectionFromHierarchy();
        }
    }
    observedProjectAssetSelectionIndex_.reset();
    projectBrowserUiRefreshPending_ = true;
    if (counters_.runtimePreviewValid) {
        previewAssetBindingsRefreshPending_ = false;
    }
    if (documentRefreshPending) {
        catalogRefreshPending_ = true;
        catalogRefreshPublished_ = true;
        authoringFeedback_ = "Catalog committed; documents and runtime preview will retry";
    }
    return true;
}

// The marker has been published. Finish ownership transfers before touching UI.
// commitReady invalidates ready, including its ingress rollback transaction.
auto EditorWorkspaceState::finalizeSourceImport(
    Detail::EditorSourceImportReadyStage& ready, RetiredSourceImport& retired, bool exiting)
    -> Tina::Core::Status
{
    if (!sourceImportTransaction_) return Core::failure(
        Core::CoreErrorCode::Internal, "Missing transaction while finishing source import");
    const bool stageCreated = ready.stageCreated;
    const auto statistics = ready.statistics;
    const auto cleanup = [transaction = &*sourceImportTransaction_, stageCreated,
                          edits = stageCreated && !sourceImportPendingAuthoringRootUtf8_.empty(),
                          added = ready.addedUnitCount, copied = ready.copiedFileCount,
                          reused = ready.reusedFileCount,
                          retry = sourceImportPublishPending_ && sourceImportLastFailed_]() noexcept {
        return SourceImportCleanup{transaction->commit(stageCreated, edits), added, copied, reused, retry};
    };
    // A live reload already transferred these mappings to the Browser. Clean
    // reuse is the only case in which Ready still owns them.
    if (!stageCreated) adoptSourceImportOutputs(ready, retired);
    // Ingress owns the actual project destination, including collision suffixes.
    // Resolve it before commitReady releases that owner. Never guess by basename.
    std::optional<ViewportImagePlacement> placement;
    if (importingPlacement_ && ready.ingress && ready.ingress->projectPathsUtf8().size() == 1U) {
        const auto& path = ready.ingress->projectPathsUtf8().front();
        for (const auto& mapping : sourceImportUnitOutputs_) {
            if (mapping.sourceUtf8Path != path) continue;
            const auto output = std::ranges::find(mapping.outputs, AssetFormat::AssetKind::Texture2D,
                                                  &Asset::SourceImportPipelineOutput::assetKind);
            if (output == mapping.outputs.end()) continue;
            const auto unit = std::find_if(ready.intendedUnits.begin(), ready.intendedUnits.end(),
                [&](const auto& item) { return item.sourcePathUtf8 == path; });
            if (unit != ready.intendedUnits.end() && unit->kind == Detail::EditorSourceImportUnitKind::Texture) {
                placement = importingPlacement_;
                placement->texture = output->assetId;
                placement->catalog = inspectorTools_.catalog;
            }
            break;
        }
    }
    sourceImportPublishPending_ = false;
    clearSourceImportCandidate();
    auto committedUnits = sourceImportService_.commitReady();
    if (!committedUnits) {
        if (auto* retained = sourceImportService_.readyStage(); retained && retained->ingress) {
            retained->ingress->commit();
        }
        // Even a service invariant failure cannot roll back a published rename.
        releaseSourceImportTransaction(cleanup().status);
        return Tina::Core::failure(std::move(committedUnits.error()));
    }
    swapSourceImportUnits(*committedUnits);
    retired.units.swap(*committedUnits);
    committedPlacement_ = placement;
    retired.retry = std::exchange(sourceImportRetry_, {});
    counters_.sourceImportStateCommitted = true;
    counters_.sourceImportUnitsTotal = statistics.unitsTotal;
    counters_.sourceImportUnitsRecooked = statistics.unitsRecooked;
    counters_.sourceImportUnitsRemoved = statistics.unitsRemoved;
    counters_.sourceImportObjectsReused = statistics.objectsReused;
    counters_.sourceImportAuthoredObjectsPreserved = statistics.authoredObjectsPreserved;
    counters_.sourceImportObjectsCooked = statistics.objectsCooked;
    counters_.sourceImportCookedPayloadBytes = statistics.cookedPayloadBytes;
    counters_.sourceImportReady = false;
    counters_.sourceImportIntendedUnits = sourceImportUnits_.size();
    activeImportStatus_ = EditorAssetImportStatus::Committed;
    sourceImportLastFailed_ = false;
    sourceImportFailureMessageUtf8_.clear();

    // Only the locked transaction crosses threads. Ingress and Ready have
    // committed, so cancellation and publication retry are no longer legal.
    if (!exiting) {
        try {
            sourceImportCleanup_ = std::async(std::launch::async, cleanup);
            counters_.sourceImportRunning = true;
            return Core::success();
        } catch (const std::system_error&) {
            // Keep the transaction in place for synchronous completion.
        } catch (const std::bad_alloc&) {
        }
    }
    return finishSourceImportCleanup(cleanup(), exiting);
}

Core::Status EditorWorkspaceState::updateSourceWatch() try
{
    // Scripted launches own their input set. Defer the scan while edits or
    // other operations own the project so an update cannot steal the gesture.
    const auto now = std::chrono::steady_clock::now();
    if (!activeProjectWorkspace_ || options_.targetFrameCount != 0 || now < nextSourceWatchPoll_ ||
        autosaveRecoveryPending() ||
        (sourceImportLastFailed_ && !sourceImportRetry_.files.fromWatch) ||
        !authoringEnabled() || projectCatalogOperationPending() || projectBrowserUiRefreshPending_ ||
        previewAssetBindingsRefreshPending_ || pendingEditorCommand_ || inspectorTools_.gesture ||
        !pendingFileDrops_.empty() || committedPlacement_ || pendingDocumentTabActivation_ ||
        pendingProjectAssetRemoveConfirmation_ || projectAssetNameEdit_ || tileSolids_ ||
        pendingDirtyCloseKey_ || pendingSceneDeleteConfirmation_) {
        return Core::success();
    }
    nextSourceWatchPoll_ = now + std::chrono::milliseconds{200};
    // A prebuilt package with no import metadata has no source ownership map.
    const bool unmanaged = sourceImportUnits_.empty() && assetResources_.system &&
        assetResources_.system->catalog() && assetResources_.system->catalog()->entryCount() != 0U;
    const bool enabled = autoImport_ && !unmanaged;
    if (!sourceWatch_.needsPoll(now, enabled)) return Core::success();
    auto dirty = hasDirtyCatalogDocument();
    if (!dirty) return Core::failure(std::move(dirty.error()));
    if (*dirty) return Core::success();
    auto result = sourceWatch_.poll(activeProjectWorkspace_->sourceRootUtf8(),
                                    assetResources_.sourceImportStatePathUtf8, enabled);
    if (!result || (*result && !(**result).missing.empty())) {
        std::string warning = !result ? formatAuthoringFailure({}, result.error()) :
            "Missing Source file: " + (**result).missing + ". Restore the file or remove its owning import.";
        if (warning != sourceWatchWarning_ || (result && (**result).manual)) {
            sourceWatchWarning_ = warning;
            authoringFeedback_ = std::move(warning);
        }
        return Core::success();
    }
    if (!*result) return Core::success();
    if (!sourceWatchWarning_.empty() && authoringFeedback_ == sourceWatchWarning_) {
        authoringFeedback_ = "Source scan recovered";
    }
    sourceWatchWarning_.clear();
    auto& batch = **result;
    if (batch.added.empty() && (!batch.recheck || sourceImportUnits_.empty())) {
        if (batch.recheck && sourceImportLastFailed_ && sourceImportRetry_.files.fromWatch &&
            sourceImportUnits_.empty() && !sourceImportRetry_.files.pathsUtf8.empty()) {
            sourceImportRetry_ = {};
            sourceImportLastFailed_ = false;
            sourceImportFailureMessageUtf8_.clear();
            sourceImportObservedPhase_ = Detail::EditorSourceImportPhase::Idle;
            sourceImportUiRefreshPending_ = true;
            authoringFeedback_ = "Failed inputs removed. Source is ready for new files";
        } else if (batch.manual) authoringFeedback_ = "No supported files found in Source";
        return Core::success();
    }
    return startSourceImport(sourceImportUnits_, {.pathsUtf8 = std::move(batch.added), .fromWatch = true});
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not queue Source updates");
}

void EditorWorkspaceState::updateSourceImportProgress()
{
    using Phase = Tina::EditorApp::Detail::EditorSourceImportPhase;
    const Phase phase = sourceImportPhase();
    if (phase == sourceImportObservedPhase_) return;
    sourceImportObservedPhase_ = phase;
    sourceImportUiRefreshPending_ = true;
    activeImportStatus_ = assetImportStatusForPhase(phase);
    switch (phase) {
    case Phase::Preparing:
        authoringFeedback_ =
            "Source import is validating and planning the selected batch";
        break;
    case Phase::Copying:
        authoringFeedback_ =
            "Source import is copying external files into the Project in the background";
        break;
    case Phase::Cooking:
        authoringFeedback_ =
            "Source import is cooking and validating a fresh Catalog stage";
        break;
    case Phase::Cancelling:
        authoringFeedback_ = "Cancelling source import. The current Catalog remains active";
        if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
            setFileDropFeedback(FileDropFeedbackState::Processing, "Cancelling import of dropped files");
        }
        break;
    case Phase::Idle:
    case Phase::ReadyToCommit:
    case Phase::Failed:
        break;
    }
}

Core::Status EditorWorkspaceState::finishSourceImportCancellation(Core::Status rollback)
{
    clearSourceImportCandidate();
    if (!rollback) {
        if (isFatalSourceImportError(rollback.error())) return rollback;
        if (auto feedback = reportAuthoringFailure(
                "Import cancelled. Rollback pending. ", rollback.error()); !feedback) return feedback;
        sourceImportRetryAt_ = std::chrono::steady_clock::now() + std::chrono::seconds{1};
        sourceImportFailureMessageUtf8_ = std::move(rollback.error().message);
    } else {
        sourceImportTransaction_.reset();
        sourceImportFailureMessageUtf8_.clear();
        authoringFeedback_ = "Source import cancelled. Previous Catalog preserved";
    }
    // Cancellation never installs the candidate. The old index still maps
    // every retained output, including inactive entries omitted by the request.
    activeImportStatus_ = EditorAssetImportStatus::Committed;
    sourceImportRetry_ = {};
    sourceImportObservedPhase_ = Detail::EditorSourceImportPhase::Idle;
    sourceImportLastFailed_ = !rollback;
    counters_.sourceImportRunning = false;
    finishSourceImportProfile();
    sourceImportUiRefreshPending_ = true;
    if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
        setFileDropFeedback(FileDropFeedbackState::Rejected, "Import cancelled. Previous Catalog preserved");
    }
    return Core::success();
}

auto EditorWorkspaceState::updateSourceImport() -> Tina::Core::Status{
    if (sourceImportPublication_.valid()) {
        // The live snapshot cannot be cancelled. Coalesce late clicks while
        // the one outstanding write owns the publication attempt.
        cancelSourceImportPending_ = false;
        retrySourceImportPending_ = false;
        if (sourceImportPublication_.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
            return Core::success();
        return finishSourceImportPublication(sourceImportPublication_.get(), false);
    }
    if (sourceImportCleanup_.valid()) {
        if (sourceImportCleanup_.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
            return Core::success();
        return finishSourceImportCleanup(sourceImportCleanup_.get(), false);
    }
    if (sourceImportPreflight_.valid()) return pollSourceImportPreflight();
    if (sourceImportStartup_.valid()) return pollSourceImportTransaction();
    if (pendingProjectSwitch_.has_value()) {
        return Tina::Core::success();
    }
    const bool retryPublish = sourceImportPublishPending_ && sourceImportLastFailed_;
    if (retryPublish) {
        // Ready still owns the new files. Never restart the worker for a failed marker write.
        if (!retrySourceImportPending_ && std::chrono::steady_clock::now() < sourceImportRetryAt_) {
            return Tina::Core::success();
        }
        retrySourceImportPending_ = false;
    }
    if (sourceImportLastFailed_ &&
        sourceImportTransaction_.has_value() &&
        sourceImportState() ==
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle) {
        if (std::chrono::steady_clock::now() < sourceImportRetryAt_) return Tina::Core::success();
        if (auto rollback = rollbackSourceImportTransaction(); !rollback) {
            if (isFatalSourceImportError(rollback.error())) {
                return rollback;
            }
            if (auto feedback = reportAuthoringFailure(
                    "Import rollback will retry. ",
                    rollback.error()); !feedback) {
                return feedback;
            }
            sourceImportUiRefreshPending_ = true;
            return Tina::Core::success();
        }
        if (sourceImportObservedPhase_ == Tina::EditorApp::Detail::EditorSourceImportPhase::Idle) {
            // A cancellation has no retry request. An empty set on an actual
            // failure, however, means "remove the last unit" and is valid.
            sourceImportLastFailed_ = false;
            sourceImportFailureMessageUtf8_.clear();
            retrySourceImportPending_ = false;
            authoringFeedback_ = "Import cancellation complete. Previous Catalog preserved";
        } else {
            authoringFeedback_ = "Import rollback complete. The original request can be retried";
        }
        sourceImportUiRefreshPending_ = true;
    }
    using State = Tina::EditorApp::Detail::EditorSourceImportServiceState;
    const auto state = sourceImportState();
    const bool cancelRequested = std::exchange(cancelSourceImportPending_, false);
    if (cancelRequested && (state == State::Running || (state == State::Ready && !sourceImportPublishPending_))) {
        if (!sourceImportTransaction_) return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal, "Cannot cancel import without its project transaction");
        if (auto status = sourceImportService_.requestCancel(&*sourceImportTransaction_); !status) return status;
        counters_.sourceImportRunning = true;
        counters_.sourceImportReady = false;
        sourceImportDirtyGateReported_ = false;
        updateSourceImportProgress();
        return Tina::Core::success();
    }
    if (state == State::Cancelling) {
        // The service borrows the transaction until the last file operation
        // completes. Keep the lock on rollback failure for the normal retry.
        auto rollback = sourceImportService_.poll();
        if (sourceImportState() != State::Idle) return rollback;
        return finishSourceImportCancellation(std::move(rollback));
    }
    // Preserve queued and retryable files on synchronous launch errors.
    const auto startRetainedImport = [this](std::span<const Detail::EditorSourceImportUnit> units,
                                            const SourceImportFiles& retainedFiles,
                                            Detail::SourceRenameRequest rename = {}) -> Core::Status {
        SourceImportFiles files;
        try {
            files = retainedFiles;
        } catch (const std::bad_alloc&) {
            protectUnverifiedImportOutputs();
            return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor could not retain the source-import request");
        }
        return startSourceImport(units, std::move(files), rename);
    };
    if (!pendingSourceImportFiles_.pathsUtf8.empty()) {
        retrySourceImportPending_ = false;
        if (auto status = startRetainedImport(sourceImportUnits_, pendingSourceImportFiles_);
            !status) {
            return status;
        }
        pendingSourceImportFiles_ = {};
    }
    if (retrySourceImportPending_) {
        retrySourceImportPending_ = false;
        // Empty is a valid intended set when removing the last source unit.
        if (sourceImportLastFailed_ && !sourceImportTransaction_ &&
            sourceImportState() == Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle) {
            if (auto status = startRetainedImport(
                    sourceImportRetry_.units, sourceImportRetry_.files,
                    {sourceImportRetry_.renameAssetId, sourceImportRetry_.renameName});
                !status) {
                return status;
            }
        }
    }
    if (sourceImportStartPending_) {
        sourceImportStartPending_ = false;
        if (auto status = startSourceImport(sourceImportUnits_, {}); !status) {
            return status;
        }
    }
    if (sourceImportPreflight_.valid()) return Core::success();
    if (auto status = sourceImportService_.poll(); !status) return status;
    counters_.sourceImportRunning = sourceImportWorkerActive();
    if (counters_.sourceImportRunning) {
        updateSourceImportProgress();
        return Tina::Core::success();
    }
    if (sourceImportState() == State::Failed) {
        activeImportStatus_ = EditorAssetImportStatus::Error;
        const auto* failure = sourceImportService_.failure();
        if (failure == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Source import service failed without an error");
        }
        if (auto status = reportAuthoringFailure("Source import failed: ", *failure);
            !status) {
            return status;
        }
        ++counters_.sourceImportFailures;
        counters_.sourceImportRunning = false;
        counters_.sourceImportReady = false;
        sourceImportObservedPhase_ =
            Tina::EditorApp::Detail::EditorSourceImportPhase::Failed;
        sourceImportLastFailed_ = true;
        try {
            sourceImportFailureMessageUtf8_ = failure->message;
        } catch (const std::bad_alloc&) {
            // Failure cleanup and service dismissal must still complete. The
            // persistent callout falls back to its generic rollback text.
            sourceImportFailureMessageUtf8_.clear();
        }
        if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
            setFileDropFeedback(
                FileDropFeedbackState::Failed,
                sourceImportFailureMessageUtf8_.empty()
                    ? std::string_view{"Source import failed; the previous Catalog was preserved"}
                    : std::string_view{sourceImportFailureMessageUtf8_});
        }
        sourceImportUiRefreshPending_ = true;
        clearSourceImportCandidate();
        finishSourceImportProfile();
        if (auto rollback = rollbackSourceImportTransaction(); !rollback) {
            if (isFatalSourceImportError(rollback.error())) {
                return rollback;
            }
            if (auto feedback = reportAuthoringFailure(
                    "Import rollback pending. ",
                    rollback.error()); !feedback) {
                return feedback;
            }
        }
        if (isFatalSourceImportError(*failure)) {
            return Tina::Core::failure(*failure);
        }
        return sourceImportService_.dismissFailure();
    }
    if (sourceImportState() != State::Ready) {
        return Tina::Core::success();
    }

    auto* ready = sourceImportService_.readyStage();
    if (!ready || !sourceImportTransaction_ || !activeProjectWorkspace_) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Ready source import requires a stage and a locked project");
    }
    counters_.sourceImportRunning = false;
    if (!counters_.sourceImportReady) {
        counters_.sourceImportReady = true;
        sourceImportObservedPhase_ = Tina::EditorApp::Detail::EditorSourceImportPhase::ReadyToCommit;
        sourceImportUiRefreshPending_ = true;
        // The old Catalog is still visible and can survive a rejection. Keep
        // its inactive entries until the new snapshot is actually installed.
        activeImportStatus_ = EditorAssetImportStatus::ReadyToCommit;
    }
    if (options_.profileUi && !sourceImportProfileWorkerSampled_) {
        const EditorProcessMemorySnapshot processMemory =
            queryEditorProcessMemory();
        counters_.sourceImportProcessAfterWorker = processMemory;
        recordEditorProcessMemory(counters_, processMemory);
        recordEditorProcessMemoryMaximum(
            counters_.sourceImportProcessPeak, processMemory);
        counters_.sourceImportCookedPayloadBytes =
            ready->statistics.cookedPayloadBytes;
        counters_.sourceImportTransientMemoryPeakBytes =
            (std::max)(counters_.sourceImportTransientMemoryPeakBytes,
                       ready->statistics.transientMemoryPeakBytes);
        counters_.sourceImportTransientMemoryBytesAfterRelease =
            ready->statistics.transientMemoryBytesAfterRelease;
        sourceImportProfileWorkerSampled_ = true;
    }
    if (!sourceImportPublishPending_) {
        auto committed = commitSourceImportCatalog(*ready, sourceImportRetired_);
        if (!committed) {
            activeImportStatus_ = EditorAssetImportStatus::Error;
            return Tina::Core::failure(std::move(committed.error()));
        }
        if (!*committed) return Tina::Core::success();
    }
    if (!ready->stageCreated) return finishSourceImportPublication(Core::success(), false);

    const auto publication = pendingSourceImport(*ready);
    try {
        sourceImportPublication_ = std::async(std::launch::async, &SourceImportPublication::publish,
                                              publication, sourceImportFilesCheckedAt_);
        counters_.sourceImportRunning = true;
        counters_.sourceImportReady = false;
        sourceImportUiRefreshPending_ = true;
        return Core::success();
    } catch (const std::system_error&) {
        // The live Catalog is already installed. Finish the same save inline
        // if the system cannot schedule a task.
    } catch (const std::bad_alloc&) {
    }
    return finishSourceImportPublication(publication.publish(sourceImportFilesCheckedAt_), false);
}

Core::Status EditorWorkspaceState::finishSourceImportPublication(Core::Status saved, bool exiting)
{
    // A failed marker write keeps Ready and Retry, but the live Catalog has
    // already replaced the old Browser and outputs. Release those even then.
    auto retired = std::exchange(sourceImportRetired_, {});
    auto release = Core::makeScopeExit([&]() noexcept {
        if (!exiting) releaseRetiredSourceImport(std::move(retired));
    });
    counters_.sourceImportRunning = false;
    sourceImportUiRefreshPending_ = true;
    if (!saved) {
        // Keep retrying Catalog publication without replaying the scene edit.
        importingPlacement_.reset();
        ++counters_.sourceImportPublishFailures;
        counters_.sourceImportReady = true;
        if (isFatalSourceImportError(saved.error())) return saved;
        const bool retry = std::exchange(sourceImportLastFailed_, true);
        if (exiting) return saved;
        sourceImportFileCursor_ = 0;
        sourceImportFilesCheckedAt_ = {};
        sourceImportRetryAt_ = std::chrono::steady_clock::now() + std::chrono::seconds{1};
        if (retry && sourceImportFailureMessageUtf8_ == saved.error().message) {
            return Tina::Core::success();
        }
        activeImportStatus_ = EditorAssetImportStatus::Error;
        if (fileDropFeedbackState_ == FileDropFeedbackState::Processing) {
            setFileDropFeedback(FileDropFeedbackState::Failed, saved.error().message);
        }
        if (auto feedback = reportAuthoringFailure(
                "Catalog live in memory. Saving will retry. ", saved.error()); !feedback) {
            return feedback;
        }
        sourceImportFailureMessageUtf8_ = std::move(saved.error().message);
        return Tina::Core::success();
    }
    auto* ready = sourceImportService_.readyStage();
    if (!ready) return Core::failure(Core::CoreErrorCode::Internal, "Missing Ready stage after Catalog publication");
    return finalizeSourceImport(*ready, retired, exiting);
}

void EditorWorkspaceState::closeSourceImportPublication() noexcept
try {
    const auto finish = [this](Core::Status saved) {
        if (auto status = finishSourceImportPublication(std::move(saved), true); !status) {
            const auto severity = isFatalSourceImportError(status.error())
                ? EditorErrorSeverity::Fatal : EditorErrorSeverity::Recoverable;
            writeEditorError(severity, status.error(), nullptr, "import-exit");
        }
    };
    // The marker may already be durable even if no frame observed completion.
    if (sourceImportPublication_.valid()) finish(sourceImportPublication_.get());
    // Only retry an actual save failure. A fatal error during installation
    // could have left the live Catalog incomplete. Never replay a success.
    if (sourceImportPublishPending_ && sourceImportLastFailed_ && sourceImportTransaction_ && activeProjectWorkspace_) {
        if (auto* ready = sourceImportService_.readyStage()) finish(pendingSourceImport(*ready).publish());
    }
} catch (...) {
    // Keep teardown noexcept. The pending marker determines which stage survives.
}

void EditorWorkspaceState::releaseSourceImportTransaction(const Core::Status& status) noexcept
{
    if (!status) {
        ++counters_.sourceImportCleanupFailures;
        writeEditorError(EditorErrorSeverity::Recoverable, status.error(), nullptr, "import-cleanup");
        if (temporaryProjectActive()) preserveTemporaryProject_ = true;
    }
    sourceImportTransaction_.reset();
}

Core::Status EditorWorkspaceState::finishSourceImportCleanup(SourceImportCleanup result, bool exiting)
{
    releaseSourceImportTransaction(result.status);
    cancelSourceImportPending_ = false;
    retrySourceImportPending_ = false;
    counters_.sourceImportRunning = false;
    ++counters_.sourceImportCompletions;
    finishSourceImportProfile();
    if (exiting) return Core::success();

    std::string completionFeedback;
    try {
        completionFeedback = "Source import complete: ";
        completionFeedback += std::to_string(result.added);
        completionFeedback += " added, ";
        completionFeedback += std::to_string(result.copied);
        completionFeedback += " copied, ";
        completionFeedback += std::to_string(result.reused);
        completionFeedback += " reused, ";
        completionFeedback += std::to_string(counters_.sourceImportUnitsRecooked);
        completionFeedback += " recooked unit(s)";
        if (counters_.sourceImportAuthoredObjectsPreserved != 0U) {
            completionFeedback += ", ";
            completionFeedback += std::to_string(counters_.sourceImportAuthoredObjectsPreserved);
            completionFeedback += " local edit(s) preserved";
        }
        if (!result.status) {
            completionFeedback += ". Reopen the project to finish import cleanup";
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor source import completion state allocation failed");
    }

    sourceImportUiRefreshPending_ = true;
    if (fileDropFeedbackState_ == FileDropFeedbackState::Processing ||
        (result.retryPublish &&
         fileDropFeedbackState_ == FileDropFeedbackState::Failed)) {
        if (previewAssetBindingsRefreshPending_) {
            setFileDropFeedback(
                FileDropFeedbackState::Failed,
                "Catalog committed; runtime preview refresh is pending");
        } else {
            setFileDropFeedback(
                FileDropFeedbackState::Committed,
                completionFeedback);
        }
    }
    if (!previewAssetBindingsRefreshPending_) {
        authoringFeedback_.swap(completionFeedback);
    }
    sourceImportObservedPhase_ =
        Tina::EditorApp::Detail::EditorSourceImportPhase::Idle;
    return Tina::Core::success();
}

auto EditorWorkspaceState::resolveSourceImportRow(
    const void* state, u64 logicalRow,
    UI::UIDataGridRowDescriptor& output) noexcept -> bool
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalRow >= self->sourceImportUnits_.size()) {
        return false;
    }
    output = UI::UIDataGridRowDescriptor{
        .key = self->firstSourceImportRowKey_ + logicalRow,
        .enabled = true,
    };
    return true;
}

auto EditorWorkspaceState::resolveSourceImportColumn(
    const void* state, u32 logicalColumn,
    UI::UIDataGridColumnDescriptor& output) noexcept -> bool
{
    if (state == nullptr || logicalColumn >= SourceImportColumnCapacity) {
        return false;
    }
    if (logicalColumn == 0U) {
        output = UI::UIDataGridColumnDescriptor{
            .key = 1U,
            .header = "Kind",
            .width = SourceImportKindColumnWidth,
        };
    } else if (logicalColumn == 1U) {
        output = UI::UIDataGridColumnDescriptor{
            .key = 2U,
            .header = "Source",
            .width = SourceImportSourceColumnWidth,
        };
    } else {
        output = UI::UIDataGridColumnDescriptor{
            .key = 3U,
            .header = "Status",
            .width = SourceImportStatusColumnWidth,
        };
    }
    return true;
}

auto EditorWorkspaceState::resolveSourceImportCell(
    const void* state, u64 logicalRow, u32 logicalColumn,
    UI::UIDataGridCellDescriptor& output) noexcept -> bool
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalRow >= self->sourceImportUnits_.size() ||
        logicalColumn >= SourceImportColumnCapacity) {
        return false;
    }
    const auto& unit = self->sourceImportUnits_[
        static_cast<Tina::Core::usize>(logicalRow)];
    if (logicalColumn == 1U) {
        output = UI::UIDataGridCellDescriptor{.text = unit.sourcePathUtf8};
        return true;
    }
    if (logicalColumn == 2U) {
        if (self->sourceImportPublishPending_) {
            output = UI::UIDataGridCellDescriptor{.text = self->sourceImportPublication_.valid() ? "Saving" : "Unsaved"};
            return true;
        }
        if (self->sourceImportDirtyGateReported_) {
            output = UI::UIDataGridCellDescriptor{.text = "Waiting"};
            return true;
        }
        const auto& mappings = self->sourceImportUnitOutputs_;
        // Restored and cooked mappings normally follow the unit order. A
        // replacement set supplied at launch can still refer to the old IDs.
        const auto* mapping = logicalRow < mappings.size() && mappings[logicalRow].sourceUtf8Path == unit.sourcePathUtf8
            ? &mappings[logicalRow] : nullptr;
        if (!mapping) {
            const auto found = std::ranges::find(mappings, unit.sourcePathUtf8,
                &Tina::Asset::SourceImportPipelineUnitOutput::sourceUtf8Path);
            if (found != mappings.end()) mapping = &*found;
        }
        if (mapping) {
            for (const auto& imported : mapping->outputs) {
                const EditorAssetImportStatus assetStatus =
                    self->projectAssetImportStatus(imported.assetId);
                if (assetStatus == EditorAssetImportStatus::Committed) {
                    output = UI::UIDataGridCellDescriptor{.text = "Imported"};
                    return true;
                }
                if (assetStatus != EditorAssetImportStatus::Ready) {
                    output = UI::UIDataGridCellDescriptor{
                        .text = self->projectAssetImportStatusLabel(
                            imported.assetId)};
                    return true;
                }
            }
        }
        using State = Tina::EditorApp::Detail::EditorSourceImportServiceState;
        std::string_view statusText = "Imported";
        if (self->pendingProjectSwitch_.has_value() ||
            !self->pendingSourceImportFiles_.pathsUtf8.empty() ||
            self->sourceImportStartPending_) {
            statusText = "Queued";
        } else if (self->sourceImportCleanup_.valid()) {
            statusText = "Finishing";
        } else if (self->sourceImportWorkerActive()) {
            using Phase = Tina::EditorApp::Detail::EditorSourceImportPhase;
            switch (self->sourceImportPhase()) {
            case Phase::Preparing:
                statusText = "Preparing";
                break;
            case Phase::Copying:
                statusText = "Copying";
                break;
            case Phase::Cooking:
                statusText = "Cooking";
                break;
            case Phase::Cancelling:
                statusText = "Cancelling";
                break;
            case Phase::Idle:
            case Phase::ReadyToCommit:
            case Phase::Failed:
                statusText = "Importing";
                break;
            }
        } else if (self->sourceImportState() == State::Ready) {
            statusText = "Committing";
        } else if (self->sourceImportLastFailed_) {
            statusText = "Failed";
        } else if (!self->assetResources_.projectCatalogConfigured &&
                   !self->temporaryProjectActive()) {
            statusText = "Waiting";
        }
        output = UI::UIDataGridCellDescriptor{.text = statusText};
        return true;
    }

    std::string_view kind{};
    switch (unit.kind) {
    case Tina::EditorApp::Detail::EditorSourceImportUnitKind::CatalogRecipe:
        kind = "Catalog";
        break;
    case Tina::EditorApp::Detail::EditorSourceImportUnitKind::Gltf:
        kind = "glTF";
        break;
    case Tina::EditorApp::Detail::EditorSourceImportUnitKind::Texture:
        kind = "Texture";
        break;
    case Tina::EditorApp::Detail::EditorSourceImportUnitKind::Audio:
        kind = unit.audioStorage == Tina::AssetFormat::AudioClipStorage::EncodedStream
                   ? "Audio stream"
                   : "Audio";
        break;
    }
    output = UI::UIDataGridCellDescriptor{.text = kind};
    return !kind.empty();
}

} // namespace Tina::EditorApp::WorkspaceInternal
