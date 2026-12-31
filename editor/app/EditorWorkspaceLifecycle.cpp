#include "EditorWorkspaceState.hpp"

#include "EditorDiagnosticReport.hpp"

#include <tina/audio/AudioDecode.hpp>
#include <tina/core/trace/Trace.hpp>
#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <utility>
#include <variant>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

[[nodiscard]] auto measureFrameWork(bool enabled, double& seconds,
                                    EditorFrameTimingStatistics* totals = nullptr) noexcept
{
    using Clock = std::chrono::steady_clock;
    const auto start = enabled ? Clock::now() : Clock::time_point{};
    return Core::makeScopeExit([enabled, start, &seconds, totals]() noexcept {
        if (!enabled) return;
        seconds = std::chrono::duration<double>(Clock::now() - start).count();
        if (totals) recordEditorFrameTiming(*totals, seconds);
    });
}

[[nodiscard]] constexpr char asciiLower(char value) noexcept
{
    return value >= 'A' && value <= 'Z'
               ? static_cast<char>(value + ('a' - 'A'))
               : value;
}

[[nodiscard]] bool containsAsciiCaseInsensitive(
    std::string_view text, std::string_view needle) noexcept
{
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > text.size()) {
        return false;
    }
    for (Tina::Core::usize offset = 0;
         offset + needle.size() <= text.size(); ++offset) {
        bool matches = true;
        for (Tina::Core::usize index = 0; index < needle.size(); ++index) {
            if (asciiLower(text[offset + index]) != asciiLower(needle[index])) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] UI::UISnackbarTone snackbarToneFor(
    std::string_view feedback) noexcept
{
    for (const std::string_view word :
         {"failed", "rejected", "error", "invalid", "cannot"}) {
        if (containsAsciiCaseInsensitive(feedback, word)) {
            return UI::UISnackbarTone::Error;
        }
    }
    for (const std::string_view word :
         {"cancel", "unchanged", "preserved", "retry", "stop"}) {
        if (containsAsciiCaseInsensitive(feedback, word)) {
            return UI::UISnackbarTone::Warning;
        }
    }
    for (const std::string_view word : {"ready", "selected", "preview"}) {
        if (containsAsciiCaseInsensitive(feedback, word)) {
            return UI::UISnackbarTone::Neutral;
        }
    }
    return UI::UISnackbarTone::Success;
}

// Output keeps the full diagnostic, including both file paths on a rename
// conflict. Fit only the transient notification to the host's UTF-8 budget.
[[nodiscard]] std::string_view snackbarTextFor(
    std::string_view feedback, std::array<char, UI::UISnackbarMaximumMessageBytes>& buffer) noexcept
{
    if (feedback.size() <= buffer.size()) return feedback;

    constexpr std::string_view suffix = "... See Output.";
    auto end = buffer.size() - suffix.size();
    const auto context = feedback.substr(0, end).find(" [");
    if (context != std::string_view::npos) end = context;
    while (end > 0U && (static_cast<unsigned char>(feedback[end]) & 0xC0U) == 0x80U) --end;
    feedback.copy(buffer.data(), end);
    suffix.copy(buffer.data() + end, suffix.size());
    return {buffer.data(), end + suffix.size()};
}

[[nodiscard]] bool logicalPointInRect(const UI::UILogicalRect& rect,
                                      double x, double y) noexcept
{
    return std::isfinite(x) && std::isfinite(y) &&
           x >= static_cast<double>(rect.x) &&
           y >= static_cast<double>(rect.y) &&
           x < static_cast<double>(rect.x + rect.width) &&
           y < static_cast<double>(rect.y + rect.height);
}

inline constexpr double FileDropFeedbackDismissSeconds = 4.0;

} // namespace

void EditorWorkspaceState::setFileDropFeedback(
    FileDropFeedbackState state, std::string_view message) noexcept
{
    fileDropFeedbackDirty_ = true;
    fileDropFeedbackState_ = state;
    fileDropFeedbackStarted_ = fileDropFeedbackClock_.now();
    try {
        fileDropFeedbackDetail_.assign(message);
    } catch (const std::bad_alloc&) {
        fileDropFeedbackDetail_.clear();
    }
}

