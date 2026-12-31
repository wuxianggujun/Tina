#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>

#include <cmath>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

constexpr float ImportQueuedProgress = 0.05F;
constexpr float ImportPreparingProgress = 0.20F;
constexpr float ImportCopyingProgress = 0.50F;
constexpr float ImportCookingProgress = 0.75F;
constexpr float ImportReadyToCommitProgress = 1.0F;

// The preview reads the live owners. Keep the previous pair available until
// both documents, their save sessions and any required preview have succeeded.
template<class Document>
struct PinnedDocumentUpdate final {
    Document& current;
    bool& placeholder;
    WorkspaceSessionState& session;
    std::optional<Document> candidate{};
    bool candidatePlaceholder = false;
    WorkspaceSessionState candidateSession{};

    void exchange() noexcept
    {
        if (!candidate) return;
        std::swap(current, *candidate);
        std::swap(placeholder, candidatePlaceholder);
        std::swap(session, candidateSession);
    }
};

// The import metadata uses Source-relative paths. Only the two active Catalog
// markers contain absolute paths. Copying the actual packages preserves stable
// media IDs, sidecars and authored assets that have no import unit at all.
struct TemporaryProjectCopy final {
    std::filesystem::path from;
    std::filesystem::path to;
    std::filesystem::path sourceCatalog;
    std::filesystem::path authoringCatalog;
    std::stop_token stop;

    [[nodiscard]] Tina::Core::Status operator()() const
    try {
        namespace fs = std::filesystem;
        using Tina::EditorApp::Detail::EditorSourceFileStamp;
        using Tina::EditorApp::Detail::sourceFileStamp;
        const auto sourceCache = from / ".tina" / "cache" / "source-import";
        const auto editCache = from / ".tina" / "cache" / "authoring";
        const auto sourcePointer = sourceCache / "active-catalog.path";
        const auto editPointer = sourceCatalog.empty() ? editCache / "active-catalog.path"
                                                       : sourceCatalog.parent_path() / "authoring-catalog.path";
        const auto destination = [&](const fs::path& path) { return to / path.lexically_relative(from); };
        if (auto status = validatePhysicalProjectDirectory(from, "temporaryProject"); !status) return status;
        if (auto status = validatePhysicalProjectDirectory(to, "savedProject"); !status) return status;
        if ((!sourceCatalog.empty() && sourceCatalog.parent_path().parent_path() != sourceCache / "stages") ||
            (!authoringCatalog.empty() && authoringCatalog.parent_path().parent_path() != editCache / "stages") ||
            pathIsSameOrDescendant(fs::canonical(to), fs::canonical(from))) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Project copy paths do not match the expected project layout");
        }
        // Keep the original and the copy independently identifiable. A failed
        // save must never remove a file somebody replaced at the destination.
        struct SavedFile final {
            fs::path output;
            EditorSourceFileStamp stamp;
            std::optional<EditorSourceFileStamp> original;
        };
        struct SavedDirectory final {
            fs::path input;
            fs::file_time_type modified;
        };
        std::vector<SavedFile> files;
        std::vector<SavedDirectory> directories{{from, fs::last_write_time(from)}};
        std::vector<fs::path> created{to / "Source", to / "Catalog"};
        const auto targetTools = to / ".tina";
        const auto pendingSave = targetTools / PendingProjectSaveFile;
        bool ownsTargetTools = false;
        std::optional<EditorSourceFileStamp> pendingStamp;
        const auto matches = [](const fs::path& path, const EditorSourceFileStamp& expected) {
            const auto actual = sourceFileStamp(path);
            return actual && *actual == expected;
        };
        auto rollback = Tina::Core::makeScopeExit([&]() noexcept {
            for (auto it = files.rbegin(); it != files.rend(); ++it) {
                try {
                    if (matches(it->output, it->stamp)) fs::remove(it->output);
                } catch (...) {}
            }
            for (auto it = created.rbegin(); it != created.rend(); ++it) {
                try {
                    if (validatePhysicalProjectDirectory(*it, "savedProjectDirectory") && fs::is_empty(*it))
                        fs::remove(*it);
                } catch (...) {}
            }
            // Keep the recovery path if a partial source or Catalog survived.
            // Remove the marker last so a second interruption remains visible.
            try {
                if (!ownsTargetTools || !validatePhysicalProjectDirectory(targetTools, "savedProjectTools")) return;
                if (pendingStamp && matches(pendingSave, *pendingStamp) &&
                    !fs::exists(fs::symlink_status(to / "Source")) &&
                    !fs::exists(fs::symlink_status(to / "Catalog"))) fs::remove(pendingSave);
                if (fs::is_empty(targetTools)) fs::remove(targetTools);
            } catch (...) {}
        });
        // Open must never adopt a partially copied Catalog. This path is for
        // manual recovery only. No operation follows a path read from it.
        if (!fs::create_directory(targetTools)) return Tina::Core::failure(
            Tina::Core::CoreErrorCode::AlreadyExists, "Project destination changed before copying");
        ownsTargetTools = true;
        const auto recoveryRoot = pathToUtf8(from);
        if (auto status = Tina::Core::writeFile(pathToUtf8(pendingSave), std::as_bytes(std::span{recoveryRoot}),
                                               {.createParents = false}); !status) return status;
        auto markerStamp = sourceFileStamp(pendingSave);
        if (!markerStamp) return Tina::Core::failure(std::move(markerStamp.error()));
        pendingStamp = *markerStamp;
        for (fs::recursive_directory_iterator it{from}, end; it != end; ++it) {
            if (stop.stop_requested()) return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io, "Project save cancelled");
            const auto& input = it->path();
            if (input == sourceCache / "import.lock") continue;
            if (input == sourceCache / "pending-import") {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                    "Resolve the interrupted import before copying the project");
            }
            const auto output = destination(input);
            const auto state = it->symlink_status();
            if (fs::is_directory(state)) {
                if (auto status = validatePhysicalProjectDirectory(input, "temporaryProjectDirectory");
                    !status) return status;
                if ((input.parent_path() == sourceCache / "stages" && input != sourceCatalog.parent_path()) ||
                    (input.parent_path() == editCache / "stages" && input != authoringCatalog.parent_path())) {
                    it.disable_recursion_pending();
                    continue;
                }
                directories.push_back({input, fs::last_write_time(input)});
                if (input == from / "Source" || input == from / "Catalog" || output == targetTools) {
                    if (auto status = validatePhysicalProjectDirectory(output, "savedProjectDirectory");
                        !status) return status;
                } else {
                    if (!fs::create_directory(output)) return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::AlreadyExists, "Project save directory already exists");
                    created.push_back(output);
                }
                continue;
            }
            if (!Tina::EditorApp::Detail::isPhysicalImportFile(input, state)) return Tina::Core::failure(
                Tina::Core::CoreErrorCode::InvalidArgument, "Project save requires physical files");
            if ((input.parent_path() == sourceCatalog.parent_path() ||
                 input.parent_path() == authoringCatalog.parent_path()) &&
                (input.filename() == "pending-owner" || input.filename() == "ingress.part")) continue;
            if (input == sourcePointer || input == editPointer || input == editCache / "active-catalog.path") continue;
            auto original = sourceFileStamp(input);
            if (!original) return Tina::Core::failure(std::move(original.error()));
            if (!fs::copy_file(input, output)) return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Io, "Could not copy project file");
            auto copied = sourceFileStamp(output);
            if (!copied) return Tina::Core::failure(std::move(copied.error()));
            files.push_back({output, *copied, *original});
            if (original->size != copied->size || !matches(input, *original)) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project file changed during copy");
            }
        }
        // A file copied early in a large batch may have changed while the
        // other files were copying. Check both sides before selecting a stage.
        for (const auto& directory : directories) {
            if (stop.stop_requested()) return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project save cancelled");
            if (!validatePhysicalProjectDirectory(directory.input, "temporaryProjectDirectory") ||
                !validatePhysicalProjectDirectory(destination(directory.input), "savedProjectDirectory") ||
                fs::last_write_time(directory.input) != directory.modified) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project directory changed during copy");
            }
        }
        for (const auto& file : files) {
            if (stop.stop_requested()) return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project save cancelled");
            const auto original = from / file.output.lexically_relative(to);
            if (!file.original || !matches(original, *file.original) || !matches(file.output, file.stamp)) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project file changed before save completed");
            }
        }
        const auto writeMarker = [&](const fs::path& marker, const fs::path& catalog) -> Tina::Core::Status {
            if (catalog.empty()) return Tina::Core::success();
            const auto path = destination(marker);
            const auto root = pathToUtf8(destination(catalog).lexically_normal());
            if (root.size() > 4096U) return Tina::Core::failure(
                Tina::Core::CoreErrorCode::CapacityExceeded, "Saved Catalog path exceeds the reopen limit");
            if (fs::exists(fs::symlink_status(path))) return Tina::Core::failure(
                Tina::Core::CoreErrorCode::AlreadyExists, "Project destination changed during save");
            if (auto status = Tina::Core::writeFile(pathToUtf8(path), std::as_bytes(std::span{root}),
                                                    {.createParents = false}); !status) return status;
            auto stamp = sourceFileStamp(path);
            if (!stamp) return Tina::Core::failure(std::move(stamp.error()));
            files.push_back({path, *stamp, std::nullopt});
            return Tina::Core::success();
        };
        if (stop.stop_requested()) return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project save cancelled");
        if (!matches(pendingSave, *pendingStamp)) return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Io, "Project save marker changed during copy");
        if (auto status = writeMarker(editPointer, authoringCatalog); !status) return status;
        if (auto status = writeMarker(sourcePointer, sourceCatalog); !status) return status;
        if (!matches(pendingSave, *pendingStamp) || !fs::remove(pendingSave)) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Project save marker changed during copy");
        }
        rollback.release();
        return Tina::Core::success();
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io, "Temporary project copy failed"};
        error.setNativeCode(exception.code().value());
        error.addContext("file", pathToUtf8(exception.path1()));
        return Tina::Core::failure(std::move(error));
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Project copy allocation failed");
    }
};

[[nodiscard]] constexpr EditorIcon projectAssetIcon(
    Tina::AssetFormat::AssetKind kind) noexcept
{
    using Kind = AssetFormat::AssetKind;
    switch (kind) {
    case Kind::Texture2D:
    case Kind::Sprite: return EditorIcon::Sprite;
    case Kind::Tileset:
    case Kind::TileMap:
    case Kind::TileMapChunk: return EditorIcon::TileMap;
    case Kind::StaticMesh: return EditorIcon::Mesh;
    case Kind::SkinnedMesh: return EditorIcon::SkinnedMesh;
    case Kind::Prefab:
    case Kind::Prefab2D: return EditorIcon::Prefab;
    case Kind::AudioClip: return EditorIcon::AudioPlayer;
    case Kind::AnimationClip3D:
    case Kind::SpriteAnimationClip: return EditorIcon::AnimatedSprite;
    case Kind::EnvironmentMap: return EditorIcon::World;
    case Kind::NavigationGrid2D: return EditorIcon::Navigation;
    case Kind::Fx2D: return EditorIcon::Emitter;
    case Kind::Material: return EditorIcon::Paint;
    case Kind::Shader: return EditorIcon::Cook;
    default: return EditorIcon::Scene;
    }
}

} // namespace

Core::AssetId EditorWorkspaceState::selectedProjectAssetTarget() const noexcept
{
    // The model retains a hidden selection for restoring filters. Only a
    // published, visible row can be targeted by a selection-based command.
    if (projectBrowserUiRefreshPending_ || projectAssetSelectionSyncPending_ ||
        !observedProjectAssetSelectionIndex_ ||
        observedProjectAssetSelectionIndex_ != projectAssets_.selectedVisibleIndex()) return {};
    const auto* asset = projectAssets_.selectedItem();
    return asset ? asset->assetId : Core::AssetId{};
}

auto EditorWorkspaceState::projectAssetCommandTarget(Core::AssetId id) const noexcept
    -> ProjectAssetCommandTarget
{
    if (!id) return {};
    const auto* asset = projectAssets_.inspectorSnapshot(id);
    if (!asset) return {};
    const bool mapped = sourceImportUnitForAsset(id) != nullptr;
    // Keep menu and palette queries in memory. Verify ownership against the
    // source manifest before actually removing anything from the editing snapshot.
    const bool localTileset = !mapped && asset->sourcePathUtf8.empty() &&
        asset->assetKind == AssetFormat::AssetKind::Tileset && !assetResources_.authoringCatalogRootUtf8.empty() &&
        asset->dependencies.size() == 1U && asset->dependencies.front().expectedKind == AssetFormat::AssetKind::Texture2D &&
        asset->dependencies.front().flags == AssetFormat::DependencyFlags::Required;
    return {.id = id, .hasSourcePath = !asset->sourcePathUtf8.empty(),
            .mapped = mapped, .renameable = mapped && projectAssetSupportsSourceRename(id),
            .localTileset = localTileset};
}

