#include "EditorWorkspaceState.hpp"

#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>

#include <type_traits>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

[[nodiscard]] constexpr Tina::Core::u64 autosaveMaximumBytes() noexcept
{
    return 16U * 1024U * 1024U;
}

[[nodiscard]] std::string autosaveStem(Tina::Editor::EditorDocumentKey key)
{
    switch (key.kind) {
    case Tina::Editor::EditorDocumentKind::World2D:
        return key.assetId ? std::string{} : "world2d";
    case Tina::Editor::EditorDocumentKind::World3D:
        return key.assetId ? std::string{} : "world3d";
    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
        if (!key.assetId) {
            return {};
        }
        {
            const auto text = key.assetId.canonicalText();
            return std::string{"anim-"} + std::string{text.data(), text.size()};
        }
    case Tina::Editor::EditorDocumentKind::Fx2D:
        if (!key.assetId) {
            return {};
        }
        {
            const auto text = key.assetId.canonicalText();
            return std::string{"fx2d-"} + std::string{text.data(), text.size()};
        }
    case Tina::Editor::EditorDocumentKind::TileMap2D:
    case Tina::Editor::EditorDocumentKind::AssetInspector:
    default:
        return {};
    }
}

[[nodiscard]] bool fileIsNewer(const std::filesystem::path& candidate,
                               const std::filesystem::path& baseline) noexcept
{
    std::error_code candidateError;
    std::error_code baselineError;
    const auto candidateTime = std::filesystem::last_write_time(candidate, candidateError);
    if (candidateError) {
        return false;
    }
    const auto baselineTime = std::filesystem::last_write_time(baseline, baselineError);
    if (baselineError) {
        return true;
    }
    return candidateTime > baselineTime;
}

} // namespace

auto EditorWorkspaceState::autosaveIdleFrameAvailable() const noexcept -> bool
{
    if (!editorSettings_.autosaveEnabled || options_.autoDemo ||
        playSessionActive() || !activeProjectWorkspace_.has_value() ||
        pendingProjectSwitch_.has_value()) {
        return false;
    }
    if (pendingEditorCommand_.has_value() || pendingDirtyCloseKey_.has_value() ||
        pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingProjectAssetRemoveConfirmation_.has_value() ||
        spriteAssetPickerVisible_ || pendingAutosaveRestoreKey_ || autosaveRestoreDialogVisible_) {
        return false;
    }
    return sourceImportState() ==
           Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle;
}