auto EditorWorkspaceState::refreshFileDropFeedbackUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!fileDropFeedbackRoot_.hasValue()) {
        return Tina::Core::success();
    }
    const bool terminal =
        fileDropFeedbackState_ == FileDropFeedbackState::Committed ||
        fileDropFeedbackState_ == FileDropFeedbackState::Rejected ||
        fileDropFeedbackState_ == FileDropFeedbackState::Failed;
    if (terminal &&
        Tina::Core::durationBetween(fileDropFeedbackStarted_, fileDropFeedbackClock_.now()).count() >=
            FileDropFeedbackDismissSeconds) {
        fileDropFeedbackState_ = FileDropFeedbackState::Hidden;
        fileDropFeedbackDetail_.clear();
        fileDropFeedbackDirty_ = true;
    }
    if (!fileDropFeedbackDirty_ && (fileDropFeedbackState_ != FileDropFeedbackState::Processing ||
        fileDropFeedbackPhase_ == sourceImportObservedPhase_)) return Tina::Core::success();
    fileDropFeedbackPhase_ = sourceImportObservedPhase_;
    fileDropFeedbackDirty_ = false;

    UI::UILayoutStyle rootLayout = fileDropFeedbackRootLayout_;
    rootLayout.visibility = fileDropFeedbackState_ == FileDropFeedbackState::Hidden
                                ? UI::UIVisibility::Collapsed
                                : UI::UIVisibility::Visible;
    if (auto status = tree.setLayoutStyle(fileDropFeedbackRoot_, rootLayout);
        !status) {
        return status;
    }
    if (fileDropFeedbackState_ == FileDropFeedbackState::Hidden) {
        return Tina::Core::success();
    }

    std::string_view stateText = "Drop accepted";
    float progress = 0.0F;
    UI::UILayoutStyle progressLayout = fileDropFeedbackProgressLayout_;
    progressLayout.visibility = UI::UIVisibility::Collapsed;
    switch (fileDropFeedbackState_) {
    case FileDropFeedbackState::Accepted:
        stateText = "Drop accepted";
        progress = 0.08F;
        break;
    case FileDropFeedbackState::Processing: {
        stateText = "Drop processing";
        progressLayout.visibility = UI::UIVisibility::Visible;
        progress = 0.35F;
        using ImportState =
            Tina::EditorApp::Detail::EditorSourceImportServiceState;
        if (sourceImportState() == ImportState::Ready) {
            progress = 0.95F;
        } else if (sourceImportWorkerActive()) {
            using ImportPhase =
                Tina::EditorApp::Detail::EditorSourceImportPhase;
            switch (fileDropFeedbackPhase_) {
            case ImportPhase::Preparing:
                progress = 0.20F;
                break;
            case ImportPhase::Copying:
                progress = 0.50F;
                break;
            case ImportPhase::Cooking:
                progress = 0.75F;
                break;
            case ImportPhase::Cancelling:
                stateText = "Cancelling drop";
                progressLayout.visibility = UI::UIVisibility::Collapsed;
                break;
            case ImportPhase::ReadyToCommit:
                progress = 0.95F;
                break;
            case ImportPhase::Idle:
            case ImportPhase::Failed:
                break;
            }
        }
        break;
    }
    case FileDropFeedbackState::Committed:
        stateText = "Drop committed";
        progress = 1.0F;
        break;
    case FileDropFeedbackState::Rejected:
        stateText = "Drop rejected";
        break;
    case FileDropFeedbackState::Failed:
        stateText = "Drop failed";
        break;
    case FileDropFeedbackState::Hidden:
        break;
    }

    const auto toneIndex = static_cast<Tina::Core::usize>(
        fileDropFeedbackState_);
    if (toneIndex >= fileDropFeedbackToneColors_.size()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor file drop feedback resolved an invalid tone");
    }
    if (auto status = tree.setBoxPaint(
            fileDropFeedbackSurface_,
            UI::makeSolidBox(fileDropFeedbackToneColors_[toneIndex]));
        !status) {
        return status;
    }
    if (auto status = tree.setText(fileDropFeedbackStateText_, stateText);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            fileDropFeedbackMessage_, fileDropFeedbackDetail_);
        !status) {
        return status;
    }
    if (auto status = tree.setLayoutStyle(
            fileDropFeedbackProgress_, progressLayout);
        !status) {
        return status;
    }
    if (progressLayout.visibility == UI::UIVisibility::Visible) {
        if (auto status = tree.setProgressBarValue(
                fileDropFeedbackProgress_, progress);
            !status) {
            return status;
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::onExit(Tina::GameStateExitContext& context) noexcept -> void{
    using ImportState = Tina::EditorApp::Detail::EditorSourceImportServiceState;
    // Let cooperative cancellation run alongside the rest of shutdown. Keep
    // the project transaction locked until the worker and its copies are done.
    if (sourceImportPreflight_.valid()) {
        sourceImportPreflightStop_.request_stop();
    } else if (sourceImportStartup_.valid()) {
        sourceImportStartupStop_.request_stop();
    } else if (sourceImportService_.state() == ImportState::Running) {
        (void)sourceImportService_.requestCancel();
    }
    sourceWatch_.reset();
    if (catalogExport_.valid()) catalogExport_.wait();
    if (sourceImportRetirement_.valid()) sourceImportRetirement_.wait();
    // Join before discarding Ready, rolling back or releasing any project data.
    closeSourceImportPublication();
    if (sourceImportCleanup_.valid()) (void)finishSourceImportCleanup(sourceImportCleanup_.get(), true);
    // Preserve the final frame diagnostics before teardown can drain GPU work.
    counters_.renderStatisticsAtExit = context.renderDevice().statistics();
#if defined(TINA_EDITOR_AUDIO_MINIAUDIO)
    closeAudioPreviewDevice();
#endif
    editorSettings_.leftDockFraction = leftDockVisibleFraction_;
    editorSettings_.inspectorFraction = inspectorVisibleFraction_;
    editorSettings_.bottomPanelFraction = bottomPanelVisibleFraction_;
    editorSettings_.leftDockVisible = leftDockVisible_;
    editorSettings_.inspectorVisible = inspectorVisible_;
    editorSettings_.bottomPanel = bottomPanel_;
    editorSettings_.layoutDebuggerVisible = layoutDebuggerVisible_;
    // Collect the protection flags before either exit write. An interrupted
    // check protects all unverified destinations and never starts a transaction.
    if (sourceImportPreflight_.valid()) {
        try {
            (void)collectSourceImportPreflight();
        } catch (...) {
            protectUnverifiedImportOutputs();
        }
    }
    // The staging task may already have renamed a file. Take its transaction
    // before clearing Retry or releasing the project, without starting cooking.
    if (sourceImportStartup_.valid()) {
        try {
            (void)collectSourceImportTransaction();
        } catch (...) {
            counters_.sourceImportRollbackFailed = true;
        }
    }
    if (sourceImportPathCheckPending()) protectUnverifiedImportOutputs();
    if (!counters_.editorSettingsPathConflict) {
        (void)saveEditorSettings(editorSettings_);
    }
    platformEventSubscription_.reset();
    if (temporaryProjectCopy_.valid()) {
        temporaryProjectMigration_->stop.request_stop();
        temporaryProjectCopy_.wait();
        temporaryProjectCopy_ = {};
    }
    temporaryProjectMigration_.reset();
    pendingFileDrops_.clear();
    queuedFileDropBytes_ = 0;
    fileDropRejection_ = {};
    cancelSourceImportPending_ = false;
    previewAssetBindingsFailureFeedbackPending_ = false;
    fileDropFeedbackState_ = FileDropFeedbackState::Hidden;
    fileDropFeedbackDetail_.clear();
    sourceImportRetry_ = {};
    if (sourceImportState() == ImportState::Cancelling) {
        (void)sourceImportService_.joinCancelled();
    } else if (sourceImportState() == ImportState::Ready) {
        (void)sourceImportService_.discardReady();
    } else if (sourceImportState() == ImportState::Failed) {
        (void)sourceImportService_.dismissFailure();
    }
    clearSourceImportCandidate();
    finishSourceImportProfile();
    counters_.sourceImportRunning = false;
    counters_.sourceImportReady = false;
    if (playSession_.has_value()) {
        (void)playSession_->stop();
        playSession_.reset();
    }
    resetViewportInteractionState();
    viewportNavigation_.reset();
    viewport2DNavigationInitialized_ = false;
    viewport3DNavigationInitialized_ = false;
    // The tile stroke and its hover cursor are cleared by
    // resetViewportInteractionState() above, alongside the other gestures.
    for (auto& listener : viewportPointerListeners_) {
        listener.reset();
    }
    for (auto& listener : viewportOrientationCompassPointerBarrierListeners_) {
        listener.reset();
    }
    for (auto& listeners : inspectorTools_.listeners) {
        for (auto& listener : listeners) listener.reset();
    }
    inspectorTools_.gesture.reset();
    inspectorTools_.request.reset();
    committedPlacement_.reset();
    viewportNormalized_.reset();
    previewBindings_.clear();
    if (auto status = releasePlayWorld3D(); !status) {
        writeEditorError(EditorErrorSeverity::Fatal, status.error(), nullptr, "workspace-exit");
        std::terminate();
    }
    releasePlayAnimators();
    preview3DBindings_.clear();
    preview3DSkinnedPoses_.clear();
    previewCamera2D_ = {};
    previewCamera3D_ = {};
    previewTileMap_.reset();
    animationPreview_.resetAnimator();
    auto previewRelease = releasePreviewAssetBindings();
    if (!previewRelease) {
        Tina::Core::Error firstFailure = std::move(previewRelease.error());
        (void)context.renderDevice().drainGpuRetirements();
        if (assetResources_.system.has_value()) {
            (void)assetResources_.system->drainGpuRetirements();
        }
        previewRelease = releasePreviewAssetBindings();
        if (!previewRelease) {
            writeEditorError(EditorErrorSeverity::Fatal, firstFailure, nullptr, "workspace-exit");
            writeEditorError(EditorErrorSeverity::Fatal, previewRelease.error(), nullptr,
                             "workspace-exit");
            std::terminate();
        }
    }
    if (assetResources_.system.has_value()) {
        if (auto status = assetResources_.system->drainGpuRetirements(); !status) {
            writeEditorError(EditorErrorSeverity::Fatal, status.error(), nullptr, "workspace-exit");
            std::terminate();
        }
    }
    // A live-only import never replaced the project marker. Its old stages
    // are still the only reopenable version and must survive shutdown.
    counters_.sourceImportPublishAborted = sourceImportPublishPending_;
    imageResolverRegistration_.reset();
    if (uiRoot_) {
        uiRoot_.reset();
        ++counters_.uiRootsReleased;
    }
    iconResources_.release();
    snackbarHost_.reset();
    if (sourceImportPublishPending_ || !temporaryProjectRootUtf8_.empty()) {
        assetResources_.system.reset();
    }
    // Only after the live snapshot is gone can its unpublished stage be removed.
    sourceImportPublishPending_ = false;
    if (auto rollback = rollbackSourceImportTransaction(); !rollback) {
        counters_.sourceImportRollbackFailed = true;
        counters_.sourceRenameRollbackFailed = sourceImportTransaction_->hasRename();
        if (temporaryProjectActive()) preserveTemporaryProject_ = true;
        writeEditorError(EditorErrorSeverity::Recoverable, rollback.error(), nullptr, "import-rollback-exit");
    }
    pendingProjectSwitch_.reset();
    projectSwitchBlockedByDirty_ = false;
    activeProjectWorkspace_.reset();
    // Closing or cancelling a migration must not delete the input project.
    if (preserveTemporaryProject_) {
        counters_.temporaryProjectRecoveryRootUtf8.swap(temporaryProjectRootUtf8_);
    }
    cleanupOwnedTemporaryProject(temporaryProjectRootUtf8_);
    previewAssetBindingsFailureFeedbackPending_ = false;
    ++counters_.stateExits;
}

auto EditorWorkspaceState::initialPolicy() const noexcept -> Tina::GameStatePolicy{
    return {};
}

auto EditorWorkspaceState::updateFrame(Tina::FrameUpdateContext& context) -> Tina::Core::Status{
    auto& work = counters_.frameWork;
    auto updateTimer = measureFrameWork(options_.profileUi, work.updateFrameSeconds);
    ++counters_.frameUpdates;
    counters_.lastFrameSeconds =
        static_cast<double>(context.frameTiming().realDelta.count());
    // Sample once per update. Several UI paths can refresh the status text in one frame.
    if (counters_.lastFrameSeconds > 0.0 && std::isfinite(counters_.lastFrameSeconds)) {
        performanceFrameMilliseconds_[performanceFrameWriteIndex_] = counters_.lastFrameSeconds * 1000.0;
        performanceFrameWriteIndex_ = (performanceFrameWriteIndex_ + 1U) % PerformanceHistoryCapacity;
        performanceFrameCount_ = std::min(performanceFrameCount_ + 1U, PerformanceHistoryCapacity);
        statusFrameMetricElapsedSeconds_ += counters_.lastFrameSeconds;
        ++statusFrameMetricFrames_;
        if (!statusFrameMetricValid_ || statusFrameMetricElapsedSeconds_ >= StatusFrameMetricIntervalSeconds) {
            statusFrameMetricFps_ = static_cast<double>(statusFrameMetricFrames_) / statusFrameMetricElapsedSeconds_;
            statusFrameMetricMilliseconds_ = 1000.0 / statusFrameMetricFps_;
            statusFrameMetricValid_ = true;
            statusFrameMetricElapsedSeconds_ = 0.0;
            statusFrameMetricFrames_ = 0;
            performanceRefreshPending_ = true;
        }
    }
    if (options_.profileUi) {
        const auto& timing = context.frameTiming();
        auto& period = sourceImportProfileActive_ ? counters_.frameTimingDuringSourceImport
            : sourceImportProfileSeen_ ? counters_.frameTimingAfterSourceImport
                                      : counters_.frameTimingBeforeSourceImport;
        const bool drag = options_.profileUiLayoutDrag && layoutDebugProfileMutationPendingCommit_;
        // Every interval belongs to one import period, so an overall maximum
        // must also set a period maximum. Only copy device statistics on peaks.
        if (device_ && work.frameIndex &&
            (counters_.lastFrameSeconds > period.intervals.maximumSeconds ||
             (drag && counters_.lastFrameSeconds > counters_.layoutDebuggerDragFrameTiming.intervals.maximumSeconds))) {
            work.render = device_->statistics().frameTiming;
        }
        counters_.frameTimingOverall.record(timing, work);
        period.record(timing, work);
        if (drag) {
            counters_.layoutDebuggerDragFrameTiming.record(timing, work);
            // realDelta covers the frame that committed the mutation
            // submitted by the previous updateUI call. Latch a separate flag
            // before updateUI can submit the next mutation.
            layoutDebugProfileCommittedStatisticsPending_ = true;
            layoutDebugProfileMutationPendingCommit_ = false;
        }
        work = {.frameIndex = timing.frameIndex};
        if (sourceImportProfileActive_) {
            const EditorProcessMemorySnapshot processMemory =
                queryEditorProcessMemory();
            recordEditorProcessMemory(counters_, processMemory);
            recordEditorProcessMemoryMaximum(
                counters_.sourceImportProcessPeak, processMemory);
            if (sourceImportProfileDeactivatePending_) {
                sourceImportProfileDeactivatePending_ = false;
                sourceImportProfileActive_ = false;
            }
        }
    }
    if (playSessionActive()) {
        if (playWorld3D_) {
            const auto& actions = context.frameActions();
            const bool inputCancelled = std::any_of(
                actions.transitions.begin(), actions.transitions.end(), [](const auto& transition) {
                    if (std::holds_alternative<Tina::FrameInputStreamReset>(transition)) {
                        return true;
                    }
                    const auto* action = std::get_if<Tina::InputActionTransition>(&transition);
                    return action != nullptr && action->kind == Tina::InputActionTransitionKind::Cancelled &&
                           (action->action == EditorShortcutActions::PlayerForward ||
                            action->action == EditorShortcutActions::PlayerBackward ||
                            action->action == EditorShortcutActions::PlayerLeft ||
                            action->action == EditorShortcutActions::PlayerRight ||
                            action->action == EditorShortcutActions::PlayerJump);
                });
            const bool acceptsInput =
                playSession_->snapshot().state == Tina::Editor::EditorPlayState::Playing &&
                !actions.states.empty() && !inputCancelled &&
                !actions.isActive(EditorShortcutActions::Control) &&
                !actions.isActive(EditorShortcutActions::Alt);
            auto inputStatus = acceptsInput
                ? playWorld3D_->runtime.setPlayerInput({
                    .moveX = actions.value(EditorShortcutActions::PlayerRight) - actions.value(EditorShortcutActions::PlayerLeft),
                    .moveZ = actions.value(EditorShortcutActions::PlayerBackward) - actions.value(EditorShortcutActions::PlayerForward),
                    .jumpPressed = editorShortcutStarted(actions, EditorShortcutActions::PlayerJump)})
                : playWorld3D_->runtime.clearPlayerInput();
            if (!inputStatus) return inputStatus;
        }
        auto steps = playSession_->advance(
            context.frameTiming().updateDelta.count());
        if (!steps) {
            return Tina::Core::failure(std::move(steps.error()));
        }
        counters_.playSimulationSteps += *steps;
        counters_.playMaximumSimulationTick = (std::max)(
            counters_.playMaximumSimulationTick,
            playSession_->snapshot().simulationTickCount);
        // The clock is only useful if something consumes it: drive the isolated
        // world's animators with the steps it just produced.
        if (auto status = advancePlayAnimators(*steps); !status) {
            Tina::Core::Error failure = std::move(status.error());
            // Report the Play failure before recovery, which can fail separately.
            writeEditorError(EditorErrorSeverity::Recoverable, failure, nullptr, "play-animation");
            if (auto stopped = playSession_->stop(); !stopped) return stopped;
            if (auto restored = validateRuntimePreview(); !restored) return restored;
            ++counters_.playStops;
            authoringFeedback_ = "Play stopped: ";
            authoringFeedback_ += failure.message;
        }
    }
    if (auto status = tickAudioPreview(context.audioEngine()); !status) {
        return status;
    }
    if (auto status = processEditorShortcuts(context.frameActions()); !status) {
        return status;
    }
    if (auto status = processPendingRecentProject(); !status) {
        return status;
    }
    if (pendingProjectSwitch_.has_value() && !projectSwitchBlockedByDirty_ &&
        !autosaveRecoveryPending()) {
        auto switched = switchLiveProjectCatalog(*pendingProjectSwitch_);
        if (!switched) {
            return Tina::Core::failure(std::move(switched.error()));
        }
        if (*switched) {
            pendingProjectSwitch_.reset();
            temporaryProjectMigration_.reset();
        }
    }
    {
        auto timer = measureFrameWork(options_.profileUi, work.sourceImportSeconds);
        if (auto status = updateSourceImport(); !status) return status;
    }
    if (auto status = pollCatalogExport(); !status) return status;
    {
        auto timer = measureFrameWork(options_.profileUi, work.sourceWatchSeconds);
        if (auto status = updateSourceWatch(); !status) return status;
    }
    if (catalogRefreshPending_ && !pendingProjectSwitch_ && !autosaveRecoveryPending()) {
        catalogRefreshPending_ = false;
        if (auto status = refreshProjectCatalog(); !status) {
            return status;
        }
    }
    if (previewAssetBindingsRefreshPending_ && !publishedProjectCatalog_ && !catalogRefreshPublished_) {
        // Keep the initiating command's feedback when a deferred refresh succeeds.
        if (auto status = rebuildLiveCatalogPreview({}); !status) {
            if (status.error().code ==
                Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
                return Tina::Core::success();
            }
            counters_.runtimePreviewValid = false;
            if (isFatalSourceImportError(status.error())) {
                return status;
            }
            if (!previewAssetBindingsFailureFeedbackPending_) {
                previewAssetBindingsFailureFeedbackPending_ = true;
                if (auto feedback = reportAuthoringFailure(
                        "Catalog is live, but preview refresh will retry: ",
                        status.error()); !feedback) {
                    return feedback;
                }
            }
            sourceImportUiRefreshPending_ = true;
            return Tina::Core::success();
        }
        previewAssetBindingsRefreshPending_ = false;
        if (previewAssetBindingsFailureFeedbackPending_) {
            previewAssetBindingsFailureFeedbackPending_ = false;
            if (!sourceImportLastFailed_) sourceImportFailureMessageUtf8_.clear();
            sourceImportUiRefreshPending_ = true;
            authoringFeedback_ =
                "Catalog, Project Browser, documents, and runtime preview bindings refreshed";
            if (fileDropFeedbackState_ == FileDropFeedbackState::Failed &&
                !sourceImportLastFailed_) {
                setFileDropFeedback(
                    FileDropFeedbackState::Committed,
                    "Catalog committed; runtime preview bindings refreshed");
            }
        }
    }
    advancePreviewThumbnails();
    if (options_.autoDemo &&
        sourceImportState() ==
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle) {
        if (automaticDemoStartFrame_ == 0U) {
            automaticDemoStartFrame_ = counters_.frameUpdates;
        }
        const u64 first =
            options_.targetFrameCount > AutomaticAuthoringMinimumFrameCount
                ? options_.targetFrameCount -
                      AutomaticAuthoringMinimumFrameCount
                : u64{1};
        if (!queuedFirstSelection_ && counters_.frameUpdates >= first) {
            std::optional<u32> stableId;
            if (workspaceMode_ == WorkspaceMode::World2D && previewWorld_.has_value()) {
                // Isometric extract rejects a rotated Camera2D. Auto-demo therefore
                // gizmos a Sprite2D leaf instead of the scene root that parents the
                // authored camera.
                for (const EditorHierarchyRow& row : hierarchyRows_) {
                    if (row.kindName != "Sprite2D" || !row.visibleIndex) {
                        continue;
                    }
                    const Tina::Scene::EntityId entity = findPreviewEntity(row.stableId);
                    if (entity.hasValue() &&
                        previewWorld_->worldTransform(entity) != nullptr) {
                        stableId = row.stableId;
                        break;
                    }
                }
            }
            if (!stableId.has_value()) {
                stableId = automaticHierarchyStableId(false);
            }
            if (stableId.has_value()) {
                pendingSelectionStableId_ = *stableId;
                counters_.automaticTransformStableId = *stableId;
                pendingViewportToolMode_ = ViewportToolMode::Translate;
                queuedFirstSelection_ = true;
            }
        }
        if (queuedFirstSelection_) {
            const auto queueAutoCommand = [&](EditorCommand command) noexcept {
                if (!queueEditorCommand(command)) {
                    return false;
                }
                pendingAutoTransformInput_ = command == EditorCommand::ApplyTransform;
                ++autoAuthoringStage_;
                return true;
            };
            switch (autoAuthoringStage_) {
            case 0:
                (void)queueAutoCommand(EditorCommand::MoveSelectedPositiveX);
                break;
            case 1:
                (void)queueAutoCommand(EditorCommand::ApplyTransform);
                break;
            case 2:
                if (queueAutomaticViewportNavigation()) {
                    ++autoAuthoringStage_;
                }
                break;
            case 3:
                if (prepareAutomaticViewportGizmo(
                        Tina::Editor::EditorTransformGizmoMode::Translate)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 4: {
                const auto point = automaticViewportGizmoPoint(0.5F);
                if (point.has_value() && updateViewportGizmo(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 5: {
                const auto point = automaticViewportGizmoPoint(1.0F);
                if (point.has_value() && requestViewportGizmoCommit(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 6:
                if (prepareAutomaticViewportMarquee(
                        Tina::Editor::EditorMarqueeSelectionMode::Replace)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 7:
                if (prepareAutomaticViewportMarquee(
                        Tina::Editor::EditorMarqueeSelectionMode::Add)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 8:
                if (prepareAutomaticViewportGizmo(
                        Tina::Editor::EditorTransformGizmoMode::Rotate)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 9: {
                const auto point = automaticViewportGizmoPoint(0.5F);
                if (point.has_value() && updateViewportGizmo(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 10: {
                const auto point = automaticViewportGizmoPoint(1.0F);
                if (point.has_value() && requestViewportGizmoCommit(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 11:
                if (prepareAutomaticViewportGizmo(
                        Tina::Editor::EditorTransformGizmoMode::Scale)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 12: {
                const auto point = automaticViewportGizmoPoint(0.5F);
                if (point.has_value() && updateViewportGizmo(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 13: {
                const auto point = automaticViewportGizmoPoint(1.0F);
                if (point.has_value() && requestViewportGizmoCommit(
                                             Tina::Platform::PrimaryPointerId,
                                             *point)) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 14:
                if (prepareAutomaticViewportMarquee(
                        Tina::Editor::EditorMarqueeSelectionMode::Toggle)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 15:
                (void)queueAutoCommand(EditorCommand::Undo);
                break;
            case 16:
                (void)queueAutoCommand(EditorCommand::Redo);
                break;
            case 17:
                // SceneAdd only opens the picker, so this stage drives the
                // confirm too and advances once the entity actually exists.
                if (pendingSceneAddRequest_.has_value()) {
                    (void)queueEditorCommand(EditorCommand::SceneAddConfirm);
                } else if (counters_.automaticAddedStableId != 0U) {
                    ++autoAuthoringStage_;
                } else {
                    (void)queueEditorCommand(EditorCommand::SceneAdd);
                }
                break;
            case 18:
                if (counters_.automaticAddedStableId != 0U &&
                    stableEntityIdForHierarchyItem(selectionKey_) ==
                        counters_.automaticAddedStableId) {
                    (void)queueAutoCommand(EditorCommand::SceneDuplicate);
                }
                break;
            case 19:
                if (counters_.automaticDuplicatedStableId != 0U &&
                    stableEntityIdForHierarchyItem(selectionKey_) ==
                        counters_.automaticDuplicatedStableId) {
                    (void)queueAutoCommand(EditorCommand::SceneReparentRoot);
                }
                break;
            case 20:
                if (counters_.automaticAddedStableId != 0U &&
                    counters_.automaticDuplicatedStableId != 0U &&
                    stableEntityIdForHierarchyItem(selectionKey_) ==
                        counters_.automaticDuplicatedStableId) {
                    if (queueAutoCommand(EditorCommand::SceneReparent)) {
                        pendingAutoParentStableId_ =
                            counters_.automaticAddedStableId;
                    }
                }
                break;
            case 21: {
                const EditorHierarchyRow* duplicated =
                    hierarchyRow(counters_.automaticDuplicatedStableId);
                if (duplicated != nullptr &&
                    duplicated->parentStableId ==
                        counters_.automaticAddedStableId &&
                    stableEntityIdForHierarchyItem(selectionKey_) ==
                        counters_.automaticDuplicatedStableId) {
                    (void)queueAutoCommand(EditorCommand::SceneDelete);
                }
                break;
            }
            case 22:
                if (pendingSceneDeleteConfirmation_.has_value() &&
                    pendingSceneDeleteConfirmation_->stableId ==
                        counters_.automaticDuplicatedStableId) {
                    (void)queueEditorCommand(EditorCommand::SceneDeleteConfirm);
                } else if (stableEntityIdForHierarchyItem(selectionKey_) ==
                           counters_.automaticAddedStableId) {
                    (void)queueAutoCommand(EditorCommand::SceneDelete);
                }
                break;
            case 23:
                if (pendingSceneDeleteConfirmation_.has_value() &&
                    pendingSceneDeleteConfirmation_->stableId ==
                        counters_.automaticAddedStableId) {
                    (void)queueEditorCommand(EditorCommand::SceneDeleteConfirm);
                } else {
                    (void)queueAutoCommand(EditorCommand::PlayStartOrResume);
                }
                break;
            case 24:
                if (playSession_.has_value() &&
                    playSession_->snapshot().state ==
                        Tina::Editor::EditorPlayState::Playing) {
                    (void)queueAutoCommand(EditorCommand::PlayPause);
                }
                break;
            case 25:
                if (playSession_.has_value() &&
                    playSession_->snapshot().state ==
                        Tina::Editor::EditorPlayState::Paused) {
                    automaticPlayStepBaseline_ =
                        playSession_->snapshot().simulationTickCount;
                    (void)queueAutoCommand(EditorCommand::PlayStep);
                }
                break;
            case 26:
                if (playSession_.has_value() &&
                    playSession_->snapshot().state ==
                        Tina::Editor::EditorPlayState::Paused &&
                    !playSession_->snapshot().stepPending &&
                    playSession_->snapshot().simulationTickCount >
                        automaticPlayStepBaseline_) {
                    (void)queueAutoCommand(EditorCommand::PlayStartOrResume);
                }
                break;
            case 27:
                if (playSession_.has_value() &&
                    playSession_->snapshot().state ==
                        Tina::Editor::EditorPlayState::Playing) {
                    (void)queueAutoCommand(EditorCommand::PlayStop);
                }
                break;
            case 28:
                if (playSession_.has_value() &&
                    playSession_->snapshot().state ==
                        Tina::Editor::EditorPlayState::Editing &&
                    counters_.playStops != 0U) {
                    ++autoAuthoringStage_;
                }
                break;
            case 29:
                if (options_.initialWorkspace != WorkspaceMode::World2D) {
                    ++autoAuthoringStage_;
                } else if (tileMapEditingContext()) {
                    (void)queueAutoCommand(EditorCommand::GenerateTileMapGameplay);
                } else if (!pendingDocumentTabActivation_.has_value()) {
                    // Gameplay generation belongs to the TileMap tab. Queue the
                    // tab activation and retry this stage after the retained UI
                    // publishes it; the initial 2D tab is World2D.
                    pendingDocumentTabActivation_ = 2U;
                }
                break;
            case 30:
                if (options_.initialWorkspace == WorkspaceMode::World2D &&
                    tileMapEditingContext()) {
                    // Stay on the Save stage until the World2D session owns the tab.
                    // queueAutoCommand would advance past Save on the switch itself.
                    (void)queueEditorCommand(EditorCommand::SwitchToWorld2D);
                } else if (!activeWorkspaceSession().hasDocumentPath()) {
                    ++autoAuthoringStage_;
                } else {
                    (void)queueAutoCommand(EditorCommand::Save);
                }
                break;
            case 31:
                (void)queueAutoCommand(options_.initialWorkspace == WorkspaceMode::World2D
                                           ? EditorCommand::SwitchToWorld3D
                                           : EditorCommand::SwitchToWorld2D);
                break;
            case 32: {
                const WorkspaceMode otherWorkspace =
                    options_.initialWorkspace == WorkspaceMode::World2D
                        ? WorkspaceMode::World3D
                        : WorkspaceMode::World2D;
                if (workspaceMode_ == otherWorkspace &&
                    !pendingEditorCommand_.has_value() &&
                    queueAutomaticViewportNavigation()) {
                    ++autoAuthoringStage_;
                }
                break;
            }
            case 33:
                if (workspaceMode_ == WorkspaceMode::World2D) {
                    ++autoAuthoringStage_;
                } else {
                    (void)queueAutoCommand(EditorCommand::SwitchToWorld2D);
                }
                break;
            case 34:
                if (workspaceMode_ == WorkspaceMode::World2D && tileMapEditingContext()) {
                    (void)queueAutoCommand(EditorCommand::BakeNavigation2D);
                } else if (workspaceMode_ == WorkspaceMode::World2D &&
                           !pendingDocumentTabActivation_.has_value()) {
                    pendingDocumentTabActivation_ = 2U;
                } else {
                    (void)queueAutoCommand(EditorCommand::SwitchToWorld2D);
                }
                break;
            case 35:
                if (workspaceMode_ == WorkspaceMode::World2D && tileMapEditingContext() &&
                    !pendingDocumentTabActivation_.has_value()) {
                    pendingDocumentTabActivation_ = 3U;
                } else {
                    (void)queueAutoCommand(EditorCommand::AnimationNextFrame);
                }
                break;
            case 36:
                (void)queueAutoCommand(EditorCommand::AnimationAddEvent);
                break;
            case 37:
                (void)queueAutoCommand(EditorCommand::AnimationRemoveEvent);
                break;
            case 38:
                (void)queueAutoCommand(EditorCommand::Undo);
                break;
            case 39:
                (void)queueAutoCommand(EditorCommand::Redo);
                break;
            case 40:
                (void)queueAutoCommand(EditorCommand::AnimationAddEvent);
                break;
            case 41:
                (void)queueAutoCommand(EditorCommand::AnimationCycleMode);
                break;
            case 42:
                (void)queueAutoCommand(EditorCommand::Undo);
                break;
            case 43:
                (void)queueAutoCommand(EditorCommand::Redo);
                break;
            case 44:
                (void)queueAutoCommand(EditorCommand::AnimationCookPreview);
                break;
            case 45:
                if (options_.initialWorkspace == WorkspaceMode::World2D) {
                    ++autoAuthoringStage_;
                } else {
                    (void)queueAutoCommand(EditorCommand::SwitchToWorld3D);
                }
                break;
            case 46:
                (void)queueAutoCommand(EditorCommand::OpenSelectedProjectAsset);
                break;
            case 47:
                if (counters_.tabOwnedDocumentLoads != 0U) {
                    const auto* activeTab = documentTabs_.activeTab();
                    if (activeTab == nullptr) {
                        break;
                    }
                    switch (activeTab->key.kind) {
                    case Tina::Editor::EditorDocumentKind::World3D:
                        pendingDocumentTabActivation_ = 1U;
                        break;
                    case Tina::Editor::EditorDocumentKind::TileMap2D:
                        pendingDocumentTabActivation_ = 2U;
                        break;
                    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
                        pendingDocumentTabActivation_ = 3U;
                        break;
                    case Tina::Editor::EditorDocumentKind::World2D:
                    case Tina::Editor::EditorDocumentKind::AssetInspector:
                    default:
                        break;
                    }
                }
                ++autoAuthoringStage_;
                break;
            case 48:
                (void)queueAutoCommand(EditorCommand::SwitchToWorld2D);
                break;
            case 49:
                if (workspaceMode_ == WorkspaceMode::World2D &&
                    !pendingEditorCommand_.has_value()) {
                    pendingSelectionStableId_ = 6U;
                    ++autoAuthoringStage_;
                }
                break;
            case 50:
                if (!pendingSelectionStableId_.has_value() &&
                    stableEntityIdForHierarchyItem(selectionKey_) == 6U) {
                    ++autoAuthoringStage_;
                }
                break;
            case 51:
                if (stableEntityIdForHierarchyItem(selectionKey_) == 6U &&
                    !pointLightColorPickerVisible_) {
                    pendingPointLightColorPickerToggle_ = true;
                    ++autoAuthoringStage_;
                }
                break;
            case AutomaticColorPickerVisibleStage:
                if (pointLightColorPickerVisible_ &&
                    (options_.rgbaOutputUtf8.empty() ||
                     options_.rgbaStage != RgbaCaptureStage::ColorPicker ||
                     counters_.rgbaCaptureOk)) {
                    ++autoAuthoringStage_;
                }
                break;
            case 53:
                if (pointLightColorPickerVisible_) {
                    pendingPointLightColorPickerToggle_ = true;
                    ++autoAuthoringStage_;
                }
                break;
            case 54:
                (void)queueAutoCommand(options_.initialWorkspace == WorkspaceMode::World2D
                                           ? EditorCommand::SwitchToWorld2D
                                           : EditorCommand::SwitchToWorld3D);
                break;
            case 55:
                if (workspaceMode_ == options_.initialWorkspace &&
                    !pendingEditorCommand_.has_value()) {
                    const auto stableId = automaticHierarchyStableId(true);
                    if (stableId.has_value()) {
                        pendingSelectionStableId_ = *stableId;
                        counters_.automaticFinalSelectionStableId = *stableId;
                        ++autoAuthoringStage_;
                    }
                }
                break;
            case AutomaticFinalSelectionCommitStage:
                // The setter publishes through a retained-UI commit. Do not
                // report the demo as settled until the next UI update has
                // observed that committed selection.
                if (!pendingSelectionStableId_.has_value() &&
                    counters_.automaticFinalSelectionStableId != 0U &&
                    stableEntityIdForHierarchyItem(selectionKey_) ==
                        counters_.automaticFinalSelectionStableId) {
                    ++autoAuthoringStage_;
                }
                break;
            default:
                break;
            }
        }
    }
    tickDocumentAutosave();
    if (auto status = tickFx2DPreview(context.frameTiming().updateDelta); !status) {
        return status;
    }
    if (workspaceMode_ == WorkspaceMode::World2D && animationPreview_.playing() &&
        animationPreview_.hasAnimator()) {
        auto update = animationPreview_.animator().update(context.frameTiming().updateDelta);
        if (!update) {
            return Tina::Core::failure(std::move(update.error()));
        }
        if (update->currentFrameChanged) {
            if (auto status = applyAnimationPreviewFrame(
                    static_cast<u32>(update->currentFrameIndex)); !status) {
                return status;
            }
            pendingAnimationTimelineRefresh_ = true;
        }
        if (animationPreview_.animator().isCompleted()) {
            animationPreview_.setPlaying(false);
            pendingAnimationTimelineRefresh_ = true;
        }
    }
    const bool sourceImportSettled =
        !sourceImportStartPending_ &&
        sourceImportState() ==
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle;
    const bool automaticDemoSettled =
        !options_.autoDemo ||
        autoAuthoringStage_ >= AutomaticAuthoringStageCount;
    counters_.automaticAuthoringStage = autoAuthoringStage_;
    const bool automaticDemoDeadlineReached =
        options_.autoDemo && automaticDemoStartFrame_ != 0U &&
        counters_.frameUpdates >= automaticDemoStartFrame_ &&
        counters_.frameUpdates - automaticDemoStartFrame_ >=
            AutomaticAuthoringMinimumFrameCount - u64{1};
    // A permanent pointer write error must not keep a finite-frame run alive
    // forever. Shutdown makes one final attempt and reports any unsaved stage.
    const bool publishStalled = sourceImportPublishPending_ && sourceImportLastFailed_ &&
                                !sourceImportPublication_.valid() && counters_.sourceImportPublishFailures >= 2U;
    if (options_.targetFrameCount != 0 &&
        counters_.frameUpdates >= options_.targetFrameCount &&
        (publishStalled || (sourceImportSettled && (automaticDemoSettled || automaticDemoDeadlineReached)))) {
        context.requestExitAfterFrame();
    }
    if (workspaceMode_ == WorkspaceMode::World2D && viewportNormalized_ && previewWorld_ &&
        !catalogPreviewBlocked()) {
        if (auto status = prepareWorld2DViewport(); !status) { return status; }
    }
    if (options_.frameDelayMilliseconds != 0) {
        auto timer = measureFrameWork(options_.profileUi, work.delaySeconds);
        std::this_thread::sleep_for(std::chrono::milliseconds{options_.frameDelayMilliseconds});
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::prepareWorld2DViewport() -> Tina::Core::Status {
    if (!previewCamera2D_.hasValue()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport is missing the independent Camera2D");
    }
    const Tina::Scene::Camera2D* authoredCamera =
        previewWorld_->camera2D(previewCamera2D_);
    if (authoredCamera == nullptr) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport is missing the Camera2D component");
    }
    Tina::Scene::Camera2D camera = *authoredCamera;
    if (auto* isometric = std::get_if<Tina::Render::IsometricProjection2D>(&camera.projection)) {
        isometric->viewHeightMeters = viewportWorldHeight();
    } else {
        camera.projection = Tina::Render::FixedWorldHeight2D{.heightMeters = viewportWorldHeight()};
    }
    camera.normalizedViewport = *viewportNormalized_;
    camera.pixelSnap = Tina::Render::RenderPixelSnapPolicy::Disabled;
    if (auto status = previewWorld_->setCamera2D(previewCamera2D_, camera); !status) {
        return status;
    }
    for (const Tina::Scene::EntityId entity : previewWorld_->liveEntities()) {
        if (entity == previewCamera2D_) {
            continue;
        }
        const Tina::Scene::Camera2D* extra = previewWorld_->camera2D(entity);
        if (extra == nullptr || !extra->active) {
            continue;
        }
        Tina::Scene::Camera2D disabled = *extra;
        disabled.active = false;
        if (auto status = previewWorld_->setCamera2D(entity, disabled); !status) {
            return status;
        }
    }
    if (previewWorld_->parent(previewCamera2D_).hasValue()) {
        if (auto status = previewWorld_->setParent(
                previewCamera2D_, std::nullopt, Tina::Scene::ReparentMode::KeepWorld);
            !status) {
            return status;
        }
    }
    if (const Tina::Scene::LocalTransform* local =
            previewWorld_->localTransform(previewCamera2D_)) {
        Tina::Scene::LocalTransform next = *local;
        next.rotation = {};
        if (auto status = previewWorld_->setLocalTransform(previewCamera2D_, next);
            !status) {
            return status;
        }
    }
    if (!playWorld2D_ || playWorld2D_->runtime.stats().tileMapCount == 0 ||
        surfacePixelWidth_ == 0 || surfacePixelHeight_ == 0) {
        return Tina::Core::success();
    }
    if (auto status = previewWorld_->updateWorldTransforms(); !status) { return status; }
    auto input = Tina::Scene::resolveWorldCamera2DInput(*previewWorld_, previewCamera2D_,
        {.pixelWidth = surfacePixelWidth_, .pixelHeight = surfacePixelHeight_});
    if (!input) { return Tina::Core::failure(std::move(input.error())); }
    auto& owner = *playWorld2D_;
    auto& assets = owner.emptyAssets ? *owner.emptyAssets : *assetResources_.system;
    if (auto status = owner.runtime.updateDemand(Tina::Render::RenderCamera2D::fromInput(*input)); !status) {
        return status;
    }
    if (auto pumped = assets.pump(); !pumped) { return Tina::Core::failure(std::move(pumped.error())); }
    return owner.runtime.commitReady();
}

auto EditorWorkspaceState::catalogPreviewBlocked() const noexcept -> bool
{
    if ((pendingProjectSwitch_ && !temporaryProjectCopy_.valid()) ||
        previewAssetBindingsRefreshPending_ || catalogRefreshPublished_) return true;
    if (sourceImportPublishPending_ || sourceImportState() !=
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Ready) return false;
    // CleanReuse only checks files and adopts source mappings. Keep rendering
    // while those checks span frames since the live Catalog stays in place.
    const auto* ready = sourceImportService_.readyStage();
    return !ready || ready->stageCreated;
}

auto EditorWorkspaceState::extractRenderScene(Tina::RenderSceneExtractionContext& context) const -> Tina::Core::Status{
    auto timer = measureFrameWork(options_.profileUi, counters_.frameWork.extractSceneSeconds);
    ++counters_.renderExtractions;
    counters_.gpuViewportSprites = 0;
    counters_.gpuViewportMeshes = 0;
    if (catalogPreviewBlocked()) {
        return Tina::Core::success();
    }
    if (!viewportNormalized_) {
        ++counters_.gpuViewportLayoutSkips;
        return Tina::Core::success();
    }
    if (surfacePixelWidth_ == 0 || surfacePixelHeight_ == 0) {
        return Tina::Core::success();
    }
    if (!previewWorld_.has_value()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport has no canonical preview World");
    }
    if (workspaceMode_ == WorkspaceMode::World3D) {
        if (auto status = context.setPrimaryPostProcess({.enabled = true, .bloom = {.enabled = true}});
            !status) { return status; }
        return extractWorld3DViewport(context);
    }

    if (auto status = Tina::Scene::extractRenderSceneFromWorld(
            *previewWorld_, context.renderSceneWriter(), context.frameResourceSink(),
            Tina::Scene::ExtractRenderSceneParams{
                .surfaceViewport = {
                    .pixelWidth = surfacePixelWidth_,
                    .pixelHeight = surfacePixelHeight_,
                },
                .spriteBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewSprite,
                },
                .normalTextureBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewTexture,
                },
                // Sprite2D reaches a custom fragment stage only through the authored
                // component handle; there is no cooked-sprite default to fall back to.
                .shaderBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewShader,
                },
                .shaderUniformBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewShaderUniforms,
                },
            });
        !status) {
        return status;
    }
    u64 emittedTileSprites = 0;
    u64 emittedParticles = 0;
    if (playWorld2D_) {
        auto& runtime = playWorld2D_->runtime;
        const auto tilesBefore = runtime.stats().tileSpritesEmitted;
        const auto particlesBefore = runtime.stats().particleSpritesEmitted;
        const Tina::Asset::AssetFrameResourceResolver resolver{
            .userData = const_cast<EditorWorkspaceState*>(this),
            .resolve = [](void* data, Tina::Asset::AssetHandle asset, Tina::Render::FrameResourceSink& sink) noexcept {
                const auto& self = *static_cast<EditorWorkspaceState*>(data);
                return self.spriteBindings_ && self.spriteBindings_->resolveTileset(asset) != 0U
                    ? resolvePreviewTileset(data, asset, sink) : resolvePreviewSprite(data, asset, sink);
            },
        };
        if (auto status = runtime.extract(*previewWorld_, context.renderSceneWriter(),
                                          context.frameResourceSink(), resolver); !status) return status;
        emittedTileSprites = runtime.stats().tileSpritesEmitted - tilesBefore;
        emittedParticles = runtime.stats().particleSpritesEmitted - particlesBefore;
    } else if (previewTileMap_.has_value() && !previewTileMapLayerIds_.empty() &&
        previewTilesetAsset_) {
        auto resolvedCamera = context.renderSceneWriter().camera2D();
        if (!resolvedCamera) {
            return Tina::Core::failure(std::move(resolvedCamera.error()));
        }
        constexpr u64 TileEntityKeyBase = 100'000U;
        constexpr u64 TileLayerEntityKeyStride =
            static_cast<u64>(Tina::AssetFormat::TileMapWire::MaxDimension) *
                Tina::AssetFormat::TileMapWire::MaxDimension +
            1U;
        for (Tina::Core::usize layerIndex = 0;
             layerIndex < previewTileMapLayerIds_.size(); ++layerIndex) {
            auto emitted = Tina::Asset::emitVisibleTileMapSprites(
                *previewTileMap_, previewTileMapLayerIds_[layerIndex], *resolvedCamera,
                Tina::Asset::TileChunkSpriteEmitParams{
                    .tileset = previewTilesetAsset_,
                    .bindingResolver = {
                        .userData = const_cast<EditorWorkspaceState*>(this),
                        .resolve = &EditorWorkspaceState::resolvePreviewTileset,
                    },
                    .stableEntityKeyBase =
                        TileEntityKeyBase + layerIndex * TileLayerEntityKeyStride,
                    .sortingLayer = static_cast<Tina::Core::i16>(
                        static_cast<Tina::Core::i32>(layerIndex) -
                        static_cast<Tina::Core::i32>(previewTileMapLayerIds_.size())),
                },
                context.frameResourceSink(), previewTileScratch_);
            if (!emitted) {
                return Tina::Core::failure(std::move(emitted.error()));
            }
            for (const auto& sprite : previewTileScratch_.sprites) {
                if (auto status = context.renderSceneWriter().addSprite2D(sprite); !status) {
                    return status;
                }
            }
            emittedTileSprites += *emitted;
        }
    }
    counters_.tileMapEmittedSprites = emittedTileSprites;
    counters_.gpuViewportSprites = previewResolvedSpriteCount_ + emittedTileSprites + emittedParticles;
    counters_.gpuViewportDocumentRevision = previewRevision_;
    if (auto status = extractFx2DPreview(context); !status) {
        return status;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::updateUI(Tina::UIUpdateContext& context) -> Tina::Core::Status{
    TINA_TRACE_ZONE("Editor.UI.Update");
    auto timer = measureFrameWork(options_.profileUi, counters_.frameWork.updateUiSeconds,
                                  &counters_.updateUiTiming);
    if (!context.hasPrimaryWindowUI() || !uiRoot_) {
        return Tina::Core::success();
    }
    auto tree = context.primaryWindowUITreeUpdater(uiRoot_);
    if (!tree) {
        return Tina::Core::failure(std::move(tree.error()));
    }
    if (auto status = syncTilePalette(*tree); !status) {
        return status;
    }
    projectAssetListRect_ = {};
    if (projectAssetListLayout_.visibility == UI::UIVisibility::Visible) {
        if (auto rect = tree->committedLayoutRect(projectAssetList_); rect) projectAssetListRect_ = *rect;
    }
    // Scroll only after the new row stride AND column count have committed.
    // Leave a fresh pointer selection or an explicit catalog reveal in charge.
    if (std::exchange(projectAssetViewRevealPending_, false) && projectAssetListRect_.height > 0.0F &&
        !projectAssetSelectionSyncPending_ && !projectBrowserUiRefreshPending_ && projectAssetPointerCount_ == 0U) {
        auto selection = tree->virtualGridViewSelection(projectAssetList_);
        if (!selection) return Core::failure(std::move(selection.error()));
        if (const auto index = projectAssets_.selectedVisibleIndex(); index && selection->hasValue() &&
            selection->logicalIndex == *index && selection->key == projectAssets_.visibleItemStableKey(*index)) {
            if (auto status = tree->scrollVirtualGridViewToIndex(projectAssetList_, *index); !status) return status;
        }
    }
    if (projectAssetEmptyStateLayout_.visibility == UI::UIVisibility::Visible) {
        const auto emptyRect = tree->committedLayoutRect(projectAssetEmptyState_);
        projectAssetDropTargetRect_ = emptyRect ? *emptyRect : UI::UILogicalRect{};
    } else {
        projectAssetDropTargetRect_ = projectAssetListRect_;
    }
    inspectorSpriteResourceRect_ = {};
    if (nodePropertySections_[0].resourceSlot.hasValue()) {
        if (auto rect = tree->committedLayoutRect(
                nodePropertySections_[0].resourceSlot); rect) {
            inspectorSpriteResourceRect_ = *rect;
        }
    }
    const u32 inspectorStableId = stableEntityIdForHierarchyItem(selectionKey_);
    const EditorHierarchyRow* inspectorRow = hierarchyRow(inspectorStableId);
    const bool spriteInspectorSelection = inspectorRow != nullptr &&
        (inspectorRow->kindName == "Sprite2D" ||
         inspectorRow->kindName == "AnimatedSprite2D");
    if (assetInspectorActive_ || !sceneDocumentActive() ||
        !spriteInspectorSelection) {
        inspectorSpriteResourceRect_ = {};
        projectAssetDragOverSpriteResource_ = false;
    }
    if (auto rect = tree->committedLayoutRect(viewportPreviewLayer_); rect) {
        viewportLogicalRect_ = *rect;
    }
    if (auto status = processProjectAssetPointerInput(*tree); !status) return status;
    if (nodePropertySections_[0].resourceSlot.hasValue()) {
        auto theme = tree->productTheme();
        if (!theme) {
            return Tina::Core::failure(std::move(theme.error()));
        }
        if (auto status = tree->setBoxPaint(
                nodePropertySections_[0].resourceSlot,
                UI::makeSolidBox(projectAssetDragOverSpriteResource_
                                     ? theme->colors.primaryContainer
                                     : theme->colors.surfaceContainerLow));
            !status) {
            return status;
        }
    }
    if (viewportAssetDropIndicator_.hasValue()) {
        UI::UILayoutStyle dropStyle = fixedSize(
            (std::max)(1.0F, viewportLogicalRect_.width),
            (std::max)(1.0F, viewportLogicalRect_.height));
        dropStyle.placement = UI::UILayoutPlacement::Overlay;
        dropStyle.overlay.horizontal = UI::UIAxisAlignment::Start;
        dropStyle.overlay.vertical = UI::UIAxisAlignment::Start;
        dropStyle.overlay.offset.x = UI::UILayoutLength::Px(0.0F);
        dropStyle.overlay.offset.y = UI::UILayoutLength::Px(0.0F);
        dropStyle.visibility = projectAssetDragOverViewport_
            ? UI::UIVisibility::Visible
            : UI::UIVisibility::Collapsed;
        if (auto status = tree->setLayoutStyle(
                viewportAssetDropIndicator_, dropStyle); !status) {
            return status;
        }
    }
    if (auto status = processPendingMenuToggle(*tree); !status) {
        return status;
    }
    if (auto status = captureRequestedRgbaFrame(*tree); !status) {
        return status;
    }
    if (auto status = processPendingSearchClear(*tree); !status) {
        return status;
    }
    if (std::exchange(pendingProjectAssetFilterReset_, false)) {
        if (auto status = tree->setText(projectAssetSearchInput_, {}); !status) {
            return status;
        }
        if (auto status = projectAssets_.setFilterAndSearchQuery(
                Tina::Editor::ProjectAssetTypeFilter::All, {}); !status) {
            return status;
        }
        if (auto status = tree->setDropdownOpen(projectAssetTypeDropdown_, false); !status) {
            return status;
        }
        if (auto status = refreshProjectAssetCollection(*tree, "Project Asset filters reset"); !status) {
            return status;
        }
        if (auto status = tree->requestFocus(projectAssetSearchInput_); !status) {
            return status;
        }
    }
    if (auto status = updateHierarchySearch(*tree); !status) {
        return status;
    }
    if (auto status = updateProjectAssetSearch(*tree); !status) {
        return status;
    }
    if (pendingProjectAssetViewMode_.has_value()) {
        const ProjectAssetViewMode mode = *pendingProjectAssetViewMode_;
        pendingProjectAssetViewMode_.reset();
        if (auto status = applyProjectAssetViewMode(*tree, mode); !status) {
            return status;
        }
    }
    if (auto status = updateSceneAddSearch(*tree); !status) {
        return status;
    }
    if (auto status = updateCommandPaletteUi(*tree); !status) {
        return status;
    }
    if (auto status = updateSpriteAssetPickerSearch(*tree); !status) {
        return status;
    }
    if (auto status = processPendingFileDrops(*tree); !status) {
        return status;
    }
    if (auto status = processPendingProjectAssetDrop(*tree); !status) {
        return status;
    }
    if (!projectBrowserUiRefreshPending_) {
        if (auto status = synchronizePendingProjectAssetSelection(*tree); !status) {
            return status;
        }
    }
    if (auto status = processPendingHierarchyRename(*tree, context); !status) {
        return status;
    }
    if (auto status = processPendingHierarchyDrop(*tree); !status) {
        return status;
    }
    if (pendingDirtyCloseDialogFocus_) {
        const WorkspaceSessionState* session =
            pendingDirtyCloseKey_.has_value()
                ? findDocumentSession(*pendingDirtyCloseKey_)
                : nullptr;
        if (auto status = tree->requestFocus(
                prefab2DEditingContext() || (session != nullptr && session->hasDocumentPath())
                    ? dirtyCloseDialog_.actions[DirtyCloseSaveActionIndex]
                    : dirtyClosePathInput_);
            !status) {
            return status;
        }
        pendingDirtyCloseDialogFocus_ = false;
    } else if (pendingAutosaveRestoreDialogFocus_) {
        if (auto status = tree->requestFocus(
                autosaveRestoreDialog_.actions[AutosaveRestoreActionIndex]);
            !status) {
            return status;
        }
        pendingAutosaveRestoreDialogFocus_ = false;
    } else if (pendingCommandPaletteFocus_) {
        if (auto status = tree->requestFocus(commandPaletteSearchInput_); !status) {
            return status;
        }
        pendingCommandPaletteFocus_ = false;
    } else if (pendingSceneAddDialogFocus_) {
        if (auto status = tree->requestFocus(searchFields_[SceneAddSearchField].textEdit); !status) {
            return status;
        }
        pendingSceneAddDialogFocus_ = false;
    } else if (spriteAssetPickerFocusPending_) {
        if (auto status = tree->requestFocus(searchFields_[SpriteAssetPickerSearchField].textEdit);
            !status) {
            return status;
        }
        spriteAssetPickerFocusPending_ = false;
    } else if (tileSolids_) {
        if (auto status = updateTileSolids(*tree); !status) return status;
    } else if (pendingSceneDeleteDialogFocus_) {
        if (auto status = tree->requestFocus(
                sceneDeleteDialog_.actions[SceneDeleteConfirmActionIndex]);
            !status) {
            return status;
        }
        pendingSceneDeleteDialogFocus_ = false;
    } else if (pendingProjectAssetRemoveDialogFocus_) {
        const auto action = pendingProjectAssetRemoveConfirmation_ && pendingProjectAssetRemoveConfirmation_->tilesetCatalog
            ? ProjectAssetDialogCancelActionIndex : ProjectAssetDialogConfirmActionIndex;
        if (auto status = tree->requestFocus(projectAssetRemoveDialog_.actions[action]);
            !status) {
            return status;
        }
        pendingProjectAssetRemoveDialogFocus_ = false;
    } else if (projectAssetNameEdit_) {
        if (auto status = updateProjectAssetNameDialog(*tree, context); !status) return status;
    } else if (pendingPreferencesFocus_.hasValue()) {
        if (auto status = tree->requestFocus(pendingPreferencesFocus_); !status) {
            return status;
        }
        pendingPreferencesFocus_ = {};
    } else if (pendingAboutDialogFocus_) {
        if (auto status = tree->requestFocus(
                aboutDialog_.actions[AboutCloseActionIndex]);
            !status) {
            return status;
        }
        pendingAboutDialogFocus_ = false;
    }
    if (auto status = processPendingInspectorSectionUpdates(*tree); !status) {
        return status;
    }
    if (auto status = processPendingPointLightColorUpdates(*tree); !status) {
        return status;
    }
    if (playSessionActive() &&
        observedPlaySessionRevision_ != playSession_->snapshot().revision) {
        observedPlaySessionRevision_ = playSession_->snapshot().revision;
        if (auto status = publishRuntimePreviewStatus(*tree); !status) {
            return status;
        }
    }
    if (auto status = updateGpuViewport(*tree); !status) {
        return status;
    }
    if (auto status = processViewportNavigation(); !status) {
        return status;
    }
    const bool gridWasVisible = viewportGridVisibleNodeCount_ != 0U;
    if (auto status = updateViewportGrid(*tree); !status) {
        return status;
    }
    if (std::exchange(viewportViewModeRefreshPending_, false) ||
        gridWasVisible != (viewportGridVisibleNodeCount_ != 0U)) {
        if (auto status = refreshViewportViewModeUi(*tree); !status) {
            return status;
        }
    }
    if (auto status = updateViewportOrientationCompass(*tree); !status) {
        return status;
    }
    if (auto status = updateViewportTransformGizmo(*tree); !status) {
        return status;
    }
    if (auto status = updateViewportMarqueeVisual(*tree); !status) {
        return status;
    }
    if (auto status = updateViewportCollisionShapeVisuals(*tree); !status) {
        return status;
    }
    if (auto status = updateViewportPreselectionVisual(*tree); !status) {
        return status;
    }
    if (pendingAnimationTimelineRefresh_) {
        pendingAnimationTimelineRefresh_ = false;
        if (auto status = refreshAnimationTimelineUi(*tree); !status) {
            return status;
        }
    }
    if (sourceImportUiRefreshPending_) {
        if (auto status = tree->invalidateDataGridItems(sourceImportGrid_); !status) {
            return status;
        }
        // Progress and error messages only invalidate cell contents. Replaying
        // a selection here would overwrite keyboard input routed this frame.
        if (sourceImportSelectionSyncPending_) {
            const auto& cell = sourceImportSelection_;
            auto status = cell.hasValue()
                ? tree->setDataGridSelectedCell(sourceImportGrid_, cell.logicalRow, cell.logicalColumn)
                : tree->clearDataGridSelection(sourceImportGrid_);
            if (!status) return status;
            sourceImportSelectionSyncPending_ = false;
        }
        // Worker progress also changes status badges without a Catalog change.
        sourceImportUiRefreshPending_ = false;
        projectAssetUiDirty_ = true;
        projectAssetItemsDirty_ = true;
    }
    if (projectBrowserUiRefreshPending_) {
        projectBrowserUiRefreshPending_ = false;
        projectAssetItemsDirty_ = true;
        resetProjectAssetInteraction();
        if (auto status = tree->clearVirtualGridViewSelection(projectAssetList_); !status) {
            return status;
        }
        const auto selectedIndex = projectAssets_.selectedVisibleIndex();
        if (selectedIndex.has_value()) {
            projectAssetSelectionSyncPending_ = true;
        } else {
            projectAssetSelectionSyncPending_ = false;
            projectAssetRevealTarget_ = {};
            observedProjectAssetSelectionIndex_.reset();
            assetInspectorActive_ = false;
        }
        synchronizeViewportSelectionFromHierarchy();
        if (auto status = refreshAuthoringUi(*tree); !status) {
            return status;
        }
    }
    if (auto status = processPendingAnimationFrameSelection(*tree); !status) {
        return status;
    }
    if (auto status = processViewportMarquee(*tree); !status) {
        return status;
    }
    if (auto status = processPendingOutputLocate(*tree); !status) {
        return status;
    }
    if (auto status = processInspectorNavigation(*tree); !status) {
        return status;
    }
    if (pendingSelectionStableId_.has_value()) {
        const u32 stableId = *pendingSelectionStableId_;
        pendingSelectionStableId_.reset();
        const auto index = visibleHierarchyIndex(stableId);
        if (!index && pendingViewportContextMenuOpen_) {
            // Viewport picking can reach descendants hidden by a collapsed
            // branch or search. Resolve the same target as Inspector Locate.
            if (auto status = revealInspectorNode(*tree, stableId); !status) return status;
        } else if (!index) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::EntityNotFound,
                "Editor automatic hierarchy target is no longer visible");
        } else if (auto status = tree->setTreeViewSelectedIndex(hierarchyTree_, *index); !status) {
            return status;
        }
        // Right-clicking the selected row does not trigger the selection
        // observer below. Its menu must still reflect this particular target.
        if (!pendingViewportContextMenuOpen_ && stableId == hierarchyContextStableId_ &&
            stableId == stableEntityIdForHierarchyItem(selectionKey_)) {
            if (auto status = refreshHierarchyContextMenuUi(*tree); !status) return status;
        }
    }
    if (pendingViewportContextMenuOpen_) {
        pendingViewportContextMenuOpen_ = false;
        if (auto status = refreshViewportContextMenuUi(*tree); !status) {
            return status;
        }
        if (auto status = tree->setMenuOpen(viewportContextMenu_, true); !status) {
            return status;
        }
    }
    auto selection = tree->treeViewSelection(hierarchyTree_);
    if (!selection) {
        return Tina::Core::failure(std::move(selection.error()));
    }
    if (selection->key != selectionKey_) {
        selectionKey_ = selection->key;
        assetInspectorActive_ = false;
        if (!preserveViewportSelectionOnHierarchyPublish_) {
            synchronizeViewportSelectionFromHierarchy();
        }
        ++counters_.hierarchySelectionChanges;
        if (auto status = syncCameraPreviewToSelection(); !status) {
            return status;
        }
        if (auto status = refreshAuthoringUi(*tree); !status) {
            return status;
        }
    }
    preserveViewportSelectionOnHierarchyPublish_ = false;
    if (!projectAssetSelectionSyncPending_) {
        auto projectSelection = tree->virtualGridViewSelection(projectAssetList_);
        if (!projectSelection) {
            return Tina::Core::failure(std::move(projectSelection.error()));
        }
        if (projectSelection->hasValue() &&
            observedProjectAssetSelectionIndex_ != projectSelection->logicalIndex) {
            if (auto status = projectAssets_.selectVisibleIndex(
                    static_cast<Tina::Core::usize>(projectSelection->logicalIndex));
                !status) {
                return status;
            }
            observedProjectAssetSelectionIndex_ = projectSelection->logicalIndex;
            // Keep the map controls in place when choosing an atlas.
            const auto* chosen = projectAssets_.selectedItem();
            const bool atlas = tileMapEditingContext() && chosen &&
                (chosen->assetKind == AssetFormat::AssetKind::Texture2D || chosen->assetKind == AssetFormat::AssetKind::Tileset);
            assetInspectorActive_ = !preserveNodeInspectorOnProjectAssetSelection_ && !atlas;
            preserveNodeInspectorOnProjectAssetSelection_ = false;
            synchronizeViewportSelectionFromHierarchy();
            ++counters_.projectAssetSelectionChanges;
            if (auto status = refreshAuthoringUi(*tree); !status) {
                return status;
            }
        } else if (!projectSelection->hasValue() &&
                   observedProjectAssetSelectionIndex_.has_value()) {
            observedProjectAssetSelectionIndex_.reset();
            assetInspectorActive_ = false;
            synchronizeViewportSelectionFromHierarchy();
            if (auto status = refreshAuthoringUi(*tree); !status) {
                return status;
            }
        }
    }
    // A valid drag may preserve the node Inspector even when the dragged
    // asset was already the Project Assets selection, so the observer above
    // has no index transition through which to consume the one-shot intent.
    // Once selection synchronization has completed, never carry it into a
    // later, unrelated asset interaction.
    if (!projectAssetSelectionSyncPending_) {
        preserveNodeInspectorOnProjectAssetSelection_ = false;
    }
    auto sourceImportSelection = tree->dataGridSelection(sourceImportGrid_);
    if (!sourceImportSelection) {
        return Tina::Core::failure(std::move(sourceImportSelection.error()));
    }
    if (sourceImportSelection->rowKey != sourceImportSelection_.rowKey) {
        // The toolbar action saw the previously published row. A simultaneous
        // navigation must not silently retarget it to the new selection.
        if (commandPending(EditorCommand::RemoveSelectedSourceImport)) pendingEditorCommand_.reset();
        projectAssetUiDirty_ = true;
    }
    sourceImportSelection_ = *sourceImportSelection;
    if (pendingDocumentTabActivation_.has_value()) {
        const u32 index = *pendingDocumentTabActivation_;
        pendingDocumentTabActivation_.reset();
        if (index != documentTabs_.activeIndex() && pendingEditorCommand_ &&
            pendingEditorCommand_->command >= EditorCommand::PaintTile &&
            pendingEditorCommand_->command <= EditorCommand::GenerateTileMapGameplay) pendingEditorCommand_.reset();
        if (playSessionActive()) {
            authoringFeedback_ =
                "Stop the isolated play session before switching documents";
            if (auto status = refreshAuthoringUi(*tree); !status) {
                return status;
            }
    } else {
        if (auto status = activateDocumentTab(*tree, index); !status) {
            return status;
        }
    }
    }
    if (pendingViewportToolMode_.has_value()) {
        const ViewportToolMode requestedMode = *pendingViewportToolMode_;
        pendingViewportToolMode_.reset();
        if (requestedMode != viewportToolMode_ && viewportGizmo_.captured) {
            if (viewportTransformGizmo_.snapshot().dragging()) {
                (void)viewportTransformGizmo_.cancelDrag(
                    ViewportPrimaryPointerToken);
            }
            viewportGizmo_.cancelRequested = true;
            if (auto status = processViewportGizmo(*tree); !status) {
                return status;
            }
        }
        if (requestedMode != viewportToolMode_ && tileStroke_.captured) {
            // Changing tools mid-drag abandons the stroke. Without this the
            // gesture would stay captured under a tool that no longer paints,
            // and nothing would ever commit or release it.
            tileStroke_.cancelRequested = true;
            if (auto status = processViewportTileStroke(*tree); !status) {
                return status;
            }
        }
        if (viewportToolMode_ != requestedMode && tileMapEditingContext()) {
            tileRegion_.cancelSelection();
        }
        tileObjectPlacement_.reset();
        tileObjectProjection_.reset();
        viewportToolMode_ = requestedMode;
        if (requestedMode != ViewportToolMode::TilePaint &&
            requestedMode != ViewportToolMode::TileErase) {
            hoveredTileCell_.reset();
        }
        Tina::Editor::EditorTransformGizmoMode gizmoMode =
            Tina::Editor::EditorTransformGizmoMode::Translate;
        bool transformTool = true;
        if (viewportToolMode_ == ViewportToolMode::Rotate) {
            gizmoMode = Tina::Editor::EditorTransformGizmoMode::Rotate;
        } else if (viewportToolMode_ == ViewportToolMode::Scale) {
            gizmoMode = Tina::Editor::EditorTransformGizmoMode::Scale;
        } else if (viewportToolMode_ != ViewportToolMode::Translate) {
            transformTool = false;
        }
        if (transformTool && viewportTransformGizmo_.setMode(gizmoMode) !=
                                 Tina::Editor::EditorTransformGizmoOperation::Success) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidConfiguration,
                "editor could not change transform gizmo mode");
        }
        if (tileMapEditingContext()) {
            if (auto status = refreshAuthoringUi(*tree); !status) return status;
        } else if (auto status = refreshViewportToolUi(*tree); !status) {
            return status;
        }
    }
    if (pendingGizmoOrientationToggle_) {
        pendingGizmoOrientationToggle_ = false;
        if (viewportGizmo_.captured) {
            if (viewportTransformGizmo_.snapshot().dragging()) {
                (void)viewportTransformGizmo_.cancelDrag(
                    ViewportPrimaryPointerToken);
            }
            viewportGizmo_.cancelRequested = true;
            if (auto status = processViewportGizmo(*tree); !status) {
                return status;
            }
        }
        const auto orientation = viewportTransformGizmo_.snapshot().orientation ==
                                         Tina::Editor::EditorTransformGizmoOrientation::World
                                     ? Tina::Editor::EditorTransformGizmoOrientation::Local
                                     : Tina::Editor::EditorTransformGizmoOrientation::World;
        if (viewportTransformGizmo_.setOrientation(orientation) !=
            Tina::Editor::EditorTransformGizmoOperation::Success) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidConfiguration,
                "editor could not change transform gizmo orientation");
        }
        if (auto status = refreshViewportToolUi(*tree); !status) {
            return status;
        }
    }
    if (pendingGizmoSnapToggle_) {
        pendingGizmoSnapToggle_ = false;
        if (viewportGizmo_.captured) {
            if (viewportTransformGizmo_.snapshot().dragging()) {
                (void)viewportTransformGizmo_.cancelDrag(
                    ViewportPrimaryPointerToken);
            }
            viewportGizmo_.cancelRequested = true;
            if (auto status = processViewportGizmo(*tree); !status) {
                return status;
            }
        }
        auto snap = viewportTransformGizmo_.snap();
        snap.enabled = !snap.enabled;
        if (viewportTransformGizmo_.setSnap(snap) !=
            Tina::Editor::EditorTransformGizmoOperation::Success) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidConfiguration,
                "editor could not change transform gizmo snapping");
        }
        editorSettings_.snap.enabled = snap.enabled;
        if (auto status = refreshViewportSnapTooltip(*tree); !status) {
            return status;
        }
        if (auto status = refreshViewportToolUi(*tree); !status) {
            return status;
        }
    }
    if (pendingMarqueeSelectionMode_.has_value()) {
        marqueeSelectionMode_ = *pendingMarqueeSelectionMode_;
        pendingMarqueeSelectionMode_.reset();
        if (auto status = refreshViewportToolUi(*tree); !status) {
            return status;
        }
    }
    if (auto status = processViewportGizmo(*tree); !status) {
        return status;
    }
    if (tileMapEditingContext()) {
        if (auto status = processTileLayerInput(*tree, context); !status) return status;
    }
    if (auto status = processViewportTileStroke(*tree); !status) {
        return status;
    }
    // Resolve the document, hierarchy and viewport selection before checking
    // the draft's owner. A Save from the same click must see the submitted edit.
    if (!tileMapEditingContext()) {
        if (auto status = processInspectorFieldCommit(*tree, context); !status) return status;
    }
    if (saveActionsRefreshPending_) {
        if (auto status = refreshSaveActions(*tree); !status) return status;
    }
    if (pendingAutoTransformInput_ && commandPending(EditorCommand::ApplyTransform)) {
        pendingAutoTransformInput_ = false;
        const char* automaticScale =
            workspaceMode_ == WorkspaceMode::World3D ? "1.25" : "1.0";
        if (auto status = tree->setText(inspectorPositionX_, "2.5"); !status) {
            return status;
        }
        if (auto status = tree->setText(inspectorPositionY_, "-1.25"); !status) {
            return status;
        }
        if (auto status = tree->setText(inspectorRotationZ_, "30.0"); !status) {
            return status;
        }
        if (auto status = tree->setText(inspectorScaleX_, automaticScale); !status) {
            return status;
        }
        if (auto status = tree->setText(inspectorScaleY_, automaticScale); !status) {
            return status;
        }
        if (workspaceMode_ == WorkspaceMode::World3D) {
            if (auto status = tree->setText(inspectorPositionZ_, "1.5"); !status) {
                return status;
            }
            if (auto status = tree->setText(inspectorRotationX_, "15.0"); !status) {
                return status;
            }
            if (auto status = tree->setText(inspectorRotationY_, "25.0"); !status) {
                return status;
            }
            if (auto status = tree->setText(inspectorScaleZ_, automaticScale); !status) {
                return status;
            }
        }
    }
    if (pendingAutoParentStableId_.has_value() &&
        commandPending(EditorCommand::SceneReparent)) {
        const u32 parentStableId = *pendingAutoParentStableId_;
        pendingAutoParentStableId_.reset();
        if (auto status = tree->setText(
                inspectorParentStableId_, std::to_string(parentStableId));
            !status) {
            return status;
        }
    }
    if (auto status = processHistoryListSelection(*tree); !status) {
        return status;
    }
    if (auto status = processInspectorTools(*tree); !status) return status;
    if (pendingEditorCommand_.has_value()) {
        auto clearInspectorInput = Core::makeScopeExit([this]() noexcept {
            inspectorDragInput_.reset();
            inspectorRegionInput_.reset();
        });
        const auto request = *std::exchange(pendingEditorCommand_, std::nullopt);
        // The click was routed before tab activation and Inspector blur. Either
        // can change which revision a plain Undo would remove in this frame.
        if (!request.snackbarUndoToken || snackbarUndoAvailable(request.snackbarUndoToken)) {
            if (auto status = executeEditorCommand(*tree, request.command, request.assetId); !status) {
                return status;
            }
        }
        // Hand off focus to the chosen action after the palette has closed.
        if (request.command == EditorCommand::CommandPaletteExecute && pendingEditorCommand_) {
            const auto chosen = *std::exchange(pendingEditorCommand_, std::nullopt);
            if (auto status = executeEditorCommand(*tree, chosen.command, chosen.assetId); !status) {
                return status;
            }
        }
    }
    if (auto status = processPendingAutosaveRestore(*tree); !status) {
        return status;
    }
    // Draw only the final selection after gestures, Undo and document switches.
    if (auto status = updateTileObjectOverlay(*tree); !status) return status;
    if (auto status = updateViewportTileCursorVisual(*tree); !status) return status;
    counters_.finalSelectionKey = selection->key;
    counters_.finalSelectionIndex = selection->logicalIndex;
    UI::UITreeViewItemDescriptor descriptor{};
    counters_.selectionVerified =
        resolveHierarchyItem(this, selection->logicalIndex, descriptor) &&
        descriptor.key == selection->key;
    if (options_.autoDemo &&
        autoAuthoringStage_ == AutomaticFinalSelectionCommitStage &&
        !pendingSelectionStableId_.has_value() &&
        counters_.automaticFinalSelectionStableId != 0U &&
        stableEntityIdForHierarchyItem(selection->key) ==
            counters_.automaticFinalSelectionStableId) {
        ++autoAuthoringStage_;
        counters_.automaticAuthoringStage = autoAuthoringStage_;
    }
    auto metrics = tree->treeViewMetrics(hierarchyTree_);
    if (!metrics) {
        return Tina::Core::failure(std::move(metrics.error()));
    }
    hierarchyTreeMetrics_ = *metrics;
    // TreeView binds the same pool in ordinal order, even after scrolling or
    // filtering. Remove the default menu chrome once per newly exposed slot.
    while (hierarchyStyledRowCount_ < metrics->materializedItemCount) {
        auto node = tree->treeViewMaterializedItemNode(
            hierarchyTree_, metrics->firstMaterializedIndex + hierarchyStyledRowCount_);
        if (!node) return Tina::Core::failure(std::move(node.error()));
        if (!node->hasValue()) break;
        if (auto status = tree->setBoxPaint(*node, {}); !status) return status;
        ++hierarchyStyledRowCount_;
    }
    if (auto rect = tree->committedLayoutRect(hierarchyTree_); rect) {
        hierarchyTreeRect_ = *rect;
    }
    if (auto status = updateHierarchyPreselectionVisual(*tree); !status) {
        return status;
    }
    if (auto status = refreshHierarchyDropIndicator(*tree); !status) return status;
    if (auto status = refreshHierarchyRenameLayout(*tree); !status) {
        return status;
    }
    counters_.hierarchyLogicalItems = metrics->logicalItemCount;
    // Publish the final state once after search, commands, import and selection.
    if (projectAssetItemsDirty_) {
        if (auto status = tree->invalidateVirtualGridViewItems(projectAssetList_); !status) {
            return status;
        }
        projectAssetItemsDirty_ = false;
    }
    if (projectAssetUiDirty_) {
        if (auto status = refreshProjectAssetUi(*tree); !status) return status;
        projectAssetUiDirty_ = false;
    }
    if (auto status = updateProjectAssetContextMenu(*tree); !status) return status;
    if (audioPreviewUiDirty_ || displayedAudioPreviewBlockReason_ != audioPreviewBlockReason()) {
        if (auto status = refreshAudioPreviewUi(*tree); !status) return status;
    }
    if (auto status = refreshOutputAndStatusUi(*tree); !status) {
        return status;
    }
    if (auto status = refreshWorkspacePanelsUi(*tree); !status) {
        return status;
    }
    // The initial authoring refresh runs before any committed geometry exists.
    // Sample hit geometry once per frame and only for the open Output panel.
    if (bottomPanel_ == BottomPanelKind::Output) {
        auto gridRect = tree->committedLayoutRect(outputGrid_);
        if (!gridRect) return Core::failure(std::move(gridRect.error()));
        auto gridMetrics = tree->dataGridMetrics(outputGrid_);
        if (!gridMetrics) return Core::failure(std::move(gridMetrics.error()));
        outputGridRect_ = *gridRect;
        outputGridMetrics_ = *gridMetrics;
    } else {
        outputGridRect_ = {};
        outputClick_.reset();
    }
    if (auto status = refreshPerformancePanelUi(context, *tree); !status) { return status; }
    if (auto status = refreshLayoutDebuggerUi(context, *tree); !status) {
        return status;
    }
    if (auto status = updateSnackbarUi(*tree); !status) {
        return status;
    }
    if (auto status = refreshFileDropFeedbackUi(*tree); !status) {
        return status;
    }
    if (auto status = synchronizeSearchClearButtons(*tree); !status) {
        return status;
    }
    if (options_.profileUi) {
        auto statistics = context.primaryWindowUIStatistics();
        if (!statistics) {
            return Tina::Core::failure(std::move(statistics.error()));
        }
        if (counters_.uiStatisticsSamples == 0U) {
            counters_.uiStatisticsFirst = *statistics;
        }
        counters_.uiStatisticsLast = *statistics;
        counters_.uiStatisticsPeakPmrBytes =
            (std::max)(counters_.uiStatisticsPeakPmrBytes, statistics->pmrPeakBytes);
        if (options_.profileUiLayoutDrag &&
            layoutDebugProfileCommittedStatisticsPending_) {
            ++counters_.layoutDebugProfileCommittedSamples;
            if (statistics->lastLayoutPassCount != 0U) {
                ++counters_.layoutDebugProfileLayoutRebuildFrames;
            }
            counters_.layoutDebugProfileLayoutMeasuredNodes +=
                statistics->lastLayoutMeasuredNodeCount;
            counters_.layoutDebugProfileLayoutArrangedNodes +=
                statistics->lastLayoutArrangedNodeCount;
            counters_.layoutDebugProfileHitRebuildFrames +=
                statistics->lastHitRebuildCount;
            counters_.layoutDebugProfilePaintSnapshotRebuildFrames +=
                statistics->lastPaintSnapshotRebuildCount;
            layoutDebugProfileCommittedStatisticsPending_ = false;
            if (counters_.layoutDebugProfileMutationFrames ==
                    LayoutDebugProfileMutationFrameCount &&
                !layoutDebugProfileMutationPendingCommit_ &&
                !layoutDebugWindowDragActive_) {
                counters_.layoutDebugProfileCompleted = true;
            }
        }
        const EditorProcessMemorySnapshot processMemory = queryEditorProcessMemory();
        if (counters_.uiStatisticsSamples == 0U) {
            counters_.processFirstUiFrame = processMemory;
        }
        counters_.processLastUiFrame = processMemory;
        recordEditorProcessMemory(counters_, processMemory);
        ++counters_.uiStatisticsSamples;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::processPendingSearchClear(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const UI::UINodeId input = std::exchange(pendingSearchClear_, UI::UINodeId{});
    if (!input.hasValue()) {
        return Tina::Core::success();
    }
    if (auto status = tree.setText(input, {}); !status) {
        return status;
    }
    return tree.requestFocus(input);
}

auto EditorWorkspaceState::synchronizeSearchClearButtons(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    for (auto& field : searchFields_) {
        auto query = tree.text(field.textEdit);
        if (!query) {
            return Tina::Core::failure(std::move(query.error()));
        }
        const UI::UIVisibility visibility = query->empty()
            ? UI::UIVisibility::Collapsed : UI::UIVisibility::Visible;
        if (field.clearLayout.visibility == visibility) {
            continue;
        }
        UI::UILayoutStyle layout = field.clearLayout;
        layout.visibility = visibility;
        if (auto status = tree.setLayoutStyle(field.clearButton, layout); !status) {
            return status;
        }
        field.clearLayout = layout;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::captureRequestedRgbaFrame(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (options_.rgbaOutputUtf8.empty() || counters_.rgbaCaptureAttempted || sourceImportPathCheckPending()) {
        return Tina::Core::success();
    }
    if (counters_.diagnosticOutputInputConflict) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::InvalidArgument,
            "RGBA capture is disabled because a diagnostic output overlaps a selected input");
    }

    bool stageReady = false;
    switch (options_.rgbaStage) {
    case RgbaCaptureStage::Workspace:
        stageReady = automaticDemoStartFrame_ != 0U &&
                     counters_.frameUpdates > automaticDemoStartFrame_;
        break;
    case RgbaCaptureStage::ColorPicker:
        stageReady = workspaceMode_ == WorkspaceMode::World2D &&
                     stableEntityIdForHierarchyItem(selectionKey_) == 6U &&
                     pointLightColorPickerVisible_;
        if (stageReady) {
            auto viewportRect = tree.committedLayoutRect(inspectorScroll_);
            if (!viewportRect) {
                return Tina::Core::failure(std::move(viewportRect.error()));
            }
            const auto isVerticallyVisible = [&](UI::UINodeId node)
                -> Tina::Core::Result<bool> {
                auto rect = tree.committedLayoutRect(node);
                if (!rect) {
                    return Tina::Core::failure(std::move(rect.error()));
                }
                return rect->width > 0.0F && rect->height > 0.0F &&
                       rect->y >= viewportRect->y &&
                       rect->y + rect->height <=
                           viewportRect->y + viewportRect->height;
            };
            const std::array<UI::UINodeId, 8> requiredNodes{
                pointLightColorField_.swatchButton,
                pointLightColorField_.textEdit,
                pointLightColorPicker_.channelSliders[0],
                pointLightColorPicker_.channelSliders[1],
                pointLightColorPicker_.channelSliders[2],
                pointLightColorPicker_.channelValueLabels[0],
                pointLightColorPicker_.channelValueLabels[1],
                pointLightColorPicker_.channelValueLabels[2],
            };
            for (const UI::UINodeId node : requiredNodes) {
                auto visible = isVerticallyVisible(node);
                if (!visible) {
                    return Tina::Core::failure(std::move(visible.error()));
                }
                if (!*visible) {
                    stageReady = false;
                    break;
                }
            }
        }
        break;
    case RgbaCaptureStage::DeleteDialog:
        stageReady = pendingSceneDeleteConfirmation_.has_value();
        break;
    }
    if (!stageReady) {
        return Tina::Core::success();
    }
    counters_.rgbaCaptureAttempted = true;
    Tina::Render::IRenderDevice* device = device_;
    if (device == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor RGBA8 capture requires the active render device");
    }
    auto captured = device->capturePrimaryFrameRgba8();
    if (!captured) {
        return Tina::Core::failure(std::move(captured.error()));
    }
    const u64 expectedBytes =
        static_cast<u64>(captured->width) * captured->height * 4U;
    if (captured->empty() || captured->byteCount() != expectedBytes) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor capture returned an invalid RGBA8 frame");
    }
    if (auto status = Tina::Core::writeFile(
            options_.rgbaOutputUtf8,
            std::span<const std::byte>{captured->rgba8Pixels});
        !status) {
        return Tina::Core::failure(std::move(status.error()).withContext(
            "--rgba-output", options_.rgbaOutputUtf8));
    }
    counters_.rgbaCaptureWidth = captured->width;
    counters_.rgbaCaptureHeight = captured->height;
    counters_.rgbaCaptureBytes = expectedBytes;
    counters_.rgbaCaptureOutputWritten = true;
    counters_.rgbaCaptureOk = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::processPendingPointLightColorUpdates(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (std::exchange(pendingPointLightColorPickerToggle_, false)) {
        pointLightColorPickerVisible_ = !pointLightColorPickerVisible_;
        pointLightColorPickerLayout_.visibility =
            pointLightColorPickerVisible_ ? UI::UIVisibility::Visible
                                          : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(
                pointLightColorPicker_.root, pointLightColorPickerLayout_);
            !status) {
            return status;
        }
        if (options_.autoDemo) {
            if (!pointLightColorPickerVisible_) {
                if (auto status = tree.setScrollViewOffset(
                        inspectorScroll_, UI::UIScrollOffset{});
                    !status) {
                    return status;
                }
            } else {
                auto viewportRect = tree.committedLayoutRect(inspectorScroll_);
                if (!viewportRect) {
                    return Tina::Core::failure(std::move(viewportRect.error()));
                }
                auto colorFieldRect = tree.committedLayoutRect(
                    pointLightColorField_.root);
                if (!colorFieldRect) {
                    return Tina::Core::failure(std::move(colorFieldRect.error()));
                }
                auto metrics = tree.scrollViewMetrics(inspectorScroll_);
                if (!metrics) {
                    return Tina::Core::failure(std::move(metrics.error()));
                }
                const float requestedOffsetY = std::max(
                    0.0F,
                    metrics->offset.y + colorFieldRect->y - viewportRect->y -
                        AutomaticInspectorCaptureInset);
                if (auto status = tree.setScrollViewOffset(
                        inspectorScroll_,
                        UI::UIScrollOffset{.x = 0.0F, .y = requestedOffsetY});
                    !status) {
                    return status;
                }
            }
        }
    }
    if (!pendingPointLightColorChannel_.has_value()) {
        return Tina::Core::success();
    }
    const InspectorPointLightColorChannelRequest request =
        std::exchange(pendingPointLightColorChannel_, std::nullopt).value();
    auto synchronized = UI::synchronizeColorPickerChannel(
        pointLightColorValue_, false, request.channel, request.value);
    if (!synchronized) {
        return Tina::Core::failure(std::move(synchronized.error()));
    }
    pointLightColorMixed_ = false;
    pointLightColorValue_ = synchronized->value;
    if (auto status = tree.setText(
            pointLightColorField_.textEdit, synchronized->text.view()); !status) {
        return status;
    }
    for (Tina::Core::usize index = 0;
         index < synchronized->channelCount; ++index) {
        if (auto status = tree.setSliderValue(
                pointLightColorPicker_.channelSliders[index],
                synchronized->channelValues[index]); !status) {
            return status;
        }
        if (auto status = tree.setText(
                pointLightColorPicker_.channelValueLabels[index],
                synchronized->channelTexts[index].view()); !status) {
            return status;
        }
    }
    auto productTheme = tree.productTheme();
    if (!productTheme) {
        return Tina::Core::failure(std::move(productTheme.error()));
    }
    const UI::UIBoxPaint paint = UI::makePanelBoxPaint(
        *productTheme, pointLightColorValue_, UI::UIElevation::Flat);
    if (auto status = tree.setBoxPaint(
            pointLightColorField_.swatchButton, paint); !status) {
        return status;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::synchronizePendingProjectAssetSelection(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    if (!projectAssetSelectionSyncPending_) {
        return Tina::Core::success();
    }
    const auto selectedIndex = projectAssets_.selectedVisibleIndex();
    if (!selectedIndex.has_value()) {
        projectAssetSelectionSyncPending_ = false;
        projectAssetRevealTarget_ = {};
        observedProjectAssetSelectionIndex_.reset();
        return tree.clearVirtualGridViewSelection(projectAssetList_);
    }
    auto metrics = tree.virtualGridViewMetrics(projectAssetList_);
    if (!metrics) {
        return Tina::Core::failure(std::move(metrics.error()));
    }
    const u64 visibleItemCount =
        static_cast<u64>(projectAssets_.visibleItemCount());
    // Selection uses a live logical index. Only an explicit reveal needs the
    // new layout's actual row count and scroll extent.
    if (metrics->logicalColumnCount == 0U ||
        (projectAssetRevealTarget_ && metrics->logicalItemCount != visibleItemCount)) {
        return Tina::Core::success();
    }
    if (*selectedIndex >= visibleItemCount) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor Project Asset Browser selected index is outside its committed item shape");
    }
    if (auto status = tree.setVirtualGridViewSelectedIndex(
            projectAssetList_, static_cast<u64>(*selectedIndex));
        !status) {
        return status;
    }
    if (projectAssetRevealTarget_ && projectAssets_.selectedAssetId() == projectAssetRevealTarget_) {
        if (auto status = tree.scrollVirtualGridViewToIndex(projectAssetList_, *selectedIndex); !status) {
            return status;
        }
    }
    projectAssetRevealTarget_ = {};
    observedProjectAssetSelectionIndex_ = static_cast<u64>(*selectedIndex);
    projectAssetSelectionSyncPending_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::processEditorShortcuts(
    const Tina::FrameActionSnapshot& actions) -> Tina::Core::Status{
    const bool control = actions.isActive(EditorShortcutActions::Control);
    const bool shift = actions.isActive(EditorShortcutActions::Shift);
    const bool alt = actions.isActive(EditorShortcutActions::Alt);
    // Shift alone can toggle the preview while the pointer is stationary.
    // Once released, the stroke already holds the exact routed modifier.
    if (tileStroke_.captured && !tileStroke_.commitRequested) {
        tileStroke_.rectangle = tileStroke_.gesture == TileGesture::Brush && shift;
    }
    const auto queue = [this](EditorCommand command) noexcept {
        queueEditorCommand(command);
    };

    // Enter belongs to the focused result, linked search edit or dialog button.
    // A global confirm would also run on IME submission or a focused Cancel.
    if (tileSolids_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            pendingEditorCommand_.reset();
            queue(EditorCommand::CancelTileSolids);
        }
        return Core::success();
    }
    if (projectAssetNameEdit_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            projectAssetNameEdit_->keyboardCommand = EditorCommand::ProjectAssetNameCancel;
        }
        return Tina::Core::success();
    }
    if (autosaveRestoreDialogVisible_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::AutosaveKeepBackup);
        }
        return Tina::Core::success();
    }
    if (preferencesOpen_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::HidePreferences);
        }
        return Tina::Core::success();
    }
    if (commandPaletteOpen_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::HideCommandPalette);
        }
        return Tina::Core::success();
    }
    if (pendingSceneAddRequest_.has_value()) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::SceneAddCancel);
        }
        return Tina::Core::success();
    }
    if (spriteAssetPickerVisible_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::SpriteAssetPickerCancel);
        }
        return Tina::Core::success();
    }
    if (pendingSceneDeleteConfirmation_.has_value()) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::SceneDeleteCancel);
        }
        return Tina::Core::success();
    }
    if (pendingProjectAssetRemoveConfirmation_.has_value()) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::ProjectAssetRemoveCancel);
        }
        return Tina::Core::success();
    }
    if (pendingDirtyCloseKey_.has_value()) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            queue(EditorCommand::DirtyCloseCancel);
        }
        return Tina::Core::success();
    }
    if (hierarchyRename_) {
        if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
            hierarchyRename_->key = HierarchyRenameEdit::Key::Cancel;
        }
        return Tina::Core::success();
    }
    if (inspectorTools_.gesture && editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
        inspectorTools_.gesture->cancelled = true;
        return Tina::Core::success();
    }

    // TextEdit owns its clipboard and deletion keys. Only unconsumed frame
    // actions may operate on a tile selection, and never during a drag.
    if (tileMapEditingContext() && authoringEnabled() && viewportToolMode_ == ViewportToolMode::Select &&
        !tileStroke_.captured && !viewportNavigationDrag_.captured && !workspaceShortcutsBlocked() &&
        !inspectorFieldEdit_.field.hasValue() && !shift && !alt) {
        if (control && editorShortcutStarted(actions, EditorShortcutActions::CopySelection)) {
            tileRegion_.pending = TileRegionAction::Copy;
        } else if (control && editorShortcutStarted(actions, EditorShortcutActions::PasteSelection)) {
            tileRegion_.pending = TileRegionAction::Paste;
        } else if (!control && editorShortcutStarted(actions, EditorShortcutActions::DeleteSelection)) {
            tileRegion_.pending = TileRegionAction::Clear;
        }
        if (tileRegion_.pending) return Core::success();
    }

    // Chords are intentionally limited to control/function keys so text
    // entry in Inspector fields never changes the active viewport tool.
    if (control &&
        editorShortcutStarted(actions, EditorShortcutActions::CommandPalette)) {
        queue(EditorCommand::ShowCommandPalette);
    } else if (!control && !shift && !alt && authoringEnabled() && sceneDocumentActive() &&
               editorShortcutStarted(actions, EditorShortcutActions::RenameSelection)) {
        // The live tree selection and keyboard focus are available in updateUI.
        pendingHierarchyRenameShortcut_ = true;
    } else if (!playSessionActive() && control &&
        editorShortcutStarted(actions, EditorShortcutActions::Save)) {
        queue(shift ? EditorCommand::SaveAs : EditorCommand::Save);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::Undo)) {
        queue(EditorCommand::Undo);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::Redo)) {
        queue(EditorCommand::Redo);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::CopySelection) &&
               !inspectorFieldEdit_.field.hasValue() &&
               sceneDocumentActive() &&
               stableEntityIdForHierarchyItem(selectionKey_) != 0U) {
        queue(EditorCommand::SceneCopy);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::PasteSelection) &&
               !inspectorFieldEdit_.field.hasValue() &&
               sceneDocumentActive() &&
               sceneClipboardKind_ != SceneClipboardKind::Empty) {
        queue(EditorCommand::ScenePaste);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::Duplicate) &&
               sceneDocumentActive() &&
               stableEntityIdForHierarchyItem(selectionKey_) != 0U) {
        queue(EditorCommand::SceneDuplicate);
    } else if (!playSessionActive() &&
               editorShortcutStarted(actions,
                                     EditorShortcutActions::DeleteSelection) &&
               sceneDocumentActive() &&
               stableEntityIdForHierarchyItem(selectionKey_) != 0U) {
        queue(EditorCommand::SceneDelete);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::Switch2D)) {
        queue(EditorCommand::SwitchToWorld2D);
    } else if (!playSessionActive() && control &&
               editorShortcutStarted(actions, EditorShortcutActions::Switch3D)) {
        queue(EditorCommand::SwitchToWorld3D);
    } else if (control &&
               editorShortcutStarted(actions, EditorShortcutActions::FrameAll)) {
        queue(EditorCommand::ViewportResetView);
    } else if (control &&
               editorShortcutStarted(actions, EditorShortcutActions::FocusSelection) &&
               stableEntityIdForHierarchyItem(selectionKey_) != 0U) {
        queue(EditorCommand::SceneFocus);
    } else if (editorShortcutStarted(actions, EditorShortcutActions::Play)) {
        queue(EditorCommand::PlayStartOrResume);
    } else if (editorShortcutStarted(actions, EditorShortcutActions::Step) &&
               playSessionActive()) {
        queue(EditorCommand::PlayStep);
    } else if (editorShortcutStarted(actions, EditorShortcutActions::Stop) &&
               playSessionActive()) {
        queue(EditorCommand::PlayStop);
    } else if (editorShortcutStarted(actions, EditorShortcutActions::Escape)) {
        if (playSessionActive()) {
            queue(EditorCommand::PlayStop);
        } else if (inspectorFieldEdit_.field.hasValue() && !workspaceShortcutsBlocked() &&
                   !viewportGizmo_.captured && !viewportMarquee_.captured &&
                   !viewportNavigationDrag_.captured && !tileStroke_.captured) {
            // updateUI checks the live owner, keyboard focus and IME before discarding text.
            inspectorFieldEdit_.cancelRequested = true;
        } else {
            if (viewportGizmo_.captured) {
                if (viewportTransformGizmo_.snapshot().dragging()) {
                    (void)viewportTransformGizmo_.cancelDrag(
                        ViewportPrimaryPointerToken);
                }
                viewportGizmo_.cancelRequested = true;
            }
            if (viewportMarquee_.captured) {
                viewportMarquee_.cancelRequested = true;
            }
            if (tileStroke_.captured) {
                tileStroke_.cancelRequested = true;
            } else if (!viewportNavigationDrag_.captured && (tileRegion_.placing || tileRegion_.selection ||
                       (objectLayerActive() && (tileObjectPlacement_ || tileLayers_.selectedObject)))) {
                tileRegion_.pending = TileRegionAction::Cancel;
            }
            viewportNavigationDrag_ = {};
        }
    }
    return Tina::Core::success();
}