auto EditorWorkspaceState::projectAssetCommandAvailability(
    EditorCommand command, const ProjectAssetCommandTarget& target) const noexcept -> CommandAvailability
{
    if (!target.id) return {.reason = "Select a visible Project Asset"};
    switch (command) {
    case EditorCommand::BindTileset:
        return tilesetBindingAvailability();
    case EditorCommand::CopyProjectAssetId:
    case EditorCommand::CopyProjectAssetSourcePath:
    case EditorCommand::LocateProjectAssetSource:
        if (command != EditorCommand::CopyProjectAssetId && !target.hasSourcePath) {
            return {.reason = "This asset has no source file"};
        }
        if (command == EditorCommand::LocateProjectAssetSource) {
            if (!shellReveal_) return {.reason = "This platform has no file-manager reveal"};
        } else if (!clipboard_) {
            return {.reason = "This platform has no clipboard"};
        }
        break;
    case EditorCommand::RenameSelectedProjectAsset:
    case EditorCommand::ReimportSelectedProjectAsset:
    case EditorCommand::RemoveSelectedProjectAsset:
        if (!activeProjectWorkspace_) return {.reason = "Open a project first"};
        if (projectCatalogOperationPending()) return {.reason = "Finish the current import"};
        if (command == EditorCommand::RemoveSelectedProjectAsset && target.localTileset) break;
        if (!target.mapped) return {.reason = "This asset has no source import"};
        if (command == EditorCommand::RenameSelectedProjectAsset && !target.renameable) {
            return {.reason = "Select a source texture or audio clip"};
        }
        break;
    default:
        break;
    }
    return {.enabled = true};
}

Core::Status EditorWorkspaceState::updateProjectAssetContextMenu(PrimaryWindowUITreeUpdater& tree)
{
    auto open = tree.isMenuOpen(projectAssetContextMenu_);
    if (!open) return Core::failure(std::move(open.error()));
    const auto hit = std::exchange(pendingProjectAssetContextHit_, Core::AssetId{});
    const bool dismiss = std::exchange(dismissProjectAssetMenu_, false);
    if (!*open || dismiss) {
        projectAssetMenuTarget_.reset();
        return *open ? tree.setMenuOpen(projectAssetContextMenu_, false) : Core::success();
    }
    const bool busy = projectCatalogOperationPending();
    if (hit || !projectAssetMenuTarget_) {
        projectAssetMenuTarget_ = projectAssetCommandTarget(hit ? hit : selectedProjectAssetTarget());
        if (!projectAssetMenuTarget_->id) {
            projectAssetMenuTarget_.reset();
            return tree.setMenuOpen(projectAssetContextMenu_, false);
        }
    } else if (busy == projectAssetMenuBusy_) {
        return Core::success();
    }
    projectAssetMenuBusy_ = busy;
    for (const auto& [item, command] : projectAssetContextBindings()) {
        const auto availability = command == EditorCommand::NewProjectAssetFolder
            ? commandPaletteAvailability(command)
            : projectAssetCommandAvailability(command, *projectAssetMenuTarget_);
        if (auto status = tree.setEnabled(item, availability.enabled); !status) return status;
    }
    return Core::success();
}

void EditorWorkspaceState::resetProjectAssetInteraction() noexcept
{
    projectAssetPointerCount_ = 0;
    projectAssetClick_.reset();
    // The router still owns capture until release/cancel. Retire the old
    // asset immediately so no further movement can act on its replacement.
    if (projectAssetDragAssetId_) clearProjectAssetDrag();
    preserveNodeInspectorOnProjectAssetSelection_ = false;
    // A replacement Catalog may contain the same ID at the same row.
    // Invalidate its old actions before publishing the new selection.
    if (pendingEditorCommand_ && pendingEditorCommand_->assetId) pendingEditorCommand_.reset();
    commandPaletteAsset_ = {};
    pendingProjectAssetContextHit_ = {};
    projectAssetMenuTarget_.reset();
    dismissProjectAssetMenu_ = true;
}