auto EditorWorkspaceState::tickDocumentAutosave() noexcept -> void
{
    if (!autosaveIdleFrameAvailable()) {
        return;
    }
    const auto now = autosaveClock_.now();
    if (autosaveEpoch_ == Tina::Core::MonotonicTimePoint{}) {
        autosaveEpoch_ = now;
    }
    const double intervalSeconds =
        static_cast<double>(editorSettings_.autosaveMinutes) * 60.0;
    std::filesystem::path directory;
    std::filesystem::path physicalDirectory;
    bool directoryChecked = false;
    // Resolve the cache once, and only when a modified document is due.
    const auto prepareDirectory = [&]() {
        if (std::exchange(directoryChecked, true)) return !physicalDirectory.empty();
        std::error_code error;
        const auto projectRoot =
            Tina::Core::Detail::pathFromUtf8Bytes(activeProjectWorkspace_->projectRootUtf8());
        const auto physicalProject = std::filesystem::weakly_canonical(projectRoot, error);
        if (error) {
            authoringFeedback_ = "Autosave failed: project root could not be resolved";
            return false;
        }
        directory = editorAutosaveDirectory(*activeProjectWorkspace_);
        (void)std::filesystem::create_directories(directory, error);
        if (error) {
            authoringFeedback_ = "Autosave failed: cache directory could not be created";
            return false;
        }
        auto resolved = std::filesystem::weakly_canonical(directory, error);
        if (error || !pathIsSameOrDescendant(resolved, physicalProject)) {
            authoringFeedback_ = "Autosave failed: cache path escaped the project root";
            return false;
        }
        physicalDirectory = std::move(resolved);
        return true;
    };
    const auto writeBackup = [&](Tina::Editor::EditorDocumentKey key,
                                std::span<const std::byte> bytes) {
        const std::string stem = autosaveStem(key);
        if (stem.empty() || !prepareDirectory()) return false;
        const auto path = directory / stem;
        std::error_code canonicalError;
        const auto physicalPath =
            std::filesystem::weakly_canonical(path, canonicalError);
        if (canonicalError ||
            !pathIsSameOrDescendant(physicalPath.parent_path(), physicalDirectory)) {
            authoringFeedback_ = "Autosave failed: document key escaped the cache";
            return false;
        }
        auto status = Tina::Core::writeFile(
            pathToUtf8(path), bytes,
            Tina::Core::WriteFileConfig{.atomicReplace = true, .createParents = true});
        if (!status) {
            authoringFeedback_ = "Autosave failed: ";
            authoringFeedback_ += status.error().message;
            return false;
        }
        return true;
    };
    const auto consider = [&](Tina::Editor::EditorDocumentKey key, auto writeIfDirty) {
        auto* session = findDocumentSession(key);
        if (session == nullptr) return;
        const auto lastWrite = session->autosaveLastWrite;
        const auto elapsed = Tina::Core::durationBetween(
            lastWrite != Tina::Core::MonotonicTimePoint{} ? lastWrite : autosaveEpoch_, now);
        if (elapsed.count() + 0.001 >= intervalSeconds && writeIfDirty(*session)) {
            session->autosaveLastWrite = now;
        }
    };
    const auto considerBytes = [&](Tina::Editor::EditorDocumentKey key, auto documentBytes) {
        consider(key, [&](const WorkspaceSessionState& session) {
            const std::span<const std::byte> bytes = documentBytes();
            return !bytes.empty() &&
                   (!session.savedBaseline.captured ||
                    !baselineBytesMatch(session.savedBaseline.primaryBytes, bytes)) &&
                   writeBackup(key, bytes);
        });
    };
    const auto resolveDocument = [this](const auto& resident,
                                        Tina::Editor::EditorDocumentKey owner,
                                        Tina::Editor::EditorDocumentKey key) {
        if (owner == key) return &resident;
        const auto* suspended = std::as_const(*this).findSuspendedAuthoringDocument(key);
        using Document = std::remove_cvref_t<decltype(resident)>;
        return suspended ? std::get_if<Document>(&suspended->document) : nullptr;
    };

    using Tina::Editor::EditorDocumentKind;
    considerBytes({.kind = EditorDocumentKind::World2D}, [&] {
        return workspaceSessionDocumentBytes(WorkspaceMode::World2D);
    });
    considerBytes({.kind = EditorDocumentKind::World3D}, [&] {
        return workspaceSessionDocumentBytes(WorkspaceMode::World3D);
    });
    for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (tab == nullptr || !tab->key.assetId) continue;
        const auto key = tab->key;
        if (key.kind == EditorDocumentKind::Fx2D) {
            considerBytes(key, [&]() -> std::span<const std::byte> {
                const auto* document = resolveDocument(fx2DDocument_, fx2DDocumentOwnerKey_, key);
                return document ? document->payloadBytes() : std::span<const std::byte>{};
            });
        } else if (key.kind == EditorDocumentKind::SpriteAnimation2D) {
            consider(key, [&](const WorkspaceSessionState& session) {
                const auto* document = resolveDocument(
                    spriteAnimationDocument_, spriteAnimationDocumentOwnerKey_, key);
                if (!document || savedBaselineMatches(session.savedBaseline, *document)) {
                    return false;
                }
                // The payload's frame indices need the cooked Sprite dependency table.
                auto backup = document->cookPreview(session.targetPlatform);
                if (!backup) {
                    authoringFeedback_ = "Animation autosave failed: ";
                    authoringFeedback_ += backup.error().message;
                    return false;
                }
                if (backup->assetId != key.assetId ||
                    backup->cookedBytes.size() > autosaveMaximumBytes()) {
                    authoringFeedback_ = "Animation autosave failed: invalid clip ID or backup size";
                    return false;
                }
                return writeBackup(key, backup->cookedBytes);
            });
        }
    }
}

auto EditorWorkspaceState::clearDocumentAutosave(
    Tina::Editor::EditorDocumentKey key) noexcept -> void
{
    if (!activeProjectWorkspace_.has_value()) {
        return;
    }
    const std::string stem = autosaveStem(key);
    if (stem.empty()) {
        return;
    }
    const auto path = editorAutosaveDirectory(*activeProjectWorkspace_) / stem;
    std::error_code removeError;
    (void)std::filesystem::remove(path, removeError);
    if (auto* session = findDocumentSession(key)) {
        session->autosaveLastWrite = {};
    }
}