void EditorWorkspaceState::updateSearchConfirmation(EditorCommand command, EditorPickerUpdate update) noexcept
{
    // A button callback saw the last published result. If the query or the
    // selection changed this frame, only a matching activation can confirm it.
    if (update.changed && commandPending(command)) {
        pendingEditorCommand_.reset();
    }
    if (update.activated) {
        queueEditorCommand(command);
    }
}

auto EditorWorkspaceState::queueEditorCommand(
    EditorCommand command, std::optional<Core::AssetId> assetId) noexcept -> bool
{
    if (pendingEditorCommand_.has_value()) {
        return false;
    }
    QueuedEditorCommand request{.command = command};
    if (targetsProjectAsset(command)) {
        request.assetId = assetId ? *assetId : selectedProjectAssetTarget();
        if (!request.assetId) return false;
    }
    if (command == EditorCommand::AudioPreviewPlay) {
        queuedAudioPreview_ = resolveAudioPreviewTarget();
    }
    pendingEditorCommand_ = request;
    return true;
}

auto EditorWorkspaceState::processPendingMenuToggle(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingMainMenuToggle_.has_value()) {
        return Tina::Core::success();
    }
    const u32 requestedIndex = *pendingMainMenuToggle_;
    pendingMainMenuToggle_.reset();
    if (requestedIndex >= mainMenus_.size()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor main-menu toggle index is outside the menu registry");
    }
    auto targetOpen = tree.isMenuOpen(mainMenus_[requestedIndex]);
    if (!targetOpen) {
        return Tina::Core::failure(std::move(targetOpen.error()));
    }
    for (u32 index = 0; index < mainMenus_.size(); ++index) {
        const bool open = index == requestedIndex && !*targetOpen;
        if (auto status = tree.setMenuOpen(mainMenus_[index], open); !status) {
            return status;
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::processPendingInspectorSectionUpdates(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    for (NodePropertySectionUi& section : nodePropertySections_) {
        if (!section.collapseUpdatePending) {
            continue;
        }
        auto checked = tree.isChecked(section.collapsible.header);
        if (!checked) {
            return Tina::Core::failure(std::move(checked.error()));
        }
        const UI::UICollapsibleSectionState state =
            UI::synchronizeCollapsibleSectionState(*checked);
        if (auto status = tree.setChecked(
                section.collapsible.header, state.headerChecked);
            !status) {
            return status;
        }
        UI::UILayoutStyle collapsedIndicatorLayout = section.indicatorLayout;
        collapsedIndicatorLayout.visibility =
            state.collapsedIndicatorVisibility;
        if (auto status = tree.setLayoutStyle(
                section.collapsible.collapsedIndicator,
                collapsedIndicatorLayout);
            !status) {
            return status;
        }
        UI::UILayoutStyle expandedIndicatorLayout = section.indicatorLayout;
        expandedIndicatorLayout.visibility = state.expandedIndicatorVisibility;
        if (auto status = tree.setLayoutStyle(
                section.collapsible.expandedIndicator,
                expandedIndicatorLayout);
            !status) {
            return status;
        }
        UI::UILayoutStyle contentLayout = section.contentLayout;
        contentLayout.visibility = state.contentVisibility;
        if (auto status = tree.setLayoutStyle(
                section.collapsible.content, contentLayout);
            !status) {
            return status;
        }
        section.expanded = *checked;
        section.collapseUpdatePending = false;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::updateHierarchySearch(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    auto activation = tree.takeTreeViewActivation(hierarchyTree_);
    if (!activation) {
        return Tina::Core::failure(std::move(activation.error()));
    }
    auto text = tree.text(hierarchySearchInput_);
    if (!text) {
        return Tina::Core::failure(std::move(text.error()));
    }
    if (*text == hierarchyFilterUtf8_) {
        if (!activation->hasValue() || hierarchyRefreshPending_ || pendingDocumentTabActivation_) {
            return Tina::Core::success();
        }
        auto selection = tree.treeViewSelection(hierarchyTree_);
        if (!selection) {
            return Tina::Core::failure(std::move(selection.error()));
        }
        if (selection->key != activation->key) {
            return Tina::Core::success();
        }
        // A filter keeps the synthetic document root visible. Enter on that
        // root goes to a direct match, skipping ancestors included for context.
        const bool findFirst = activation->key == HierarchyDocumentRootKey && !text->empty();
        if (findFirst && hierarchyMatchCount_ == 0U) {
            return Tina::Core::success();
        }
        const auto index = visibleHierarchyIndex(findFirst ? hierarchyFirstMatchStableId_
            : stableEntityIdForHierarchyItem(activation->key));
        if (!index || (!findFirst && *index != activation->logicalIndex)) {
            return Tina::Core::success();
        }
        if (auto status = selectAndRevealHierarchyItem(tree, *index); !status) {
            return status;
        }
        return tree.requestFocus(hierarchyTree_);
    }

    const u32 selectedStableId = stableEntityIdForHierarchyItem(selectionKey_);
    try {
        hierarchyFilterUtf8_.assign(text->data(), text->size());
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor hierarchy search filter allocation failed");
    }
    updateHierarchyVisibility();
    if (auto status = tree.invalidateTreeViewItems(hierarchyTree_); !status) {
        return status;
    }

    std::string countText;
    try {
        countText = hierarchyCountText();
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor hierarchy search result count allocation failed");
    }
    if (auto status = tree.setText(hierarchyCount_, countText); !status) {
        return status;
    }

    const u64 selectedIndex = visibleHierarchyIndex(selectedStableId).value_or(0U);
    return tree.setTreeViewSelectedIndex(hierarchyTree_, selectedIndex);
}

auto EditorWorkspaceState::stageUndoableFeedback() -> Core::Status
{
    if (!snackbarHost_ || authoringFeedback_.empty() || !authoringEnabled() || !activeCanUndo()) {
        return Core::success();
    }
    // Capture the edit at its commit site. Later feedback (e.g. Save on the
    // same click as a field commit) must not inherit this action.
    try {
        lastSnackbarFeedback_ = authoringFeedback_;
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor could not capture edit feedback");
    }
    snackbarUndoTarget_ = inspectorTarget().documentOnly();
    if (++snackbarUndoToken_ == 0U) ++snackbarUndoToken_;
    snackbarUndoPending_ = true;
    return Core::success();
}

bool EditorWorkspaceState::snackbarUndoAvailable(u64 token) const noexcept
{
    return token != 0U && token == snackbarUndoToken_ && snackbarUndoTarget_ &&
           authoringEnabled() && activeCanUndo() && *snackbarUndoTarget_ == inspectorTarget().documentOnly();
}

void EditorWorkspaceState::requestSnackbarUndo() noexcept
{
    if (!snackbarHost_) return;
    const auto current = snackbarHost_->presentation();
    if (current.phase == UI::UISnackbarPhase::Exiting || !snackbarUndoAvailable(current.actionToken) ||
        !queueEditorCommand(EditorCommand::Undo)) return;
    pendingEditorCommand_->snackbarUndoToken = current.actionToken;
    (void)snackbarHost_->activateAction(snackbarClock_.now());
}

auto EditorWorkspaceState::updateSnackbarUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!snackbarHost_.has_value()) {
        return Tina::Core::success();
    }
    const Tina::Core::MonotonicTimePoint now = snackbarClock_.now();
    (void)snackbarHost_->update(now);
    if (snackbarUndoTarget_ && !snackbarUndoAvailable(snackbarUndoToken_)) {
        snackbarUndoTarget_.reset();
        snackbarUndoPending_ = false;
    }
    const bool feedbackChanged = authoringFeedback_ != lastSnackbarFeedback_;
    if (feedbackChanged) {
        try {
            lastSnackbarFeedback_ = authoringFeedback_;
        } catch (const std::bad_alloc&) {
            return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor Snackbar feedback tracking allocation failed");
        }
        snackbarUndoPending_ = false;
    }
    // If the fixed queue is full, keep only the latest edit pending. Avoid
    // formatting a message or producing a capacity error on every busy frame.
    if ((feedbackChanged || snackbarUndoPending_) && !authoringFeedback_.empty() &&
        snackbarHost_->queuedCount() < snackbarHost_->config().queueCapacity) {
        std::array<char, UI::UISnackbarMaximumMessageBytes> summary;
        const UI::UISnackbarMessage message{
            .text = snackbarTextFor(authoringFeedback_, summary),
            .actionLabel = snackbarUndoPending_ ? std::optional<std::string_view>{"Undo"} : std::nullopt,
            .actionToken = snackbarUndoPending_ ? snackbarUndoToken_ : 0U,
            .tone = snackbarToneFor(authoringFeedback_),
        };
        if (auto enqueued = snackbarHost_->enqueue(message, now); !enqueued) return enqueued;
        snackbarUndoPending_ = false;
    }

    auto presentation = snackbarHost_->presentation();
    if (presentation.hasAction() && (!snackbarUndoTarget_ || presentation.actionToken != snackbarUndoToken_)) {
        snackbarHost_->dismiss(now);
        presentation = snackbarHost_->presentation();
    }
    if (!presentation.visible()) snackbarUndoTarget_.reset();
    if (presentation.revision == observedSnackbarRevision_) {
        return Tina::Core::success();
    }

    UI::UILayoutStyle rootLayout = snackbarRootLayout_;
    rootLayout.visibility = presentation.visible()
                                ? UI::UIVisibility::Visible
                                : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(snackbarParts_.root, rootLayout);
        !status) {
        return status;
    }
    if (!presentation.visible()) {
        observedSnackbarRevision_ = presentation.revision;
        return Tina::Core::success();
    }

    if (auto status = tree.setText(snackbarParts_.message, presentation.text);
        !status) {
        return status;
    }
    const auto toneIndex = static_cast<Tina::Core::usize>(presentation.tone);
    if (toneIndex >= snackbarToneColors_.size()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor Snackbar resolved an invalid presentation tone");
    }
    if (auto status = tree.setBoxPaint(
            snackbarParts_.toneBar,
            UI::makeSolidBox(snackbarToneColors_[toneIndex], 2.0F));
        !status) {
        return status;
    }
    UI::UILayoutStyle actionLayout = snackbarActionLayout_;
    const bool showAction = presentation.hasAction() && presentation.phase != UI::UISnackbarPhase::Exiting;
    actionLayout.visibility = showAction ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(snackbarParts_.action, actionLayout);
        !status) {
        return status;
    }
    if (showAction) {
        if (auto status = tree.setText(
                snackbarParts_.action, presentation.actionLabel);
            !status) {
            return status;
        }
    }

    if (presentation.phase == UI::UISnackbarPhase::Entering) {
        if (auto status = tree.beginOpacityTransition(
                snackbarParts_.surface, 1.0F,
                UI::UITransitionSpec{
                    .property = UI::UIAnimatableProperty::Opacity,
                    .duration = snackbarHost_->config().enterDuration,
                    .easing = UI::UIEasing::EaseOut,
                });
            !status) {
            return status;
        }
        if (auto status = tree.beginVisualOffsetTransition(
                snackbarParts_.surface, 0.0F, 0.0F,
                UI::UITransitionSpec{
                    .property = UI::UIAnimatableProperty::VisualOffset,
                    .duration = snackbarHost_->config().enterDuration,
                    .easing = UI::UIEasing::EaseOut,
                });
            !status) {
            return status;
        }
    } else if (presentation.phase == UI::UISnackbarPhase::Exiting) {
        if (auto status = tree.beginOpacityTransition(
                snackbarParts_.surface, 0.0F,
                UI::UITransitionSpec{
                    .property = UI::UIAnimatableProperty::Opacity,
                    .duration = snackbarHost_->config().exitDuration,
                    .easing = UI::UIEasing::EaseInOut,
                });
            !status) {
            return status;
        }
        if (auto status = tree.beginVisualOffsetTransition(
                snackbarParts_.surface, 0.0F, SnackbarSlideDistance,
                UI::UITransitionSpec{
                    .property = UI::UIAnimatableProperty::VisualOffset,
                    .duration = snackbarHost_->config().exitDuration,
                    .easing = UI::UIEasing::EaseInOut,
                });
            !status) {
            return status;
        }
    }
    observedSnackbarRevision_ = presentation.revision;
    return Tina::Core::success();
}

