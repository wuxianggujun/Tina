#include "EditorWorkspaceState.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

struct CommandPaletteCatalogEntry final {
    EditorCommand command = EditorCommand::ShowAbout;
    std::string_view name{};
    std::string_view shortcut{};
};

inline constexpr std::array kCommandPaletteCatalog{
    CommandPaletteCatalogEntry{EditorCommand::Save, "Save", "Ctrl+S"},
    CommandPaletteCatalogEntry{EditorCommand::SaveAs, "Save As", "Ctrl+Shift+S"},
    CommandPaletteCatalogEntry{EditorCommand::CloseActiveDocument, "Close Document", {}},
    CommandPaletteCatalogEntry{EditorCommand::CreateProject, "New Project", {}},
    CommandPaletteCatalogEntry{EditorCommand::OpenProject, "Open Project", {}},
    CommandPaletteCatalogEntry{EditorCommand::ImportSource, "Import Files", {}},
    CommandPaletteCatalogEntry{EditorCommand::ToggleAutoImport, "Toggle Auto Import Source", {}},
    CommandPaletteCatalogEntry{EditorCommand::ScanSource, "Scan Source Folder", {}},
    CommandPaletteCatalogEntry{EditorCommand::PublishCatalog, "Publish Saved Catalog", {}},
    CommandPaletteCatalogEntry{EditorCommand::ImportStreamAudio, "Import Stream Audio", {}},
    CommandPaletteCatalogEntry{EditorCommand::Undo, "Undo", "Ctrl+Z"},
    CommandPaletteCatalogEntry{EditorCommand::Redo, "Redo", "Ctrl+Y"},
    CommandPaletteCatalogEntry{EditorCommand::SceneCopy, "Copy", "Ctrl+C"},
    CommandPaletteCatalogEntry{EditorCommand::ScenePaste, "Paste", "Ctrl+V"},
    CommandPaletteCatalogEntry{EditorCommand::SceneDuplicate, "Duplicate", "Ctrl+D"},
    CommandPaletteCatalogEntry{EditorCommand::SceneDelete, "Delete", "Delete"},
    CommandPaletteCatalogEntry{EditorCommand::SceneAdd, "Add Node", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::SceneSaveSubtreeTemplate, "Save as Prefab2D", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::ScenePasteSubtreeTemplate, "Place Prefab2D Instance", {}},
    CommandPaletteCatalogEntry{EditorCommand::SceneReparentRoot, "Move to Root", {}},
    CommandPaletteCatalogEntry{EditorCommand::SwitchToWorld2D, "Switch to 2D", "Ctrl+1"},
    CommandPaletteCatalogEntry{EditorCommand::SwitchToWorld3D, "Switch to 3D", "Ctrl+2"},
    CommandPaletteCatalogEntry{EditorCommand::ViewportResetView, "Frame All", "Ctrl+0"},
    CommandPaletteCatalogEntry{EditorCommand::SceneFocus, "Focus Selection", "Ctrl+F"},
    CommandPaletteCatalogEntry{EditorCommand::ToggleCameraPreview, "Camera Preview", {}},
    CommandPaletteCatalogEntry{EditorCommand::ViewportCyclePreset, "Cycle 3D View", {}},
    CommandPaletteCatalogEntry{EditorCommand::ViewportPresetTop, "3D View Top", {}},
    CommandPaletteCatalogEntry{EditorCommand::ViewportPresetFront, "3D View Front", {}},
    CommandPaletteCatalogEntry{EditorCommand::ViewportPresetRight, "3D View Right", {}},
    CommandPaletteCatalogEntry{EditorCommand::PlayStartOrResume, "Play / Resume", "F6"},
    CommandPaletteCatalogEntry{EditorCommand::PlayPause, "Pause", {}},
    CommandPaletteCatalogEntry{EditorCommand::PlayStep, "Step", "F7"},
    CommandPaletteCatalogEntry{EditorCommand::PlayStop, "Stop", "F8"},
    CommandPaletteCatalogEntry{EditorCommand::BindTileset, "Bind Tileset from Selected Texture or Tileset", {}},
    CommandPaletteCatalogEntry{EditorCommand::EditTileSolids, "Edit Solid Tiles in Bound Tileset", {}},
    CommandPaletteCatalogEntry{EditorCommand::PaintTile, "Paint Tile", {}},
    CommandPaletteCatalogEntry{EditorCommand::EraseTile, "Erase Tile", {}},
    CommandPaletteCatalogEntry{EditorCommand::ToggleTileLayer, "Show / Hide TileMap Layer", {}},
    CommandPaletteCatalogEntry{EditorCommand::ToggleTileLayerLock, "Lock / Unlock TileMap Layer", {}},
    CommandPaletteCatalogEntry{EditorCommand::RaiseTileLayer, "Move TileMap Layer Up", {}},
    CommandPaletteCatalogEntry{EditorCommand::LowerTileLayer, "Move TileMap Layer Down", {}},
    CommandPaletteCatalogEntry{EditorCommand::AddTileLayer, "Add Tile Layer", {}},
    CommandPaletteCatalogEntry{EditorCommand::AddObjectLayer, "Add Object Layer", {}},
    CommandPaletteCatalogEntry{EditorCommand::PlaceTilePoint, "Place TileMap Point", {}},
    CommandPaletteCatalogEntry{EditorCommand::PlaceTileRectangle, "Place TileMap Rectangle", {}},
    CommandPaletteCatalogEntry{EditorCommand::CookTileMapPreview, "Cook TileMap Preview", {}},
    CommandPaletteCatalogEntry{EditorCommand::BakeNavigation2D, "Bake Navigation 2D", {}},
    CommandPaletteCatalogEntry{EditorCommand::ToggleTileObjectBlocker, "Toggle Navigation Blocker", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::GenerateTileMapGameplay, "Generate TileMap Gameplay", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationTogglePlayback, "Animation Play/Pause", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationPreviousFrame, "Animation Previous Frame", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationNextFrame, "Animation Next Frame", {}},
    CommandPaletteCatalogEntry{EditorCommand::AnimationAddFrame, "Animation Add Frame", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationDuplicateFrame, "Animation Duplicate Frame", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationDeleteFrame, "Animation Delete Frame", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationCycleMode, "Animation Cycle Mode", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::AnimationCookPreview, "Animation Cook Preview", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::OpenSelectedProjectAsset, "Open Selected Asset", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::InspectSelectedProjectAsset, "Inspect Selected Asset", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::ReimportSelectedProjectAsset, "Reimport Selected Asset", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::LocateProjectAssetSource, "Locate Source", {}},
    CommandPaletteCatalogEntry{EditorCommand::CopyProjectAssetId, "Copy Asset Id", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::CopyProjectAssetSourcePath, "Copy Source Path", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::RenameSelectedProjectAsset, "Rename Selected Asset", {}},
    CommandPaletteCatalogEntry{EditorCommand::NewProjectAssetFolder, "New Folder", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::RemoveSelectedProjectAsset, "Remove Selected Asset", {}},
    CommandPaletteCatalogEntry{
        EditorCommand::RefreshProjectCatalog, "Refresh Catalog", {}},
    CommandPaletteCatalogEntry{EditorCommand::FxPreviewPlay, "Fx Preview Play", {}},
    CommandPaletteCatalogEntry{EditorCommand::FxPreviewRestart, "Fx Preview Restart", {}},
    CommandPaletteCatalogEntry{EditorCommand::AudioPreviewPlay, "Audio Preview Play", {}},
    CommandPaletteCatalogEntry{EditorCommand::AudioPreviewStop, "Audio Preview Stop", {}},
    CommandPaletteCatalogEntry{EditorCommand::ShowAbout, "About Tina Editor", {}},
};