auto EditorWorkspaceState::queueAutosaveRestoreScan() noexcept -> void
{
    if (pendingAutosaveRestoreKey_ || !activeProjectWorkspace_.has_value() ||
        options_.autoDemo || !editorSettings_.autosaveEnabled) {
        return;
    }
    const auto directory = editorAutosaveDirectory(*activeProjectWorkspace_);
    const auto consider = [&](Tina::Editor::EditorDocumentKey key) {
        auto* session = findDocumentSession(key);
        if (session == nullptr || session->autosaveRestoreChecked) return false;
        const std::string stem = autosaveStem(key);
        if (stem.empty()) return false;
        // A freshly opened session checks disk once. Switching to an existing
        // tab must not offer the backup written during this editing session.
        session->autosaveRestoreChecked = true;
        const auto autosavePath = directory / stem;
        std::error_code existsError;
        if (!std::filesystem::is_regular_file(
                std::filesystem::symlink_status(autosavePath, existsError))) {
            return false;
        }
        if (session->hasDocumentPath()) {
            const auto documentPath = std::filesystem::u8path(
                session->documentPathUtf8.begin(), session->documentPathUtf8.end());
            if (!fileIsNewer(autosavePath, documentPath)) {
                return false;
            }
        }
        pendingAutosaveRestoreKey_ = key;
        return true;
    };
    using Tina::Editor::EditorDocumentKind;
    if (consider({.kind = EditorDocumentKind::World2D}) ||
        consider({.kind = EditorDocumentKind::World3D})) {
        return;
    }
    for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (tab && (tab->key.kind == EditorDocumentKind::Fx2D ||
                    tab->key.kind == EditorDocumentKind::SpriteAnimation2D) &&
            consider(tab->key)) {
            return;
        }
    }
}

auto EditorWorkspaceState::processPendingAutosaveRestore(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingAutosaveRestoreKey_.has_value() || autosaveRestoreDialogVisible_) {
        return Tina::Core::success();
    }
    if (!documentTabs_.find(*pendingAutosaveRestoreKey_)) {
        pendingAutosaveRestoreKey_.reset();
        queueAutosaveRestoreScan();
        return Tina::Core::success();
    }
    if (pendingDirtyCloseKey_.has_value() || pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingProjectAssetRemoveConfirmation_.has_value() ||
        spriteAssetPickerVisible_) {
        return Tina::Core::success();
    }
    return showAutosaveRestoreModal(tree);
}

auto EditorWorkspaceState::showAutosaveRestoreModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingAutosaveRestoreKey_.has_value()) {
        return Tina::Core::success();
    }
    const auto index = documentTabs_.find(*pendingAutosaveRestoreKey_);
    const auto* tab = index ? documentTabs_.tab(*index) : nullptr;
    std::string message = "A newer autosave exists for ";
    if (tab != nullptr) message += tab->title;
    else message += "the document";
    message += ". Restore it, or discard the backup?";
    if (auto status = tree.setText(autosaveRestoreMessage_, message); !status) {
        return status;
    }
    if (auto status = tree.openDialog(autosaveRestoreDialog_.modal); !status) {
        return status;
    }
    autosaveRestoreDialogVisible_ = true;
    pendingAutosaveRestoreDialogFocus_ = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideAutosaveRestoreModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (auto status = tree.dismissDialog(autosaveRestoreDialog_.modal); !status) {
        return status;
    }
    pendingAutosaveRestoreDialogFocus_ = false;
    autosaveRestoreDialogVisible_ = false;
    pendingAutosaveRestoreKey_.reset();
    return Tina::Core::success();
}