auto EditorWorkspaceState::refreshProjectAssetCollection(
    Tina::PrimaryWindowUITreeUpdater& tree, std::string_view feedback)
    -> Tina::Core::Status
{
    resetProjectAssetInteraction();
    observedProjectAssetSelectionIndex_.reset();
    projectAssetItemsDirty_ = true;
    if (auto status = tree.clearVirtualGridViewSelection(projectAssetList_); !status) {
        return status;
    }
    if (projectAssets_.visibleItemCount() != 0U) {
        projectAssetSelectionSyncPending_ = true;
        // A collection refresh (import finished, filter changed, folder added) is
        // not a request to inspect an asset. Stealing the Inspector from a
        // selected scene node would hide the resource slot the user is about to
        // assign into, so the node context wins unless the Asset Inspector was
        // already the active context or there is no node selected.
        const bool nodeSelected =
            sceneDocumentActive() &&
            stableEntityIdForHierarchyItem(selectionKey_) != 0U;
        assetInspectorActive_ = !tileMapEditingContext() && (assetInspectorActive_ || !nodeSelected);
        preserveNodeInspectorOnProjectAssetSelection_ = !assetInspectorActive_;
    } else {
        projectAssetSelectionSyncPending_ = false;
        projectAssetRevealTarget_ = {};
        assetInspectorActive_ = false;
    }
    synchronizeViewportSelectionFromHierarchy();
    if (!feedback.empty()) {
        authoringFeedback_.assign(feedback);
    }
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::updateProjectAssetSearch(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    auto activation = tree.takeVirtualGridViewActivation(projectAssetList_);
    if (!activation) {
        return Tina::Core::failure(std::move(activation.error()));
    }
    auto text = tree.text(projectAssetSearchInput_);
    if (!text) {
        return Tina::Core::failure(std::move(text.error()));
    }
    if (*text != projectAssets_.searchQuery()) {
        if (auto status = projectAssets_.setSearchQuery(*text); !status) {
            return status;
        }
        return refreshProjectAssetCollection(tree, {});
    }
    if (!activation->hasValue() || projectBrowserUiRefreshPending_ ||
        projectAssetSelectionSyncPending_ || pendingProjectAssetViewMode_ || !authoringEnabled()) {
        return Tina::Core::success();
    }
    auto selection = tree.virtualGridViewSelection(projectAssetList_);
    if (!selection) {
        return Tina::Core::failure(std::move(selection.error()));
    }
    const auto index = static_cast<Tina::Core::usize>(activation->logicalIndex);
    if (selection->key == activation->key && selection->logicalIndex == activation->logicalIndex &&
        projectAssets_.visibleItemStableKey(index) == activation->key) {
        if (const auto* asset = projectAssets_.visibleItem(index)) {
            queueEditorCommand(EditorCommand::OpenSelectedProjectAsset, asset->assetId);
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshProjectAssetUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    const auto total = projectAssets_.itemCount();
    const auto shown = projectAssets_.visibleItemCount();
    const auto count = shown == total ? std::format("{} item{}", total, total == 1U ? "" : "s")
                                      : std::format("{}/{}", shown, total);
    if (auto status = tree.setText(projectAssetCount_, count); !status) {
        return status;
    }
    std::string selectedAssetSummary;
    std::string summaryDetail;
    using ImportState =
        Tina::EditorApp::Detail::EditorSourceImportServiceState;
    const ImportState importState = sourceImportState();
    const bool fileDropPending = !pendingFileDrops_.empty();
    const bool importPending =
        pendingProjectSwitch_.has_value() ||
        sourceImportPublishPending_ ||
        projectBrowserUiRefreshPending_ ||
        previewAssetBindingsRefreshPending_ ||
        !pendingSourceImportFiles_.pathsUtf8.empty() ||
        sourceImportStartPending_ || retrySourceImportPending_ ||
        fileDropPending ||
        sourceImportWorkerActive() ||
        importState == ImportState::Ready;
    std::string_view importProgressSummary = "Preparing project import...";
    std::string_view importStatusLabel = "Preparing";
    float importProgressValue = ImportQueuedProgress;
    if (temporaryProjectCopy_.valid()) {
        importProgressSummary = "Saving project files and Catalog snapshots...";
        importStatusLabel = "Saving";
        importProgressValue = ImportCopyingProgress;
    } else if (sourceImportCleanup_.valid()) {
        importProgressSummary = "Catalog saved. Finishing import...";
        importStatusLabel = "Finishing";
        importProgressValue = ImportReadyToCommitProgress;
    } else if (sourceImportPublication_.valid()) {
        importProgressSummary = "Saving the imported Catalog...";
        importStatusLabel = "Saving";
        importProgressValue = ImportReadyToCommitProgress;
    } else if (sourceImportPublishPending_) {
        importProgressSummary = "Catalog live in memory. Retrying save...";
        importStatusLabel = "Unsaved";
    } else if (fileDropPending && importState == ImportState::Idle) {
        importProgressSummary = "File drop queued; waiting for the Editor to become idle...";
        importStatusLabel = "Drop queued";
    } else if (importState == ImportState::Ready) {
        importProgressSummary = sourceImportDirtyGateReported_
            ? "Unsaved edits. Cancel import to save them."
            : "Import ready. Committing Catalog...";
        importStatusLabel = sourceImportDirtyGateReported_ ? "Waiting" : "Committing";
        importProgressValue = ImportReadyToCommitProgress;
    } else if (sourceImportWorkerActive()) {
        using ImportPhase =
            Tina::EditorApp::Detail::EditorSourceImportPhase;
        switch (sourceImportPhase()) {
        case ImportPhase::Preparing:
            importProgressSummary = "Preparing resource batch...";
            importStatusLabel = "Preparing";
            importProgressValue = ImportPreparingProgress;
            break;
        case ImportPhase::Copying:
            importProgressSummary = "Copying resources in background...";
            importStatusLabel = "Copying";
            importProgressValue = ImportCopyingProgress;
            break;
        case ImportPhase::Cooking:
            importProgressSummary = "Cooking and validating resources...";
            importStatusLabel = "Cooking";
            importProgressValue = ImportCookingProgress;
            break;
        case ImportPhase::Cancelling:
            importProgressSummary = "Cancelling import. Keeping current resources...";
            importStatusLabel = "Cancelling";
            break;
        case ImportPhase::ReadyToCommit:
            importProgressSummary = "Import ready; committing Catalog...";
            importStatusLabel = "Committing";
            importProgressValue = ImportReadyToCommitProgress;
            break;
        case ImportPhase::Idle:
        case ImportPhase::Failed:
            importProgressSummary = "Importing resources...";
            importStatusLabel = "Importing";
            break;
        }
    }
    if (importPending) {
        selectedAssetSummary = importStatusLabel;
    } else if (sourceImportLastFailed_) {
        // The red callout below is the only actionable failure surface. Keep
        // the compact summary a recovery/state hint instead of repeating the
        // same error announcement in the Project Assets header.
        selectedAssetSummary = "Catalog remains available";
    } else if (projectAssets_.selectedAssetId().has_value() &&
               projectAssets_.selectedItem() == nullptr) {
        selectedAssetSummary = "Selection hidden by filters";
    } else if (projectAssets_.visibleItemCount() == 0U) {
        if (!projectAssets_.searchQuery().empty()) {
            selectedAssetSummary = "No assets match this search";
        } else if (projectAssets_.itemCount() == 0U &&
                   (assetResources_.projectCatalogConfigured ||
                    assetResources_.testFixtureCatalog)) {
            selectedAssetSummary = "Catalog is empty; import files to add resources";
        } else if (assetResources_.projectCatalogConfigured ||
                   assetResources_.testFixtureCatalog) {
            selectedAssetSummary = "No assets match this type filter";
        } else {
            selectedAssetSummary = "No project open";
        }
    } else if (const auto* asset = projectAssets_.selectedItem(); asset != nullptr) {
        selectedAssetSummary = projectAssets_.visibleItemLabel(*projectAssets_.selectedVisibleIndex());
        const auto kind = Editor::projectAssetKindLabel(asset->assetKind);
        if (asset->displayName != kind) {
            selectedAssetSummary += "  ·  ";
            selectedAssetSummary += kind;
        }
        const auto bytes = asset->cookedFileBytes;
        if (bytes < 1024U) summaryDetail = std::format("{} B", bytes);
        else if (bytes < 1024U * 1024U) summaryDetail = std::format("{:.1f} KiB", static_cast<double>(bytes) / 1024.0);
        else summaryDetail = std::format("{:.1f} MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        selectedAssetSummary = "Select an asset to inspect it";
    }
    if (auto status = tree.setText(projectAssetSummary_, selectedAssetSummary);
        !status) {
        return status;
    }
    if (auto status = tree.setText(projectAssetSummaryDetail_, summaryDetail); !status) return status;
    if (auto status = tree.setText(
            sourceImportCount_, std::to_string(sourceImportUnits_.size()));
        !status) {
        return status;
    }
    const std::string_view projectBreadcrumb = temporaryProjectActive() ? "Temp / Assets"
        : assetResources_.testFixtureCatalog && !assetResources_.projectCatalogConfigured ? "Test / Assets"
        : "Project / Assets";
    if (auto status = tree.setText(projectAssetBreadcrumb_, projectBreadcrumb);
        !status) {
        return status;
    }
    // Auto-demo uses an in-memory fixture Catalog without a project workspace;
    // keep its authored asset surface available while real sessions use the
    // Start Center until a project is opened or created.
    const bool hasActiveProject = activeProjectWorkspace_.has_value();
    const bool showProjectAssets = hasActiveProject || assetResources_.testFixtureCatalog;
    projectAssetToolsLayout_.visibility =
        showProjectAssets ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(projectAssetTools_, projectAssetToolsLayout_); !status) return status;
    projectAssetStartCenterLayout_.visibility =
        showProjectAssets ? UI::UIVisibility::Collapsed : UI::UIVisibility::Visible;
    // Leave spare height to Hierarchy when there is no recent list to scroll.
    const bool hasRecent = editorSettings_.recentProjectCount != 0U;
    projectAssetStartCenterLayout_.flexItem.grow = hasRecent ? 1.0F : 0.0F;
    projectAssetStartCenterLayout_.minMax.minHeight = UI::UILayoutLength::Px(hasRecent ? 152.0F : 116.0F);
    if (auto status = tree.setLayoutStyle(
            projectAssetStartCenter_, projectAssetStartCenterLayout_);
        !status) {
        return status;
    }
    if (auto status = refreshRecentProjectsUi(tree); !status) {
        return status;
    }
    const bool showProjectAssetEmptyState =
        showProjectAssets && projectAssets_.visibleItemCount() == 0U &&
        !importPending && !sourceImportLastFailed_;
    projectAssetListLayout_.visibility =
        showProjectAssets && !showProjectAssetEmptyState
            ? UI::UIVisibility::Visible
            : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            projectAssetList_, projectAssetListLayout_);
        !status) {
        return status;
    }
    projectAssetEmptyStateLayout_.visibility = showProjectAssetEmptyState
        ? UI::UIVisibility::Visible
        : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            projectAssetEmptyState_, projectAssetEmptyStateLayout_);
        !status) {
        return status;
    }
    std::string_view emptyStateTitle = "No resources yet";
    std::string_view emptyStateText = "Import files to add resources.";
    const bool projectAssetFiltersActive = !projectAssets_.searchQuery().empty() ||
        projectAssets_.typeFilter() != Tina::Editor::ProjectAssetTypeFilter::All;
    if (!projectAssets_.searchQuery().empty()) {
        emptyStateTitle = "No matching resources";
        emptyStateText = "Try another search or change the type filter.";
    } else if (projectAssetFiltersActive) {
        emptyStateTitle = "No resources in this view";
        emptyStateText = "Choose another type filter.";
    }
    if (auto status = tree.setText(projectAssetEmptyStateTitle_, emptyStateTitle);
        !status) {
        return status;
    }
    if (auto status = tree.setText(projectAssetEmptyStateText_, emptyStateText);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            projectAssetEmptyStateAction_,
            projectAssetFiltersActive ? "Reset filters" : "Import Files..."); !status) {
        return status;
    }
    projectAssetActivityLayout_.visibility =
        importPending && (!sourceImportPublishPending_ || !sourceImportLastFailed_)
            ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            projectAssetActivity_, projectAssetActivityLayout_);
        !status) {
        return status;
    }
    if (auto status = tree.setText(projectAssetActivityText_, importProgressSummary);
        !status) {
        return status;
    }
    if (projectAssetActivityProgress_.hasValue()) {
        if (auto status = tree.setProgressBarRange(
                projectAssetActivityProgress_, 0.0F, 1.0F);
            !status) {
            return status;
        }
        if (auto status = tree.setProgressBarValue(
                projectAssetActivityProgress_, importProgressValue);
            !status) {
            return status;
        }
    }
    if (auto status = tree.setEnabled(
            cancelSourceImportButton_,
            (temporaryProjectCopy_.valid() || importState == ImportState::Running || importState == ImportState::Ready) &&
                !sourceImportPublishPending_ && !sourceImportCleanup_.valid() && !cancelSourceImportPending_);
        !status) {
        return status;
    }
    const bool rollbackPending = sourceImportTransaction_ && importState == ImportState::Idle;
    const bool showImportError = sourceImportLastFailed_ && (!importPending || sourceImportPublishPending_ || rollbackPending);
    std::string importFailureText = rollbackPending ? "Import rollback pending" :
        sourceImportPublishPending_ ? "Catalog not saved" : "Import failed";
    if (!sourceImportFailureMessageUtf8_.empty()) {
        importFailureText += ": ";
        importFailureText += sourceImportFailureMessageUtf8_;
    }
    if (!sourceImportPublishPending_ && !rollbackPending) importFailureText += ". Previous Catalog preserved.";
    projectAssetImportCalloutLayout_.visibility =
        showImportError ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            projectAssetImportCallout_, projectAssetImportCalloutLayout_);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            projectAssetImportFailureText_, importFailureText);
        !status) {
        return status;
    }
    sourceImportSectionLayout_.visibility = sourceImportUnits_.empty()
                                                ? UI::UIVisibility::Collapsed
                                                : UI::UIVisibility::Visible;
    if (auto status = tree.setLayoutStyle(
            sourceImportSection_, sourceImportSectionLayout_);
        !status) {
        return status;
    }
    sourceImportDetailsLayout_.visibility =
        sourceImportExpanded_ ? UI::UIVisibility::Visible
                              : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            sourceImportDetails_, sourceImportDetailsLayout_);
        !status) {
        return status;
    }
    sourceImportExpandButtonRootLayout_.visibility =
        sourceImportExpanded_ ? UI::UIVisibility::Collapsed
                              : UI::UIVisibility::Visible;
    if (auto status = tree.setLayoutStyle(
            sourceImportExpandButtonRoot_, sourceImportExpandButtonRootLayout_);
        !status) {
        return status;
    }
    sourceImportCollapseButtonRootLayout_.visibility =
        sourceImportExpanded_ ? UI::UIVisibility::Visible
                              : UI::UIVisibility::Collapsed;
    if (auto status = tree.setLayoutStyle(
            sourceImportCollapseButtonRoot_, sourceImportCollapseButtonRootLayout_);
        !status) {
        return status;
    }
    const u32 activeFilter = static_cast<u32>(projectAssets_.typeFilter());
    if (activeFilter >= projectAssetTypeDropdownItems_.size()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor Project Asset type filter is outside the Dropdown model");
    }
    if (auto status = tree.setDropdownSelectedItem(
            projectAssetTypeDropdown_, projectAssetTypeDropdownItems_[activeFilter]);
        !status) {
        return status;
    }
    if (auto status = tree.setText(
            projectAssetTypeDropdown_,
            Tina::Editor::projectAssetTypeFilterLabel(projectAssets_.typeFilter()));
        !status) {
        return status;
    }
    const bool editing = authoringEnabled();
    if (auto status = tree.setEnabled(projectAssetTypeDropdown_, editing); !status) {
        return status;
    }
    for (const auto button : projectAssetViewButtons_) {
        if (auto status = tree.setEnabled(button, editing); !status) {
            return status;
        }
    }
    if (auto status = tree.setEnabled(openProjectAssetButton_,
                                      editing && projectAssets_.selectedItem() != nullptr);
        !status) {
        return status;
    }
    const bool projectLifecycleAvailable = editing && !projectCatalogOperationPending();
    const bool sourceImportAvailable =
        projectLifecycleAvailable && !projectBrowserUiRefreshPending_ && !previewAssetBindingsRefreshPending_;
    const bool sourceImportEditable =
        activeProjectWorkspace_.has_value() && sourceImportAvailable;
    if (auto status = tree.setEnabled(sourceImportGrid_, sourceImportEditable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            removeSourceImportButton_, sourceImportEditable && selectedSourceImportUnit() != nullptr);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(refreshProjectCatalogButton_,
                                      projectLifecycleAvailable && assetResources_.projectCatalogConfigured);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(fileCreateProjectMenuItem_,
                                      projectLifecycleAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(fileOpenProjectMenuItem_,
                                      projectLifecycleAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(projectAssetStartCenterNewButton_,
                                      projectLifecycleAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(projectAssetStartCenterOpenButton_,
                                      projectLifecycleAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(importSourceButton_,
                                      sourceImportAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(fileImportSourceMenuItem_, sourceImportAvailable); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(fileScanSourceMenuItem_, sourceImportEditable); !status) return status;
    if (auto status = tree.setEnabled(filePublishCatalogMenuItem_, sourceImportEditable && !temporaryProjectActive()); !status) return status;
    if (auto status = tree.setMenuItemChecked(fileAutoImportMenuItem_, autoImport_); !status) return status;
    if (auto status = tree.setEnabled(projectAssetStartCenterImportButton_,
                                      sourceImportAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(projectAssetEmptyStateAction_,
                                      projectAssetFiltersActive || sourceImportAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            retrySourceImportButton_,
            activeProjectWorkspace_.has_value() && showImportError && !sourceImportPublication_.valid() &&
                (sourceImportPublishPending_ || sourceImportAvailable));
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            openImportOutputButton_, showImportError);
        !status) {
        return status;
    }
    counters_.projectAssetVisibleItems = projectAssets_.visibleItemCount();
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshRecentProjectsUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    for (u32 index = 0; index < RecentProjectCapacity; ++index) {
        UI::UILayoutStyle layout{};
        layout.size.width = UI::UILayoutLength::Percent(100.0F);
        layout.size.height = UI::UILayoutLength::Px(28.0F);
        layout.flexItem.shrink = 0.0F;
        layout.visibility = index < editorSettings_.recentProjectCount
            ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(recentProjectButtons_[index], layout); !status) {
            return status;
        }
        if (index < editorSettings_.recentProjectCount) {
            if (auto status = tree.setText(
                    recentProjectButtons_[index], editorSettings_.recentProjects[index]); !status) {
                return status;
            }
        }
        if (auto status = tree.setEnabled(
                recentProjectMenuItems_[index], index < editorSettings_.recentProjectCount); !status) {
            return status;
        }
        if (index < editorSettings_.recentProjectCount) {
            if (auto status = tree.setText(
                    recentProjectMenuItems_[index], editorSettings_.recentProjects[index]); !status) {
                return status;
            }
        }
    }
    return Tina::Core::success();
}

void EditorWorkspaceState::rememberRecentProject(std::string_view projectRootUtf8) noexcept
{
    if (projectRootUtf8.empty() ||
        !Tina::Core::isStrictUtf8WithoutNul(projectRootUtf8)) {
        return;
    }
    try {
        u32 existing = editorSettings_.recentProjectCount;
        for (u32 index = 0; index < existing; ++index) {
            if (editorSettings_.recentProjects[index] == projectRootUtf8) {
                existing = index;
                break;
            }
        }
        std::string root(projectRootUtf8);
        const u32 shiftStart = (std::min)(existing, RecentProjectCapacity - 1U);
        for (u32 index = shiftStart; index > 0U; --index) {
            editorSettings_.recentProjects[index] = std::move(editorSettings_.recentProjects[index - 1U]);
        }
        editorSettings_.recentProjects[0] = std::move(root);
        if (existing == editorSettings_.recentProjectCount && existing < RecentProjectCapacity) {
            ++editorSettings_.recentProjectCount;
        }
        if (!sourceImportPathCheckPending() && !counters_.editorSettingsPathConflict) {
            (void)saveEditorSettings(editorSettings_);
        }
    } catch (...) {
    }
}

auto EditorWorkspaceState::projectCatalogOperationPending() const noexcept -> bool
{
    return catalogExport_.valid() || pendingProjectSwitch_ || sourceImportTransaction_ || sourceImportPublishPending_ ||
           catalogRefreshPending_ || sourceImportStartPending_ ||
           retrySourceImportPending_ || !pendingSourceImportFiles_.pathsUtf8.empty() ||
           sourceImportState() != Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle;
}

auto EditorWorkspaceState::processPendingRecentProject() -> Tina::Core::Status
{
    if (!pendingRecentProjectIndex_.has_value()) {
        return Tina::Core::success();
    }
    const u32 index = *pendingRecentProjectIndex_;
    pendingRecentProjectIndex_.reset();
    if (projectCatalogOperationPending() || temporaryProjectActive() || playSessionActive()) {
        authoringFeedback_ = "Finish the current project operation before opening a recent project";
        return Tina::Core::success();
    }
    if (index >= editorSettings_.recentProjectCount) {
        return Tina::Core::success();
    }
    auto workspace = openExistingEditorProjectWorkspace(editorSettings_.recentProjects[index]);
    if (!workspace) {
        editorSettings_.recentProjects[index].clear();
        for (u32 cursor = index; cursor + 1U < editorSettings_.recentProjectCount; ++cursor) {
            editorSettings_.recentProjects[cursor] = std::move(editorSettings_.recentProjects[cursor + 1U]);
        }
        if (editorSettings_.recentProjectCount > 0U) --editorSettings_.recentProjectCount;
        if (!sourceImportPathCheckPending() && !counters_.editorSettingsPathConflict) {
            (void)saveEditorSettings(editorSettings_);
        }
        return reportAuthoringFailure("Recent project is unavailable: ", workspace.error());
    }
    if (auto status = validateEditorProjectProtectedPaths(options_, workspace->projectRootUtf8(), counters_);
        !status) {
        return reportAuthoringFailure("Recent project open blocked: ", status.error());
    }
    pendingProjectSwitch_ = std::move(*workspace);
    projectSwitchBlockedByDirty_ = false;
    authoringFeedback_ = "Recent project open scheduled";
    return Tina::Core::success();
}

auto EditorWorkspaceState::prepareProjectBrowserForSnapshot(
    const Tina::Asset::CatalogSnapshot& catalog,
    Tina::Editor::ProjectAssetTypeFilter filter,
    std::optional<Tina::Core::AssetId> selectedAsset,
    std::string_view searchQuery,
    std::span<const Tina::Asset::SourceImportPipelineUnitOutput> sourceMappings,
    std::span<const EditorAssetMetadataRecord> metadata,
    std::string_view sourceRootUtf8)
    -> Tina::Core::Result<Tina::Editor::ProjectAssetBrowserModel>{
    if (sourceRootUtf8.empty() && activeProjectWorkspace_.has_value()) {
        sourceRootUtf8 = activeProjectWorkspace_->sourceRootUtf8();
    }
    auto browser = createProjectAssetBrowser(
        catalog, sourceMappings, metadata, sourceRootUtf8);
    if (!browser) {
        return Tina::Core::failure(std::move(browser.error()));
    }
    if (auto status = restoreProjectBrowserView(*browser, filter, selectedAsset, searchQuery); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    return std::move(*browser);
}

Core::Status EditorWorkspaceState::restoreProjectBrowserView(
    Editor::ProjectAssetBrowserModel& browser, Editor::ProjectAssetTypeFilter filter,
    std::optional<Core::AssetId> selectedAsset, std::string_view searchQuery)
{
    if (auto status = browser.setFilterAndSearchQuery(filter, searchQuery); !status) return status;
    // Filtering preserves a hidden logical selection. A busy retry can reuse
    // this index even if the user changed the selection or query in the meantime.
    if (selectedAsset && (browser.selectedAssetId() == selectedAsset ||
                          browser.restoreAssetSelection(*selectedAsset))) return Core::success();
    if (browser.visibleItemCount()) return browser.selectVisibleIndex(0U);
    // Match a freshly created model when the selected asset was removed and
    // the current query hides every row, regardless of earlier retry selections.
    if (browser.itemCount()) return browser.restoreAssetSelection(browser.items().front().assetId);
    return Core::success();
}

auto EditorWorkspaceState::hasDirtyCatalogDocument() -> Tina::Core::Result<bool>
{
    if (auto status = synchronizeActiveTabDirty(); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (!tab) return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                              "Editor document tab disappeared during project switch staging");
        if (tab->pinned && !findDocumentSession(tab->key)) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                       "Cannot replace a pinned document without its save session");
        }
        if (tab->key.assetId && tab->dirty) return true;
    }
    return false;
}

auto EditorWorkspaceState::requireCleanProjectSwitchDocuments() -> Tina::Core::Status
{
    auto dirty = hasDirtyCatalogDocument();
    if (!dirty) return Tina::Core::failure(std::move(dirty.error()));
    if (*dirty) return Tina::Core::failure(
        Tina::Editor::EditorErrorCode::DirtyDocumentRequiresConfirmation,
        "Save or discard modified Catalog documents before switching projects");
    return Tina::Core::success();
}

auto EditorWorkspaceState::stageCleanDocumentTabs(CatalogDocumentChange change)
    -> Tina::Core::Result<Tina::Editor::EditorDocumentTabs>
{
    std::vector<Tina::Editor::EditorDocumentTabDesc> retainedTabs;
    try {
        retainedTabs.reserve(documentTabs_.tabCount());
        for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
            const auto* tab = documentTabs_.tab(index);
            if (tab->pinned || !tab->key.assetId) {
                retainedTabs.push_back(*tab);
            }
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor project switch tab staging allocation failed");
    }

    auto candidate = Tina::Editor::EditorDocumentTabs::Create(
        retainedTabs, documentTabs_.config());
    if (!candidate) {
        return Tina::Core::failure(std::move(candidate.error()));
    }
    const Tina::Editor::EditorDocumentKey fallbackKey{
        .kind = workspaceMode_ == WorkspaceMode::World2D
                    ? Tina::Editor::EditorDocumentKind::World2D
                    : Tina::Editor::EditorDocumentKind::World3D,
    };
    // Importing an atlas keeps the pinned map in focus, including when the
    // first Import Files creates a temporary project. Tab indices can change.
    const auto* active = documentTabs_.activeTab();
    const bool firstImport = !activeProjectWorkspace_ && !pendingSourceImportFiles_.pathsUtf8.empty();
    const bool keepMap = (change == CatalogDocumentChange::SameProject || firstImport) &&
                         tileMapEditingContext() && active && active->pinned;
    const auto next = candidate->find(keepMap ? active->key : fallbackKey);
    if (!next.has_value()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Editor Catalog update has no matching workspace tab");
    }
    if (auto status = candidate->activate(*next); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    return std::move(*candidate);
}

auto EditorWorkspaceState::refreshPinnedCatalogAuthoringDocuments(
    const Tina::Editor::ProjectAssetBrowserModel& browser,
    CatalogDocumentChange change,
    std::optional<std::string> previewFeedback) -> Tina::Core::Status{
    const std::array previousOwners{
        world2DDocumentOwnerKey_, world3DDocumentOwnerKey_,
        tileMapDocumentOwnerKey_, spriteAnimationDocumentOwnerKey_,
    };
    const auto previousFrame = animationPreview_.selectedFrameIndex();
    auto restoreOwners = Tina::Core::makeScopeExit([&]() noexcept {
        for (const auto key : previousOwners) {
            (void)switchActiveAuthoringDocument(key);
        }
        animationPreview_.setSelectedFrameIndex(previousFrame);
    });
    for (const auto key : previousOwners) {
        const Tina::Editor::EditorDocumentTabDesc* pinned = nullptr;
        for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
            const auto* candidate = documentTabs_.tab(index);
            if (candidate != nullptr && candidate->pinned &&
                candidate->key.kind == key.kind) {
                pinned = candidate;
                break;
            }
        }
        if (pinned == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor project switch has no pinned authoring document owner");
        }
        if (auto status = switchActiveAuthoringDocument(pinned->key); !status) {
            return status;
        }
    }

    auto* mapSession = findDocumentSession(tileMapDocumentOwnerKey_);
    auto* clipSession = findDocumentSession(spriteAnimationDocumentOwnerKey_);
    if (!mapSession || !clipSession) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "Pinned authoring document has no save session");
    }
    const auto stage = [&]<class Document>(PinnedDocumentUpdate<Document>& update,
                                           auto createInitial) -> Tina::Core::Status {
        const bool sameProject = change == CatalogDocumentChange::SameProject;
        const auto& session = update.session;
        // Save As detached this document from the project's cooked payload.
        // Reloading that payload would silently revert the saved edit.
        if (sameProject && session.hasDocumentPath()) {
            return Tina::Core::success();
        }
        const auto* asset = browser.inspectorSnapshot(session.key.assetId);
        if (!asset || Tina::Editor::editorDocumentKindForAsset(asset->assetKind) != session.key.kind) {
            if (sameProject && update.placeholder) return Tina::Core::success();
            auto empty = createInitial(false);
            if (!empty) return Tina::Core::failure(std::move(empty.error()));
            auto baseline = captureSavedBaseline(*empty);
            if (!baseline) return Tina::Core::failure(std::move(baseline.error()));
            update.candidate.emplace(std::move(*empty));
            update.candidatePlaceholder = true;
            update.candidateSession = {
                .key = session.key,
                .savedBaseline = std::move(*baseline),
                .targetPlatform = editorTargetPlatform(),
            };
            return Tina::Core::success();
        }
        auto loaded = loadProjectAssetDocument(*asset);
        if (!loaded) return Tina::Core::failure(std::move(loaded.error()));
        auto* document = loaded->document ? std::get_if<Document>(&*loaded->document) : nullptr;
        if (!document) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Pinned Catalog asset produced the wrong authoring document kind");
        }
        // Keep undo/redo history when only unrelated assets changed.
        if (sameProject && !update.placeholder && session.targetPlatform == loaded->targetPlatform &&
            savedBaselineMatches(session.savedBaseline, *document)) {
            return Tina::Core::success();
        }
        auto next = makeProjectAssetSession(session.key, *loaded->document, loaded->targetPlatform);
        if (!next) return Tina::Core::failure(std::move(next.error()));
        update.candidate.emplace(std::move(*document));
        update.candidateSession = std::move(*next);
        return Tina::Core::success();
    };
    PinnedDocumentUpdate map{tileMapDocument_, tileMapFromBlank_, *mapSession};
    PinnedDocumentUpdate clip{spriteAnimationDocument_, animationUsesPlaceholderSprite_, *clipSession};
    if (auto status = stage(map, createInitialTileMap); !status) return status;
    if (auto status = stage(clip, createInitialSpriteAnimation); !status) return status;

    map.exchange();
    clip.exchange();
    animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
    // Startup builds the preview in onEnter. Source Import publishes its
    // documents even if the preview needs a later retry. Refresh and project
    // switch require the preview to succeed before committing their tabs.
    if (previewFeedback) {
        if (auto status = rebuildLiveCatalogPreview(std::move(*previewFeedback)); !status) {
            clip.exchange();
            map.exchange();
            return status;
        }
    }
    // Pinned replacements can reuse both the previous ids and revision.
    if (map.candidate) {
        tileLayers_ = {};
        tileLayerRowsRevision_ = 0;
        tileLayerRevealPending_ = true;
    }
    navigationDocument_.markCatalogDirty();
    restoreOwners.release();
    return Tina::Core::success();
}