auto EditorWorkspaceState::tileMapEditingContext() const noexcept -> bool{
    const auto* tab = documentTabs_.activeTab();
    return workspaceMode_ == WorkspaceMode::World2D && tab != nullptr &&
           tab->key.kind == Tina::Editor::EditorDocumentKind::TileMap2D;
}

auto EditorWorkspaceState::playSessionActive() const noexcept -> bool{
    return playSession_.has_value() && playSession_->active();
}

auto EditorWorkspaceState::authoringEnabled() const noexcept -> bool{
    return !playSessionActive();
}

auto EditorWorkspaceState::playStartReady() const noexcept -> bool{
    using ImportState =
        Tina::EditorApp::Detail::EditorSourceImportServiceState;
    return sceneDocumentActive() && counters_.runtimePreviewValid &&
           !sourceImportStartPending_ &&
           pendingSourceImportFiles_.pathsUtf8.empty() &&
           sourceImportState() == ImportState::Idle &&
           !sourceImportPublishPending_ && !sourceImportTransaction_ &&
           !pendingProjectSwitch_.has_value() &&
           !catalogRefreshPending_ &&
           !projectBrowserUiRefreshPending_ &&
           !previewAssetBindingsRefreshPending_;
}

auto EditorWorkspaceState::sceneDocumentActive() const noexcept -> bool{
    const auto* tab = documentTabs_.activeTab();
    return tab != nullptr &&
           (tab->key.kind == Tina::Editor::EditorDocumentKind::World2D ||
            tab->key.kind == Tina::Editor::EditorDocumentKind::World3D);
}