auto EditorWorkspaceState::confirmAutosaveRestore(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto finishRestore = [&]() {
        auto status = hideAutosaveRestoreModal(tree);
        if (status) queueAutosaveRestoreScan();
        return status;
    };
    if (!pendingAutosaveRestoreKey_.has_value() ||
        !activeProjectWorkspace_.has_value()) {
        return finishRestore();
    }
    const auto key = *pendingAutosaveRestoreKey_;
    const auto tabIndex = documentTabs_.find(key);
    const std::string stem = autosaveStem(key);
    if (!tabIndex || stem.empty()) {
        authoringFeedback_ = "Autosave restore skipped: document tab is no longer open";
        return finishRestore();
    }
    const auto path = editorAutosaveDirectory(*activeProjectWorkspace_) / stem;
    auto bytes = Tina::Core::readFile(
        pathToUtf8(path), Tina::Core::ReadFileConfig{.maxBytes = autosaveMaximumBytes(),
                                                    .memoryResource = std::pmr::new_delete_resource()});
    if (!bytes) {
        authoringFeedback_ = "Autosave restore failed: ";
        authoringFeedback_ += bytes.error().message;
        return finishRestore();
    }
    const auto resolveDocument = [&](auto& resident, Tina::Editor::EditorDocumentKey owner) {
        if (owner == key) return &resident;
        auto* suspended = findSuspendedAuthoringDocument(key);
        using Document = std::remove_reference_t<decltype(resident)>;
        return suspended ? std::get_if<Document>(&suspended->document) : nullptr;
    };
    const auto missingDocument = [] {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::DocumentTabNotFound,
                                   "Autosave target has no matching authoring document");
    };
    Tina::Core::Status loaded = Tina::Core::success();
    bool refreshPreview = false;
    bool refreshAnimation = false;
    bool dirty = true;
    switch (key.kind) {
    case Tina::Editor::EditorDocumentKind::World2D: {
        auto* target = resolveDocument(document_, world2DDocumentOwnerKey_);
        if (target) loaded = target->loadSnapshot(*bytes);
        else loaded = missingDocument();
        refreshPreview = target == &document_ && workspaceMode_ == WorkspaceMode::World2D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::World3D: {
        auto* target = resolveDocument(document3D_, world3DDocumentOwnerKey_);
        if (target) loaded = target->loadPayload(*bytes);
        else loaded = missingDocument();
        refreshPreview = target == &document3D_ && workspaceMode_ == WorkspaceMode::World3D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D: {
        auto* target = resolveDocument(spriteAnimationDocument_, spriteAnimationDocumentOwnerKey_);
        const auto* session = findDocumentSession(key);
        if (!target || !session) {
            loaded = missingDocument();
            break;
        }
        auto cooked = Tina::AssetFormat::parseCookedAssetView(*bytes);
        if (!cooked) {
            loaded = Tina::Core::failure(std::move(cooked.error()));
            break;
        }
        if (cooked->header().assetId != key.assetId) {
            loaded = Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                         "Animation autosave belongs to another clip");
            break;
        }
        loaded = target->loadCookedAsset(*bytes);
        if (!loaded) break;
        dirty = !savedBaselineMatches(session->savedBaseline, *target);
        refreshAnimation = target == &spriteAnimationDocument_;
        refreshPreview = refreshAnimation && workspaceMode_ == WorkspaceMode::World2D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::Fx2D: {
        auto* target = resolveDocument(fx2DDocument_, fx2DDocumentOwnerKey_);
        if (!target) {
            loaded = missingDocument();
            break;
        }
        auto parsed = Tina::AssetFormat::parseFx2DPayloadBytes(*bytes);
        if (!parsed) {
            loaded = Tina::Core::failure(std::move(parsed.error()));
            break;
        }
        auto restored = Tina::Editor::Fx2DAuthoringDocument::Create(
            *parsed, target->config());
        if (!restored) {
            loaded = Tina::Core::failure(std::move(restored.error()));
            break;
        }
        *target = std::move(*restored);
        if (target == &fx2DDocument_) {
            fxPreview_.reset();
            fxPreviewRevision_ = 0;
            refreshPreview = fxEditingContext();
        }
        break;
    }
    default:
        loaded = Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Autosave restore is not available for this document kind");
        break;
    }
    if (!loaded) {
        authoringFeedback_ = "Autosave restore rejected: ";
        authoringFeedback_ += loaded.error().message;
        return finishRestore();
    }
    if (auto status = documentTabs_.setDirty(*tabIndex, dirty); !status) return status;
    authoringFeedback_ = dirty ? "Autosave restored; save the document to keep the recovery"
                               : "Autosave matches the saved document";
    if (auto status = finishRestore(); !status) {
        return status;
    }
    if (refreshAnimation) {
        animationPreview_.resetAnimator();
        animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
        animationSelectedEventIndex_ = 0U;
        counters_.animationCookPreviewBytes = bytes->size();
        if (auto status = rebuildAnimationAnimator(); !status) {
            animationPreview_.resetAnimator();
            previewAssetBindingsRefreshPending_ = true;
            authoringFeedback_ += " | Animation preview rebuild pending";
        }
    }
    if (refreshPreview) {
        if (auto preview = validateRuntimePreview(); !preview) {
            previewAssetBindingsRefreshPending_ = true;
            authoringFeedback_ += " | Preview rebuild pending";
        }
        hierarchyRefreshPending_ = true;
    }
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::confirmAutosaveDiscard(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (pendingAutosaveRestoreKey_.has_value()) {
        clearDocumentAutosave(*pendingAutosaveRestoreKey_);
        authoringFeedback_ = "Autosave discarded";
    }
    if (auto status = hideAutosaveRestoreModal(tree); !status) {
        return status;
    }
    queueAutosaveRestoreScan();
    return refreshAuthoringUi(tree);
}

} // namespace Tina::EditorApp::WorkspaceInternal