auto EditorWorkspaceState::commitProjectSwitchDocumentTabs(
    Tina::Editor::EditorDocumentTabs candidateTabs) noexcept -> void{
    documentTabs_ = std::move(candidateTabs);
    documentSessions_.retainLiveTabs(documentTabs_);
    pendingDirtyCloseKey_.reset();
    assetInspectorActive_ = false;
    // Fx2D has no pinned tab. Project switch drops unpinned catalog tabs and
    // every suspended dummy, so the live owner must return to the hidden
    // placeholder or the next last-tab close looks for an empty-key dummy that
    // no longer exists.
    fx2DDocumentOwnerKey_ = {
        .kind = Tina::Editor::EditorDocumentKind::Fx2D,
    };
    fxPreview_.reset();
    fxPreviewRevision_ = 0;
    fxPreviewPlaying_ = true;
    queuedAudioPreview_.reset();
    audioSelection_ = {};
    audioInspectorInfo_ = {};
    fxTrailPhase_ = 0.0F;
    synchronizeViewportSelectionFromHierarchy();
    counters_.documentTabCount = documentTabs_.tabCount();
}

auto EditorWorkspaceState::rebuildLiveCatalogPreview(
    std::string successFeedback) -> Tina::Core::Status{
    if (previewAssetBindingsHaveActiveFrameBorrows()) {
        return Tina::Core::failure(
            Tina::Asset::AssetErrorCode::CatalogReloadBusy,
            "Catalog preview rebuild is waiting for active frame resources");
    }
    counters_.runtimePreviewValid = false;
    counters_.catalogReady = false;
    animationPreview_.resetAnimator();
    if (auto status = releasePreviewAssetBindingsDraining(PreviewRelease::KeepSpriteTextures); !status) {
        return status;
    }
    if (auto status = preparePreviewAssetBindings(); !status) {
        auto error = std::move(status.error());
        (void)releasePreviewAssetBindingsDraining();
        if (auto feedback = reportAuthoringFailure(
                "Catalog committed, but runtime preview binding rebuild failed: ",
                error);
            !feedback) {
            return feedback;
        }
        return Tina::Core::failure(std::move(error));
    }
    if (auto status = rebuildAnimationAnimator(); !status) {
        auto error = std::move(status.error());
        (void)releasePreviewAssetBindingsDraining();
        counters_.runtimePreviewValid = false;
        if (auto feedback = reportAuthoringFailure(
                "Catalog committed, but animation preview rebuild failed: ",
                error);
            !feedback) {
            return feedback;
        }
        return Tina::Core::failure(std::move(error));
    }
    if (auto status = validateRuntimePreview(); !status) {
        auto error = std::move(status.error());
        (void)releasePreviewAssetBindingsDraining();
        counters_.runtimePreviewValid = false;
        if (auto feedback = reportAuthoringFailure(
                "Catalog committed, but runtime preview validation failed: ",
                error);
            !feedback) {
            return feedback;
        }
        return Tina::Core::failure(std::move(error));
    }
    ++counters_.previewAssetBindingRefreshes;
    if (!successFeedback.empty()) authoringFeedback_.swap(successFeedback);
    return Tina::Core::success();
}