[[nodiscard]] constexpr char asciiLower(char value) noexcept
{
    return value >= 'A' && value <= 'Z'
               ? static_cast<char>(value + ('a' - 'A'))
               : value;
}

[[nodiscard]] bool asciiSubsequenceInsensitive(std::string_view text,
                                               std::string_view needle) noexcept
{
    if (needle.empty()) {
        return true;
    }
    Tina::Core::usize cursor = 0;
    for (char expected : needle) {
        expected = asciiLower(expected);
        bool found = false;
        while (cursor < text.size()) {
            if (asciiLower(text[cursor++]) == expected) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] u32 commandPaletteMatchRank(std::string_view name,
                                          std::string_view shortcut,
                                          std::string_view filter) noexcept
{
    if (filter.empty()) {
        return 1U;
    }
    if (editorSearchContains(name, filter)) {
        return 2U;
    }
    if (!shortcut.empty() && editorSearchContains(shortcut, filter)) {
        return 3U;
    }
    if (asciiSubsequenceInsensitive(name, filter)) {
        return 4U;
    }
    return 0U;
}

[[nodiscard]] bool commandAllowedDuringPlay(EditorCommand command) noexcept
{
    switch (command) {
    case EditorCommand::PlayStartOrResume:
    case EditorCommand::PlayPause:
    case EditorCommand::PlayStep:
    case EditorCommand::PlayStop:
    case EditorCommand::SceneFocus:
    case EditorCommand::ViewportResetView:
    case EditorCommand::ViewportCyclePreset:
    case EditorCommand::ViewportPresetTop:
    case EditorCommand::ViewportPresetFront:
    case EditorCommand::ViewportPresetRight:
    case EditorCommand::ShowAbout:
    case EditorCommand::ShowCommandPalette:
    case EditorCommand::HideCommandPalette:
    case EditorCommand::CommandPaletteExecute:
        return true;
    default:
        return false;
    }
}

} // namespace

auto EditorWorkspaceState::commandPaletteAvailability(EditorCommand command) const noexcept
    -> EditorWorkspaceState::CommandAvailability
{
    if (playSessionActive() && !commandAllowedDuringPlay(command)) {
        return {.enabled = false, .reason = "Play session is active"};
    }
    if (targetsProjectAsset(command)) {
        if (!commandPaletteAsset_.id || commandPaletteAsset_.id != selectedProjectAssetTarget()) {
            return {.enabled = false, .reason = "Select a visible Project Asset"};
        }
        return projectAssetCommandAvailability(command, commandPaletteAsset_);
    }
    switch (command) {
    case EditorCommand::Undo:
        return activeCanUndo()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Nothing to undo"};
    case EditorCommand::Redo:
        return activeCanRedo()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Nothing to redo"};
    case EditorCommand::SaveAs:
        if (prefab2DEditingContext() && !temporaryProjectActive()) {
            return {.enabled = false, .reason = "Use Save to publish the Prefab to the project Catalog"};
        }
        return {.enabled = true};
    case EditorCommand::Save:
    case EditorCommand::CloseActiveDocument:
        return {.enabled = true};
    case EditorCommand::SceneCopy:
    case EditorCommand::SceneDuplicate:
    case EditorCommand::SceneDelete:
    case EditorCommand::SceneFocus:
    case EditorCommand::SceneSaveSubtreeTemplate:
    case EditorCommand::SceneReparentRoot:
        if (!sceneDocumentActive()) {
            return {.enabled = false,
                    .reason = "Requires a World2D or World3D document"};
        }
        if (stableEntityIdForHierarchyItem(selectionKey_) == 0U) {
            return {.enabled = false, .reason = "Select a scene node"};
        }
        return {.enabled = true};
    case EditorCommand::ScenePaste:
    case EditorCommand::ScenePasteSubtreeTemplate:
        if (!sceneDocumentActive()) {
            return {.enabled = false,
                    .reason = "Requires a World2D or World3D document"};
        }
        if (command == EditorCommand::ScenePaste &&
            sceneClipboardKind_ == SceneClipboardKind::Empty) {
            return {.enabled = false, .reason = "Scene clipboard is empty"};
        }
        return {.enabled = true};
    case EditorCommand::SceneAdd:
        return sceneDocumentActive()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false,
                         .reason = "Requires a World2D or World3D document"};
    case EditorCommand::ToggleCameraPreview:
        return workspaceMode_ == WorkspaceMode::World2D && authoringEnabled()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Requires the 2D workspace"};
    case EditorCommand::ViewportCyclePreset:
    case EditorCommand::ViewportPresetTop:
    case EditorCommand::ViewportPresetFront:
    case EditorCommand::ViewportPresetRight:
        return workspaceMode_ == WorkspaceMode::World3D
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Requires the 3D workspace"};
    case EditorCommand::PlayPause:
    case EditorCommand::PlayStep:
    case EditorCommand::PlayStop:
        return playSessionActive()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Play session is not active"};
    case EditorCommand::PaintTile:
    case EditorCommand::EraseTile:
    case EditorCommand::ToggleTileLayer:
    case EditorCommand::ToggleTileLayerLock:
    case EditorCommand::RaiseTileLayer:
    case EditorCommand::LowerTileLayer:
    case EditorCommand::AddTileLayer:
    case EditorCommand::AddObjectLayer:
    case EditorCommand::PlaceTilePoint:
    case EditorCommand::PlaceTileRectangle:
    case EditorCommand::ToggleTileObjectBlocker:
        return tileLayerCommandAvailability(command);
    case EditorCommand::GenerateTileMapGameplay:
        return gameplaySourceLayer() ? CommandAvailability{.enabled = true}
            : CommandAvailability{.reason = "Select a visible object layer"};
    case EditorCommand::BakeNavigation2D:
        return navigationBakeAvailability();
    case EditorCommand::EditTileSolids:
        return tileSolidsAvailability();
    case EditorCommand::CookTileMapPreview:
        return tileMapEditingContext()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Requires TileMap editing"};
    case EditorCommand::AnimationTogglePlayback:
    case EditorCommand::AnimationPreviousFrame:
    case EditorCommand::AnimationNextFrame:
    case EditorCommand::AnimationAddFrame:
    case EditorCommand::AnimationDuplicateFrame:
    case EditorCommand::AnimationDeleteFrame:
    case EditorCommand::AnimationCycleMode:
    case EditorCommand::AnimationCookPreview:
        return workspaceMode_ == WorkspaceMode::World2D
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false,
                         .reason = "Sprite animation is available in 2D"};
    case EditorCommand::FxPreviewPlay:
    case EditorCommand::FxPreviewRestart:
        return fxEditingContext()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Requires an open Fx2D document"};
    case EditorCommand::AudioPreviewPlay:
        if (const auto reason = audioPreviewBlockReason(); !reason.empty()) {
            return {.enabled = false, .reason = reason};
        }
        if (pendingAudioPreviewStop_ || audioPreviewStopQueued_ || pendingAudioPreviewPlay_) {
            return {.enabled = false, .reason = "Audio preview is changing"};
        }
        return resolveAudioPreviewTarget().has_value()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false,
                         .reason = "Select an AudioClip or AudioPlayer2D"};
    case EditorCommand::AudioPreviewStop:
        return canStopAudioPreview()
                   ? CommandAvailability{.enabled = true}
                   : CommandAvailability{
                         .enabled = false, .reason = "Audio preview is not playing"};
    case EditorCommand::PublishCatalog:
        if (temporaryProjectActive()) return {.enabled = false, .reason = "Save the project first"};
        [[fallthrough]];
    case EditorCommand::ScanSource:
    case EditorCommand::NewProjectAssetFolder:
        if (!activeProjectWorkspace_) return {.enabled = false, .reason = "Open a project first"};
        if (projectCatalogOperationPending()) return {.enabled = false, .reason = "Finish the current import"};
        return {.enabled = true};
    case EditorCommand::ToggleAutoImport:
    case EditorCommand::RefreshProjectCatalog:
    case EditorCommand::CreateProject:
    case EditorCommand::OpenProject:
    case EditorCommand::ImportSource:
    case EditorCommand::ImportStreamAudio:
    case EditorCommand::SwitchToWorld2D:
    case EditorCommand::SwitchToWorld3D:
    case EditorCommand::ViewportResetView:
    case EditorCommand::PlayStartOrResume:
    case EditorCommand::ShowAbout:
        return {.enabled = true};
    default:
        return {.enabled = false, .reason = "Command is not available"};
    }
}