auto EditorWorkspaceState::previewEntityHasAncestorInSelection(
    Tina::Scene::EntityId entity,
    std::span<const u64> selection) const noexcept -> bool{
    if (!previewWorld_.has_value()) {
        return false;
    }
    Tina::Scene::EntityId parent = previewWorld_->parent(entity);
    for (Tina::Core::usize depth = 0;
         depth < ViewportTransformTargetCapacity && parent.hasValue();
         ++depth) {
        const u64 parentStableId = stableIdForPreviewEntity(parent);
        if (parentStableId != 0U &&
            std::find(selection.begin(), selection.end(), parentStableId) !=
                selection.end()) {
            return true;
        }
        const Tina::Scene::EntityId next = previewWorld_->parent(parent);
        if (next == parent) {
            break;
        }
        parent = next;
    }
    return false;
}

auto EditorWorkspaceState::previewEntityHasSelectedAncestor(
    Tina::Scene::EntityId entity) const noexcept -> bool{
    return previewEntityHasAncestorInSelection(
        entity,
        std::span<const u64>{viewportSelectedEntityIds_.data(),
                             viewportSelectedEntityCount_});
}

void EditorWorkspaceState::enqueueFileDrop(const Tina::Platform::FileDropEvent& drop) noexcept
{
    // Resolve the user's target at release. A queued drop must never acquire a
    // different target just because a panel moved while another batch cooked.
    if (!activeProjectWorkspace_ || pendingProjectSwitch_) {
        fileDropRejection_ = "Open a project and finish switching before dropping files";
        return;
    }
    if (!logicalPointInRect(projectAssetDropTargetRect_, drop.logicalX, drop.logicalY) &&
        !logicalPointInRect(viewportLogicalRect_, drop.logicalX, drop.logicalY)) {
        fileDropRejection_ = "Release files over Project Assets or the active viewport";
        return;
    }
    constexpr Tina::Core::usize MaximumQueuedFileDrops = 32U;
    constexpr Tina::EditorApp::Detail::EditorSourceImportServiceConfig limits{};
    if (drop.paths.empty() || pendingFileDrops_.size() >= MaximumQueuedFileDrops || drop.paths.size() > limits.maxUnits) {
        fileDropRejection_ = "The drop batch exceeds the Editor queue capacity";
        return;
    }
    PendingFileDrop request;
    if (drop.paths.size() == 1U && logicalPointInRect(viewportLogicalRect_, drop.logicalX, drop.logicalY) &&
        authoringEnabled() && sceneDocumentActive() && !tileMapEditingContext() &&
        workspaceMode_ == WorkspaceMode::World2D && documentTabs_.activeTab()) {
        if (const auto point = unprojectViewportPoint2D(
                {static_cast<float>(drop.logicalX), static_cast<float>(drop.logicalY)})) {
            request.placement = ViewportImagePlacement{inspectorTarget(), *point};
        }
    }
    for (const std::string_view path : drop.paths) {
        if (path.empty() || path.size() > limits.maxPathBytes ||
            path.size() > limits.maxAggregatePathBytes - queuedFileDropBytes_ - request.pathBytes ||
            !Tina::Core::isStrictUtf8WithoutNul(path)) {
            fileDropRejection_ = "A dropped path is invalid or exceeds the queue size limit";
            return;
        }
        request.pathBytes += path.size();
    }
    try {
        request.pathsUtf8.reserve(drop.paths.size());
        for (const std::string_view path : drop.paths) request.pathsUtf8.emplace_back(path);
        pendingFileDrops_.push_back(std::move(request));
        queuedFileDropBytes_ += pendingFileDrops_.back().pathBytes;
        sourceImportUiRefreshPending_ = true;
        if (fileDropFeedbackState_ != FileDropFeedbackState::Processing && !sourceImportPublishPending_)
            setFileDropFeedback(FileDropFeedbackState::Accepted, "Files queued for import into Project Assets");
    } catch (const std::bad_alloc&) {
        fileDropRejection_ = "The Editor could not retain the dropped file paths";
    }
}