auto EditorWorkspaceState::applyCatalogSnapshot(
    std::string_view root, Tina::Asset::CatalogSnapshot* prepared) -> Tina::Core::Status
{
    auto* sprite = spriteBindings_ ? &*spriteBindings_ : nullptr;
    auto* mesh = mesh3DBindings_ ? &*mesh3DBindings_ : nullptr;
    auto* shader = shaderBindings_ ? &*shaderBindings_ : nullptr;
    Tina::Asset::CatalogReloadConfig config{};
    if (activeProjectWorkspace_ || pendingProjectSwitch_) {
        Tina::EditorApp::Detail::applyEditorCatalogLimits(config.package.manifest.catalog);
    }
    config.package.validation.verifyTypedPayload = true;
    if (sprite) config.bindings.sprite2D = std::span{&sprite, 1U};
    if (mesh) config.bindings.mesh3D = std::span{&mesh, 1U};
    if (shader) config.bindings.shader = std::span{&shader, 1U};
    auto reload = prepared
        ? assetResources_.system->reloadPreparedCatalog(root, std::move(*prepared), config)
        : assetResources_.system->reloadCatalog(root, config);
    if (!reload) return Tina::Core::failure(std::move(reload.error()));
    // Queue indices belong to the old snapshot, even if a later preview rebuild is deferred.
    clearPreviewThumbnails();
    // A committed replacement in the Sprite registry already includes a GPU upload.
    if (sprite) {
        for (const auto& migration : reload->residentMigrations) {
            if (migration.kind == Asset::CatalogResidentMigrationKind::Replaced &&
                assetResources_.system->store().assetKind(migration.current) == AssetFormat::AssetKind::Texture2D &&
                sprite->bindingKey(migration.current) != 0U) {
                ++counters_.previewTextureMigrationUploads;
                ++counters_.previewTextureUploads;
            }
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::checkProjectCatalogPointers(
    std::string_view sourceRoot, std::string_view authoringRoot) const -> Tina::Core::Status
{
    if (!activeProjectWorkspace_) return Core::failure(Core::CoreErrorCode::Internal,
                                                      "Catalog publication requires a project baseline");
    return checkProjectCatalogPointers(*activeProjectWorkspace_, sourceRoot, authoringRoot);
}

Core::Status EditorWorkspaceState::checkProjectCatalogPointers(
    const Editor::EditorProjectWorkspace& workspace,
    std::string_view sourceRoot, std::string_view authoringRoot)
try {
    using Tina::EditorApp::Detail::checkCatalogPointer;
    if (sourceRoot.empty()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "Catalog publication requires a project baseline");
    }
    const auto expected = sourceRoot == workspace.cookedCatalogRootUtf8() ? std::string_view{} : sourceRoot;
    if (auto status = checkCatalogPointer(sourceImportCachePaths(workspace).activeCatalogPointer,
                                          expected); !status) return status;
    return checkCatalogPointer(authoringCatalogPointer(workspace, sourceRoot), authoringRoot);
} catch (const std::filesystem::filesystem_error&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::Io, "Could not inspect project Catalog pointers");
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory, "Catalog pointer check allocation failed");
}

auto EditorWorkspaceState::commitAuthoringCatalog(
    const std::filesystem::path& stageParent, std::string catalogRootUtf8,
    Tina::Asset::CatalogSnapshot&& staged) -> Tina::Core::Status
{
    // The caller transfers ownership of its fresh stage. Once the marker has
    // changed, only a confirmed rollback permits deletion of that stage.
    bool keepStage = false;
    bool registered = false;
    auto cleanup = Tina::Core::makeScopeExit([&]() noexcept {
        if (keepStage) return;
        if (registered) assetResources_.ownedCatalogStageRoots.pop_back();
        Tina::EditorApp::Detail::removeRetiredCatalogStage(stageParent, false);
    });
    if (projectCatalogOperationPending() || sourceImportPublishPending_ || publishedProjectCatalog_ || catalogRefreshPublished_) {
        return Tina::Core::failure(Tina::Asset::AssetErrorCode::CatalogReloadBusy,
                                   "Finish the current Catalog update before publishing edits");
    }
    auto browser = prepareProjectBrowserForSnapshot(
        staged, projectAssets_.typeFilter(), projectAssets_.selectedAssetId(),
        projectAssets_.searchQuery(), sourceImportUnitOutputs_, assetMetadata_,
        activeProjectWorkspace_ ? activeProjectWorkspace_->sourceRootUtf8() : std::string_view{});
    if (!browser) return Tina::Core::failure(std::move(browser.error()));

    std::string nextAuthoringRoot;
    std::filesystem::path pointer;
    std::string pointerUtf8;
    const auto& previous = assetResources_.authoringCatalogRootUtf8;
    try {
        if (activeProjectWorkspace_) {
            if (catalogRootUtf8.size() > 4096U) {
                return Tina::Core::failure(Tina::Core::CoreErrorCode::CapacityExceeded,
                                           "Authoring Catalog path exceeds the reopen limit");
            }
            nextAuthoringRoot = catalogRootUtf8;
            pointer = authoringCatalogPointer(*activeProjectWorkspace_,
                                               assetResources_.sourceImportCatalogRootUtf8);
            pointerUtf8 = pathToUtf8(pointer);
        } else {
            assetResources_.ownedCatalogStageRoots.push_back(stageParent);
            registered = true;
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Editor could not stage authoring Catalog ownership");
    } catch (const std::filesystem::filesystem_error&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Io,
                                   "Editor could not prepare the authoring Catalog pointer");
    }
    Tina::EditorApp::Detail::EditorProjectCatalogLock publicationLock;
    if (activeProjectWorkspace_) {
        auto cache = ensureSourceImportCache(*activeProjectWorkspace_);
        if (!cache) return Tina::Core::failure(std::move(cache.error()));
        if (auto status = publicationLock.acquire(cache->root); !status) return status;
        if (auto status = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                      previous); !status) return status;
    }
    if (auto stopped = stopAudioPreview(); !stopped) return stopped;
    if (activeProjectWorkspace_) {
        if (auto status = Tina::Core::writeFile(pointerUtf8, std::as_bytes(std::span{catalogRootUtf8}),
                                                {.createParents = false}); !status) return status;
        keepStage = true;
    }
    if (auto reload = applyCatalogSnapshot(catalogRootUtf8, &staged); !reload) {
        if (!activeProjectWorkspace_) return reload;
        if (auto status = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                      catalogRootUtf8); !status) {
            status.error().addContext("reload", reload.error().message);
            status.error().addContext("rollback", "Pointer changed. Authoring stage retained");
            return status;
        }
        if (previous.empty()) {
            std::error_code error;
            std::filesystem::remove(pointer, error);
            if (error) {
                Tina::Core::Error failure{Tina::Core::CoreErrorCode::Io,
                    "Catalog reload and pointer removal failed; stage retained, reopen the project"};
                failure.setNativeCode(error.value());
                failure.addContext("reload", reload.error().message);
                return Tina::Core::failure(std::move(failure));
            }
        } else if (auto rollback = Tina::Core::writeFile(
                       pointerUtf8, std::as_bytes(std::span{previous}), {.createParents = false}); !rollback) {
            rollback.error().addContext("reload", reload.error().message);
            rollback.error().addContext("rollback", "Authoring stage retained; reopen the project");
            return rollback;
        }
        keepStage = false;
        return reload;
    }
    keepStage = true;
    assetResources_.catalogRootUtf8.swap(catalogRootUtf8);
    assetResources_.authoringCatalogRootUtf8.swap(nextAuthoringRoot);
    assetResources_.catalogEntryCount = static_cast<u32>(browser->itemCount());
    counters_.catalogEntryCount = assetResources_.catalogEntryCount;
    projectAssets_ = std::move(*browser);
    ++inspectorTools_.catalog;
    observedProjectAssetSelectionIndex_.reset();
    projectBrowserUiRefreshPending_ = true;
    previewAssetBindingsRefreshPending_ = true;
    cleanupOwnedAuthoringStage(nextAuthoringRoot);
    return Tina::Core::success();
}