bool EditorWorkspaceState::workspaceShortcutsBlocked() const noexcept
{
    return commandPaletteOpen_ || preferencesOpen_ || tileSolids_ || pendingSceneAddRequest_ ||
           spriteAssetPickerVisible_ || pendingSceneDeleteConfirmation_ ||
           pendingProjectAssetRemoveConfirmation_ || projectAssetNameEdit_ || pendingDirtyCloseKey_ ||
           autosaveRecoveryPending() || hierarchyRename_;
}

auto EditorWorkspaceState::showCommandPalette(Tina::PrimaryWindowUITreeUpdater& tree)
    -> Tina::Core::Status
{
    if (workspaceShortcutsBlocked()) {
        return Tina::Core::success();
    }
    auto aboutOpen = tree.isDialogOpen(aboutDialog_.modal);
    if (!aboutOpen) return Tina::Core::failure(std::move(aboutOpen.error()));
    if (*aboutOpen) return Tina::Core::success();
    if (auto status = tree.setText(commandPaletteSearchInput_, {}); !status) {
        return status;
    }
    commandPaletteAsset_ = projectAssetCommandTarget(selectedProjectAssetTarget());
    if (auto status = rebuildCommandPaletteResults(tree, {}); !status) {
        return status;
    }
    if (auto status = tree.openDialog(commandPaletteDialog_.modal); !status) {
        return status;
    }
    commandPaletteOpen_ = true;
    pendingCommandPaletteFocus_ = true;
    authoringFeedback_ = "Command palette: type to filter, Enter to run";
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideCommandPalette(Tina::PrimaryWindowUITreeUpdater& tree)
    -> Tina::Core::Status
{
    if (!commandPaletteOpen_) {
        return Tina::Core::success();
    }
    if (auto status = tree.dismissDialog(commandPaletteDialog_.modal); !status) {
        return status;
    }
    commandPaletteOpen_ = false;
    commandPaletteAsset_ = {};
    pendingCommandPaletteFocus_ = false;
    // Modal publication restores the opener or passes it to the next dialog.
    return Tina::Core::success();
}

auto EditorWorkspaceState::commandPaletteRowLabel(
    Tina::Core::usize catalogIndex, std::string_view reason) -> std::string_view
{
    const auto key = std::pair{catalogIndex, reason};
    if (const auto found = commandPaletteLabels_.find(key); found != commandPaletteLabels_.end()) {
        return found->second;
    }
    const auto& entry = kCommandPaletteCatalog[catalogIndex];
    std::string label{entry.name};
    if (!entry.shortcut.empty()) {
        label += "  ";
        label += entry.shortcut;
    }
    if (!reason.empty()) {
        label += "  — ";
        label += reason;
    }
    return commandPaletteLabels_.emplace(key, std::move(label)).first->second;
}

auto EditorWorkspaceState::rebuildCommandPaletteResults(
    Tina::PrimaryWindowUITreeUpdater& tree, std::string_view filter) -> Tina::Core::Status
{
    struct RankedMatch final {
        u32 rank = 0;
        Tina::Core::usize catalogIndex = 0;
    };
    std::array<RankedMatch, kCommandPaletteCatalog.size()> ranked{};
    Tina::Core::usize matchCount = 0;
    for (Tina::Core::usize index = 0; index < kCommandPaletteCatalog.size();
         ++index) {
        const auto& entry = kCommandPaletteCatalog[index];
        const u32 rank = commandPaletteMatchRank(
            entry.name, entry.shortcut, filter);
        if (rank == 0U) {
            continue;
        }
        ranked[matchCount++] = RankedMatch{.rank = rank, .catalogIndex = index};
    }
    std::sort(
        ranked.begin(), ranked.begin() + static_cast<Tina::Core::isize>(matchCount),
        [](const RankedMatch& left, const RankedMatch& right) {
            if (left.rank != right.rank) {
                return left.rank < right.rank;
            }
            return left.catalogIndex < right.catalogIndex;
        });
    try {
        std::vector<CommandPaletteRow> rows;
        rows.reserve(matchCount);
        for (Tina::Core::usize index = 0; index < matchCount; ++index) {
            const auto catalogIndex = ranked[index].catalogIndex;
            const auto& entry = kCommandPaletteCatalog[catalogIndex];
            const auto availability = commandPaletteAvailability(entry.command);
            rows.push_back(CommandPaletteRow{
                .catalogIndex = catalogIndex,
                .availability = availability,
                .label = commandPaletteRowLabel(catalogIndex, availability.reason),
            });
        }
        commandPaletteFilterUtf8_ = filter;
        commandPaletteRows_.swap(rows);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Command palette list allocation failed");
    }
    if (auto status = commandPaletteResults_.showEmpty(tree, commandPaletteRows_.empty()); !status) {
        return status;
    }
    if (auto status = tree.invalidateListViewItems(commandPaletteResults_.collection); !status) {
        return status;
    }
    if (commandPaletteRows_.empty()) {
        if (auto status = tree.clearListViewSelection(commandPaletteResults_.collection); !status) {
            return status;
        }
        observedCommandPaletteSelectionIndex_.reset();
    } else {
        if (auto status = tree.setListViewSelectedIndex(commandPaletteResults_.collection, 0U); !status) {
            return status;
        }
        if (auto status = tree.scrollListViewToIndex(
                commandPaletteResults_.collection, 0U, UI::UIListViewScrollAlignment::Start); !status) {
            return status;
        }
        observedCommandPaletteSelectionIndex_ = 0U;
    }
    return updateCommandPaletteSummary(tree);
}

auto EditorWorkspaceState::updateCommandPaletteSummary(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto selected = observedCommandPaletteSelectionIndex_;
    const bool selectedEnabled = selected && *selected < commandPaletteRows_.size() &&
        commandPaletteRows_[static_cast<Tina::Core::usize>(*selected)].availability.enabled;
    std::string summary;
    try {
        if (commandPaletteRows_.empty()) {
            summary = "0 commands";
        } else {
            summary = std::to_string(commandPaletteRows_.size());
            summary += commandPaletteRows_.size() == 1U ? " command" : " commands";
            if (!selected) {
                summary += " · select a command";
            } else if (!selectedEnabled) {
                summary += " · selected command is unavailable";
            } else {
                summary += " · Enter runs the selected command";
            }
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Command palette summary allocation failed");
    }
    if (auto status = tree.setText(commandPaletteSummary_, summary); !status) {
        return status;
    }
    return tree.setEnabled(commandPaletteDialog_.actions[CommandPaletteRunActionIndex],
                           selectedEnabled);
}

auto EditorWorkspaceState::updateCommandPaletteUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!commandPaletteOpen_) {
        return Tina::Core::success();
    }
    auto text = tree.text(commandPaletteSearchInput_);
    if (!text) {
        return Tina::Core::failure(std::move(text.error()));
    }
    auto activation = tree.takeListViewActivation(commandPaletteResults_.collection);
    if (!activation) {
        return Tina::Core::failure(std::move(activation.error()));
    }
    if (*text != commandPaletteFilterUtf8_) {
        // Discard commands from the previous result set, even if its first
        // row and the newly filtered first row happen to share an index.
        updateSearchConfirmation(EditorCommand::CommandPaletteExecute, {.changed = true});
        return rebuildCommandPaletteResults(tree, *text);
    }

    auto selection = tree.listViewSelection(commandPaletteResults_.collection);
    if (!selection) {
        return Tina::Core::failure(std::move(selection.error()));
    }
    std::optional<u64> selected;
    if (selection->hasValue() && selection->logicalIndex < commandPaletteRows_.size() &&
        commandPaletteRows_[static_cast<Tina::Core::usize>(selection->logicalIndex)].catalogIndex + 1U ==
            selection->key) {
        selected = selection->logicalIndex;
    }
    bool summaryChanged = selected != observedCommandPaletteSelectionIndex_;
    updateSearchConfirmation(EditorCommand::CommandPaletteExecute,
        {.changed = summaryChanged, .activated = selected && *activation == *selection});
    bool itemsChanged = false;
    try {
        for (Tina::Core::usize index = 0U; index < commandPaletteRows_.size(); ++index) {
            auto& row = commandPaletteRows_[index];
            const auto& entry = kCommandPaletteCatalog[row.catalogIndex];
            const auto availability = commandPaletteAvailability(entry.command);
            if (row.availability.reason != availability.reason) {
                row.label = commandPaletteRowLabel(row.catalogIndex, availability.reason);
                itemsChanged = true;
            }
            if (selected && *selected == index &&
                row.availability.enabled != availability.enabled) {
                summaryChanged = true;
            }
            row.availability = availability;
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Command palette row allocation failed");
    }
    if (itemsChanged) {
        if (auto status = tree.invalidateListViewItems(commandPaletteResults_.collection); !status) {
            return status;
        }
    }
    observedCommandPaletteSelectionIndex_ = selected;
    return summaryChanged ? updateCommandPaletteSummary(tree) : Tina::Core::success();
}

auto EditorWorkspaceState::executeCommandPaletteSelection(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto selected = observedCommandPaletteSelectionIndex_;
    if (!commandPaletteOpen_ || !selected || *selected >= commandPaletteRows_.size()) {
        return Tina::Core::success();
    }
    const CommandPaletteRow& row =
        commandPaletteRows_[static_cast<Tina::Core::usize>(*selected)];
    const EditorCommand command = kCommandPaletteCatalog[row.catalogIndex].command;
    if (!commandPaletteAvailability(command).enabled) {
        authoringFeedback_ = "Command palette: the selected command is unavailable";
        return Tina::Core::success();
    }
    const auto assetId = commandPaletteAsset_.id;
    if (auto status = hideCommandPalette(tree); !status) {
        return status;
    }
    queueEditorCommand(command, assetId);
    return Tina::Core::success();
}

auto EditorWorkspaceState::commandPaletteDataSource() const noexcept
    -> UI::UIListViewDataSource
{
    return UI::UIListViewDataSource{
        .state = this,
        .itemCount = &EditorWorkspaceState::commandPaletteItemCount,
        .resolveItem = &EditorWorkspaceState::resolveCommandPaletteItem,
    };
}

auto EditorWorkspaceState::commandPaletteItemCount(const void* state) noexcept -> u64
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    return self != nullptr ? self->commandPaletteRows_.size() : 0U;
}

auto EditorWorkspaceState::resolveCommandPaletteItem(
    const void* state, u64 logicalIndex,
    UI::UIListViewItemDescriptor& output) noexcept -> bool
{
    const auto* self = static_cast<const EditorWorkspaceState*>(state);
    if (self == nullptr || logicalIndex >= self->commandPaletteRows_.size()) {
        return false;
    }
    const auto& row =
        self->commandPaletteRows_[static_cast<Tina::Core::usize>(logicalIndex)];
    output = UI::UIListViewItemDescriptor{
        .key = static_cast<u64>(row.catalogIndex) + 1U,
        .label = row.label,
        .enabled = true,
    };
    return true;
}

} // namespace Tina::EditorApp::WorkspaceInternal