auto EditorWorkspaceState::hasOpenWorkspaceDialog(
    const Tina::PrimaryWindowUITreeUpdater& tree) const -> Tina::Core::Result<bool>
{
    for (const auto dialog : {sceneAddDialog_.modal, spriteAssetPickerDialog_.modal, tileSolidsDialog_.modal, dirtyCloseDialog_.modal,
             sceneDeleteDialog_.modal, projectAssetRemoveDialog_.modal, projectAssetRenameDialog_.modal,
             projectAssetFolderDialog_.modal, aboutDialog_.modal, commandPaletteDialog_.modal,
             autosaveRestoreDialog_.modal, preferencesDialog_.modal}) {
        if (!dialog.hasValue()) continue;
        auto open = tree.isDialogOpen(dialog);
        if (!open) return Tina::Core::failure(std::move(open.error()));
        if (*open) return true;
    }
    return false;
}

auto EditorWorkspaceState::processPendingFileDrops(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (hierarchyRefreshPending_) {
        hierarchyRefreshPending_ = false;
        if (auto status = refreshHierarchyTree(tree, pendingSelectionStableId_.value_or(0U)); !status) return status;
    }
    if (!fileDropRejection_.empty()) {
        authoringFeedback_ = "File drop rejected: ";
        authoringFeedback_ += fileDropRejection_;
        if (fileDropFeedbackState_ != FileDropFeedbackState::Processing && !sourceImportPublishPending_)
            setFileDropFeedback(FileDropFeedbackState::Rejected, fileDropRejection_);
        fileDropRejection_ = {};
        return Tina::Core::success();
    }
    if ((!committedPlacement_ && pendingFileDrops_.empty()) || projectCatalogOperationPending() || !authoringEnabled() ||
        projectBrowserUiRefreshPending_ || previewAssetBindingsRefreshPending_ ||
        pendingSceneAddRequest_ || pendingDirtyCloseKey_ || pendingSceneDeleteConfirmation_) {
        return Tina::Core::success();
    }
    auto dialogOpen = hasOpenWorkspaceDialog(tree);
    if (!dialogOpen) return Tina::Core::failure(std::move(dialogOpen.error()));
    if (*dialogOpen) return Tina::Core::success();
    if (committedPlacement_) {
        if (pendingProjectAssetDrop_ || pendingEditorCommand_) return Core::success();
        const auto placement = *committedPlacement_;
        committedPlacement_.reset();
        const auto target = inspectorTarget();
        if (placement.target.document != target.document || placement.target.project != target.project ||
            placement.target.revision != target.revision || placement.target.tabSwitches != target.tabSwitches ||
            placement.catalog != inspectorTools_.catalog || hierarchyOwner_ != target.document ||
            !sceneDocumentActive() || tileMapEditingContext() || workspaceMode_ != WorkspaceMode::World2D) {
            authoringFeedback_ = "Image imported. Scene changed before placement.";
            return Core::success();
        }
        pendingProjectAssetDrop_ = ProjectAssetDropRequest{
            .assetId = placement.texture, .target = ProjectAssetDropTarget::Viewport,
            .worldPoint = placement.point};
        return Core::success();
    }
    PendingFileDrop request = std::move(pendingFileDrops_.front());
    pendingFileDrops_.erase(pendingFileDrops_.begin());
    queuedFileDropBytes_ -= request.pathBytes;
    sourceImportUiRefreshPending_ = true;
    setFileDropFeedback(FileDropFeedbackState::Processing, "Preparing dropped files");
    if (auto status = startSourceImport(sourceImportUnits_, {std::move(request.pathsUtf8), {}}); !status) {
        setFileDropFeedback(FileDropFeedbackState::Failed, status.error().message);
        if (isFatalSourceImportError(status.error())) return status;
        return reportAuthoringFailure("File drop rejected: ", status.error());
    }
    if (sourceImportState() == Tina::EditorApp::Detail::EditorSourceImportServiceState::Running) {
        importingPlacement_ = request.placement;
        authoringFeedback_ = "Dropped files are importing into Project Assets";
        setFileDropFeedback(
            FileDropFeedbackState::Processing,
            "Dropped files are validating and cooking into Project Assets");
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::importSourceFromDialog() -> Tina::Core::Status{
    if (projectCatalogOperationPending() || projectBrowserUiRefreshPending_ || previewAssetBindingsRefreshPending_) {
        authoringFeedback_ =
            "Finish the current resource import and refresh before selecting more files";
        return Tina::Core::success();
    }
    std::string audioPattern;
    for (const auto extension : Tina::Audio::AudioSourceExtensions) {
        if (!audioPattern.empty()) { audioPattern += ';'; }
        audioPattern += '*';
        audioPattern += extension;
    }
    const std::string sourcePattern = "*.recipe;*.gltf;*.glb;*.png;*.jpg;*.jpeg;" + audioPattern;
    const std::array filters{
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "Tina importable sources",
            .patternUtf8 = sourcePattern,
        },
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "Images",
            .patternUtf8 = "*.png;*.jpg;*.jpeg",
        },
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "Audio",
            .patternUtf8 = audioPattern,
        },
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "All files",
            .patternUtf8 = "*.*",
        },
    };
    auto selected = fileDialog_.openExistingFiles({
        .titleUtf8 = "Select Files to Import",
        .initialDirectoryUtf8 = activeProjectWorkspace_.has_value()
                                    ? activeProjectWorkspace_->sourceRootUtf8()
                                    : std::string_view{},
        .filters = filters,
        .maxSelectedPaths = Tina::EditorApp::Detail::EditorSourceImportUnitCapacity,
    });
    if (!selected) {
        if (selected.error().code == Tina::Core::CoreErrorCode::Unsupported) {
            authoringFeedback_ =
                "Native source import selection is unavailable on this platform";
            return Tina::Core::success();
        }
        if (isFatalSourceImportError(selected.error())) {
            return Tina::Core::failure(std::move(selected.error()));
        }
        return reportAuthoringFailure(
            "Source import selection failed: ", selected.error());
    }
    if (!selected->selected()) {
        authoringFeedback_ = "Source import cancelled";
        return Tina::Core::success();
    }

    if (activeProjectWorkspace_.has_value()) {
        return startSourceImport(sourceImportUnits_, {std::move(selected->selectedPathsUtf8), {}});
    }

    return startSourceImportPreflight({.files = {std::move(selected->selectedPathsUtf8), {}}}, true);
}