auto EditorWorkspaceState::switchLiveProjectCatalog(
    Tina::Editor::EditorProjectWorkspace& workspace) -> Tina::Core::Result<bool>{
    if (temporaryProjectCopy_.valid()) {
        if (cancelSourceImportPending_) {
            temporaryProjectMigration_->stop.request_stop();
            cancelSourceImportPending_ = false;
        }
        if (temporaryProjectCopy_.wait_for(std::chrono::seconds{0}) != std::future_status::ready) {
            return false;
        }
        const bool cancelled = temporaryProjectMigration_->stop.stop_requested();
        sourceImportUiRefreshPending_ = true;
        try {
            auto copied = temporaryProjectCopy_.get();
            if (!copied || cancelled) {
                if (!copied) {
                    if (auto status = reportAuthoringFailure("Temporary project retained. ", copied.error());
                        !status) return Tina::Core::failure(std::move(status.error()));
                } else {
                    authoringFeedback_ = "Copy finished before cancellation. Temporary project remains active";
                }
                return true;
            }
        } catch (const std::exception&) {
            authoringFeedback_ = "Project copy interrupted. Temporary project remains active";
            return true;
        }
    }
    if (!assetResources_.system.has_value()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Project switch requires the Editor AssetSystem");
    }

    if (auto clean = requireCleanProjectSwitchDocuments(); !clean) {
        if (clean.error().code ==
            Tina::Editor::EditorErrorCode::DirtyDocumentRequiresConfirmation) {
            projectSwitchBlockedByDirty_ = true;
            if (auto status = reportAuthoringFailure(
                publishedProjectCatalog_ ? "Project Catalog is live; document update blocked: "
                                         : "Project switch blocked; previous Catalog preserved: ",
                clean.error()); !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
            return false;
        }
        return Tina::Core::failure(std::move(clean.error()));
    }

    if (previewAssetBindingsHaveActiveFrameBorrows()) {
        authoringFeedback_ =
            "Project switch is waiting for the previous preview frame to finish";
        return false;
    }

    const auto reportSwitchFailure = [this, &workspace](Tina::Core::Error error) -> Tina::Core::Result<bool> {
        if (error.code == Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
            authoringFeedback_ = std::move(error.message);
            return false;
        }
        if (isFatalSourceImportError(error)) {
            return Tina::Core::failure(std::move(error));
        }
        // These files belong to the rejected destination, not the live project.
        pendingSourceImportFiles_ = {};
        if (!temporaryProjectActive() && workspace.projectRootUtf8() == temporaryProjectRootUtf8_) {
            cleanupOwnedTemporaryProject(temporaryProjectRootUtf8_);
        }
        if (auto status = reportAuthoringFailure(
                "Project switch failed; previous Catalog preserved: ", error); !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        return true;
    };
    if (!publishedProjectCatalog_) {
        if (auto stopped = stopAudioPreview(); !stopped) {
            return reportSwitchFailure(std::move(stopped.error()));
        }
        if (assetResources_.system->retirement().liveCount() != 0U) {
            authoringFeedback_ = "Project switch is waiting for GPU resources to retire";
            return false;
        }
    }

    // Do not allocate tabs or resolve the destination while waiting on the old preview.
    const auto change = activeProjectWorkspace_ &&
                        activeProjectWorkspace_->projectRootUtf8() == workspace.projectRootUtf8()
        ? CatalogDocumentChange::SameProject : CatalogDocumentChange::NewProject;
    auto candidateTabs = stageCleanDocumentTabs(change);
    if (!candidateTabs) return Tina::Core::failure(std::move(candidateTabs.error()));
    const auto previousSelection = projectAssets_.selectedAssetId();
    const auto previousFilter = projectAssets_.typeFilter();
    const std::string_view previousSearchQuery = projectAssets_.searchQuery();

    if (!publishedProjectCatalog_) {
        auto candidate = resolveProjectCatalog(workspace, assetResources_.memory);
        if (!candidate) return reportSwitchFailure(std::move(candidate.error()));
        if (candidate->importRecovered) ++counters_.sourceImportRecoveries;
        if (temporaryProjectMigration_) {
            const auto& migration = *temporaryProjectMigration_;
            using Tina::Core::Detail::pathFromUtf8Bytes;
            const auto matchesCopy = [&](std::string_view original, std::string_view saved) {
                if (original.empty() || saved.empty()) return original.empty() && saved.empty();
                return pathFromUtf8Bytes(original).lexically_relative(pathFromUtf8Bytes(temporaryProjectRootUtf8_)) ==
                       pathFromUtf8Bytes(saved).lexically_relative(pathFromUtf8Bytes(migration.targetRoot));
            };
            if (workspace.projectRootUtf8() != migration.targetRoot ||
                !matchesCopy(migration.sourceCatalog, candidate->sourceImportCatalogRootUtf8) ||
                !matchesCopy(migration.authoringCatalog, candidate->authoringCatalogRootUtf8) ||
                candidate->sourceImportUnits.size() != sourceImportUnits_.size()) {
                authoringFeedback_ = "Saved project does not match the original. Temporary project retained";
                return true;
            }
        }
        if (auto published = applyCatalogSnapshot(candidate->catalogRootUtf8, &candidate->snapshot); !published) {
            return reportSwitchFailure(std::move(published.error()));
        }
        publishedProjectCatalog_.emplace(std::move(*candidate));
    }
    auto& resolvedCatalog = publishedProjectCatalog_;
    std::string nextCatalogRoot;
    std::string nextSourceImportCatalogRoot;
    std::string nextSourceImportStatePath;
    std::string nextAuthoringCatalogRoot;
    std::string successFeedback;
    try {
        nextCatalogRoot = resolvedCatalog->catalogRootUtf8;
        nextSourceImportCatalogRoot = resolvedCatalog->sourceImportCatalogRootUtf8;
        nextSourceImportStatePath = resolvedCatalog->sourceImportStatePathUtf8;
        nextAuthoringCatalogRoot = resolvedCatalog->authoringCatalogRootUtf8;
        successFeedback = "Project switched: ";
        successFeedback += workspace.projectRootUtf8();
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Project switch path staging allocation failed");
    }

    const Tina::Asset::CatalogSnapshot* committedCatalog =
        assetResources_.system->catalog();
    if (committedCatalog == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Project switch committed without an AssetSystem Catalog snapshot");
    }
    auto candidateBrowser = prepareProjectBrowserForSnapshot(
        *committedCatalog, previousFilter, previousSelection, previousSearchQuery,
        resolvedCatalog->sourceImportUnitOutputs, resolvedCatalog->assetMetadata,
        workspace.sourceRootUtf8());
    if (!candidateBrowser) {
        auto error = std::move(candidateBrowser.error());
        if (isFatalSourceImportError(error)) {
            return Tina::Core::failure(std::move(error));
        }
        if (auto feedback = reportAuthoringFailure(
                "Project Catalog committed, but Browser rebuild failed: ", error);
            !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        // AssetSystem has already published the candidate Catalog. Keep the
        // project switch pending, suppress preview extraction, and retry the
        // Browser transaction on a later frame instead of terminating Runtime.
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
        projectBrowserUiRefreshPending_ = true;
        return false;
    }
    assetResources_.catalogRootUtf8.swap(nextCatalogRoot);
    assetResources_.sourceImportCatalogRootUtf8.swap(nextSourceImportCatalogRoot);
    assetResources_.sourceImportStatePathUtf8.swap(nextSourceImportStatePath);
    assetResources_.authoringCatalogRootUtf8.swap(nextAuthoringCatalogRoot);
    assetResources_.catalogEntryCount =
        static_cast<u32>(candidateBrowser->itemCount());
    assetResources_.projectCatalogConfigured = true;
    assetResources_.testFixtureCatalog = false;
    counters_.catalogEntryCount = assetResources_.catalogEntryCount;
    counters_.projectCatalogConfigured = true;
    counters_.testFixtureCatalog = false;
    if (auto status = refreshPinnedCatalogAuthoringDocuments(
            *candidateBrowser, change, std::move(successFeedback)); !status) {
        if (isFatalSourceImportError(status.error())) {
            return Tina::Core::failure(std::move(status.error()));
        }
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
        previewAssetBindingsFailureFeedbackPending_ = true;
        projectBrowserUiRefreshPending_ = true;
        if (auto feedback = reportAuthoringFailure(
                "Project Catalog is live, but documents and preview will retry: ",
                status.error()); !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        return false;
    }

    projectAssets_ = std::move(*candidateBrowser);
    ++inspectorTools_.catalog;
    projectAssetRevealTarget_ = {};
    resetProjectAssetInteraction();
    pendingProjectAssetDrop_.reset();
    committedPlacement_.reset();
    commitProjectSwitchDocumentTabs(std::move(*candidateTabs));
    publishedHistory_.reset();
    const bool migratedTemporaryProject = temporaryProjectMigration_ && temporaryProjectActive() &&
        workspace.projectRootUtf8() == temporaryProjectMigration_->targetRoot &&
        checkProjectCatalogPointers(temporaryProjectMigration_->sourceCatalog,
                                    temporaryProjectMigration_->authoringCatalog);
    if (!pendingFileDrops_.empty()) {
        pendingFileDrops_.clear();
        queuedFileDropBytes_ = 0;
        setFileDropFeedback(FileDropFeedbackState::Rejected, "Queued drops cancelled because the project changed");
    }
    activeProjectWorkspace_ = std::move(workspace);
    // Equal IDs in different projects have unrelated expansion state.
    hierarchyOwner_.reset();
    inspectorParentTarget_.reset();
    pendingInspectorNavigation_.reset();
    hierarchyRefreshPending_ = true;
    autosaveEpoch_ = {};
    pendingAutosaveRestoreKey_.reset();
    for (const auto mode : {WorkspaceMode::World2D, WorkspaceMode::World3D}) {
        auto& session = documentSessions_.workspaceSession(mode);
        session.autosaveRestoreChecked = false;
        session.autosaveLastWrite = {};
        session.autosaveLastFailure = {};
        session.autosaveCleanupLastFailure.reset();
        session.autosaveProcessedRevision.reset();
    }
    queueAutosaveRestoreScan();
    rememberRecentProject(activeProjectWorkspace_->projectRootUtf8());
    sourceImportSelection_ = {};
    swapSourceImportUnits(resolvedCatalog->sourceImportUnits);
    sourceImportUnitOutputs_ = std::move(resolvedCatalog->sourceImportUnitOutputs);
    assetMetadata_ = std::move(resolvedCatalog->assetMetadata);
    publishedProjectCatalog_.reset();
    sourceImportExpanded_ = false;
    projectAssetUiDirty_ = true;
    assetImportHistory_ = buildAssetImportHistory(sourceImportUnitOutputs_);
    activeImportStatus_ = EditorAssetImportStatus::Committed;
    sourceImportRetry_ = {};
    sourceImportLastFailed_ = false;
    sourceImportFailureMessageUtf8_.clear();
    counters_.sourceImportIntendedUnits = sourceImportUnits_.size();
    clearSourceImportCandidate();
    sourceImportPublishPending_ = false;
    previewAssetBindingsFailureFeedbackPending_ = false;
    projectSwitchBlockedByDirty_ = false;
    sourceWatch_.reset();
    sourceWatchWarning_.clear();
    ++counters_.projectSwitches;
    observedProjectAssetSelectionIndex_.reset();
    previewAssetBindingsRefreshPending_ = false;
    previewAssetBindingsFailureFeedbackPending_ = false;
    projectBrowserUiRefreshPending_ = true;
    if (temporaryProjectMigration_) {
        if (migratedTemporaryProject && checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                                   assetResources_.authoringCatalogRootUtf8)) {
            // Windows cannot remove an open exclusive lock file.
            temporaryProjectMigration_->sourceLock.reset();
            cleanupOwnedTemporaryProject(temporaryProjectRootUtf8_);
        }
        preserveTemporaryProject_ = !temporaryProjectRootUtf8_.empty();
        authoringFeedback_ = preserveTemporaryProject_
            ? "Project saved. Temporary copy retained at " + temporaryProjectRootUtf8_
            : "Temporary project saved to its permanent location";
    }
    return true;
}

// Source is the project input. A fresh checkout need not contain a generated
// package. A project with tool state, however, may be in the middle of recovery.
Core::Status prepareSourceOnlyProject(const Editor::EditorProjectWorkspace& workspace)
{
    namespace fs = std::filesystem;
    using Core::Detail::pathFromUtf8Bytes;
    const auto root = pathFromUtf8Bytes(workspace.projectRootUtf8());
    const auto catalog = pathFromUtf8Bytes(workspace.cookedCatalogRootUtf8());
    const auto package = catalog / Asset::DefaultCatalogPackageRelativePath;
    const auto absent = [](const fs::path& path) { return fs::symlink_status(path).type() == fs::file_type::not_found; };
    const bool newDirectory = absent(catalog);
    if (!newDirectory) {
        if (auto s = validatePhysicalProjectDirectory(catalog, "Catalog"); !s) return s;
        if (!absent(package) || !fs::is_empty(catalog)) return Core::success();
    }
    if (!absent(root / ".tina")) {
        if (!newDirectory) return Core::success();
        return Core::failure(Core::CoreErrorCode::Io,
            "Existing project state found. Restore its missing Catalog directory before opening");
    }
    if (auto s = validatePhysicalProjectDirectory(root, "projectRoot"); !s) return s;
    if (auto s = validatePhysicalProjectDirectory(pathFromUtf8Bytes(workspace.sourceRootUtf8()), "Source"); !s) return s;
    if (auto s = ensurePhysicalDirectory(catalog, fs::canonical(root), "Catalog"); !s) return s;
    // Publish without replacing a package that another editor created after
    // the preflight. Only clean up files in our own exclusive staging directory.
    const auto staging = catalog / (".initial-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(staging)) return Core::failure(Core::CoreErrorCode::Io, "Catalog initialization is busy");
    const auto staged = staging / Asset::DefaultCatalogPackageRelativePath;
    auto cleanup = Core::makeScopeExit([&]() noexcept {
        std::error_code ignored;
        fs::remove(staged, ignored);
        fs::remove(staging, ignored);
    });
    if (auto s = publishEmptyEditorCatalog(pathToUtf8(staging), workspace.targetPlatform()); !s) return s;
    auto moved = Detail::moveSourceFile(staged, package);
    if (!moved && moved.error().code != Core::CoreErrorCode::AlreadyExists) return moved;
    return Core::success();
}

auto EditorWorkspaceState::initializeNewProjectAt(
    std::string_view projectRootUtf8)
    -> Tina::Core::Result<Tina::Editor::EditorProjectWorkspace>
{
    if (auto status = validateEditorProjectProtectedPaths(options_, projectRootUtf8, counters_); !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    auto workspace = Tina::Editor::CreateNewEditorProject({
        .projectRootUtf8 = projectRootUtf8,
        .targetPlatform = editorTargetPlatform(),
    });
    if (!workspace) {
        return Tina::Core::failure(std::move(workspace.error()));
    }

    if (auto status = publishEmptyEditorCatalog(
            workspace->cookedCatalogRootUtf8(), workspace->targetPlatform());
        !status) {
        return Tina::Core::failure(std::move(status.error()));
    }
    std::pmr::unsynchronized_pool_resource validationMemory;
    Tina::Asset::CatalogPackageOpenConfig openConfig{};
    openConfig.manifest.catalog = {
        .maxEntries = 1,
        .maxDependencies = 0,
        .maxDependenciesPerAsset = 0,
        .memoryResource = &validationMemory,
    };
    openConfig.validation.verifyTypedPayload = true;
    auto validatedCatalog = Tina::Asset::openCatalogPackage(
        workspace->cookedCatalogRootUtf8(), openConfig);
    if (!validatedCatalog) {
        return Tina::Core::failure(std::move(validatedCatalog.error()));
    }
    return std::move(*workspace);
}

auto EditorWorkspaceState::scheduleNewProjectAt(
    std::string_view projectRootUtf8,
    SourceImportFiles files) -> Tina::Core::Status
{
    auto workspace = initializeNewProjectAt(projectRootUtf8);
    if (!workspace) {
        return reportAuthoringFailure("Project creation failed: ", workspace.error());
    }

    try {
        std::string feedback = files.pathsUtf8.empty()
                                   ? "Project created; live Catalog switch scheduled: "
                                   : "Project created; selected files will import after the Catalog switch: ";
        feedback += workspace->projectRootUtf8();
        pendingSourceImportFiles_ = std::move(files);
        pendingProjectSwitch_ = std::move(*workspace);
        projectSwitchBlockedByDirty_ = false;
        authoringFeedback_.swap(feedback);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Project creation success message allocation failed");
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::createTemporaryProjectForImport(
    SourceImportFiles files) -> Tina::Core::Status
{
    auto projectRoot = createUniqueEditorTempDirectory("tina_editor_project_");
    if (!projectRoot) {
        return reportAuthoringFailure(
            "Temporary project creation failed: ", projectRoot.error());
    }

    try {
        temporaryProjectRootUtf8_ = pathToUtf8(*projectRoot);
    } catch (const std::bad_alloc&) {
        std::error_code cleanupError;
        (void)std::filesystem::remove_all(*projectRoot, cleanupError);
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Temporary project path allocation failed");
    }

    auto status = scheduleNewProjectAt(temporaryProjectRootUtf8_, std::move(files));
    if (!status || !pendingProjectSwitch_.has_value()) {
        cleanupOwnedTemporaryProject(temporaryProjectRootUtf8_);
        return status;
    }
    authoringFeedback_ =
        "Temporary project created; selected files will import without choosing a project folder";
    return Tina::Core::success();
}

auto EditorWorkspaceState::saveTemporaryProjectFromDialog() -> Tina::Core::Status
{
    if (!temporaryProjectActive()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "No temporary Editor project is active");
    }
    if (projectCatalogOperationPending()) {
        authoringFeedback_ =
            "Wait for the current resource import to finish before saving the project";
        return Tina::Core::success();
    }
    if (auto clean = requireCleanProjectSwitchDocuments(); !clean) return clean;

    auto selected = fileDialog_.pickFolder({
        .titleUtf8 = "Save Tina Project in Empty Folder",
    });
    if (!selected) {
        if (selected.error().code == Tina::Core::CoreErrorCode::Unsupported) {
            authoringFeedback_ =
                "Native project folder selection is unavailable on this platform";
            return Tina::Core::success();
        }
        return Tina::Core::failure(std::move(selected.error()));
    }
    if (!selected->selected()) {
        authoringFeedback_ = "Project save cancelled; temporary project preserved";
        return Tina::Core::success();
    }

    preserveTemporaryProject_ = true;
    try {
        using Tina::Core::Detail::pathFromUtf8Bytes;
        if (auto status = validateEditorProjectProtectedPaths(options_, selected->selectedPathUtf8, counters_);
            !status) return status;
        const auto from = pathFromUtf8Bytes(temporaryProjectRootUtf8_).lexically_normal();
        const auto target = pathFromUtf8Bytes(selected->selectedPathUtf8);
        if (pathIsSameOrDescendant(std::filesystem::weakly_canonical(target),
                                   std::filesystem::weakly_canonical(from))) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument,
                                       "Choose a folder outside the temporary project");
        }
        auto sourceCache = ensureSourceImportCache(*activeProjectWorkspace_);
        if (!sourceCache) return Tina::Core::failure(std::move(sourceCache.error()));
        auto sourceLock = std::make_unique<Tina::EditorApp::Detail::EditorProjectCatalogLock>();
        if (auto status = sourceLock->acquire(sourceCache->root); !status) return status;
        if (auto status = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                                      assetResources_.authoringCatalogRootUtf8); !status) return status;
        auto workspace = Tina::Editor::CreateNewEditorProject({
            .projectRootUtf8 = selected->selectedPathUtf8, .targetPlatform = editorTargetPlatform()});
        if (!workspace) return Tina::Core::failure(std::move(workspace.error()));
        auto rollbackReservation = Tina::Core::makeScopeExit([&]() noexcept {
            temporaryProjectMigration_.reset();
            try {
                std::error_code ignored;
                std::filesystem::remove(target / "Source", ignored);
                std::filesystem::remove(target / "Catalog", ignored);
            } catch (...) {}
        });
        const auto& source = assetResources_.sourceImportCatalogRootUtf8;
        temporaryProjectMigration_.emplace(TemporaryProjectMigration{
            .sourceLock = std::move(sourceLock),
            .targetRoot = std::string{workspace->projectRootUtf8()},
            .sourceCatalog = source,
            .authoringCatalog = assetResources_.authoringCatalogRootUtf8,
        });
        std::string feedback = "Saving temporary project to ";
        feedback += workspace->projectRootUtf8();
        temporaryProjectCopy_ = std::async(std::launch::async, TemporaryProjectCopy{
            .from = from,
            .to = pathFromUtf8Bytes(workspace->projectRootUtf8()),
            .sourceCatalog = source == activeProjectWorkspace_->cookedCatalogRootUtf8()
                ? std::filesystem::path{} : pathFromUtf8Bytes(source),
            .authoringCatalog = pathFromUtf8Bytes(assetResources_.authoringCatalogRootUtf8),
            .stop = temporaryProjectMigration_->stop.get_token(),
        });
        rollbackReservation.release();
        pendingProjectSwitch_ = std::move(*workspace);
        projectSwitchBlockedByDirty_ = false;
        sourceImportUiRefreshPending_ = true;
        authoringFeedback_.swap(feedback);
    } catch (const std::system_error& exception) {
        Tina::Core::Error error{Tina::Core::CoreErrorCode::Io, "Could not prepare the temporary project copy"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Temporary project save staging allocation failed");
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::temporaryProjectActive() const noexcept -> bool
{
    return !temporaryProjectRootUtf8_.empty() &&
           activeProjectWorkspace_.has_value() &&
           activeProjectWorkspace_->projectRootUtf8() == temporaryProjectRootUtf8_;
}

auto EditorWorkspaceState::cleanupOwnedTemporaryProject(
    std::string& projectRootUtf8) noexcept -> void
{
    if (projectRootUtf8.empty()) {
        return;
    }
    try {
        std::error_code tempError;
        const auto tempRoot = std::filesystem::temp_directory_path(tempError);
        const auto projectRoot = std::filesystem::u8path(
            projectRootUtf8.begin(), projectRootUtf8.end()).lexically_normal();
        const std::string fileName = pathToUtf8(projectRoot.filename());
        if (tempError ||
            !pathsReferToSameLocation(projectRoot.parent_path(),
                                      tempRoot.lexically_normal()) ||
            !fileName.starts_with("tina_editor_project_")) {
            return;
        }

        std::error_code cleanupError;
        if (validatePhysicalProjectDirectory(projectRoot, "temporaryProjectRoot")) {
            (void)std::filesystem::remove_all(projectRoot, cleanupError);
        } else {
            (void)std::filesystem::remove(projectRoot, cleanupError);
        }
        if (!cleanupError) {
            projectRootUtf8.clear();
        }
    } catch (...) {
    }
}

auto EditorWorkspaceState::createNewProjectFromDialog() -> Tina::Core::Status{
    if (projectCatalogOperationPending()) {
        authoringFeedback_ = "Finish the current project operation before creating a project";
        return Tina::Core::success();
    }
    if (temporaryProjectActive()) {
        authoringFeedback_ =
            "Save the temporary project before creating another project";
        return Tina::Core::success();
    }
    auto location = makeSaveDialogLocation(
        assetResources_.catalogRootUtf8, {}, true);
    if (!location) {
        return Tina::Core::failure(std::move(location.error()));
    }
    auto selected = fileDialog_.pickFolder({
        .titleUtf8 = "Create Tina Project in Empty Folder",
        .initialDirectoryUtf8 = location->initialDirectoryUtf8,
    });
    if (!selected) {
        if (selected.error().code == Tina::Core::CoreErrorCode::Unsupported) {
            authoringFeedback_ =
                "Native project folder selection is unavailable on this platform";
            return Tina::Core::success();
        }
        return Tina::Core::failure(std::move(selected.error()));
    }
    if (!selected->selected()) {
        authoringFeedback_ = "New project creation cancelled";
        return Tina::Core::success();
    }
    return scheduleNewProjectAt(selected->selectedPathUtf8, {});
}

auto EditorWorkspaceState::openProjectFromDialog() -> Tina::Core::Status{
    if (projectCatalogOperationPending()) {
        authoringFeedback_ = "Finish the current project operation before opening a project";
        return Tina::Core::success();
    }
    if (temporaryProjectActive()) {
        authoringFeedback_ =
            "Save the temporary project before opening another project";
        return Tina::Core::success();
    }
    const std::string_view currentRoot = activeProjectWorkspace_.has_value()
                                             ? activeProjectWorkspace_->projectRootUtf8()
                                             : std::string_view{assetResources_.catalogRootUtf8};
    auto location = makeSaveDialogLocation(currentRoot, {}, true);
    if (!location) {
        return Tina::Core::failure(std::move(location.error()));
    }
    auto selected = fileDialog_.pickFolder({
        .titleUtf8 = "Open Tina Project",
        .initialDirectoryUtf8 = location->initialDirectoryUtf8,
    });
    if (!selected) {
        if (selected.error().code == Tina::Core::CoreErrorCode::Unsupported) {
            authoringFeedback_ =
                "Native project folder selection is unavailable on this platform";
            return Tina::Core::success();
        }
        return Tina::Core::failure(std::move(selected.error()));
    }
    if (!selected->selected()) {
        authoringFeedback_ = "Open project cancelled";
        return Tina::Core::success();
    }

    auto workspace = openExistingEditorProjectWorkspace(selected->selectedPathUtf8);
    if (!workspace) {
        return reportAuthoringFailure("Project open failed: ", workspace.error());
    }
    if (auto status = validateEditorProjectProtectedPaths(options_, workspace->projectRootUtf8(), counters_);
        !status) {
        return reportAuthoringFailure("Project open blocked: ", status.error());
    }
    try {
        std::string feedback = "Project open scheduled: ";
        feedback += workspace->projectRootUtf8();
        pendingProjectSwitch_ = std::move(*workspace);
        projectSwitchBlockedByDirty_ = false;
        authoringFeedback_.swap(feedback);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Project open success feedback allocation failed");
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshProjectCatalog() -> Tina::Core::Status{
    if (!assetResources_.projectCatalogConfigured ||
        !assetResources_.system.has_value()) {
        authoringFeedback_ = "Catalog refresh requires a configured project Catalog";
        return Tina::Core::success();
    }

    const auto reportTabFailure = [this](Tina::Core::Error error) -> Tina::Core::Status {
        if (isFatalSourceImportError(error)) {
            return Tina::Core::failure(std::move(error));
        }
        if (catalogRefreshPublished_) {
            catalogRefreshPending_ = true;
            authoringFeedback_ = "Catalog is live; document refresh is waiting for open edits";
            return Tina::Core::success();
        }
        return reportAuthoringFailure(
            "Catalog refresh blocked; previous Catalog preserved: ", error);
    };
    auto dirty = hasDirtyCatalogDocument();
    if (!dirty) return reportTabFailure(std::move(dirty.error()));
    if (*dirty) {
        return reportTabFailure(Tina::Core::Error{
            Tina::Editor::EditorErrorCode::DirtyDocumentRequiresConfirmation,
            "Save or discard modified Catalog documents before refreshing the Catalog"});
    }

    const auto reportReloadFailure = [this](Tina::Core::Error error) -> Tina::Core::Status {
        if (error.code == Tina::Asset::AssetErrorCode::CatalogReloadBusy) {
            catalogRefreshPending_ = true;
            authoringFeedback_ = std::move(error.message);
            return Tina::Core::success();
        }
        if (isFatalSourceImportError(error)) return Tina::Core::failure(std::move(error));
        return reportAuthoringFailure("Catalog refresh failed; previous Catalog preserved: ", error);
    };
    if (!catalogRefreshPublished_) {
        if (previewAssetBindingsHaveActiveFrameBorrows()) {
            return reportReloadFailure(Tina::Core::Error{Tina::Asset::AssetErrorCode::CatalogReloadBusy,
                "Waiting for the previous preview frame to finish"});
        }
        if (assetResources_.system->retirement().liveCount() != 0U) {
            return reportReloadFailure(Tina::Core::Error{Tina::Asset::AssetErrorCode::CatalogReloadBusy,
                "Catalog refresh is waiting for GPU resources to retire"});
        }
        if (auto stopped = stopAudioPreview(); !stopped) {
            return reportReloadFailure(std::move(stopped.error()));
        }
    }
    // Build the replacement tabs only when the refresh can attempt publication.
    auto candidateTabs = stageCleanDocumentTabs(CatalogDocumentChange::SameProject);
    if (!candidateTabs) return reportTabFailure(std::move(candidateTabs.error()));

    const Tina::Editor::ProjectAssetTypeFilter previousFilter =
        projectAssets_.typeFilter();
    const std::string_view previousSearchQuery = projectAssets_.searchQuery();
    std::optional<Tina::Core::AssetId> previousSelection{};
    previousSelection = projectAssets_.selectedAssetId();

    if (!catalogRefreshPublished_) {
        if (auto reload = applyCatalogSnapshot(assetResources_.catalogRootUtf8, nullptr); !reload) {
            return reportReloadFailure(std::move(reload.error()));
        }
        catalogRefreshPublished_ = true;
    }

    const Tina::Asset::CatalogSnapshot* committedCatalog =
        assetResources_.system->catalog();
    if (committedCatalog == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Catalog refresh committed without an AssetSystem Catalog snapshot");
    }
    auto refreshedBrowser = prepareProjectBrowserForSnapshot(
        *committedCatalog, previousFilter, previousSelection, previousSearchQuery,
        sourceImportUnitOutputs_, assetMetadata_,
        activeProjectWorkspace_.has_value()
            ? activeProjectWorkspace_->sourceRootUtf8()
            : std::string_view{});
    if (!refreshedBrowser) {
        auto error = std::move(refreshedBrowser.error());
        if (isFatalSourceImportError(error)) {
            return Tina::Core::failure(std::move(error));
        }
        if (auto feedback = reportAuthoringFailure(
                "Catalog refresh committed, but Browser rebuild failed: ", error);
            !feedback) {
            return feedback;
        }
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
        projectBrowserUiRefreshPending_ = true;
        catalogRefreshPending_ = true;
        return Tina::Core::success();
    }
    assetResources_.catalogEntryCount =
        static_cast<u32>(refreshedBrowser->itemCount());
    counters_.catalogEntryCount = assetResources_.catalogEntryCount;
    if (auto status = refreshPinnedCatalogAuthoringDocuments(
            *refreshedBrowser, CatalogDocumentChange::SameProject,
            "Catalog, Project Browser, documents, and preview bindings refreshed");
        !status) {
        if (isFatalSourceImportError(status.error())) {
            return status;
        }
        counters_.runtimePreviewValid = false;
        previewAssetBindingsRefreshPending_ = true;
        previewAssetBindingsFailureFeedbackPending_ = true;
        projectBrowserUiRefreshPending_ = true;
        catalogRefreshPending_ = true;
        if (auto feedback = reportAuthoringFailure(
                "Catalog is live, but documents and preview will retry: ",
                status.error()); !feedback) {
            return feedback;
        }
        return Tina::Core::success();
    }

    projectAssets_ = std::move(*refreshedBrowser);
    ++inspectorTools_.catalog;
    pruneAssetImportHistoryToCatalog();
    resetProjectAssetInteraction();
    pendingProjectAssetDrop_.reset();
    commitProjectSwitchDocumentTabs(std::move(*candidateTabs));
    catalogRefreshPublished_ = false;
    observedProjectAssetSelectionIndex_.reset();
    projectBrowserUiRefreshPending_ = true;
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
    return Tina::Core::success();
}

auto EditorWorkspaceState::applyProjectAssetTypeFilter(
    Tina::PrimaryWindowUITreeUpdater& tree,
    Tina::Editor::ProjectAssetTypeFilter filter) -> Tina::Core::Status{
    if (auto status = projectAssets_.setTypeFilter(filter); !status) {
        return status;
    }
    if (auto status = tree.setDropdownOpen(projectAssetTypeDropdown_, false);
        !status) {
        return status;
    }
    return refreshProjectAssetCollection(
        tree, "Project Asset type filter changed");
}

auto EditorWorkspaceState::applyProjectAssetViewMode(
    Tina::PrimaryWindowUITreeUpdater& tree,
    ProjectAssetViewMode mode) -> Tina::Core::Status
{
    const auto style = projectAssetViewStyle(mode);
    if (auto status = tree.setVirtualGridViewStyle(projectAssetList_, style); !status) {
        return status;
    }
    projectAssetListStyle_ = style;
    if (mode != projectAssetViewMode_) projectAssetViewRevealPending_ = true;
    projectAssetViewMode_ = mode;
    // A committed presentation change invalidates any in-flight pointer
    // gesture; the next click must establish a fresh stable AssetId candidate.
    resetProjectAssetInteraction();
    for (u32 index = 0; index < projectAssetViewButtons_.size(); ++index) {
        if (auto status = tree.setRadioButtonSelected(
                projectAssetViewButtons_[index],
                index == static_cast<u32>(projectAssetViewMode_));
            !status) {
            return status;
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::inspectedProjectAsset() const noexcept -> const Tina::Editor::ProjectAssetDescriptor*{
    return projectAssets_.selectedInspectorSnapshot();
}

auto EditorWorkspaceState::sourceImportUnitForAsset(
    Tina::Core::AssetId assetId) const noexcept
    -> const Tina::EditorApp::Detail::EditorSourceImportUnit*
{
    const auto* mapping = sourceImportMappingForAsset(assetId);
    if (mapping == nullptr) {
        return nullptr;
    }
    const auto index = static_cast<Tina::Core::usize>(mapping - sourceImportUnitOutputs_.data());
    if (index < sourceImportUnits_.size() && sourceImportUnits_[index].sourcePathUtf8 == mapping->sourceUtf8Path) {
        return &sourceImportUnits_[index];
    }
    const auto unit = std::find_if(
        sourceImportUnits_.begin(), sourceImportUnits_.end(),
        [mapping](const auto& candidate) {
            return candidate.sourcePathUtf8 == mapping->sourceUtf8Path;
        });
    return unit != sourceImportUnits_.end() ? &*unit : nullptr;
}

auto EditorWorkspaceState::sourceImportMappingForAsset(
    Tina::Core::AssetId assetId) const noexcept
    -> const Tina::Asset::SourceImportPipelineUnitOutput*
{
    if (!assetId) {
        return nullptr;
    }
    if (const auto* entry = findImportHistory(assetId); entry && entry->mappingIndex < sourceImportUnitOutputs_.size()) {
        return &sourceImportUnitOutputs_[entry->mappingIndex];
    }
    // The status index is best effort. Preserve command availability if it
    // could not be allocated or a Catalog refresh pruned the display history.
    for (const auto& mapping : sourceImportUnitOutputs_) {
        const bool ownsAsset = std::any_of(
            mapping.outputs.begin(), mapping.outputs.end(),
            [assetId](const Tina::Asset::SourceImportPipelineOutput& output) {
                return output.assetId == assetId;
            });
        if (ownsAsset) {
            return &mapping;
        }
    }
    return nullptr;
}

auto EditorWorkspaceState::projectAssetSupportsSourceRename(
    Tina::Core::AssetId assetId) const noexcept -> bool
{
    const auto* unit = sourceImportUnitForAsset(assetId);
    const auto* mapping = sourceImportMappingForAsset(assetId);
    if (!unit || !mapping) return false;
    return std::ranges::any_of(mapping->outputs, [&](const auto& output) {
        return output.assetId == assetId &&
            ((unit->kind == Detail::EditorSourceImportUnitKind::Texture && output.assetKind == AssetFormat::AssetKind::Texture2D) ||
             (unit->kind == Detail::EditorSourceImportUnitKind::Audio && output.assetKind == AssetFormat::AssetKind::AudioClip));
    });
}

auto EditorWorkspaceState::resolveProjectAssetItem(const void* state, u64 logicalIndex,
                                    UI::UIVirtualGridViewItemDescriptor& output) noexcept -> bool{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr) {
        return false;
    }
    const auto* asset = self->projectAssets_.visibleItem(
        static_cast<Tina::Core::usize>(logicalIndex));
    if (asset == nullptr) {
        return false;
    }
    const auto iconSource = editorIconContent(projectAssetIcon(asset->assetKind)).source;
    const EditorAssetImportStatus assetImportStatus =
        self->projectAssetImportStatus(asset->assetId);
    const bool assetImportPending =
        assetImportStatus == EditorAssetImportStatus::Preparing ||
        assetImportStatus == EditorAssetImportStatus::Copying ||
        assetImportStatus == EditorAssetImportStatus::Cooking ||
        assetImportStatus == EditorAssetImportStatus::Cancelling ||
        assetImportStatus == EditorAssetImportStatus::ReadyToCommit;
    const bool assetImportError =
        assetImportStatus == EditorAssetImportStatus::Error;
    UI::UIVirtualGridViewItemPresentation presentation{
        .secondaryLabel = Tina::Editor::projectAssetKindLabel(asset->assetKind),
        .statusLabel = self->projectAssetImportStatusLabel(asset->assetId),
        .status = assetImportPending
                      ? UI::UIVirtualGridViewItemStatus::Importing
                      : assetImportError
                            ? UI::UIVirtualGridViewItemStatus::Error
                            : UI::UIVirtualGridViewItemStatus::Ready,
        .preview = std::nullopt,
        .icon = iconSource,
    };

    const auto makeTextureSource = [&](Tina::Core::AssetId textureId,
                                       std::optional<UI::UIImagePixelRect> crop = std::nullopt)
        -> std::optional<UI::UIImageSource> {
        if (!textureId || !self->assetResources_.system.has_value()) {
            return std::nullopt;
        }
        const Tina::Asset::AssetHandle textureHandle = self->loadedAsset(
            textureId, Tina::AssetFormat::AssetKind::Texture2D);
        if (!textureHandle || !self->spriteBindings_ || self->spriteBindings_->bindingKey(textureHandle) == 0U) {
            return std::nullopt;
        }
        const Tina::Asset::CookedAssetFile* textureFile =
            self->assetResources_.system->tryGet(textureHandle);
        if (textureFile == nullptr) {
            return std::nullopt;
        }
        const auto texture = Tina::Asset::parseTexture2DFromCooked(*textureFile);
        if (!texture) return std::nullopt;
        const auto pixels = crop.value_or(UI::UIImagePixelRect{.width = texture->width, .height = texture->height});
        if (!pixels.width || !pixels.height || pixels.x > texture->width || pixels.y > texture->height ||
            pixels.width > texture->width - pixels.x || pixels.height > texture->height - pixels.y) {
            return std::nullopt;
        }
        return UI::UIImageSource{
            .texture = textureId,
            .sourcePixels = pixels,
            .texturePixelExtent = {.width = texture->width, .height = texture->height},
            .intrinsicLogicalSize = {
                .width = static_cast<float>(pixels.width),
                .height = static_cast<float>(pixels.height),
            },
        };
    };

    auto thumbnailId = asset->assetId;
    if (asset->assetKind == Tina::AssetFormat::AssetKind::Texture2D) {
        presentation.preview = makeTextureSource(thumbnailId);
    } else if (asset->assetKind == Tina::AssetFormat::AssetKind::Tileset &&
               asset->dependencies.size() == 1U &&
               asset->dependencies.front().expectedKind == Tina::AssetFormat::AssetKind::Texture2D) {
        // Share the atlas thumbnail already covered by the preview budget.
        thumbnailId = asset->dependencies.front().assetId;
        presentation.preview = makeTextureSource(thumbnailId);
    } else if (asset->assetKind == Tina::AssetFormat::AssetKind::Sprite &&
               self->assetResources_.system.has_value()) {
        const auto spriteHandle = self->resolvedPreviewSprite(asset->assetId);
        const Tina::Asset::CookedAssetFile* spriteFile = spriteHandle
            ? self->assetResources_.system->tryGet(spriteHandle)
            : nullptr;
        std::optional<Tina::Core::AssetId> textureId;
        if (spriteFile != nullptr) {
            for (Tina::Core::u32 dependencyIndex = 0;
                 dependencyIndex < spriteFile->header().dependencyCount;
                 ++dependencyIndex) {
                const auto dependency = spriteFile->dependency(dependencyIndex);
                if (dependency.has_value() &&
                    dependency->expectedKind == Tina::AssetFormat::AssetKind::Texture2D) {
                    textureId = dependency->assetId;
                    break;
                }
            }
        }
        std::optional<Tina::AssetFormat::SpritePayloadView> sprite;
        if (spriteFile != nullptr) {
            if (const auto parsed = Tina::Asset::parseSpriteFromCooked(*spriteFile);
                parsed) {
                sprite = *parsed;
            }
        }
        if (textureId.has_value() && sprite.has_value() &&
            std::isfinite(sprite->u0) && std::isfinite(sprite->v0) &&
            std::isfinite(sprite->u1) && std::isfinite(sprite->v1) &&
            sprite->u0 >= 0.0F && sprite->u0 <= 1.0F &&
            sprite->v0 >= 0.0F && sprite->v0 <= 1.0F &&
            sprite->u1 >= 0.0F && sprite->u1 <= 1.0F &&
            sprite->v1 >= 0.0F && sprite->v1 <= 1.0F &&
            sprite->u1 > sprite->u0 && sprite->v1 > sprite->v0) {
            const Tina::Asset::AssetHandle textureHandle = self->loadedAsset(
                *textureId, Tina::AssetFormat::AssetKind::Texture2D);
            const Tina::Asset::CookedAssetFile* textureFile = textureHandle
                ? self->assetResources_.system->tryGet(textureHandle)
                : nullptr;
            std::optional<Tina::AssetFormat::Texture2DPayloadView> texture;
            if (textureFile != nullptr) {
                if (const auto parsed = Tina::Asset::parseTexture2DFromCooked(*textureFile);
                    parsed && parsed->width != 0U && parsed->height != 0U) {
                    texture = *parsed;
                }
            }
            if (texture.has_value()) {
                const auto toPixel = [](float uv, Tina::Core::u16 extent) noexcept {
                    return static_cast<Tina::Core::u32>(std::lround(
                        static_cast<double>(uv) * static_cast<double>(extent)));
                };
                const Tina::Core::u32 left = toPixel(sprite->u0, texture->width);
                const Tina::Core::u32 top = toPixel(sprite->v0, texture->height);
                const Tina::Core::u32 right = toPixel(sprite->u1, texture->width);
                const Tina::Core::u32 bottom = toPixel(sprite->v1, texture->height);
                if (right > left && bottom > top &&
                    right <= texture->width && bottom <= texture->height) {
                    presentation.preview = makeTextureSource(*textureId, UI::UIImagePixelRect{
                        .x = left, .y = top, .width = right - left, .height = bottom - top});
                }
            }
        }
    }
    // Small sprites are magnified even in the smaller 40 px list slot. Keep
    // individual texels legible and prevent neighbouring atlas cells bleeding in.
    if (presentation.preview && presentation.preview->sourcePixels.width < 40U &&
        presentation.preview->sourcePixels.height < 40U) {
        presentation.sampling = UI::UIImageSampling::Nearest;
    }
    if (!presentation.preview && !assetImportPending && !assetImportError && self->thumbnailFailed(thumbnailId)) {
        presentation.status = UI::UIVirtualGridViewItemStatus::Missing;
        presentation.statusLabel = "Preview unavailable";
    }

    output = UI::UIVirtualGridViewItemDescriptor{
        .key = self->projectAssets_.visibleItemStableKey(
            static_cast<Tina::Core::usize>(logicalIndex)),
        .label = self->projectAssets_.visibleItemLabel(static_cast<Tina::Core::usize>(logicalIndex)),
        .enabled = true,
        .presentation = presentation,
    };
    return true;
}

} // namespace Tina::EditorApp::WorkspaceInternal