auto EditorWorkspaceState::importStreamAudioFromDialog() -> Tina::Core::Status
{
    if (projectCatalogOperationPending() || projectBrowserUiRefreshPending_ || previewAssetBindingsRefreshPending_) {
        authoringFeedback_ =
            "Finish the current resource import and refresh before selecting more files";
        return Tina::Core::success();
    }
    std::string audioPattern;
    for (const auto extension : Tina::Audio::AudioSourceExtensions) {
        if (!audioPattern.empty()) { audioPattern += ';'; }
        audioPattern += '*';
        audioPattern += extension;
    }
    const std::array filters{
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "Audio (cook as Opus stream)",
            .patternUtf8 = audioPattern,
        },
        Tina::EditorApp::Detail::EditorFileDialogFilter{
            .labelUtf8 = "All files",
            .patternUtf8 = "*.*",
        },
    };
    auto selected = fileDialog_.openExistingFiles({
        .titleUtf8 = "Select Music / Voice to Import as Stream",
        .initialDirectoryUtf8 = activeProjectWorkspace_.has_value()
                                    ? activeProjectWorkspace_->sourceRootUtf8()
                                    : std::string_view{},
        .filters = filters,
        .maxSelectedPaths = Tina::EditorApp::Detail::EditorSourceImportUnitCapacity,
    });
    if (!selected) {
        if (selected.error().code == Tina::Core::CoreErrorCode::Unsupported) {
            authoringFeedback_ =
                "Native source import selection is unavailable on this platform";
            return Tina::Core::success();
        }
        if (isFatalSourceImportError(selected.error())) {
            return Tina::Core::failure(std::move(selected.error()));
        }
        return reportAuthoringFailure(
            "Stream audio import selection failed: ", selected.error());
    }
    if (!selected->selected()) {
        authoringFeedback_ = "Stream audio import cancelled";
        return Tina::Core::success();
    }
    SourceImportFiles files{std::move(selected->selectedPathsUtf8), {}};
    try {
        files.audioStorage.assign(files.pathsUtf8.size(), Tina::AssetFormat::AudioClipStorage::EncodedStream);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor could not stage stream audio selection");
    }
    if (activeProjectWorkspace_) return startSourceImport(sourceImportUnits_, std::move(files));
    return startSourceImportPreflight({.files = std::move(files)}, true);
}

auto EditorWorkspaceState::activateWorkspace(Tina::PrimaryWindowUITreeUpdater& tree, WorkspaceMode mode) -> Tina::Core::Status{
    if (workspaceMode_ == mode) {
        return Tina::Core::success();
    }
    resetViewportInteractionState();
    workspaceMode_ = mode;
    if (mode == WorkspaceMode::World3D) {
        animationPreview_.setPlaying(false);
        if (animationPreview_.hasAnimator()) {
            animationPreview_.animator().pause();
        }
    }
    if (auto status = refreshHierarchyTree(tree, 0); !status) {
        return status;
    }
    if (auto status = refreshWorkspaceChrome(tree); !status) {
        return status;
    }
    if (auto status = validateRuntimePreview(); !status) {
        return status;
    }
    ++counters_.workspaceSwitches;
    authoringFeedback_ = mode == WorkspaceMode::World2D
                             ? "World2D workspace active"
                             : "World3D workspace active";
    return Tina::Core::success();
}

auto EditorWorkspaceState::sourceImportGridDataSource() const noexcept
    -> UI::UIDataGridDataSource
{
    return UI::UIDataGridDataSource{
        .state = this,
        .rowCount = &EditorWorkspaceState::sourceImportRowCount,
        .columnCount = &EditorWorkspaceState::sourceImportColumnCount,
        .resolveRow = &EditorWorkspaceState::resolveSourceImportRow,
        .resolveColumn = &EditorWorkspaceState::resolveSourceImportColumn,
        .resolveCell = &EditorWorkspaceState::resolveSourceImportCell,
    };
}

auto EditorWorkspaceState::sourceImportRowCount(const void* state) noexcept -> u64
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self != nullptr ? self->sourceImportUnits_.size() : 0U;
}

auto EditorWorkspaceState::sourceImportColumnCount(const void* state) noexcept -> u32
{
    return state != nullptr ? SourceImportColumnCapacity : 0U;
}

auto EditorWorkspaceState::projectAssetDataSource() const noexcept -> UI::UIVirtualGridViewDataSource{
    return UI::UIVirtualGridViewDataSource{
        .state = this,
        .itemCount = &EditorWorkspaceState::projectAssetItemCount,
        .resolveItem = &EditorWorkspaceState::resolveProjectAssetItem,
    };
}

auto EditorWorkspaceState::projectAssetItemCount(const void* state) noexcept -> u64{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self != nullptr ? self->projectAssets_.visibleItemCount() : 0U;
}

} // namespace Tina::EditorApp::WorkspaceInternal
