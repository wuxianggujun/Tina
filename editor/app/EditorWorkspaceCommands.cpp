#include "EditorWorkspaceState.hpp"
#include <tina/core/text/ParseInteger.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/editor/EditorErrors.hpp>
#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::sceneAddTemplateCount() const noexcept
    -> Tina::Core::usize
{
    return workspaceMode_ == WorkspaceMode::World2D
               ? Tina::Editor::world2DNodeTemplateRegistry().size()
               : Tina::Editor::world3DNodeTemplateRegistry().size();
}

auto EditorWorkspaceState::showSceneAddModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingDirtyCloseKey_.has_value() || !sceneDocumentActive()) {
        return Tina::Core::success();
    }
    const auto* activeTab = documentTabs_.activeTab();
    if (activeTab == nullptr) {
        return Tina::Core::success();
    }
    // The selected item becomes the parent, matching what SceneAdd did before
    // the picker existed.
    const u32 parentStableId = pendingSceneAddParentOverride_.has_value()
                                   ? *pendingSceneAddParentOverride_
                                   : (assetInspectorActive_
                                          ? 0U
                                          : stableEntityIdForHierarchyItem(selectionKey_));
    pendingSceneAddParentOverride_.reset();
    pendingSceneAddRequest_ = SceneAddRequest{
        .documentKey = activeTab->key,
        .workspace = workspaceMode_,
        .parentStableId = parentStableId,
        .documentRevision = activeDocumentRevision(),
    };
    const auto registry = workspaceMode_ == WorkspaceMode::World2D
        ? Tina::Editor::world2DNodeTemplateRegistry() : Tina::Editor::world3DNodeTemplateRegistry();
    std::vector<EditorPickerItem> items;
    try {
        items.reserve(registry.size());
        for (const auto& entry : registry) {
            items.push_back({.label = std::string{entry.displayName},
                             .category = entry.category, .keywords = entry.description});
        }
    } catch (const std::bad_alloc&) {
        pendingSceneAddRequest_.reset();
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Create Node catalog allocation failed");
    }
    if (sceneAddTemplateIndex_ >= sceneAddTemplateCount()) {
        sceneAddTemplateIndex_ = 0;
    }
    if (auto status = sceneAddPicker_.open(tree, std::move(items), sceneAddTemplateIndex_, true);
        !status) {
        pendingSceneAddRequest_.reset();
        return status;
    }
    if (auto status = refreshSceneAddModalUi(tree); !status) {
        pendingSceneAddRequest_.reset();
        return status;
    }
    if (auto status = tree.openDialog(sceneAddDialog_.modal); !status) {
        pendingSceneAddRequest_.reset();
        return status;
    }
    authoringFeedback_ = "Choose the node kind to create";
    pendingSceneAddDialogFocus_ = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideSceneAddModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingSceneAddRequest_.has_value()) {
        return Tina::Core::success();
    }
    if (auto status = tree.dismissDialog(sceneAddDialog_.modal); !status) {
        return status;
    }
    if (auto status = sceneAddPicker_.close(tree); !status) {
        return status;
    }
    pendingSceneAddRequest_.reset();
    sceneAddCanCreate_ = false;
    pendingSceneAddDialogFocus_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::createNodeFromSceneAddRequest(
    Tina::PrimaryWindowUITreeUpdater& tree,
    std::optional<u32>& hierarchyRefreshStableId,
    bool& requiresPreviewValidation) -> Tina::Core::Status
{
    if (!pendingSceneAddRequest_.has_value() ||
        pendingSceneAddRequest_->creating || !sceneAddCanCreate_ ||
        sceneAddPicker_.selected() != sceneAddTemplateIndex_) {
        return Tina::Core::success();
    }
    pendingSceneAddRequest_->creating = true;
    const SceneAddRequest request = *pendingSceneAddRequest_;
    const auto* activeTab = documentTabs_.activeTab();
    // The picker is modal, but a queued command or an external reload can still
    // land first, so the captured target is re-checked before publishing.
    const bool targetIsCurrent =
        activeTab != nullptr && activeTab->key == request.documentKey &&
        workspaceMode_ == request.workspace && sceneDocumentActive() &&
        activeDocumentRevision() == request.documentRevision &&
        (request.parentStableId == 0U ||
         hierarchyRow(request.parentStableId) != nullptr);
    if (!targetIsCurrent) {
        authoringFeedback_ =
            "Create cancelled: the target or canonical document changed before confirmation";
        return hideSceneAddModal(tree);
    }
    const auto slot = static_cast<Tina::Core::usize>(sceneAddTemplateIndex_);
    if (slot >= sceneAddTemplateCount()) {
        authoringFeedback_ = "Create cancelled: the node kind is unavailable";
        return hideSceneAddModal(tree);
    }
    if (request.workspace == WorkspaceMode::World2D && prefab2DEditingContext() &&
        static_cast<Tina::Editor::World2DNodeTemplate>(slot) ==
            Tina::Editor::World2DNodeTemplate::PrefabInstance2D) {
        authoringFeedback_ =
            "Prefab2D documents cannot contain PrefabInstance2D nodes";
        return hideSceneAddModal(tree);
    }

    Tina::Core::Result<Tina::Editor::EditorSceneOperationResult> added =
        Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Editor scene node template is unknown");
    std::string_view createdKind{};
    auto resolvedAssets = resolveNodeTemplateAssets(
        slot, request.workspace == WorkspaceMode::World2D);
    if (!resolvedAssets) {
        return Tina::Core::failure(std::move(resolvedAssets.error()));
    }
    const std::string_view templateDisplayName =
        request.workspace == WorkspaceMode::World2D
            ? Tina::Editor::world2DNodeTemplateRegistry()[slot].displayName
            : Tina::Editor::world3DNodeTemplateRegistry()[slot].displayName;
    // A node bound to an absent AssetId renders nothing and reports as a plain
    // Node2D, so the refusal happens before the document is touched.
    if (!resolvedAssets->missingAssetKindName.empty()) {
        try {
            authoringFeedback_.assign("Create cancelled: ");
            authoringFeedback_ += templateDisplayName;
            authoringFeedback_ += " requires a ";
            authoringFeedback_ += resolvedAssets->missingAssetKindName;
            authoringFeedback_ +=
                " asset. Import one, then select it in Project Assets.";
        } catch (const std::bad_alloc&) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::OutOfMemory,
                "Create Node rejection feedback allocation failed");
        }
        return hideSceneAddModal(tree);
    }
    createdKind = templateDisplayName;
    if (request.workspace == WorkspaceMode::World2D) {
        added = Tina::Editor::addWorld2DNode(
            document_,
            static_cast<Tina::Editor::World2DNodeTemplate>(slot),
            request.parentStableId, resolvedAssets->world2D);
    } else {
        added = Tina::Editor::addWorld3DNode(
            document3D_, static_cast<Tina::Editor::World3DNodeTemplate>(slot),
            request.parentStableId, resolvedAssets->world3D);
    }
    if (!added) {
        Tina::Core::Error createError = std::move(added.error());
        if (auto status = reportAuthoringFailure(
                "Create failed; scene hierarchy preserved: ", createError);
            !status) {
            return status;
        }
        return hideSceneAddModal(tree);
    }

    hierarchyRefreshStableId = added->primaryStableId;
    requiresPreviewValidation = true;
    ++counters_.authoringEdits;
    ++counters_.sceneAddCommands;
    if (options_.autoDemo) {
        counters_.automaticAddedStableId = added->primaryStableId;
    }
    try {
        authoringFeedback_ = createdKind;
        authoringFeedback_ += " added as one scene revision";
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Create Node feedback allocation failed");
    }
    return hideSceneAddModal(tree);
}

auto EditorWorkspaceState::refreshSceneAddModalUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    const auto registry = world2D
                              ? Tina::Editor::world2DNodeTemplateRegistry()
                              : Tina::Editor::world3DNodeTemplateRegistry();
    try {
        std::string parentText = "Parent: ";
        const u32 parentStableId = pendingSceneAddRequest_.has_value()
                                       ? pendingSceneAddRequest_->parentStableId
                                       : 0U;
        const EditorHierarchyRow* parentRow = hierarchyRow(parentStableId);
        parentText += parentStableId != 0U && parentRow != nullptr
                          ? std::string_view{parentRow->label}
                          : (world2D ? std::string_view{"World2D Scene"}
                                     : std::string_view{"World3D Scene"});
        if (auto status = tree.setText(sceneAddParentLabel_, parentText);
            !status) {
            return status;
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Create Node parent label allocation failed");
    }

    const auto choice = sceneAddPicker_.selected();
    if (!choice || *choice >= registry.size()) {
        sceneAddCanCreate_ = false;
        if (auto status = tree.setEnabled(sceneAddCreateButton_, false); !status) {
            return status;
        }
        return tree.setText(sceneAddDescription_, {});
    }
    const auto selected = *choice;
    sceneAddTemplateIndex_ = static_cast<u32>(selected);
    auto resolvedAssets = resolveNodeTemplateAssets(selected, world2D);
    if (!resolvedAssets) {
        return Tina::Core::failure(std::move(resolvedAssets.error()));
    }
    const auto missingAssetKindName = resolvedAssets->missingAssetKindName;
    bool selectedParentAcceptsCreation = missingAssetKindName.empty();
    const bool nestedPrefab = world2D && prefab2DEditingContext() &&
        selected == static_cast<Tina::Core::usize>(Tina::Editor::World2DNodeTemplate::PrefabInstance2D);
    if (selectedParentAcceptsCreation && world2D &&
        selected == static_cast<Tina::Core::usize>(
                        Tina::Editor::World2DNodeTemplate::CollisionShape2D)) {
        const u32 parentStableId = pendingSceneAddRequest_.has_value()
                                       ? pendingSceneAddRequest_->parentStableId
                                       : 0U;
        const EditorHierarchyRow* parentRow = hierarchyRow(parentStableId);
        selectedParentAcceptsCreation = parentRow != nullptr &&
            (parentRow->kindName == "StaticBody2D" ||
             parentRow->kindName == "RigidBody2D" ||
             parentRow->kindName == "CharacterBody2D" ||
             parentRow->kindName == "Area2D");
    }
    sceneAddCanCreate_ = selectedParentAcceptsCreation && !nestedPrefab;
    if (auto status = tree.setEnabled(sceneAddCreateButton_, sceneAddCanCreate_);
        !status) {
        return status;
    }
    if (nestedPrefab) {
        return tree.setText(sceneAddDescription_,
                            "Prefab2D documents cannot contain PrefabInstance2D nodes.");
    }
    if (!selectedParentAcceptsCreation && missingAssetKindName.empty()) {
        return tree.setText(sceneAddDescription_,
            "CollisionShape2D needs a StaticBody2D, RigidBody2D, CharacterBody2D or Area2D parent.");
    }
    if (!missingAssetKindName.empty()) {
        try {
            sceneAddDescriptionUtf8_.assign("Requires a ");
            sceneAddDescriptionUtf8_ += missingAssetKindName;
            sceneAddDescriptionUtf8_ +=
                " asset in this project. Import one, then select it in Project Assets.";
        } catch (const std::bad_alloc&) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::OutOfMemory,
                "Create Node description allocation failed");
        }
        return tree.setText(sceneAddDescription_, sceneAddDescriptionUtf8_);
    }
    return tree.setText(sceneAddDescription_, registry[selected].description);
}

auto EditorWorkspaceState::updateSceneAddSearch(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingSceneAddRequest_) {
        return Tina::Core::success();
    }
    auto update = sceneAddPicker_.update(tree);
    if (!update) {
        return Tina::Core::failure(std::move(update.error()));
    }
    if (update->changed) {
        if (auto status = refreshSceneAddModalUi(tree); !status) {
            return status;
        }
    }
    updateSearchConfirmation(EditorCommand::SceneAddConfirm,
        {.changed = update->changed, .activated = update->activated && sceneAddCanCreate_});
    return Tina::Core::success();
}

void EditorWorkspaceState::requestHierarchyRename(u32 stableId) noexcept
{
    if (stableId == 0U || !sceneDocumentActive() || !authoringEnabled()) return;
    hierarchyRename_ = HierarchyRenameEdit{.owner = inspectorTarget().documentOnly(), .stableId = stableId};
}

namespace {

// Read both rectangles from the same layout publication. The editor caches the
// tree bounds later in updateUI, after the input callbacks can request a rename.
auto visibleHierarchyRenameRect(PrimaryWindowUITreeUpdater& tree, UI::UINodeId hierarchy, u64 index)
    -> Core::Result<std::optional<UI::UILogicalRect>>
{
    auto node = tree.treeViewMaterializedItemNode(hierarchy, index);
    if (!node) return Core::failure(std::move(node.error()));
    if (!node->hasValue()) return std::nullopt;
    auto rect = tree.committedLayoutRect(*node);
    if (!rect) return Core::failure(std::move(rect.error()));
    auto viewport = tree.committedLayoutRect(hierarchy);
    if (!viewport) return Core::failure(std::move(viewport.error()));
    // The pool includes overscan rows. The input is a sibling of the tree and
    // would otherwise extend outside the clip or cover an unrelated row.
    constexpr float tolerance = 0.01F;
    if (rect->width <= 0.0F || rect->height <= 0.0F || rect->y < viewport->y - tolerance ||
        rect->bottom() > viewport->bottom() + tolerance) return std::nullopt;
    return *rect;
}

} // namespace

auto EditorWorkspaceState::refreshHierarchyRenameLayout(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    using Phase = HierarchyRenameEdit::Phase;
    if (!hierarchyRename_) return Core::success();
    auto& edit = *hierarchyRename_;
    const auto* row = hierarchyRow(edit.stableId);
    if (!authoringEnabled() || edit.owner != inspectorTarget().documentOnly() ||
        !row || !row->visibleIndex || row->key != selectionKey_) {
        return hideHierarchyRename(tree);
    }
    auto bounds = visibleHierarchyRenameRect(tree, hierarchyTree_, *row->visibleIndex);
    if (!bounds) return Core::failure(std::move(bounds.error()));
    if (!*bounds) {
        // A viewport command or F2 can target a row outside the current pool.
        // Reveal once on entry. Later scrolling belongs to the user.
        if (edit.phase != Phase::Requested) return hideHierarchyRename(tree);
        edit.phase = Phase::Revealing;
        return tree.scrollTreeViewToIndex(hierarchyTree_, *row->visibleIndex, UI::UITreeViewScrollAlignment::Nearest);
    }
    auto dockRect = tree.committedLayoutRect(leftDock_);
    if (!dockRect) {
        return Tina::Core::failure(std::move(dockRect.error()));
    }
    if (edit.phase == Phase::Requested || edit.phase == Phase::Revealing) {
        if (auto status = tree.setText(hierarchyRenameInput_, row->label); !status) return status;
        if (auto status = tree.setTextSelection(hierarchyRenameInput_, {
                .anchorCodepoint = 0,
                .caretCodepoint = Core::countStrictUtf8CodepointsWithoutNul(row->label).value_or(0U)});
            !status) return status;
        edit.phase = Phase::Focusing;
    }
    // Put the editor's padding in the icon gap so the caret and the original
    // label start at the same x. Keep room to edit even in a very deep branch.
    const auto& rect = **bounds;
    const auto& style = hierarchyTreeStyle_;
    constexpr float textPadding = 4.0F;
    const float labelInset = hierarchyDisclosureInset(style, row->level) + style.disclosureExtent +
                             style.disclosureGap + style.iconExtent + style.iconGap;
    const float available = (std::max)(0.0F, rect.width - 2.0F);
    const float inset = (std::min)(labelInset - textPadding, (std::max)(0.0F, available - 64.0F));
    auto layout = hierarchyRenameLayout(UI::UIVisibility::Visible,
        rect.x - dockRect->x + inset, rect.y - dockRect->y, available - inset, rect.height);
    layout.padding = UI::UIEdgeSpacing::HorizontalVertical(textPadding, 0.0F);
    layout.overlay.anchorToBorderBox = true;
    return tree.setLayoutStyle(hierarchyRenameInput_, layout);
}

auto EditorWorkspaceState::hideHierarchyRename(
    Tina::PrimaryWindowUITreeUpdater& tree, bool restoreTreeFocus) -> Tina::Core::Status
{
    hierarchyRename_.reset();
    if (auto status = tree.setLayoutStyle(hierarchyRenameInput_, hierarchyRenameLayout(UI::UIVisibility::Collapsed));
        !status) return status;
    if (restoreTreeFocus) {
        auto status = tree.requestFocus(hierarchyTree_);
        if (!status && status.error().code != UI::UIErrorCode::InvalidFocusTarget) return status;
    }
    return Core::success();
}

auto EditorWorkspaceState::applyHierarchyRename(
    Tina::PrimaryWindowUITreeUpdater& tree, const EditorHierarchyRow& row) -> Tina::Core::Status
{
    auto text = tree.text(hierarchyRenameInput_);
    if (!text) {
        return Tina::Core::failure(std::move(text.error()));
    }
    // Unnamed nodes display a synthesized label. Accepting it unchanged must
    // not write the label into the document or stage an undo history entry.
    if (*text == row.label) return hideHierarchyRename(tree, true);
    const auto limit = workspaceMode_ == WorkspaceMode::World2D
        ? AssetFormat::World2DSnapshotWire::MaximumNameBytes : AssetFormat::PrefabWire::MaximumNameBytes;
    if (text->empty() || text->size() > limit || !Core::isStrictUtf8WithoutNul(*text)) {
        authoringFeedback_ = std::format("Rename rejected: enter a name of 1 to {} UTF-8 bytes (currently {})",
                                         limit, text->size());
        return Core::success();
    }
    const u32 renamedStableId = row.stableId;
    const u64 revisionBefore = activeDocumentRevision();
    stageActiveDocumentHistoryLabel("Rename");
    const Tina::Core::Status renameStatus = workspaceMode_ == WorkspaceMode::World2D
        ? Editor::renameWorld2DNode(document_, renamedStableId, *text)
        : Editor::renameWorld3DNode(document3D_, renamedStableId, *text);
    if (!renameStatus) {
        clearPendingHistoryLabels();
        if (renameStatus.error().code ==
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation ||
            renameStatus.error().code == Tina::Editor::EditorErrorCode::EntityNotFound) {
            authoringFeedback_ = "Rename rejected: ";
            authoringFeedback_ += renameStatus.error().message;
            return Tina::Core::success();
        }
        return renameStatus;
    }
    if (activeDocumentRevision() == revisionBefore) {
        clearPendingHistoryLabels();
        return hideHierarchyRename(tree, true);
    }
    ++counters_.authoringEdits;
    if (auto status = validateRuntimePreview(); !status) return status;
    authoringFeedback_ = "Scene node renamed";
    if (auto status = stageUndoableFeedback(); !status) return status;
    if (auto status = hideHierarchyRename(tree, true); !status) return status;
    if (auto status = refreshHierarchyTree(tree, renamedStableId); !status) return status;
    // A rename keeps the same selected key, so selection polling won't refresh
    // the Inspector, history or Save state for this revision.
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::processPendingHierarchyRename(
    Tina::PrimaryWindowUITreeUpdater& tree, const Tina::UIUpdateContext& context) -> Tina::Core::Status
{
    using Phase = HierarchyRenameEdit::Phase;
    using Key = HierarchyRenameEdit::Key;
    const bool shortcut = std::exchange(pendingHierarchyRenameShortcut_, false);
    if (!hierarchyRename_ && !shortcut) return Core::success();
    auto focus = tree.focusedNode();
    if (!focus) return Core::failure(std::move(focus.error()));
    if (!hierarchyRename_) {
        if (*focus != hierarchyTree_ || workspaceShortcutsBlocked()) return Core::success();
        auto selection = tree.treeViewSelection(hierarchyTree_);
        if (!selection) return Core::failure(std::move(selection.error()));
        requestHierarchyRename(stableEntityIdForHierarchyItem(selection->key));
        return Core::success();
    }

    auto& edit = *hierarchyRename_;
    const auto* row = hierarchyRow(edit.stableId);
    if (edit.phase == Phase::Dismissed || !authoringEnabled() || edit.owner != inspectorTarget().documentOnly() ||
        !row || !row->visibleIndex || (edit.phase == Phase::Editing && *focus != hierarchyRenameInput_)) {
        return hideHierarchyRename(tree);
    }
    const auto key = std::exchange(edit.key, Key::None);
    if (edit.phase == Phase::Requested || edit.phase == Phase::Revealing) {
        return key == Key::Cancel ? hideHierarchyRename(tree) : Core::success();
    }
    if (edit.phase == Phase::Focusing) {
        if (*focus != hierarchyRenameInput_) {
            if (auto status = tree.requestFocus(hierarchyRenameInput_); !status) {
                if (status.error().code != UI::UIErrorCode::InvalidFocusTarget) return status;
                return hideHierarchyRename(tree);
            }
        }
        edit.phase = Phase::Editing;
    }
    // The key ending composition can share a frame with the final IME event.
    auto composing = context.imeCompositionActive();
    if (!composing) return Core::failure(std::move(composing.error()));
    const bool wasComposing = std::exchange(edit.composing, *composing);
    if (wasComposing || *composing || key == Key::None) return Core::success();
    if (key == Key::Cancel) return hideHierarchyRename(tree, true);
    // Enter can arrive immediately after scrolling, before the overlay has
    // been hidden. Never commit through a stale selection or recycled row.
    auto selection = tree.treeViewSelection(hierarchyTree_);
    if (!selection) return Core::failure(std::move(selection.error()));
    if (selection->key != row->key || selection->logicalIndex != *row->visibleIndex) return hideHierarchyRename(tree);
    auto bounds = visibleHierarchyRenameRect(tree, hierarchyTree_, *row->visibleIndex);
    if (!bounds) return Core::failure(std::move(bounds.error()));
    if (!*bounds) return hideHierarchyRename(tree);
    return applyHierarchyRename(tree, *row);
}

auto EditorWorkspaceState::processPendingHierarchyDrop(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingHierarchyDrop_.has_value()) {
        return Tina::Core::success();
    }
    const HierarchyDropRequest request = *pendingHierarchyDrop_;
    pendingHierarchyDrop_.reset();
    const EditorHierarchyRow* source = hierarchyRow(request.sourceStableId);
    const EditorHierarchyRow* target = hierarchyRow(request.targetStableId);
    if (!sceneDocumentActive() || source == nullptr || target == nullptr ||
        request.sourceStableId == request.targetStableId) {
        return Tina::Core::success();
    }

    const auto rejectDrop = [&](std::string_view reason) -> Tina::Core::Status {
        try {
            authoringFeedback_ = "Hierarchy drop rejected: ";
            authoringFeedback_ += reason;
        } catch (const std::bad_alloc&) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::OutOfMemory,
                "Hierarchy drop feedback allocation failed");
        }
        return Tina::Core::success();
    };
    if (request.intent == HierarchyDropIntent::Reparent) {
        u32 ancestorId = request.targetStableId;
        while (ancestorId != 0U) {
            if (ancestorId == request.sourceStableId) {
                return rejectDrop("a node cannot become a child of its own subtree");
            }
            const EditorHierarchyRow* ancestor = hierarchyRow(ancestorId);
            ancestorId = ancestor != nullptr ? ancestor->parentStableId : 0U;
        }
    }

    u32 beforeStableId = request.targetStableId;
    if (request.intent == HierarchyDropIntent::ReorderAfter) {
        beforeStableId = 0U;
        const auto targetIndex = std::find_if(
            hierarchyRows_.begin(), hierarchyRows_.end(), [&](const auto& row) {
                return row.stableId == request.targetStableId;
            });
        if (targetIndex != hierarchyRows_.end()) {
            auto candidate = targetIndex;
            for (++candidate; candidate != hierarchyRows_.end(); ++candidate) {
                if (candidate->parentStableId == target->parentStableId) {
                    beforeStableId = candidate->stableId;
                    break;
                }
            }
        }
    }

    const u64 revisionBefore = activeDocumentRevision();
    Tina::Core::Status status = Tina::Core::success();
    if (request.intent == HierarchyDropIntent::Reparent) {
        status = workspaceMode_ == WorkspaceMode::World2D
            ? Tina::Editor::reparentWorld2DNode(
                  document_, request.sourceStableId, request.targetStableId)
            : Tina::Editor::reparentWorld3DNode(
                  document3D_, request.sourceStableId, request.targetStableId);
    } else {
        if (source->parentStableId != target->parentStableId) {
            return rejectDrop("ordering is only valid between siblings");
        }
        status = workspaceMode_ == WorkspaceMode::World2D
            ? Tina::Editor::reorderWorld2DNode(
                  document_, request.sourceStableId, beforeStableId)
            : Tina::Editor::reorderWorld3DNode(
                  document3D_, request.sourceStableId, beforeStableId);
    }
    if (!status) {
        if (status.error().code ==
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation ||
            status.error().code == Tina::Editor::EditorErrorCode::EntityNotFound) {
            return rejectDrop(status.error().message);
        }
        return status;
    }
    if (activeDocumentRevision() == revisionBefore) {
        authoringFeedback_ = "Hierarchy unchanged; no document revision published";
        return Tina::Core::success();
    }
    ++counters_.authoringEdits;
    authoringFeedback_ = request.intent == HierarchyDropIntent::Reparent
        ? "Node reparented as one canonical revision"
        : "Sibling order updated as one canonical revision";
    if (auto previewStatus = validateRuntimePreview(); !previewStatus) {
        return previewStatus;
    }
    if (auto refresh = refreshHierarchyTree(tree, request.sourceStableId); !refresh) {
        return refresh;
    }
    if (auto feedback = stageUndoableFeedback(); !feedback) return feedback;
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::processPendingProjectAssetDrop(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingProjectAssetDrop_.has_value()) {
        return Tina::Core::success();
    }
    const ProjectAssetDropRequest request = *pendingProjectAssetDrop_;
    pendingProjectAssetDrop_.reset();
    // The pointer gesture has ended. Invalid or stale drops must not leak the
    // temporary Inspector-preservation intent into the next asset click; valid
    // assignment/viewport branches opt back in below until selection sync.
    preserveNodeInspectorOnProjectAssetSelection_ = false;
    if (request.target == ProjectAssetDropTarget::Viewport) {
        if (!sceneDocumentActive() || workspaceMode_ != WorkspaceMode::World2D) {
            authoringFeedback_ =
                "Resource drop rejected: open an editable World2D scene first";
            return Tina::Core::success();
        }
        const auto* asset = projectAssets_.inspectorSnapshot(request.assetId);
        if (asset == nullptr ||
            (asset->assetKind != Tina::AssetFormat::AssetKind::Sprite &&
             asset->assetKind != Tina::AssetFormat::AssetKind::Texture2D &&
             asset->assetKind != Tina::AssetFormat::AssetKind::Prefab2D)) {
            authoringFeedback_ =
                "Resource drop rejected: drop a Sprite, Texture2D, or Prefab2D into the 2D viewport";
            return Tina::Core::success();
        }
        if (asset->assetKind == Tina::AssetFormat::AssetKind::Prefab2D &&
            prefab2DEditingContext()) {
            authoringFeedback_ =
                "Resource drop rejected: Prefab2D documents cannot nest PrefabInstance2D";
            return Tina::Core::success();
        }
        if (!std::isfinite(request.viewportPosition.x) ||
            !std::isfinite(request.viewportPosition.y) ||
            viewportLogicalRect_.width <= 0.0F ||
            viewportLogicalRect_.height <= 0.0F) {
            authoringFeedback_ =
                "Resource drop rejected: the 2D viewport has no committed layout";
            return Tina::Core::success();
        }
        const Tina::Scene::WorldTransform* camera =
            previewWorld_.has_value()
                ? previewWorld_->worldTransform(previewCamera2D_)
                : nullptr;
        if (camera == nullptr) {
            authoringFeedback_ =
                "Resource drop rejected: Camera2D preview is unavailable";
            return Tina::Core::success();
        }
        const auto worldPoint = request.worldPoint ? request.worldPoint : unprojectViewportPoint2D(request.viewportPosition);
        if (!worldPoint) {
            authoringFeedback_ =
                "Resource drop rejected: the viewport world position is invalid";
            return Tina::Core::success();
        }
        Tina::Editor::World2DNodeTemplateAssets assets{};
        const auto nodeTemplate =
            asset->assetKind == Tina::AssetFormat::AssetKind::Prefab2D
                ? Tina::Editor::World2DNodeTemplate::PrefabInstance2D
                : Tina::Editor::World2DNodeTemplate::Sprite2D;
        if (nodeTemplate == Tina::Editor::World2DNodeTemplate::PrefabInstance2D) {
            assets.resourceId = request.assetId;
        } else {
            assets.spriteId = request.assetId;
        }
        // An imported image may be hidden by a Project Assets filter. Keep that
        // filter and its selection, and still place the validated texture.
        const auto selection = projectAssets_.selectAsset(request.assetId);
        if (!selection && !request.worldPoint) {
            return reportAuthoringFailure("Resource drop rejected: ", selection.error());
        }
        const auto added = Tina::Editor::addWorld2DNode(
            document_, nodeTemplate, 0U, assets,
            Tina::Editor::World2DNodePlacement{
                .positionX = worldPoint->x,
                .positionY = worldPoint->y,
            });
        if (!added) {
            return reportAuthoringFailure(
                "Resource drop rejected; scene hierarchy preserved: ",
                added.error());
        }
        projectAssetSelectionSyncPending_ = selection.has_value() || projectAssetSelectionSyncPending_;
        preserveNodeInspectorOnProjectAssetSelection_ = projectAssetSelectionSyncPending_;
        assetInspectorActive_ = false;
        pendingSelectionStableId_.reset();
        queueViewportToolMode(ViewportToolMode::Translate);
        ++counters_.authoringEdits;
        ++counters_.sceneAddCommands;
        authoringFeedback_ = "Sprite2D created from dropped resource at viewport position";
        if (auto previewStatus = validateRuntimePreview(); !previewStatus) {
            return previewStatus;
        }
        if (auto refresh = refreshHierarchyTree(tree, added->primaryStableId); !refresh) {
            return refresh;
        }
        if (auto feedback = stageUndoableFeedback(); !feedback) return feedback;
        return revealInspectorNode(tree, added->primaryStableId);
    }
    if (request.target != ProjectAssetDropTarget::HierarchyNode &&
        request.target != ProjectAssetDropTarget::InspectorResourceSlot) {
        authoringFeedback_ =
            "Resource drop rejected: the drop target is no longer valid";
        return Tina::Core::success();
    }
    const EditorHierarchyRow* target = hierarchyRow(request.targetStableId);
    if (!sceneDocumentActive() || workspaceMode_ != WorkspaceMode::World2D ||
        target == nullptr ||
        (target->kindName != "Sprite2D" &&
         target->kindName != "AnimatedSprite2D")) {
        authoringFeedback_ =
            "Resource drop rejected: drop a Sprite or Texture2D onto Sprite2D/AnimatedSprite2D";
        return Tina::Core::success();
    }
    const auto* droppedAsset = request.assetId
        ? projectAssets_.inspectorSnapshot(request.assetId)
        : nullptr;
    if (droppedAsset == nullptr) {
        authoringFeedback_ =
            "Resource drop rejected: the Project Assets item is no longer available";
        return Tina::Core::success();
    }
    if (droppedAsset->assetKind != Tina::AssetFormat::AssetKind::Sprite &&
        droppedAsset->assetKind != Tina::AssetFormat::AssetKind::Texture2D) {
        authoringFeedback_ =
            "Resource drop rejected: Sprite2D requires a Sprite or Texture2D asset";
        return Tina::Core::success();
    }
    if (auto status = projectAssets_.selectAsset(request.assetId); !status) {
        return reportAuthoringFailure("Resource drop rejected: ", status.error());
    }
    // Selecting a candidate asset for an assignment must not switch the
    // Inspector away from the node being edited. The selected Project Asset
    // remains the command input; the canonical document selection stays the
    // Inspector context.
    preserveNodeInspectorOnProjectAssetSelection_ = true;
    assetInspectorActive_ = false;
    projectAssetSelectionSyncPending_ = true;
    pendingSelectionStableId_ = request.targetStableId;
    if (!queueEditorCommand(EditorCommand::NodeAssignSprite)) {
        preserveNodeInspectorOnProjectAssetSelection_ = false;
        authoringFeedback_ =
            "Resource drop rejected: another editor command is already pending";
        return Tina::Core::success();
    }
    authoringFeedback_ =
        request.target == ProjectAssetDropTarget::InspectorResourceSlot
        ? "Assigning dropped resource to the Sprite resource slot"
        : "Assigning dropped resource to the selected Sprite node";
    return Tina::Core::success();
}

auto EditorWorkspaceState::showSceneDeleteConfirmation(
    Tina::PrimaryWindowUITreeUpdater& tree,
    std::optional<u32> requestedStableId) -> Tina::Core::Status
{
    if (pendingSceneDeleteConfirmation_.has_value() ||
        pendingDirtyCloseKey_.has_value() || !sceneDocumentActive()) {
        return Tina::Core::success();
    }
    const auto* activeTab = documentTabs_.activeTab();
    const u32 stableId = requestedStableId.value_or(
        stableEntityIdForHierarchyItem(selectionKey_));
    const EditorHierarchyRow* target = hierarchyRow(stableId);
    if (activeTab == nullptr || stableId == 0U || target == nullptr) {
        return Tina::Core::success();
    }
    if (workspaceMode_ == WorkspaceMode::World3D) {
        const bool hasSiblingRoot = target->parentStableId != 0U ||
            std::any_of(
                hierarchyRows_.begin(), hierarchyRows_.end(),
                [stableId](const EditorHierarchyRow& row) noexcept {
                    return row.stableId != 0U && row.stableId != stableId &&
                           row.parentStableId == 0U;
                });
        if (document3D_.nodeCount() <= 1U || !hasSiblingRoot) {
            authoringFeedback_ =
                "Delete rejected: a World3D document must retain at least one node";
            return Tina::Core::success();
        }
    }

    pendingSceneDeleteConfirmation_ = SceneDeleteConfirmation{
        .documentKey = activeTab->key,
        .workspace = workspaceMode_,
        .stableId = stableId,
        .documentRevision = activeDocumentRevision(),
    };
    if (auto status = tree.openDialog(sceneDeleteDialog_.modal); !status) {
        pendingSceneDeleteConfirmation_.reset();
        return status;
    }
    authoringFeedback_ =
        "Delete confirmation opened for the selected scene subtree";
    pendingSceneDeleteDialogFocus_ = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideSceneDeleteConfirmation(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingSceneDeleteConfirmation_.has_value()) {
        return Tina::Core::success();
    }
    if (auto status = tree.dismissDialog(sceneDeleteDialog_.modal); !status) {
        return status;
    }
    pendingSceneDeleteConfirmation_.reset();
    pendingSceneDeleteDialogFocus_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::showProjectAssetRemoveConfirmation(
    Tina::PrimaryWindowUITreeUpdater& tree, std::optional<Core::AssetId> assetId) -> Tina::Core::Status
{
    if (pendingProjectAssetRemoveConfirmation_.has_value() ||
        !activeProjectWorkspace_ || projectCatalogOperationPending() ||
        (!assetId && (projectBrowserUiRefreshPending_ || previewAssetBindingsRefreshPending_))) {
        return Tina::Core::success();
    }
    const auto* sourceUnit = assetId ? sourceImportUnitForAsset(*assetId) : selectedSourceImportUnit();
    const bool sliced = assetId && !sourceUnit && projectAssetCommandTarget(*assetId).localTileset;
    if (!sourceUnit && !sliced) {
        authoringFeedback_ = assetId
            ? "Remove unavailable: this Catalog asset has no retained source-import mapping"
            : "Select a source import unit to remove";
        return Tina::Core::success();
    }
    try {
        ProjectAssetRemoveConfirmation confirmation{.assetId = assetId.value_or(Core::AssetId{})};
        std::string label;
        if (sliced) {
            if (const auto reason = tilesetRemovalBlocker(*assetId); !reason.empty()) {
                authoringFeedback_ = reason;
                return Core::success();
            }
            const auto* grid = projectAssets_.inspectorSnapshot(*assetId);
            const auto* atlas = projectAssets_.inspectorSnapshot(grid->dependencies.front().assetId);
            label = grid->displayName;
            if (atlas && !atlas->folderPathUtf8.empty()) label.append("  ·  ").append(atlas->folderPathUtf8);
            confirmation.tilesetCatalog = inspectorTools_.catalog;
        } else {
            // A sprite or mesh can share its owning import with other assets.
            // Show the source that will actually be removed, filename first.
            const auto source = Core::Detail::pathFromUtf8Bytes(sourceUnit->sourcePathUtf8);
            const auto root = Core::Detail::pathFromUtf8Bytes(activeProjectWorkspace_->projectRootUtf8());
            const auto folder = source.parent_path().lexically_relative(root);
            label = pathToUtf8(source.filename());
            if (!folder.empty()) label.append("  ·  ").append(pathToUtf8(folder));
            confirmation.rowKey = firstSourceImportRowKey_ + static_cast<u64>(sourceUnit - sourceImportUnits_.data());
            confirmation.sourcePathUtf8 = sourceUnit->sourcePathUtf8;
        }
        const auto title = sliced ? "Remove sliced Tileset?" : RemoveImportTitle;
        const auto body = sliced ? "Only this grid is removed. The image stays.\nCheck exported maps that may still use it."
                                 : RemoveImportBody;
        if (auto status = tree.setText(projectAssetRemoveDialog_.title, title); !status) return status;
        if (auto status = tree.setText(projectAssetRemoveDialog_.body, body); !status) return status;
        if (auto status = tree.setText(projectAssetRemoveSource_, label); !status) return status;
        pendingProjectAssetRemoveConfirmation_ = std::move(confirmation);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor could not stage the Project Asset removal confirmation");
    }
    if (auto status = tree.openDialog(projectAssetRemoveDialog_.modal); !status) {
        pendingProjectAssetRemoveConfirmation_.reset();
        return status;
    }
    pendingProjectAssetRemoveDialogFocus_ = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideProjectAssetRemoveConfirmation(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingProjectAssetRemoveConfirmation_.has_value()) {
        return Tina::Core::success();
    }
    if (auto status = tree.dismissDialog(projectAssetRemoveDialog_.modal); !status) {
        return status;
    }
    pendingProjectAssetRemoveConfirmation_.reset();
    pendingProjectAssetRemoveDialogFocus_ = false;
    return Tina::Core::success();
}

auto EditorWorkspaceState::showProjectAssetNameDialog(
    Tina::PrimaryWindowUITreeUpdater& tree, Core::AssetId assetId) -> Core::Status
{
    if (projectAssetNameEdit_) return Core::success();
    if (!activeProjectWorkspace_ || projectCatalogOperationPending()) {
        authoringFeedback_ = activeProjectWorkspace_ ? "Finish the current import first" : "Open a project first";
        return Core::success();
    }
    try {
        ProjectAssetNameEdit edit;
        if (!assetId) {
            edit.input = projectAssetFolderInput_;
            edit.sourcePathUtf8 = activeProjectWorkspace_->sourceRootUtf8();
            if (auto status = tree.setText(edit.input, {}); !status) return status;
        } else {
            edit.assetId = assetId;
            const auto* unit = sourceImportUnitForAsset(edit.assetId);
            if (!unit || !projectAssets_.inspectorSnapshot(edit.assetId) ||
                !projectAssetSupportsSourceRename(edit.assetId)) {
                authoringFeedback_ = "Select the source texture or audio clip to rename its file";
                return Core::success();
            }
            edit.input = projectAssetRenameInput_;
            edit.sourcePathUtf8 = unit->sourcePathUtf8;
            const auto filename = Core::Detail::pathFromUtf8Bytes(edit.sourcePathUtf8).filename();
            const auto stemLength = Core::countStrictUtf8CodepointsWithoutNul(pathToUtf8(filename.stem()));
            if (!stemLength || *stemLength == 0U || filename.extension().empty()) {
                authoringFeedback_ = "Rename unavailable: the source file name is invalid";
                return Core::success();
            }
            if (auto status = tree.setText(edit.input, pathToUtf8(filename)); !status) return status;
            if (auto status = tree.setTextSelection(edit.input, {.anchorCodepoint = 0, .caretCodepoint = *stemLength});
                !status) return status;
        }
        const auto& dialog = edit.assetId ? projectAssetRenameDialog_ : projectAssetFolderDialog_;
        if (auto status = tree.openDialog(dialog.modal); !status) return status;
        projectAssetNameEdit_ = std::move(edit);
        return Core::success();
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor could not prepare the source name");
    }
}

auto EditorWorkspaceState::updateProjectAssetNameDialog(
    Tina::PrimaryWindowUITreeUpdater& tree, const Tina::UIUpdateContext& context) -> Core::Status
{
    auto& edit = *projectAssetNameEdit_;
    if (edit.focusPending) {
        if (auto status = tree.requestFocus(edit.input); !status) return status;
        edit.focusPending = false;
    }
    if (edit.feedback == ProjectAssetNameEdit::Feedback::RestoreHint) {
        const auto& dialog = edit.assetId ? projectAssetRenameDialog_ : projectAssetFolderDialog_;
        if (auto status = tree.setText(dialog.body, edit.assetId ? ProjectAssetRenameHint : ProjectAssetFolderHint);
            !status) return status;
        edit.feedback = ProjectAssetNameEdit::Feedback::Hint;
    }
    // A platform may finish composition in the same frame as the key. Discard
    // that key instead of submitting the old name or dismissing the dialog.
    auto composing = context.imeCompositionActive();
    if (!composing) return Core::failure(std::move(composing.error()));
    const bool wasComposing = std::exchange(edit.composing, *composing);
    const auto command = std::exchange(edit.keyboardCommand, std::nullopt);
    if (command && !wasComposing && !*composing) queueEditorCommand(*command);
    return Core::success();
}

auto EditorWorkspaceState::hideProjectAssetNameDialog(Tina::PrimaryWindowUITreeUpdater& tree) -> Core::Status
{
    if (!projectAssetNameEdit_) return Core::success();
    const auto& edit = *projectAssetNameEdit_;
    const auto& dialog = edit.assetId ? projectAssetRenameDialog_ : projectAssetFolderDialog_;
    if (edit.feedback != ProjectAssetNameEdit::Feedback::Hint) {
        if (auto status = tree.setText(dialog.body, edit.assetId ? ProjectAssetRenameHint : ProjectAssetFolderHint);
            !status) return status;
    }
    if (auto status = tree.dismissDialog(dialog.modal); !status) return status;
    projectAssetNameEdit_.reset();
    return Core::success();
}

auto EditorWorkspaceState::confirmProjectAssetName(Tina::PrimaryWindowUITreeUpdater& tree) -> Core::Status
{
    if (!projectAssetNameEdit_) return Core::success();
    auto& edit = *projectAssetNameEdit_;
    const auto assetId = edit.assetId;
    const auto* sourceUnit = assetId ? sourceImportUnitForAsset(assetId) : nullptr;
    const bool sameTarget = assetId
        ? sourceUnit && sourceUnit->sourcePathUtf8 == edit.sourcePathUtf8 && projectAssetSupportsSourceRename(assetId)
        : activeProjectWorkspace_ && activeProjectWorkspace_->sourceRootUtf8() == edit.sourcePathUtf8;
    if (!activeProjectWorkspace_ || !sameTarget) {
        authoringFeedback_ = "Name change cancelled: the project or source changed";
        return hideProjectAssetNameDialog(tree);
    }
    const auto reject = [&](std::string_view message) -> Core::Status {
        const auto& dialog = assetId ? projectAssetRenameDialog_ : projectAssetFolderDialog_;
        if (auto status = tree.setText(dialog.body, message); !status) return status;
        edit.feedback = ProjectAssetNameEdit::Feedback::Error;
        return tree.requestFocus(edit.input);
    };
    if (projectCatalogOperationPending()) return reject("Wait for the current import to finish and try again.");
    auto text = tree.text(edit.input);
    if (!text) return Core::failure(std::move(text.error()));
    if (text->size() > (assetId ? 255U : 128U)) {
        return reject(assetId ? "Use at most 255 UTF-8 bytes for the file name."
                              : "Use at most 128 UTF-8 bytes for the folder name.");
    }
    if (!Core::Detail::isSafeRelativeContentPath(*text) || text->find('/') != std::string_view::npos ||
        std::ranges::any_of(*text, [](unsigned char value) { return value < 0x20U || value == 0x7fU; })) {
        return reject("Enter one name without path separators or control characters.");
    }
#if defined(_WIN32)
    if (text->find_first_of("<>\"|?*") != std::string_view::npos || text->back() == ' ' || text->back() == '.') {
        return reject("Choose a valid Windows name without a trailing space or period.");
    }
#endif
    try {
        const auto sourceRoot = Core::Detail::pathFromUtf8Bytes(
            activeProjectWorkspace_->sourceRootUtf8()).lexically_normal();
        const auto name = Core::Detail::pathFromUtf8Bytes(*text);
        if (!assetId) {
            const auto candidate = (sourceRoot / name).lexically_normal();
            if (candidate == sourceRoot || !pathIsSameOrDescendant(candidate, sourceRoot)) {
                return reject("Choose a folder name inside the Source directory.");
            }
            std::error_code error;
            if (!std::filesystem::create_directory(candidate, error)) {
                if (!error || error == std::errc::file_exists) return reject("That name is already in use.");
                return reject("Cannot create the folder. Check the name and write permissions.");
            }
            if (auto status = hideProjectAssetNameDialog(tree); !status) return status;
            return refreshProjectAssetCollection(tree, "Project Source folder created");
        }
        const auto previousPath = Core::Detail::pathFromUtf8Bytes(edit.sourcePathUtf8).lexically_normal();
        if (name == previousPath.filename()) {
            authoringFeedback_ = "Source file name unchanged";
            return hideProjectAssetNameDialog(tree);
        }
        const auto renamedPath = (previousPath.parent_path() / name).lexically_normal();
        if (previousPath.empty() || !previousPath.is_absolute() ||
            previousPath == sourceRoot ||
            !pathIsSameOrDescendant(previousPath, sourceRoot) ||
            renamedPath == sourceRoot ||
            !pathIsSameOrDescendant(renamedPath, sourceRoot)) {
            return reject("Choose a file name inside the Source directory.");
        }
        std::string previousExtension = pathToUtf8(previousPath.extension());
        std::string renamedExtension = pathToUtf8(renamedPath.extension());
        std::transform(previousExtension.begin(), previousExtension.end(),
                       previousExtension.begin(), [](unsigned char value) {
                           return static_cast<char>(std::tolower(value));
                       });
        std::transform(renamedExtension.begin(), renamedExtension.end(),
                       renamedExtension.begin(), [](unsigned char value) {
                           return static_cast<char>(std::tolower(value));
                       });
        if (previousExtension.empty() || previousExtension != renamedExtension) {
            return reject("Keep the original file extension.");
        }

        // Catch known collisions before copying the import set. Only compare full
        // paths for matching names. The transaction still checks the disk atomically.
        const auto nameInUse = [&](const auto& unit) {
            if (&unit == sourceUnit) return false;
            const std::string_view path = unit.sourcePathUtf8;
            const auto leaf = path.substr(path.find_last_of("/\\") + 1U);
#if defined(_WIN32)
            if (!pathComponentEquals(Core::Detail::pathFromUtf8Bytes(leaf), name)) return false;
#else
            if (leaf != *text) return false;
#endif
            return pathsReferToSameLocation(Core::Detail::pathFromUtf8Bytes(path), renamedPath);
        };
        if (std::ranges::any_of(sourceImportUnits_, nameInUse)) return reject("That name is already in use.");

        // sourceImportUnitForAsset returns an element of sourceImportUnits_.
        // Change only the worker's owned copy, then move it into preflight.
        const auto index = static_cast<Core::usize>(sourceUnit - sourceImportUnits_.data());
        SourceImportRetry request;
        request.units = sourceImportUnits_;
        request.units[index].sourcePathUtf8 = pathToUtf8(renamedPath);
        request.units[index].mediaAssetId = assetId;
        request.renameAssetId = assetId;
        request.renameName.assign(*text);
        if (auto status = startSourceImportPreflight(std::move(request), false); !status) return status;
        if (sourceImportState() ==
            Tina::EditorApp::Detail::EditorSourceImportServiceState::Running) {
            authoringFeedback_ =
                "Renaming source file and rebuilding its Project Asset";
        }
        return hideProjectAssetNameDialog(tree);
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor could not prepare the source name");
    } catch (const std::filesystem::filesystem_error& exception) {
        Tina::Core::Error error{
            Tina::Core::CoreErrorCode::Io,
            "Editor could not prepare the source name"};
        error.setNativeCode(exception.code().value());
        return Tina::Core::failure(std::move(error));
    }
}

namespace {

[[nodiscard]] std::string_view historyLabelForCommand(EditorCommand command) noexcept
{
    switch (command) {
    case EditorCommand::MoveSelectedPositiveX:
        return "Move";
    case EditorCommand::ApplyTransform:
    case EditorCommand::ResetTransform:
    case EditorCommand::NodeApplySprite:
    case EditorCommand::NodeApplyCamera:
    case EditorCommand::NodeApplyPointLight:
    case EditorCommand::NodeApplyShadowOccluder:
    case EditorCommand::NodeApplyAnimationProperties:
    case EditorCommand::NodeApplyPhysicsBody:
    case EditorCommand::NodeApplyPhysicsShape:
    case EditorCommand::NodeApplyPhysics3D:
    case EditorCommand::NodeApplyAnimation3D:
    case EditorCommand::NodeApplyCamera3D:
        return "Properties";
    case EditorCommand::FxApplyProperties:
    case EditorCommand::FxAssignSprite:
        return "Fx";
    case EditorCommand::SceneAddConfirm:
        return "Create";
    case EditorCommand::ViewportPaste:
    case EditorCommand::ScenePaste:
    case EditorCommand::ScenePasteContext:
    case EditorCommand::ScenePasteSubtreeTemplate:
    case EditorCommand::ScenePasteSubtreeTemplateContext:
        return "Paste";
    case EditorCommand::SceneDuplicate:
        return "Duplicate";
    case EditorCommand::SceneDeleteConfirm:
        return "Delete";
    case EditorCommand::SceneMoveUpContext:
    case EditorCommand::SceneMoveDownContext:
        return "Reorder";
    case EditorCommand::SceneMoveToRootContext:
    case EditorCommand::SceneReparentRoot:
    case EditorCommand::SceneReparent:
        return "Reparent";
    case EditorCommand::PaintTile:
        return "Paint";
    case EditorCommand::BindTileset:
        return "Bind Tileset";
    case EditorCommand::EraseTile:
        return "Erase";
    case EditorCommand::AddTileLayer:
        return "Add tile layer";
    case EditorCommand::AddObjectLayer:
        return "Add object layer";
    case EditorCommand::ToggleTileLayer:
        return "Toggle layer visibility";
    case EditorCommand::RenameTileLayer:
        return "Rename layer";
    case EditorCommand::RaiseTileLayer:
        return "Move layer up";
    case EditorCommand::LowerTileLayer:
        return "Move layer down";
    case EditorCommand::RenameTileObject:
        return "Rename object";
    case EditorCommand::SetTileObjectArchetype:
        return "Set object archetype";
    case EditorCommand::ToggleTileObjectBlocker:
        return "Toggle navigation blocker";
    case EditorCommand::ToggleTileObject:
        return "Toggle object visibility";
    case EditorCommand::DeleteTileObject:
        return "Delete object";
    case EditorCommand::GenerateTileMapGameplay:
        return "Gameplay";
    case EditorCommand::AnimationAddFrame:
    case EditorCommand::AnimationDuplicateFrame:
    case EditorCommand::AnimationDeleteFrame:
    case EditorCommand::AnimationMoveFrameLeft:
    case EditorCommand::AnimationMoveFrameRight:
    case EditorCommand::AnimationCycleSprite:
    case EditorCommand::AnimationDecreaseDuration:
    case EditorCommand::AnimationIncreaseDuration:
    case EditorCommand::AnimationAddEvent:
    case EditorCommand::AnimationApplyEvent:
    case EditorCommand::AnimationRemoveEvent:
    case EditorCommand::AnimationCycleMode:
        return "Animation";
    case EditorCommand::AutosaveRestore:
        return "Restore";
    case EditorCommand::SpriteAssetPickerConfirm:
    case EditorCommand::NodeAssignSprite:
    case EditorCommand::NodeAssignResource:
    case EditorCommand::NodeAssignAnimation3D:
        return "Assign";
    case EditorCommand::Undo:
    case EditorCommand::Redo:
    case EditorCommand::HistoryJump:
        return {};
    default:
        if (command >= EditorCommand::NodeToggleSpriteVisible &&
            command <= EditorCommand::NodeToggleAudioLoop) {
            return "Properties";
        }
        return {};
    }
}

} // namespace

auto EditorWorkspaceState::executeEditorCommand(
    Tina::PrimaryWindowUITreeUpdater& tree, EditorCommand command,
    Core::AssetId requestedAssetId) -> Tina::Core::Status
{
    Tina::Core::Status status = Tina::Core::success();
    bool requiresPreviewValidation = false;
    bool animationDocumentChanged = false;
    std::optional<u32> hierarchyRefreshStableId{};
    const bool playCommand =
        command >= EditorCommand::PlayStartOrResume &&
        command <= EditorCommand::PlayStop;
    const bool previewNavigationCommand =
        command == EditorCommand::SceneFocus ||
        command == EditorCommand::ViewportCyclePreset ||
        command == EditorCommand::ViewportPresetTop ||
        command == EditorCommand::ViewportPresetFront ||
        command == EditorCommand::ViewportPresetRight ||
        command == EditorCommand::ViewportResetView;
    const bool informationalCommand =
        command == EditorCommand::ShowAbout || command == EditorCommand::HideAbout ||
        command == EditorCommand::ShowPreferences || command == EditorCommand::HidePreferences ||
        command == EditorCommand::ApplyPreferences ||
        command == EditorCommand::AutosaveKeepBackup ||
        command == EditorCommand::ShowCommandPalette ||
        command == EditorCommand::HideCommandPalette ||
        command == EditorCommand::CommandPaletteExecute;
    if (playSessionActive() && !playCommand && !previewNavigationCommand &&
        !informationalCommand) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Editor authoring commands are locked while the isolated play session is active");
    }
    if (command >= EditorCommand::AnimationTogglePlayback &&
        command <= EditorCommand::AnimationCookPreview &&
        workspaceMode_ != WorkspaceMode::World2D) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "SpriteAnimationClip authoring is available in the 2D workspace");
    }
    struct PendingHistoryLabelGuard final {
        EditorWorkspaceState* self = nullptr;
        ~PendingHistoryLabelGuard()
        {
            if (self != nullptr) {
                self->clearPendingHistoryLabels();
            }
        }
    } historyLabelGuard{this};
    std::optional<Editor::EditorDocumentKey> editOwner;
    u64 editRevision = 0;
    if (const auto label = historyLabelForCommand(command); !label.empty()) {
        // The Timeline can edit its owner while a scene tab is active. Do not
        // refresh the UI before the command has read the event input fields.
        if (command >= EditorCommand::AnimationAddFrame &&
            command <= EditorCommand::AnimationCycleMode) {
            editOwner = spriteAnimationDocumentOwnerKey_;
            editRevision = spriteAnimationDocument_.revision();
            spriteAnimationDocument_.setPendingHistoryLabel(label);
        } else if (command == EditorCommand::GenerateTileMapGameplay) {
            // Generation publishes into the scene, never into the source map's history.
            document_.setPendingHistoryLabel(label);
        } else if (const auto* tab = documentTabs_.activeTab()) {
            editOwner = tab->key;
            editRevision = activeDocumentRevision();
            stageActiveDocumentHistoryLabel(label);
        }
    }
    switch (command) {
    case EditorCommand::SwitchToWorld2D:
        status = activateDocumentTab(tree, 0U);
        break;
    case EditorCommand::SwitchToWorld3D:
        status = activateDocumentTab(tree, 1U);
        break;
    case EditorCommand::MoveSelectedPositiveX:
        status = moveSelectedPositiveX();
        if (status) {
            ++counters_.authoringEdits;
            requiresPreviewValidation = true;
            authoringFeedback_ = "Move X +1 applied as one document revision";
        }
        break;
    case EditorCommand::ApplyTransform:
    case EditorCommand::ResetTransform: {
        const bool resetTransform = command == EditorCommand::ResetTransform;
        inspectorTransformErrorUtf8_.clear();
        inspectorTransformErrorStableId_ = 0U;
        InspectorTransformInput input{};
        const auto parseField = [&](UI::UINodeId field,
                                    std::string_view fieldName)
            -> Tina::Core::Result<std::optional<float>> {
            auto text = tree.text(field);
            if (!text) {
                return Tina::Core::failure(std::move(text.error()));
            }
            return parseInspectorTransformValue(*text, fieldName);
        };
        const auto parseInto = [&](UI::UINodeId field,
                                   std::string_view fieldName,
                                   std::optional<float>& output)
            -> Tina::Core::Status {
            auto parsed = parseField(field, fieldName);
            if (!parsed) {
                return Tina::Core::failure(std::move(parsed.error()));
            }
            output = *parsed;
            return Tina::Core::success();
        };
        const auto rejectInput = [&](const Tina::Core::Error& error)
            -> Tina::Core::Status {
            try {
                authoringFeedback_ = "Transform rejected: ";
                authoringFeedback_ += error.message;
                inspectorTransformErrorUtf8_ = error.message;
                inspectorTransformErrorStableId_ =
                    stableEntityIdForHierarchyItem(selectionKey_);
            } catch (const std::bad_alloc&) {
                inspectorTransformErrorUtf8_.clear();
                inspectorTransformErrorStableId_ = 0U;
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Inspector rejection feedback allocation failed");
            }
            recordInspectorRejection();
            return refreshAuthoringUi(tree);
        };

        if (inspectorDragInput_ && !resetTransform) {
            input = *inspectorDragInput_;
        } else if (resetTransform) {
            input.positionX = 0.0F;
            input.positionY = 0.0F;
            input.rotationZ = 0.0F;
            input.scaleX = 1.0F;
            input.scaleY = 1.0F;
            if (workspaceMode_ == WorkspaceMode::World3D) {
                input.positionZ = 0.0F;
                input.rotationX = 0.0F;
                input.rotationY = 0.0F;
                input.scaleZ = 1.0F;
            }
        } else {
            status = parseInto(inspectorPositionX_, "Position X",
                               input.positionX);
            if (status) {
                status = parseInto(inspectorPositionY_, "Position Y",
                                   input.positionY);
            }
            if (status && workspaceMode_ == WorkspaceMode::World3D) {
                status = parseInto(inspectorPositionZ_, "Position Z",
                                   input.positionZ);
            }
            if (status && workspaceMode_ == WorkspaceMode::World3D) {
                status = parseInto(inspectorRotationX_, "Rotation X",
                                   input.rotationX);
            }
            if (status && workspaceMode_ == WorkspaceMode::World3D) {
                status = parseInto(inspectorRotationY_, "Rotation Y",
                                   input.rotationY);
            }
            if (status) {
                status = parseInto(inspectorRotationZ_, "Rotation Z",
                                   input.rotationZ);
            }
            if (status) {
                status = parseInto(inspectorScaleX_, "Scale X", input.scaleX);
            }
            if (status) {
                status = parseInto(inspectorScaleY_, "Scale Y", input.scaleY);
            }
            if (status && workspaceMode_ == WorkspaceMode::World3D) {
                status = parseInto(inspectorScaleZ_, "Scale Z", input.scaleZ);
            }
        }
        if (!status) {
            if (status.error().code ==
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation) {
                return rejectInput(status.error());
            }
            return status;
        }

        const u64 revisionBefore = activeDocumentRevision();
        status = applySelectedTransform(input);
        if (!status) {
            if (status.error().code ==
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation ||
                status.error().code ==
                    Tina::Editor::EditorErrorCode::EntityNotFound) {
                return rejectInput(status.error());
            }
            break;
        }
        const u64 revisionAfter = activeDocumentRevision();
        if (revisionAfter == revisionBefore) {
            authoringFeedback_ = resetTransform
                ? "Transform already has identity values; no document revision published"
                : "Transform unchanged; no document revision published";
            break;
        }
        if (revisionAfter < revisionBefore ||
            revisionAfter - revisionBefore != 1U) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Inspector batch transform did not publish exactly one document revision");
        }
        ++counters_.authoringEdits;
        ++counters_.inspectorTransactions;
        requiresPreviewValidation = true;
        if (viewportSelectedEntityCount_ > 1U) {
            try {
                authoringFeedback_ = resetTransform
                    ? "Transform reset for "
                    : "Transform applied to ";
                authoringFeedback_ +=
                    std::to_string(viewportSelectedEntityCount_);
                authoringFeedback_ +=
                    " selected entities as one document revision";
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Inspector transaction feedback allocation failed");
            }
        } else {
            authoringFeedback_ = resetTransform
                ? "Transform reset as one document revision"
                : "Transform applied as one document revision";
        }
        break;
    }
    case EditorCommand::NodeApplySprite:
    case EditorCommand::NodeApplyCamera:
    case EditorCommand::NodeApplyPointLight:
    case EditorCommand::NodeApplyShadowOccluder:
    case EditorCommand::NodeApplyAnimationProperties:
    case EditorCommand::NodeApplyPhysicsBody:
    case EditorCommand::NodeApplyPhysicsShape:
    case EditorCommand::NodeToggleSpriteVisible:
    case EditorCommand::NodeToggleSpriteFlipX:
    case EditorCommand::NodeToggleSpriteFlipY:
    case EditorCommand::NodeSpriteBlendPremultiplied:
    case EditorCommand::NodeSpriteBlendAdditive:
    case EditorCommand::NodeToggleCameraActive:
    case EditorCommand::NodeTogglePointLightActive:
    case EditorCommand::NodeToggleShadowOccluderActive:
    case EditorCommand::NodeToggleSpriteAnimationAutoPlay:
    case EditorCommand::NodeTogglePhysicsBodyEnabled:
    case EditorCommand::NodeTogglePhysicsShapeEnabled:
    case EditorCommand::NodeTogglePhysicsShapeSensor:
    case EditorCommand::NodeTogglePhysicsShapeSensorEvents:
    case EditorCommand::NodeTogglePhysicsShapeContactEvents:
    case EditorCommand::NodeTogglePhysicsShapeHitEvents:
    case EditorCommand::NodeToggleMeshVisible:
    case EditorCommand::NodeTogglePhysics3D:
    case EditorCommand::NodeApplyPhysics3D:
    case EditorCommand::NodePhysics3DStatic:
    case EditorCommand::NodePhysics3DKinematic:
    case EditorCommand::NodePhysics3DDynamic:
    case EditorCommand::NodePhysics3DCharacter:
    case EditorCommand::NodePhysics3DBox:
    case EditorCommand::NodePhysics3DSphere:
    case EditorCommand::NodePhysics3DCapsule:
    case EditorCommand::NodeTogglePhysics3DSensor:
    case EditorCommand::NodeTogglePlayer3D:
    case EditorCommand::NodeToggleAnimation3D:
    case EditorCommand::NodeApplyAnimation3D:
    case EditorCommand::NodeToggleAnimation3DAutoPlay:
    case EditorCommand::NodeAssignAnimation3D:
    case EditorCommand::NodeToggleCamera3D:
    case EditorCommand::NodeApplyCamera3D:
    case EditorCommand::NodeToggleResourceActive:
    case EditorCommand::NodeToggleAudioLoop:
    case EditorCommand::NodeAssignResource:
    case EditorCommand::NodeAssignSprite: {
        bool published = false;
        status = runNodePropertyCommand(tree, command, published);
        if (command == EditorCommand::NodeAssignSprite ||
            command == EditorCommand::NodeAssignResource ||
            command == EditorCommand::NodeAssignAnimation3D) {
            preserveNodeInspectorOnProjectAssetSelection_ = false;
        }
        if (status && published) {
            requiresPreviewValidation = true;
        }
        break;
    }
    case EditorCommand::FxApplyProperties:
    case EditorCommand::FxPickSprite:
    case EditorCommand::FxAssignSprite:
    case EditorCommand::FxPreviewPlay:
    case EditorCommand::FxPreviewRestart:
        // FX commands own the active Fx2D document. Routing them through
        // runNodePropertyCommand would reject because that path requires a
        // scene document and a Hierarchy selection.
        status = applyFx2DPropertyCommand(tree, command);
        break;
    case EditorCommand::NodePickSpriteAsset:
    case EditorCommand::NodePickResourceAsset:
    case EditorCommand::NodePickAnimation3D:
        // Both slots open the same picker; it derives the accepted AssetKind from
        // the selected node rather than from which slot was clicked.
        status = showSpriteAssetPicker(tree);
        break;
    case EditorCommand::SpriteAssetPickerConfirm:
        status = confirmSpriteAssetPicker(tree);
        break;
    case EditorCommand::SpriteAssetPickerCancel:
        if (spriteAssetPickerVisible_) {
            authoringFeedback_ = "Sprite resource assignment cancelled";
        }
        status = hideSpriteAssetPicker(tree);
        break;
    case EditorCommand::Undo: {
        const auto* activeTab = documentTabs_.activeTab();
        if (activeTab == nullptr) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::DocumentTabNotFound,
                "Editor has no active document to undo");
        }
        const Tina::Editor::EditorDocumentKind activeKind = activeTab->key.kind;
        switch (activeKind) {
        case Tina::Editor::EditorDocumentKind::TileMap2D:
            status = tileMapDocument_.undo();
            break;
        case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
            status = spriteAnimationDocument_.undo();
            break;
        case Tina::Editor::EditorDocumentKind::Fx2D:
            status = fx2DDocument_.undo();
            fxPreviewRevision_ = 0;
            break;
        case Tina::Editor::EditorDocumentKind::World3D:
            status = document3D_.undo();
            break;
        case Tina::Editor::EditorDocumentKind::World2D:
        default:
            status = document_.undo();
            break;
        }
        if (status) {
            ++counters_.authoringUndos;
            if (activeKind == Tina::Editor::EditorDocumentKind::TileMap2D) {
                ++counters_.tileMapUndos;
            } else if (activeKind ==
                       Tina::Editor::EditorDocumentKind::SpriteAnimation2D) {
                animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
                ++counters_.animationUndos;
                animationDocumentChanged = true;
            } else if (activeKind == Tina::Editor::EditorDocumentKind::Fx2D) {
                requiresPreviewValidation = true;
            }
            requiresPreviewValidation = true;
            if (activeKind == Tina::Editor::EditorDocumentKind::World2D ||
                activeKind == Tina::Editor::EditorDocumentKind::World3D) {
                hierarchyRefreshStableId =
                    stableEntityIdForHierarchyItem(selectionKey_);
            }
            authoringFeedback_ = "Undo restored the previous canonical snapshot";
        }
        break;
    }
    case EditorCommand::HistoryJump: {
        if (!pendingHistoryJumpIndex_.has_value()) {
            authoringFeedback_ = "History jump cancelled: no target revision";
            break;
        }
        const Tina::Core::usize target = *pendingHistoryJumpIndex_;
        pendingHistoryJumpIndex_.reset();
        const auto* activeTab = documentTabs_.activeTab();
        if (activeTab == nullptr) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::DocumentTabNotFound,
                "Editor has no active document history");
        }
        const Tina::Editor::EditorDocumentKind activeKind = activeTab->key.kind;
        const Tina::Core::usize before = static_cast<Tina::Core::usize>(activeUndoDepth());
        status = jumpActiveDocumentHistory(target);
        if (status) {
            if (activeKind == Tina::Editor::EditorDocumentKind::SpriteAnimation2D) {
                animationPreview_.clampSelection(static_cast<u32>(
                    spriteAnimationDocument_.frameCount()));
                animationDocumentChanged = true;
            }
            if (activeKind == Tina::Editor::EditorDocumentKind::Fx2D) {
                fxPreviewRevision_ = 0;
            }
            if (activeKind == Tina::Editor::EditorDocumentKind::World2D ||
                activeKind == Tina::Editor::EditorDocumentKind::World3D) {
                hierarchyRefreshStableId =
                    stableEntityIdForHierarchyItem(selectionKey_);
            }
            requiresPreviewValidation = true;
            const Tina::Core::usize after =
                static_cast<Tina::Core::usize>(activeUndoDepth());
            authoringFeedback_ = after < before
                                     ? "History restored an earlier revision"
                                     : after > before
                                           ? "History restored a later revision"
                                           : "History already at the selected revision";
        }
        break;
    }
    case EditorCommand::Redo: {
        const auto* activeTab = documentTabs_.activeTab();
        if (activeTab == nullptr) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::DocumentTabNotFound,
                "Editor has no active document to redo");
        }
        const Tina::Editor::EditorDocumentKind activeKind = activeTab->key.kind;
        switch (activeKind) {
        case Tina::Editor::EditorDocumentKind::TileMap2D:
            status = tileMapDocument_.redo();
            break;
        case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
            status = spriteAnimationDocument_.redo();
            break;
        case Tina::Editor::EditorDocumentKind::Fx2D:
            status = fx2DDocument_.redo();
            fxPreviewRevision_ = 0;
            break;
        case Tina::Editor::EditorDocumentKind::World3D:
            status = document3D_.redo();
            break;
        case Tina::Editor::EditorDocumentKind::World2D:
        default:
            status = document_.redo();
            break;
        }
        if (status) {
            ++counters_.authoringRedos;
            if (activeKind == Tina::Editor::EditorDocumentKind::TileMap2D) {
                ++counters_.tileMapRedos;
            } else if (activeKind ==
                       Tina::Editor::EditorDocumentKind::SpriteAnimation2D) {
                animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
                ++counters_.animationRedos;
                animationDocumentChanged = true;
            }
            requiresPreviewValidation = true;
            if (activeKind == Tina::Editor::EditorDocumentKind::World2D ||
                activeKind == Tina::Editor::EditorDocumentKind::World3D) {
                hierarchyRefreshStableId =
                    stableEntityIdForHierarchyItem(selectionKey_);
            }
            authoringFeedback_ = "Redo restored the next canonical snapshot";
        }
        break;
    }
    case EditorCommand::Save:
    case EditorCommand::SaveAs: {
        if (temporaryProjectActive()) {
            status = saveTemporaryProjectFromDialog();
            if (!status) {
                try {
                    authoringFeedback_ = "Project save failed; temporary project preserved: ";
                    authoringFeedback_ += status.error().message;
                } catch (const std::bad_alloc&) {
                    return Tina::Core::failure(
                        Tina::Core::CoreErrorCode::OutOfMemory,
                        "Project save failure message allocation failed");
                }
                status = Tina::Core::success();
            }
            break;
        }
        if (command == EditorCommand::SaveAs) {
            const WorkspaceSessionState* session = activeDocumentSession();
            const std::string_view currentPath = session != nullptr
                                                     ? session->documentPathUtf8
                                                     : std::string_view{};
            auto selectedPath = requestNativeSaveAsPath(currentPath);
            if (!selectedPath) {
                status = Tina::Core::failure(std::move(selectedPath.error()));
            } else if (!selectedPath->has_value()) {
                authoringFeedback_ = "Save As cancelled; document preserved";
                status = Tina::Core::success();
                break;
            } else {
                status = saveActiveDocument(**selectedPath);
            }
        } else {
            status = saveActiveDocument();
        }
        if (!status) {
            try {
                authoringFeedback_ = "Save failed: ";
                authoringFeedback_ += status.error().message;
            } catch (const std::bad_alloc&) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Save failure message allocation failed");
            }
            status = Tina::Core::success();
            break;
        }
        projectSwitchBlockedByDirty_ = false;
        switch (documentTabs_.activeTab()->key.kind) {
        case Tina::Editor::EditorDocumentKind::World2D:
            authoringFeedback_ =
                documentTabs_.activeTab() != nullptr &&
                        documentTabs_.activeTab()->key.assetId
                    ? "Canonical Prefab2D asset published to Catalog"
                    : "Canonical World2D document saved atomically";
            break;
        case Tina::Editor::EditorDocumentKind::World3D:
            authoringFeedback_ = "Canonical Prefab document saved atomically";
            break;
        case Tina::Editor::EditorDocumentKind::TileMap2D:
            authoringFeedback_ = "Canonical TileMap root and chunks saved root-last";
            break;
        case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
            authoringFeedback_ = "Canonical SpriteAnimationClip saved atomically";
            break;
        case Tina::Editor::EditorDocumentKind::Fx2D:
            authoringFeedback_ = "Canonical Fx2D document saved atomically";
            break;
        case Tina::Editor::EditorDocumentKind::AssetInspector:
        default:
            break;
        }
        if (const auto* session = activeDocumentSession(); session && session->autosaveCleanupLastFailure) {
            authoringFeedback_ += " | Autosave cleanup failed. Backup may remain";
        }
        break;
    }
    case EditorCommand::SceneAdd: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        // Creation is a two-step command now: pick the node kind, then confirm.
        // Confirm publishes the complete node payload as one canonical revision.
        status = showSceneAddModal(tree);
        break;
    }
    case EditorCommand::SceneAddConfirm:
        status = createNodeFromSceneAddRequest(tree, hierarchyRefreshStableId,
                                               requiresPreviewValidation);
        break;
    case EditorCommand::SceneAddCancel:
        if (pendingSceneAddRequest_.has_value()) {
            authoringFeedback_ = "Create cancelled; scene hierarchy preserved";
            status = hideSceneAddModal(tree);
        }
        break;
    case EditorCommand::ViewportCreateNode:
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        pendingSceneAddParentOverride_ = hierarchyContextStableId_;
        status = showSceneAddModal(tree);
        if (!status || !pendingSceneAddRequest_.has_value()) {
            pendingSceneAddParentOverride_.reset();
        }
        break;
    case EditorCommand::ViewportPaste: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 parentStableId = hierarchyContextStableId_;
        hierarchyContextStableId_ = 0U;
        const bool wantWorld2D = workspaceMode_ == WorkspaceMode::World2D;
        if (sceneClipboardKind_ == SceneClipboardKind::Empty) {
            authoringFeedback_ = "Paste cancelled: the scene clipboard is empty";
            break;
        }
        if (wantWorld2D && sceneClipboardKind_ != SceneClipboardKind::World2D) {
            authoringFeedback_ =
                "Paste cancelled: the clipboard holds a World3D subtree";
            break;
        }
        if (!wantWorld2D && sceneClipboardKind_ != SceneClipboardKind::World3D) {
            authoringFeedback_ =
                "Paste cancelled: the clipboard holds a World2D subtree";
            break;
        }
        auto pasted = wantWorld2D
            ? Tina::Editor::pasteWorld2DNodeSubtree(
                  document_, parentStableId, sceneClipboardWorld2D_)
            : Tina::Editor::pasteWorld3DNodeSubtree(
                  document3D_, parentStableId, sceneClipboardWorld3D_);
        if (!pasted) {
            status = Tina::Core::failure(std::move(pasted.error()));
            break;
        }
        hierarchyRefreshStableId = pasted->primaryStableId;
        requiresPreviewValidation = true;
        ++counters_.authoringEdits;
        authoringFeedback_ = "Scene subtree pasted as one canonical revision";
        break;
    }
    case EditorCommand::SceneDuplicate: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
        if (stableId == 0U) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Select a scene item before duplicating it");
            break;
        }
        auto duplicated = workspaceMode_ == WorkspaceMode::World2D
                              ? Tina::Editor::duplicateWorld2DNodeSubtree(
                                    document_, stableId)
                              : Tina::Editor::duplicateWorld3DNodeSubtree(
                                    document3D_, stableId);
        if (!duplicated) {
            status = Tina::Core::failure(std::move(duplicated.error()));
            break;
        }
        hierarchyRefreshStableId = duplicated->primaryStableId;
        requiresPreviewValidation = true;
        ++counters_.authoringEdits;
        ++counters_.sceneDuplicateCommands;
        if (options_.autoDemo) {
            counters_.automaticDuplicatedStableId =
                duplicated->primaryStableId;
        }
        authoringFeedback_ = "Scene subtree duplicated as one canonical revision";
        break;
    }
    case EditorCommand::SceneCopy:
    case EditorCommand::SceneCopyContext: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 stableId = command == EditorCommand::SceneCopyContext
            ? std::exchange(hierarchyContextStableId_, 0U)
            : stableEntityIdForHierarchyItem(selectionKey_);
        if (stableId == 0U) {
            authoringFeedback_ = "Copy cancelled: select a scene node first";
            break;
        }
        if (workspaceMode_ == WorkspaceMode::World2D) {
            auto copied = Tina::Editor::copyWorld2DNodeSubtree(document_, stableId);
            if (!copied) {
                status = Tina::Core::failure(std::move(copied.error()));
                break;
            }
            sceneClipboardWorld2D_ = std::move(*copied);
            sceneClipboardWorld3D_.clear();
            sceneClipboardKind_ = SceneClipboardKind::World2D;
        } else {
            auto copied = Tina::Editor::copyWorld3DNodeSubtree(document3D_, stableId);
            if (!copied) {
                status = Tina::Core::failure(std::move(copied.error()));
                break;
            }
            sceneClipboardWorld3D_ = std::move(*copied);
            sceneClipboardWorld2D_.clear();
            sceneClipboardKind_ = SceneClipboardKind::World3D;
        }
        authoringFeedback_ = "Scene subtree copied";
        break;
    }
    case EditorCommand::ScenePaste:
    case EditorCommand::ScenePasteContext: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 parentStableId = command == EditorCommand::ScenePasteContext
            ? std::exchange(hierarchyContextStableId_, 0U)
            : stableEntityIdForHierarchyItem(selectionKey_);
        if (command == EditorCommand::ScenePasteContext && parentStableId == 0U) {
            authoringFeedback_ = "Paste cancelled: the hierarchy target is no longer valid";
            break;
        }
        const bool wantWorld2D = workspaceMode_ == WorkspaceMode::World2D;
        if (sceneClipboardKind_ == SceneClipboardKind::Empty) {
            authoringFeedback_ = "Paste cancelled: the scene clipboard is empty";
            break;
        }
        if (wantWorld2D && sceneClipboardKind_ != SceneClipboardKind::World2D) {
            authoringFeedback_ =
                "Paste cancelled: the clipboard holds a World3D subtree";
            break;
        }
        if (!wantWorld2D && sceneClipboardKind_ != SceneClipboardKind::World3D) {
            authoringFeedback_ =
                "Paste cancelled: the clipboard holds a World2D subtree";
            break;
        }
        auto pasted = wantWorld2D
            ? Tina::Editor::pasteWorld2DNodeSubtree(
                  document_, parentStableId, sceneClipboardWorld2D_)
            : Tina::Editor::pasteWorld3DNodeSubtree(
                  document3D_, parentStableId, sceneClipboardWorld3D_);
        if (!pasted) {
            status = Tina::Core::failure(std::move(pasted.error()));
            break;
        }
        hierarchyRefreshStableId = pasted->primaryStableId;
        requiresPreviewValidation = true;
        ++counters_.authoringEdits;
        authoringFeedback_ = "Scene subtree pasted as one canonical revision";
        break;
    }
    case EditorCommand::SceneSaveSubtreeTemplate:
    case EditorCommand::SceneSaveSubtreeTemplateContext: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 stableId = command == EditorCommand::SceneSaveSubtreeTemplateContext
                                 ? std::exchange(hierarchyContextStableId_, 0U)
                                 : stableEntityIdForHierarchyItem(selectionKey_);
        if (stableId == 0U) {
            authoringFeedback_ =
                workspaceMode_ == WorkspaceMode::World2D
                    ? "Save as Prefab2D cancelled: select a scene node first"
                    : "Save Subtree Template cancelled: select a scene node first";
            break;
        }
        status = saveSceneSubtreeTemplate(stableId);
        break;
    }
    case EditorCommand::ScenePasteSubtreeTemplate:
    case EditorCommand::ScenePasteSubtreeTemplateContext: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 parentStableId =
            command == EditorCommand::ScenePasteSubtreeTemplateContext
                ? std::exchange(hierarchyContextStableId_, 0U)
                : stableEntityIdForHierarchyItem(selectionKey_);
        if (command == EditorCommand::ScenePasteSubtreeTemplateContext &&
            parentStableId == 0U) {
            authoringFeedback_ =
                workspaceMode_ == WorkspaceMode::World2D
                    ? "Place Prefab2D cancelled: the hierarchy target is no longer valid"
                    : "Paste Template cancelled: the hierarchy target is no longer valid";
            break;
        }
        {
            auto pasted = pasteSceneSubtreeTemplate(parentStableId);
            if (!pasted) {
                status = Tina::Core::failure(std::move(pasted.error()));
                break;
            }
            if (pasted->has_value()) {
                hierarchyRefreshStableId = **pasted;
                requiresPreviewValidation = true;
                ++counters_.authoringEdits;
            }
        }
        break;
    }
    case EditorCommand::SceneDelete: {
        status = showSceneDeleteConfirmation(tree);
        break;
    }
    case EditorCommand::SceneDeleteConfirm: {
        if (!pendingSceneDeleteConfirmation_.has_value() ||
            pendingSceneDeleteConfirmation_->confirming) {
            break;
        }
        pendingSceneDeleteConfirmation_->confirming = true;
        const SceneDeleteConfirmation confirmation =
            *pendingSceneDeleteConfirmation_;
        const auto* activeTab = documentTabs_.activeTab();
        const bool targetIsCurrent =
            activeTab != nullptr && activeTab->key == confirmation.documentKey &&
            workspaceMode_ == confirmation.workspace && sceneDocumentActive() &&
            activeDocumentRevision() == confirmation.documentRevision &&
            hierarchyRow(confirmation.stableId) != nullptr;
        if (!targetIsCurrent) {
            authoringFeedback_ =
                "Delete cancelled: the target or canonical document changed before confirmation";
            status = hideSceneDeleteConfirmation(tree);
            break;
        }
        auto deleted = confirmation.workspace == WorkspaceMode::World2D
                           ? Tina::Editor::deleteWorld2DNodeSubtree(
                                 document_, confirmation.stableId)
                           : Tina::Editor::deleteWorld3DNodeSubtree(
                                 document3D_, confirmation.stableId);
        if (!deleted) {
            Tina::Core::Error deleteError = std::move(deleted.error());
            status = reportAuthoringFailure("Delete failed; scene hierarchy preserved: ",
                                            deleteError);
            if (status) {
                status = hideSceneDeleteConfirmation(tree);
            }
            break;
        }
        hierarchyRefreshStableId = deleted->primaryStableId;
        requiresPreviewValidation = true;
        ++counters_.authoringEdits;
        ++counters_.sceneDeleteCommands;
        authoringFeedback_ = "Scene subtree deleted as one canonical revision";
        status = hideSceneDeleteConfirmation(tree);
        break;
    }
    case EditorCommand::SceneDeleteCancel:
        if (pendingSceneDeleteConfirmation_.has_value()) {
            authoringFeedback_ =
                "Delete cancelled; scene hierarchy and selection preserved";
            status = hideSceneDeleteConfirmation(tree);
        }
        break;
    case EditorCommand::SceneRenameContext: {
        requestHierarchyRename(std::exchange(hierarchyContextStableId_, 0U));
        break;
    }
    case EditorCommand::SceneMoveUpContext:
    case EditorCommand::SceneMoveDownContext: {
        const u32 stableId = hierarchyContextStableId_;
        hierarchyContextStableId_ = 0U;
        const EditorHierarchyRow* source = hierarchyRow(stableId);
        if (!sceneDocumentActive() || source == nullptr || stableId == 0U) {
            break;
        }
        u32 previousSibling = 0U;
        u32 nextSibling = 0U;
        bool sourceSeen = false;
        for (const EditorHierarchyRow& row : hierarchyRows_) {
            if (row.stableId == stableId) {
                sourceSeen = true;
                continue;
            }
            if (row.stableId == 0U || row.parentStableId != source->parentStableId) {
                continue;
            }
            if (!sourceSeen) {
                previousSibling = row.stableId;
                continue;
            }
            if (nextSibling == 0U) {
                nextSibling = row.stableId;
                break;
            }
        }
        if (command == EditorCommand::SceneMoveUpContext) {
            if (previousSibling == 0U) {
                authoringFeedback_ = "Node is already the first sibling";
                break;
            }
            status = workspaceMode_ == WorkspaceMode::World2D
                ? Tina::Editor::reorderWorld2DNode(document_, stableId, previousSibling)
                : Tina::Editor::reorderWorld3DNode(document3D_, stableId, previousSibling);
        } else {
            if (nextSibling == 0U) {
                authoringFeedback_ = "Node is already the last sibling";
                break;
            }
            u32 beforeSibling = 0U;
            bool foundNext = false;
            for (const EditorHierarchyRow& row : hierarchyRows_) {
                if (row.stableId == nextSibling) {
                    foundNext = true;
                    continue;
                }
                if (foundNext && row.stableId != 0U &&
                    row.parentStableId == source->parentStableId) {
                    beforeSibling = row.stableId;
                    break;
                }
            }
            status = workspaceMode_ == WorkspaceMode::World2D
                ? Tina::Editor::reorderWorld2DNode(document_, stableId, beforeSibling)
                : Tina::Editor::reorderWorld3DNode(document3D_, stableId, beforeSibling);
        }
        if (status) {
            hierarchyRefreshStableId = stableId;
            requiresPreviewValidation = true;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Sibling order updated as one canonical revision";
        }
        break;
    }
    case EditorCommand::SceneMoveToRootContext: {
        const u32 stableId = hierarchyContextStableId_;
        hierarchyContextStableId_ = 0U;
        const EditorHierarchyRow* selectedRow = hierarchyRow(stableId);
        if (!sceneDocumentActive() || stableId == 0U || selectedRow == nullptr) {
            break;
        }
        if (selectedRow->parentStableId == 0U) {
            authoringFeedback_ = "Node is already at the document root";
            break;
        }
        status = workspaceMode_ == WorkspaceMode::World2D
            ? Tina::Editor::reparentWorld2DNode(document_, stableId, 0U)
            : Tina::Editor::reparentWorld3DNode(document3D_, stableId, 0U);
        if (status) {
            hierarchyRefreshStableId = stableId;
            requiresPreviewValidation = true;
            ++counters_.authoringEdits;
            ++counters_.sceneReparentRootCommands;
            authoringFeedback_ = "Node reparented to the document root";
        }
        break;
    }
    case EditorCommand::SceneDeleteContext:
        if (hierarchyContextStableId_ != 0U) {
            const u32 stableId = hierarchyContextStableId_;
            hierarchyContextStableId_ = 0U;
            status = showSceneDeleteConfirmation(tree, stableId);
        }
        break;
    case EditorCommand::SceneReparentRoot: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
        if (stableId == 0U) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Select a scene item before reparenting it");
            break;
        }
        const EditorHierarchyRow* selectedRow = hierarchyRow(stableId);
        if (selectedRow != nullptr && selectedRow->parentStableId == 0U) {
            authoringFeedback_ = "Scene item is already at the document root";
            break;
        }
        status = workspaceMode_ == WorkspaceMode::World2D
                     ? Tina::Editor::reparentWorld2DNode(
                           document_, stableId, 0U)
                     : Tina::Editor::reparentWorld3DNode(
                           document3D_, stableId, 0U);
        if (status) {
            hierarchyRefreshStableId = stableId;
            requiresPreviewValidation = true;
            ++counters_.authoringEdits;
            ++counters_.sceneReparentRootCommands;
            authoringFeedback_ = "Scene item reparented to the document root";
        }
        break;
    }
    case EditorCommand::SceneReparent: {
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Scene hierarchy commands require an active World2D or World3D document");
            break;
        }
        const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
        if (stableId == 0U) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Select a scene item before reparenting it");
            break;
        }
        auto parentText = tree.text(inspectorParentStableId_);
        if (!parentText) {
            return Tina::Core::failure(std::move(parentText.error()));
        }
        u32 parentStableId = 0U;
        if (!Core::parseUnsigned(*parentText, parentStableId)) {
            recordInspectorRejection();
            authoringFeedback_ = "Parent rejected: enter an unsigned stable ID (0 means scene root)";
            return refreshAuthoringUi(tree);
        }
        const EditorHierarchyRow* selectedRow = hierarchyRow(stableId);
        if (selectedRow != nullptr && selectedRow->parentStableId == parentStableId) {
            authoringFeedback_ = "Parent unchanged; no document revision was published";
            break;
        }
        status = workspaceMode_ == WorkspaceMode::World2D
                     ? Tina::Editor::reparentWorld2DNode(
                           document_, stableId, parentStableId)
                     : Tina::Editor::reparentWorld3DNode(
                           document3D_, stableId, parentStableId);
        if (!status && (status.error().code == Tina::Editor::EditorErrorCode::EntityNotFound ||
                        status.error().code == Tina::Editor::EditorErrorCode::InvalidAuthoringOperation)) {
            recordInspectorRejection();
            if (auto feedback = reportAuthoringFailure("Parent rejected: ", status.error()); !feedback) {
                return feedback;
            }
            return refreshAuthoringUi(tree);
        }
        if (status) {
            hierarchyRefreshStableId = stableId;
            requiresPreviewValidation = true;
            ++counters_.authoringEdits;
            ++counters_.sceneReparentCommands;
            authoringFeedback_ = "Scene item reparented as one canonical revision";
        }
        break;
    }
    case EditorCommand::SceneFocus:
        status = focusViewportOnSelection();
        if (status) {
            authoringFeedback_ = "Viewport focused on the selected scene item";
        }
        break;
    case EditorCommand::PlayStartOrResume:
        if (!playSession_.has_value()) {
            status = Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor play session owner is unavailable");
            break;
        }
        if (playSession_->snapshot().state == Tina::Editor::EditorPlayState::Paused) {
            status = playSession_->resume();
            if (status) {
                ++counters_.playResumes;
                authoringFeedback_ = "Isolated scene simulation resumed";
            }
            break;
        }
        if (playSession_->snapshot().state == Tina::Editor::EditorPlayState::Playing) {
            authoringFeedback_ = "Isolated scene simulation is already running";
            break;
        }
        if (!sceneDocumentActive()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Play requires an active World2D or World3D scene document");
            break;
        }
        if (!playStartReady()) {
            authoringFeedback_ =
                "Play is waiting for project, import, Catalog, and preview updates to settle";
            break;
        }
        if (auto stopped = stopAudioPreview(); !stopped) {
            return reportAuthoringFailure("Play could not start: ", stopped.error());
        }
        resetViewportInteractionState();
        viewportToolMode_ = ViewportToolMode::Select;
        animationPreview_.setPlaying(false);
        if (animationPreview_.hasAnimator()) {
            animationPreview_.animator().pause();
        }
        if (workspaceMode_ == WorkspaceMode::World2D) {
            status = playSession_->start(
                Tina::Editor::EditorPlayWorkspace::TwoD,
                document_.revision(), document_.snapshotBytes());
        } else {
            status = playSession_->start(
                Tina::Editor::EditorPlayWorkspace::ThreeD,
                document3D_.revision(), document3D_.payloadBytes());
        }
        if (status) {
            queuedAudioPreview_.reset();
            requiresPreviewValidation = true;
            ++counters_.playStarts;
            authoringFeedback_ = "Isolated scene simulation started from a canonical snapshot";
        }
        break;
    case EditorCommand::PlayPause:
        if (!playSession_.has_value()) {
            status = Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor play session owner is unavailable");
            break;
        }
        status = playSession_->pause();
        if (status) {
            ++counters_.playPauses;
            authoringFeedback_ = "Isolated scene simulation paused";
        }
        break;
    case EditorCommand::PlayStep: {
        if (!playSession_.has_value()) {
            status = Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor play session owner is unavailable");
            break;
        }
        const bool stepWasPending = playSession_->snapshot().stepPending;
        status = playSession_->requestStep();
        if (status) {
            if (!stepWasPending) {
                ++counters_.playStepRequests;
            }
            authoringFeedback_ = "One fixed simulation step queued";
        }
        break;
    }
    case EditorCommand::PlayStop: {
        if (!playSession_.has_value()) {
            status = Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "Editor play session owner is unavailable");
            break;
        }
        const bool playWasActive = playSession_->active();
        counters_.playMaximumSimulationTick = (std::max)(
            counters_.playMaximumSimulationTick,
            playSession_->snapshot().simulationTickCount);
        status = releasePlayWorld3D();
        if (status) status = playSession_->stop();
        if (status) {
            if (playWasActive) {
                ++counters_.playStops;
            }
            requiresPreviewValidation = true;
            authoringFeedback_ = "Play session stopped; canonical authoring scene restored";
        }
        break;
    }
    case EditorCommand::EditTileSolids:
        status = showTileSolids(tree);
        if (!status && !isFatalSourceImportError(status.error()))
            status = reportAuthoringFailure("Cannot edit solid tiles. ", status.error());
        break;
    case EditorCommand::ToggleTileSolid:
        return toggleTileSolid(tree);
    case EditorCommand::ApplyTileSolids:
    case EditorCommand::CancelTileSolids:
        status = closeTileSolids(tree, command == EditorCommand::ApplyTileSolids);
        break;
    case EditorCommand::BindTileset: {
        const auto before = tileMapDocument_.revision();
        status = bindTileset(tree, requestedAssetId);
        if (!status) {
            if (isFatalSourceImportError(status.error())) return status;
            status = reportAuthoringFailure("Map unchanged. ", status.error());
        } else if (before != tileMapDocument_.revision()) {
            ++counters_.authoringEdits;
            ++counters_.tileMapEdits;
            // A newly published atlas is loaded at the safe Catalog frame boundary.
            requiresPreviewValidation = !previewAssetBindingsRefreshPending_;
        }
        break;
    }
    case EditorCommand::PaintTile:
    case EditorCommand::EraseTile:
    case EditorCommand::ToggleTileLayer:
    case EditorCommand::ToggleTileLayerLock:
    case EditorCommand::RenameTileLayer:
    case EditorCommand::RaiseTileLayer:
    case EditorCommand::LowerTileLayer:
    case EditorCommand::PlaceTilePoint:
    case EditorCommand::PlaceTileRectangle:
    case EditorCommand::RenameTileObject:
    case EditorCommand::SetTileObjectArchetype:
    case EditorCommand::ToggleTileObjectBlocker:
    case EditorCommand::ToggleTileObject:
    case EditorCommand::DeleteTileObject:
    case EditorCommand::AddTileLayer:
    case EditorCommand::AddObjectLayer: {
        const auto before = tileMapDocument_.revision();
        status = editTileLayer(tree, command);
        if (!status) {
            if (status.error().code == Core::CoreErrorCode::OutOfMemory ||
                status.error().code == Core::CoreErrorCode::Internal) return status;
            if (command == EditorCommand::RenameTileLayer || command == EditorCommand::RenameTileObject ||
                command == EditorCommand::SetTileObjectArchetype) recordInspectorRejection();
            status = reportAuthoringFailure("Map unchanged. ", status.error());
        } else if (before != tileMapDocument_.revision()) {
            ++counters_.authoringEdits;
            ++counters_.tileMapEdits;
            requiresPreviewValidation = true;
            authoringFeedback_ = std::format("{} · Layer #{}", historyLabelForCommand(command), tileLayers_.active);
        }
        break;
    }
    case EditorCommand::CookTileMapPreview: {
        if (!tileMapEditingContext()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "TileMap cook preview requires the 2D TileMap selection");
            break;
        }
        auto preview = tileMapDocument_.cookPreview();
        if (!preview) {
            status = Tina::Core::failure(std::move(preview.error()));
            break;
        }
        counters_.tileMapCookArtifacts = preview->artifacts.size();
        counters_.tileMapCookPreviewBytes = 0;
        for (const auto& artifact : preview->artifacts) {
            counters_.tileMapCookPreviewBytes += artifact.cookedBytes.size();
        }
        authoringFeedback_ = "TileMap root and chunk cook preview rebuilt";
        break;
    }
    case EditorCommand::BakeNavigation2D:
        status = bakeAndPublishNavigation2D();
        if (!status && !isFatalSourceImportError(status.error())) {
            status = reportAuthoringFailure("Navigation not published. ", status.error());
        }
        break;
    case EditorCommand::GenerateTileMapGameplay: {
        const auto sourceLayer = gameplaySourceLayer();
        if (!sourceLayer) {
            authoringFeedback_ = "Select a visible object layer to generate gameplay";
            break;
        }
        constexpr std::array Archetypes{
            Tina::Editor::TileMapGameplayArchetypeBinding{
                .archetype = "player", .gameArchetypeId = EditorPlayerArchetypeId},
            Tina::Editor::TileMapGameplayArchetypeBinding{
                .archetype = "crate", .gameArchetypeId = EditorCrateArchetypeId},
        };
        auto generated = Tina::Editor::generateTileMapGameplay(
            tileMapDocument_, document_, Archetypes,
            {
                .objectLayerId = sourceLayer,
                .archetypePropertyKey = "archetype",
                .recordCapacity = tileMapDocument_.config().objectCapacity,
            },
            {
                .gameplaySchema = EditorGameplaySpawnSchema,
                .gameplayVersion = EditorGameplaySpawnVersion,
            },
            encodeEditorGameplaySpawns);
        if (!generated) {
            if (generated.error().code == Core::CoreErrorCode::OutOfMemory ||
                generated.error().code == Core::CoreErrorCode::Internal) return Core::failure(std::move(generated.error()));
            status = reportAuthoringFailure("Gameplay unchanged. ", generated.error());
            break;
        }
        ++counters_.tileMapGameplayGenerations;
        counters_.tileMapGameplaySpawnRecords = generated->records().size();
        counters_.tileMapGameplayBytes = document_.gameplayByteCount();
        counters_.tileMapGameplaySourceRevision = generated->sourceDocumentRevision();
        ++counters_.authoringEdits;
        requiresPreviewValidation = true;
        const auto count = generated->records().size();
        authoringFeedback_ = std::format("World2D gameplay from layer #{} · {} {}", sourceLayer,
                                         count, count == 1U ? "spawn" : "spawns");
        break;
    }
    case EditorCommand::AnimationTogglePlayback:
        if (!animationPreview_.hasAnimator() || !animationPreview_.previewAvailable()) {
            status = Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                "Animation preview requires resolved Sprite frames");
            break;
        }
        if (animationPreview_.playing()) {
            animationPreview_.animator().pause();
            animationPreview_.setPlaying(false);
            authoringFeedback_ = "Animation preview paused";
        } else {
            animationPreview_.animator().play();
            animationPreview_.setPlaying(true);
            status = applyAnimationPreviewFrame(
                static_cast<u32>(animationPreview_.animator().frameIndex()));
            authoringFeedback_ = "Animation preview playing";
        }
        ++counters_.animationPlaybackTransitions;
        break;
    case EditorCommand::AnimationPreviousFrame:
        animationPreview_.setPlaying(false);
        if (animationPreview_.hasAnimator()) {
            animationPreview_.animator().pause();
        }
        if (animationPreview_.selectedFrameIndex() > 0U) {
            status = applyAnimationPreviewFrame(animationPreview_.selectedFrameIndex() - 1U);
        }
        authoringFeedback_ = "Animation playhead stepped backward";
        break;
    case EditorCommand::AnimationNextFrame:
        animationPreview_.setPlaying(false);
        if (animationPreview_.hasAnimator()) {
            animationPreview_.animator().pause();
        }
        if (animationPreview_.selectedFrameIndex() + 1U < spriteAnimationDocument_.frameCount()) {
            status = applyAnimationPreviewFrame(animationPreview_.selectedFrameIndex() + 1U);
        }
        authoringFeedback_ = "Animation playhead stepped forward";
        break;
    case EditorCommand::AnimationAddFrame: {
        const auto selected = spriteAnimationDocument_.frameAt(animationPreview_.selectedFrameIndex());
        if (!selected) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected frame does not exist");
            break;
        }
        status = spriteAnimationDocument_.appendFrame(*selected);
        if (status) {
            animationPreview_.setSelectedFrameIndex(static_cast<u32>(spriteAnimationDocument_.frameCount() - 1U));
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation frame appended as one clip revision";
        }
        break;
    }
    case EditorCommand::AnimationDuplicateFrame:
        status = spriteAnimationDocument_.duplicateFrame(animationPreview_.selectedFrameIndex());
        if (status) {
            animationPreview_.setSelectedFrameIndex(animationPreview_.selectedFrameIndex() + 1U);
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation frame duplicated as one clip revision";
        }
        break;
    case EditorCommand::AnimationDeleteFrame:
        status = spriteAnimationDocument_.eraseFrame(animationPreview_.selectedFrameIndex());
        if (status) {
            animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation frame deleted as one clip revision";
        }
        break;
    case EditorCommand::AnimationMoveFrameLeft:
        if (animationPreview_.selectedFrameIndex() > 0U) {
            status = spriteAnimationDocument_.moveFrame(
                animationPreview_.selectedFrameIndex(), animationPreview_.selectedFrameIndex() - 1U);
            if (status) {
                animationPreview_.setSelectedFrameIndex(animationPreview_.selectedFrameIndex() - 1U);
                animationDocumentChanged = true;
                ++counters_.animationEdits;
                ++counters_.authoringEdits;
                authoringFeedback_ = "Animation frame moved left";
            }
        }
        break;
    case EditorCommand::AnimationMoveFrameRight:
        if (animationPreview_.selectedFrameIndex() + 1U < spriteAnimationDocument_.frameCount()) {
            status = spriteAnimationDocument_.moveFrame(
                animationPreview_.selectedFrameIndex(), animationPreview_.selectedFrameIndex() + 1U);
            if (status) {
                animationPreview_.setSelectedFrameIndex(animationPreview_.selectedFrameIndex() + 1U);
                animationDocumentChanged = true;
                ++counters_.animationEdits;
                ++counters_.authoringEdits;
                authoringFeedback_ = "Animation frame moved right";
            }
        }
        break;
    case EditorCommand::AnimationCycleSprite: {
        const auto selected = spriteAnimationDocument_.frameAt(animationPreview_.selectedFrameIndex());
        if (!selected) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected frame does not exist");
            break;
        }
        Tina::Core::AssetId nextSprite = selected->spriteId;
        for (u32 offset = 1; offset < spriteAnimationDocument_.frameCount(); ++offset) {
            const u32 candidateIndex = static_cast<u32>(
                (animationPreview_.selectedFrameIndex() + offset) %
                spriteAnimationDocument_.frameCount());
            const auto candidate = spriteAnimationDocument_.frameAt(candidateIndex);
            if (candidate && candidate->spriteId != selected->spriteId) {
                nextSprite = candidate->spriteId;
                break;
            }
        }
        if (nextSprite != selected->spriteId) {
            auto updated = *selected;
            updated.spriteId = nextSprite;
            status = spriteAnimationDocument_.setFrame(animationPreview_.selectedFrameIndex(), updated);
            if (status) {
                animationDocumentChanged = true;
                ++counters_.animationEdits;
                ++counters_.authoringEdits;
                authoringFeedback_ = "Animation frame Sprite binding changed";
            }
        }
        break;
    }
    case EditorCommand::AnimationDecreaseDuration:
    case EditorCommand::AnimationIncreaseDuration: {
        const auto selected = spriteAnimationDocument_.frameAt(animationPreview_.selectedFrameIndex());
        if (!selected) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected frame does not exist");
            break;
        }
        const float delta = command == EditorCommand::AnimationIncreaseDuration
                                ? 0.05F
                                : -0.05F;
        const float duration = (std::max)(0.01F, selected->durationSeconds + delta);
        status = spriteAnimationDocument_.setFrameDuration(
            animationPreview_.selectedFrameIndex(), duration);
        if (status && duration != selected->durationSeconds) {
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation frame duration changed";
        }
        break;
    }
    case EditorCommand::AnimationPreviousEvent:
        if (animationSelectedEventIndex_ > 0U) {
            --animationSelectedEventIndex_;
            authoringFeedback_ = "Animation notify selection moved backward";
        }
        break;
    case EditorCommand::AnimationNextEvent: {
        const auto selected = spriteAnimationDocument_.frameAt(
            animationPreview_.selectedFrameIndex());
        if (!selected) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected frame does not exist");
            break;
        }
        if (animationSelectedEventIndex_ + 1U < selected->events.size()) {
            ++animationSelectedEventIndex_;
            authoringFeedback_ = "Animation notify selection moved forward";
        }
        break;
    }
    case EditorCommand::AnimationAddEvent:
    case EditorCommand::AnimationApplyEvent: {
        const auto selected = spriteAnimationDocument_.frameAt(
            animationPreview_.selectedFrameIndex());
        if (!selected) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected frame does not exist");
            break;
        }
        auto input = readAnimationEventInput(tree);
        if (!input) {
            ++counters_.animationEventRejectedEdits;
            return reportAuthoringFailure("Animation notify rejected: ", input.error());
        }
        if (command == EditorCommand::AnimationAddEvent &&
            selected->events.size() >=
                Tina::AssetFormat::SpriteAnimationClipWire::MaxEventsPerFrame) {
            ++counters_.animationEventRejectedEdits;
            return reportAuthoringFailure(
                "Animation notify rejected: ",
                Tina::Core::Error{
                    Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
                    "selected frame already contains 64 notify events"});
        }
        if (command == EditorCommand::AnimationApplyEvent &&
            animationSelectedEventIndex_ >= selected->events.size()) {
            ++counters_.animationEventRejectedEdits;
            return reportAuthoringFailure(
                "Animation notify rejected: ",
                Tina::Core::Error{
                    Tina::Editor::EditorErrorCode::FrameNotFound,
                    "selected notify event does not exist"});
        }
        std::vector<Tina::AssetFormat::SpriteAnimationEventDesc> events{
            selected->events.begin(), selected->events.end()};
        if (command == EditorCommand::AnimationAddEvent) {
            events.push_back(*input);
        } else {
            events[animationSelectedEventIndex_] = *input;
        }
        std::stable_sort(
            events.begin(), events.end(),
            [](const auto& left, const auto& right) noexcept {
                return left.normalizedOffset < right.normalizedOffset;
            });
        const auto selectedEvent = std::find_if(
            events.begin(), events.end(), [&input](const auto& event) noexcept {
                return event.eventTag == input->eventTag &&
                       event.normalizedOffset == input->normalizedOffset;
            });
        status = spriteAnimationDocument_.setFrameEvents(
            animationPreview_.selectedFrameIndex(), events);
        if (status) {
            animationSelectedEventIndex_ = static_cast<u32>(
                std::distance(events.begin(), selectedEvent));
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.animationEventEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = command == EditorCommand::AnimationAddEvent
                                     ? "Animation notify added as one clip revision"
                                     : "Animation notify edited as one clip revision";
        }
        break;
    }
    case EditorCommand::AnimationRemoveEvent: {
        const auto selected = spriteAnimationDocument_.frameAt(
            animationPreview_.selectedFrameIndex());
        if (!selected || animationSelectedEventIndex_ >= selected->events.size()) {
            status = Tina::Core::failure(Tina::Editor::EditorErrorCode::FrameNotFound,
                                         "Animation selected notify event does not exist");
            break;
        }
        std::vector<Tina::AssetFormat::SpriteAnimationEventDesc> events{
            selected->events.begin(), selected->events.end()};
        events.erase(events.begin() +
                     static_cast<Tina::Core::isize>(animationSelectedEventIndex_));
        status = spriteAnimationDocument_.setFrameEvents(
            animationPreview_.selectedFrameIndex(), events);
        if (status) {
            animationSelectedEventIndex_ = events.empty()
                                               ? 0U
                                               : (std::min)(animationSelectedEventIndex_,
                                                            static_cast<u32>(events.size() - 1U));
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.animationEventEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation notify removed as one clip revision";
        }
        break;
    }
    case EditorCommand::AnimationCycleMode: {
        Tina::AssetFormat::SpriteAnimationPlaybackMode nextMode =
            Tina::AssetFormat::SpriteAnimationPlaybackMode::Loop;
        switch (spriteAnimationDocument_.playbackMode()) {
        case Tina::AssetFormat::SpriteAnimationPlaybackMode::Once:
            nextMode = Tina::AssetFormat::SpriteAnimationPlaybackMode::Loop;
            break;
        case Tina::AssetFormat::SpriteAnimationPlaybackMode::Loop:
            nextMode = Tina::AssetFormat::SpriteAnimationPlaybackMode::PingPong;
            break;
        case Tina::AssetFormat::SpriteAnimationPlaybackMode::PingPong:
            nextMode = Tina::AssetFormat::SpriteAnimationPlaybackMode::Once;
            break;
        }
        status = spriteAnimationDocument_.setPlaybackMode(nextMode);
        if (status) {
            animationDocumentChanged = true;
            ++counters_.animationEdits;
            ++counters_.authoringEdits;
            authoringFeedback_ = "Animation playback mode changed";
        }
        break;
    }
    case EditorCommand::AnimationCookPreview: {
        auto preview = spriteAnimationDocument_.cookPreview();
        if (!preview) {
            status = Tina::Core::failure(std::move(preview.error()));
            break;
        }
        counters_.animationCookPreviewBytes = preview->cookedBytes.size();
        authoringFeedback_ = "SpriteAnimationClip Cook preview rebuilt";
        break;
    }
    case EditorCommand::ViewportCyclePreset:
    case EditorCommand::ViewportPresetTop:
    case EditorCommand::ViewportPresetFront:
    case EditorCommand::ViewportPresetRight: {
        if (workspaceMode_ != WorkspaceMode::World3D) {
            authoringFeedback_ = "2D viewport uses a fixed Orthographic view";
            break;
        }
        if (auto navigationStatus = ensureViewportNavigation(); !navigationStatus) {
            return navigationStatus;
        }
        using Preset = Tina::Editor::EditorViewport3DViewPreset;
        const Preset preset =
            command == EditorCommand::ViewportPresetTop
                ? Preset::Top
                : command == EditorCommand::ViewportPresetFront
                      ? Preset::Front
                      : command == EditorCommand::ViewportPresetRight
                            ? Preset::Right
                            : nextViewportViewPreset(viewport3DViewPreset_);
        status = viewportNavigation_->set3DViewPreset(preset);
        if (status) {
            viewport3DViewPreset_ = preset;
            viewportViewModeRefreshPending_ = true;
            status = applyViewportNavigationToPreview();
            authoringFeedback_ = "3D view: ";
            authoringFeedback_ += viewportViewPresetName(preset);
        }
        break;
    }
    case EditorCommand::ViewportResetView:
        status = frameViewportContents();
        viewport3DViewPreset_.reset();
        if (status) {
            viewportViewModeRefreshPending_ = true;
            authoringFeedback_ = "Viewport framed to the authored content";
        }
        break;
    case EditorCommand::ProjectTypeFilterAll:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::All);
        break;
    case EditorCommand::ProjectTypeFilterImages:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Images);
        break;
    case EditorCommand::ProjectTypeFilterModels:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Models);
        break;
    case EditorCommand::ProjectTypeFilterScenes:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Scenes);
        break;
    case EditorCommand::ProjectTypeFilterAudio:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Audio);
        break;
    case EditorCommand::ProjectTypeFilterAnimation:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Animation);
        break;
    case EditorCommand::ProjectTypeFilterOther:
        status = applyProjectAssetTypeFilter(
            tree, Tina::Editor::ProjectAssetTypeFilter::Other);
        break;
    case EditorCommand::RefreshProjectCatalog:
        if (projectCatalogOperationPending()) {
            authoringFeedback_ = "Finish the current project operation before refreshing the Catalog";
            break;
        }
        catalogRefreshPending_ = true;
        authoringFeedback_ = "Catalog refresh scheduled before the next render packet";
        break;
    case EditorCommand::CreateProject:
        status = createNewProjectFromDialog();
        break;
    case EditorCommand::OpenProject:
        status = openProjectFromDialog();
        break;
    case EditorCommand::ImportSource:
        status = importSourceFromDialog();
        break;
    case EditorCommand::PublishCatalog:
        status = publishProjectCatalog();
        break;
    case EditorCommand::ToggleAutoImport:
        autoImport_ = !autoImport_;
        if (!autoImport_) sourceWatch_.pauseAutomatic();
        sourceWatchWarning_.clear();
        authoringFeedback_ = autoImport_ ? "Watching the project Source folder" : "Automatic import paused";
        status = tree.setMenuItemChecked(fileAutoImportMenuItem_, autoImport_);
        break;
    case EditorCommand::ScanSource:
        if (sourceImportLastFailed_ && !sourceImportRetry_.files.fromWatch) {
            authoringFeedback_ = "Resolve the failed import before scanning Source";
        } else if (activeProjectWorkspace_ && !projectCatalogOperationPending()) {
            sourceWatch_.rescan();
            // A manual retry should report its outcome even if the error repeats.
            sourceWatchWarning_.clear();
            authoringFeedback_ = "Source scan queued. Save resource edits and stop Play to continue";
        } else authoringFeedback_ = "Open a project and finish any pending import first";
        break;
    case EditorCommand::ImportStreamAudio:
        status = importStreamAudioFromDialog();
        break;
    case EditorCommand::RemoveSelectedSourceImport:
        status = showProjectAssetRemoveConfirmation(tree, std::nullopt);
        break;
    case EditorCommand::OpenSelectedProjectAsset:
    case EditorCommand::RevealProjectAssetDependencies:
    case EditorCommand::InspectSelectedProjectAsset: {
        if (!projectAssets_.selectAsset(requestedAssetId)) {
            authoringFeedback_ = "Action cancelled: the Project Asset is no longer visible";
            break;
        }
        projectAssetSelectionSyncPending_ = true;
        assetInspectorActive_ = true;
        if (command == EditorCommand::OpenSelectedProjectAsset) {
            status = openSelectedProjectAsset(tree);
        } else if (command == EditorCommand::RevealProjectAssetDependencies) {
            inspectorTools_.assets.reverse = false;
            inspectorTools_.assets.dirty = true;
            authoringFeedback_ = "Project Asset dependencies revealed in Inspector";
        } else {
            authoringFeedback_ = "Project Asset selected in Inspector";
        }
        break;
    }
    case EditorCommand::RenameSelectedProjectAsset:
    case EditorCommand::NewProjectAssetFolder:
        status = showProjectAssetNameDialog(tree, requestedAssetId);
        break;
    case EditorCommand::ProjectAssetNameConfirm:
        status = confirmProjectAssetName(tree);
        break;
    case EditorCommand::ProjectAssetNameCancel:
        status = hideProjectAssetNameDialog(tree);
        break;
    case EditorCommand::ReimportSelectedProjectAsset:
        status = reimportProjectAsset(requestedAssetId, false);
        break;
    case EditorCommand::LocateProjectAssetSource: {
        if (shellReveal_ == nullptr) {
            authoringFeedback_ =
                "Locate Source is unavailable: this platform has no file-manager reveal";
            break;
        }
        const auto* asset =
            projectAssets_.inspectorSnapshot(requestedAssetId);
        if (asset == nullptr) {
            authoringFeedback_ =
                "Locate Source unavailable: Catalog asset no longer exists";
            break;
        }
        if (asset->sourcePathUtf8.empty()) {
            authoringFeedback_ =
                "Locate Source unavailable: this asset has no source file";
            break;
        }
        if (auto reveal = shellReveal_->revealPath(asset->sourcePathUtf8); !reveal) {
            try {
                authoringFeedback_.assign("Locate Source failed: ");
                authoringFeedback_ += reveal.error().message;
            } catch (const std::bad_alloc&) {
                status = Tina::Core::failure(
                    Tina::Core::CoreErrorCode::OutOfMemory,
                    "Locate Source feedback allocation failed");
            }
            break;
        }
        authoringFeedback_ = "Located source in the file manager";
        break;
    }
    case EditorCommand::CopyProjectAssetId: {
        const auto* asset = projectAssets_.inspectorSnapshot(requestedAssetId);
        if (asset == nullptr) {
            authoringFeedback_ = "Copy AssetId unavailable: Catalog asset no longer exists";
            break;
        }
        // canonicalText() is a fixed 32-char array with no NUL terminator.
        const auto text = asset->assetId.canonicalText();
        copyTextToClipboard(std::string_view(text.data(), text.size()), "AssetId");
        break;
    }
    case EditorCommand::CopyProjectAssetSourcePath: {
        const auto* asset = projectAssets_.inspectorSnapshot(requestedAssetId);
        if (asset == nullptr) {
            authoringFeedback_ = "Copy Source Path unavailable: Catalog asset no longer exists";
            break;
        }
        if (asset->sourcePathUtf8.empty()) {
            // Generated assets have no source-import owner. Copying an empty
            // string would silently wipe whatever the user had on the clipboard.
            authoringFeedback_ = "Copy Source Path unavailable: this asset has no source file";
            break;
        }
        copyTextToClipboard(asset->sourcePathUtf8, "Source Path");
        break;
    }
    case EditorCommand::RemoveSelectedProjectAsset:
        status = showProjectAssetRemoveConfirmation(tree, requestedAssetId);
        break;
    case EditorCommand::ProjectAssetRemoveConfirm: {
        if (!pendingProjectAssetRemoveConfirmation_.has_value() ||
            pendingProjectAssetRemoveConfirmation_->confirming) {
            break;
        }
        pendingProjectAssetRemoveConfirmation_->confirming = true;
        const auto& confirmation = *pendingProjectAssetRemoveConfirmation_;
        if (confirmation.tilesetCatalog) {
            status = removeSlicedTileset(confirmation.assetId, *confirmation.tilesetCatalog);
            if (!status) {
                if (isFatalSourceImportError(status.error())) return status;
                status = reportAuthoringFailure("Tileset kept. ", status.error());
            } else {
                authoringFeedback_ = "Tileset removed. The source image is unchanged";
            }
            if (status) status = hideProjectAssetRemoveConfirmation(tree);
            break;
        }
        const auto* sourceUnit = confirmation.assetId ? sourceImportUnitForAsset(confirmation.assetId)
                                                      : selectedSourceImportUnit();
        const auto unitIndex = sourceUnit ? static_cast<Core::usize>(sourceUnit - sourceImportUnits_.data())
                                          : sourceImportUnits_.size();
        if (!activeProjectWorkspace_ || projectCatalogOperationPending() || !sourceUnit ||
            firstSourceImportRowKey_ + unitIndex != confirmation.rowKey ||
            sourceUnit->sourcePathUtf8 != confirmation.sourcePathUtf8) {
            authoringFeedback_ =
                "Remove cancelled: the source-import mapping changed before confirmation";
            status = hideProjectAssetRemoveConfirmation(tree);
            break;
        }
        // Use the exact owner checked above, including for a generated child.
        auto intendedUnits = Tina::EditorApp::Detail::removeEditorSourceImportUnit(
            sourceImportUnits_, unitIndex);
        if (!intendedUnits) {
            status = reportAuthoringFailure(
                "Project Asset removal rejected: ", intendedUnits.error());
            if (status) {
                status = hideProjectAssetRemoveConfirmation(tree);
            }
            break;
        }
        // Removal already owns the complete candidate. Pass it directly to
        // preflight, including the valid empty set after removing the last row.
        const bool removesFinalUnit = intendedUnits->empty();
        SourceImportRetry request;
        request.units = std::move(*intendedUnits);
        status = startSourceImportPreflight(std::move(request), false);
        if (status && sourceImportState() ==
                          Tina::EditorApp::Detail::EditorSourceImportServiceState::Running) {
            authoringFeedback_ = removesFinalUnit
                ? "Removing the final source import and checking saved edits"
                : "Rebuilding the Catalog without the selected source import";
        }
        if (status) {
            status = hideProjectAssetRemoveConfirmation(tree);
        }
        break;
    }
    case EditorCommand::ProjectAssetRemoveCancel:
        if (pendingProjectAssetRemoveConfirmation_.has_value()) {
            authoringFeedback_ = pendingProjectAssetRemoveConfirmation_->tilesetCatalog
                ? "Tileset removal cancelled" : "Source import removal cancelled";
            status = hideProjectAssetRemoveConfirmation(tree);
        }
        break;
    case EditorCommand::CloseActiveDocument:
        status = closeActiveDocument(tree);
        break;
    case EditorCommand::DirtyCloseSave:
        status = confirmDirtyCloseSave(tree);
        break;
    case EditorCommand::DirtyCloseDiscard:
        status = confirmDirtyCloseDiscard(tree);
        break;
    case EditorCommand::DirtyCloseCancel:
        status = cancelDirtyClose(tree);
        break;
    case EditorCommand::AutosaveRestore:
        status = confirmAutosaveRestore(tree);
        break;
    case EditorCommand::AutosaveDiscard:
        status = confirmAutosaveDiscard(tree);
        break;
    case EditorCommand::AutosaveKeepBackup:
        status = keepAutosaveBackup(tree);
        break;
    case EditorCommand::ToggleCameraPreview:
        cameraPreviewEnabled_ = !cameraPreviewEnabled_;
        observedCameraPreviewStableId_ = 0U;
        requiresPreviewValidation = true;
        authoringFeedback_ = cameraPreviewEnabled_
                                 ? "Camera preview enabled"
                                 : "Camera preview disabled";
        break;
    case EditorCommand::ShowCommandPalette:
        status = showCommandPalette(tree);
        break;
    case EditorCommand::HideCommandPalette:
        status = hideCommandPalette(tree);
        break;
    case EditorCommand::CommandPaletteExecute:
        status = executeCommandPaletteSelection(tree);
        break;
    case EditorCommand::AudioPreviewPlay:
        if (const auto reason = audioPreviewBlockReason(); !reason.empty()) {
            queuedAudioPreview_.reset();
            authoringFeedback_ = reason;
            break;
        }
        if (pendingAudioPreviewStop_ || audioPreviewStopQueued_ || pendingAudioPreviewPlay_) {
            queuedAudioPreview_.reset();
            break;
        }
        pendingAudioPreviewPlay_ = queuedAudioPreview_;
        queuedAudioPreview_.reset();
        if (!pendingAudioPreviewPlay_) {
            authoringFeedback_ = "Select an AudioClip or AudioPlayer2D to preview";
            break;
        }
        audioPreviewUiDirty_ = true;
        authoringFeedback_ = "Audio preview requested";
        break;
    case EditorCommand::AudioPreviewStop:
        queuedAudioPreview_.reset();
        pendingAudioPreviewPlay_.reset();
        pendingAudioPreviewStop_ = true;
        audioPreviewUiDirty_ = true;
        authoringFeedback_ = "Audio preview stop requested";
        break;
    case EditorCommand::ShowPreferences:
        if (auto changed = tree.setChecked(preferencesAutosaveSwitch_, editorSettings_.autosaveEnabled);
            !changed) {
            return changed;
        }
        if (auto changed = tree.setText(preferencesAutosaveMinutes_,
                                        std::to_string(editorSettings_.autosaveMinutes)); !changed) {
            return changed;
        }
        for (usize index = 0; index < EditorSnapPreferences.size(); ++index) {
            const auto& field = EditorSnapPreferences[index];
            if (auto changed = tree.setText(preferencesSnapInputs_[index],
                    std::format("{}", editorSettings_.snap.*(field.step))); !changed) {
                return changed;
            }
        }
        if (auto changed = tree.setText(preferencesMessage_, {}); !changed) {
            return changed;
        }
        if (auto opened = tree.openDialog(preferencesDialog_.modal); !opened) {
            return opened;
        }
        preferencesOpen_ = true;
        pendingPreferencesFocus_ = preferencesAutosaveMinutes_;
        return Tina::Core::success();
    case EditorCommand::ApplyPreferences: {
        auto enabled = tree.isChecked(preferencesAutosaveSwitch_);
        if (!enabled) return Tina::Core::failure(std::move(enabled.error()));
        auto input = tree.text(preferencesAutosaveMinutes_);
        if (!input) return Tina::Core::failure(std::move(input.error()));
        u32 minutes = 0;
        if (!parseEditorAutosaveMinutes(*input, minutes)) {
            pendingPreferencesFocus_ = preferencesAutosaveMinutes_;
            return tree.setText(preferencesMessage_, "Enter a whole number from 1 to 60 minutes.");
        }
        auto snap = editorSettings_.snap;
        for (usize index = 0; index < EditorSnapPreferences.size(); ++index) {
            const auto& field = EditorSnapPreferences[index];
            const auto node = preferencesSnapInputs_[index];
            auto text = tree.text(node);
            if (!text) return Tina::Core::failure(std::move(text.error()));
            const auto step = field.parse(*text);
            if (!step) {
                pendingPreferencesFocus_ = node;
                return tree.setText(preferencesMessage_, field.invalidMessage);
            }
            snap.*(field.step) = *step;
        }
        const bool snapChanged = snap != editorSettings_.snap;
        if (snapChanged || *enabled != editorSettings_.autosaveEnabled || minutes != editorSettings_.autosaveMinutes) {
            if (sourceImportPathCheckPending()) {
                return tree.setText(preferencesMessage_, "Wait for the import path check, then apply again.");
            }
            if (counters_.editorSettingsPathConflict) {
                return tree.setText(preferencesMessage_, "The settings file is protected because an import uses its path.");
            }
            // Validate the gizmo change without touching an active drag or the live state.
            auto updatedGizmo = viewportTransformGizmo_;
            if (snapChanged && updatedGizmo.setSnap(snap) !=
                    Tina::Editor::EditorTransformGizmoOperation::Success) {
                return tree.setText(preferencesMessage_, "Finish the active viewport drag, then apply again.");
            }
            EditorSettings updated = editorSettings_;
            updated.autosaveEnabled = *enabled;
            updated.autosaveMinutes = minutes;
            updated.snap = snap;
            if (auto saved = saveEditorSettings(updated); !saved) {
                return tree.setText(preferencesMessage_, "Could not save Preferences. Check the settings directory and try again.");
            }
            editorSettings_ = std::move(updated);
            if (snapChanged) {
                viewportTransformGizmo_ = updatedGizmo;
                if (auto status = refreshViewportSnapTooltip(tree); !status) {
                    return status;
                }
            }
        }
        [[fallthrough]];
    }
    case EditorCommand::HidePreferences:
        if (auto dismissed = tree.dismissDialog(preferencesDialog_.modal); !dismissed) {
            return dismissed;
        }
        preferencesOpen_ = false;
        pendingPreferencesFocus_ = {};
        return Tina::Core::success();
    case EditorCommand::ShowAbout:
        status = tree.openDialog(aboutDialog_.modal);
        if (status) {
            pendingAboutDialogFocus_ = true;
        }
        break;
    case EditorCommand::HideAbout:
        status = tree.dismissDialog(aboutDialog_.modal);
        if (status) {
            pendingAboutDialogFocus_ = false;
        }
        break;
    }
    if (!status) {
        return status;
    }
    if (animationDocumentChanged) {
        if (auto animationStatus = rebuildAnimationAnimator(); !animationStatus) {
            animationPreview_.resetAnimator();
            animationPreview_.setPlaying(false);
            animationPreview_.setPreviewAvailable(false);
            authoringFeedback_ += " | Runtime preview unavailable: ";
            authoringFeedback_ += animationStatus.error().message;
        }
        auto preview = spriteAnimationDocument_.cookPreview();
        counters_.animationDocumentRevision = spriteAnimationDocument_.revision();
        counters_.animationFrameCount = spriteAnimationDocument_.frameCount();
        if (preview) {
            counters_.animationCookPreviewBytes = preview->cookedBytes.size();
        } else {
            counters_.animationCookPreviewBytes = 0;
            authoringFeedback_ += " | Cook preview unavailable: ";
            authoringFeedback_ += preview.error().message;
        }
    }
    if (requiresPreviewValidation) {
        if (auto previewStatus = validateRuntimePreview(); !previewStatus) {
            if (command == EditorCommand::PlayStartOrResume && playSessionActive()) {
                Tina::Core::Error failure = std::move(previewStatus.error());
                if (auto stopped = playSession_->stop(); !stopped) return stopped;
                if (auto restored = validateRuntimePreview(); !restored) return restored;
                if (counters_.playStarts != 0) --counters_.playStarts;
                return Tina::Core::failure(std::move(failure));
            }
            return previewStatus;
        }
    }
    if (hierarchyRefreshStableId.has_value()) {
        if (auto hierarchyStatus = refreshHierarchyTree(
                tree, *hierarchyRefreshStableId);
            !hierarchyStatus) {
            return hierarchyStatus;
        }
    }
    bool activatedClip = false;
    if (animationDocumentChanged) {
        const auto owner = documentTabs_.find(spriteAnimationDocumentOwnerKey_);
        if (!owner) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                       "Edited animation has no document tab");
        }
        if (*owner != documentTabs_.activeIndex()) {
            if (auto activated = activateDocumentTab(tree, static_cast<u32>(*owner)); !activated) return activated;
            activatedClip = true;
        }
    }
    // Only offer Undo for a new edit of the intended document. A no-op may
    // succeed, and history navigation advances revisions without an edit.
    if (const auto* tab = documentTabs_.activeTab();
        tab && editOwner == tab->key && activeDocumentRevision() == editRevision + 1U) {
        if (auto feedback = stageUndoableFeedback(); !feedback) return feedback;
    }
    return activatedClip ? Core::success() : refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::requestSubtreeTemplateSavePath()
    -> Tina::Core::Result<std::optional<std::string>>
{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    const WorkspaceSessionState* session = activeDocumentSession();
    const std::string_view currentPath =
        session != nullptr ? session->documentPathUtf8 : std::string_view{};
    const std::string_view fallbackFileName =
        world2D ? "subtree.tworld" : "subtree.tprefab";
    auto location = makeSaveDialogLocation(currentPath, fallbackFileName, false);
    if (!location) {
        return Tina::Core::failure(std::move(location.error()));
    }
    const Tina::EditorApp::Detail::EditorFileDialogFilter filter =
        world2D ? Tina::EditorApp::Detail::EditorFileDialogFilter{
                      .labelUtf8 = "Tina World2D Template",
                      .patternUtf8 = "*.tworld",
                  }
                : Tina::EditorApp::Detail::EditorFileDialogFilter{
                      .labelUtf8 = "Tina Prefab Template",
                      .patternUtf8 = "*.tprefab",
                  };
    const std::array filters{filter};
    auto selected = fileDialog_.saveFile({
        .titleUtf8 = world2D ? "Save Tina World2D Subtree Template"
                             : "Save Tina Prefab Subtree Template",
        .initialDirectoryUtf8 = location->initialDirectoryUtf8,
        .suggestedFileNameUtf8 = location->suggestedFileNameUtf8,
        .defaultExtensionUtf8 = world2D ? "tworld" : "tprefab",
        .filters = filters,
    });
    if (!selected) {
        return Tina::Core::failure(std::move(selected.error()));
    }
    if (!selected->selected()) {
        return std::optional<std::string>{};
    }
    return std::optional<std::string>{std::move(selected->selectedPathUtf8)};
}

auto EditorWorkspaceState::requestSubtreeTemplateOpenPath()
    -> Tina::Core::Result<std::optional<std::string>>
{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    const WorkspaceSessionState* session = activeDocumentSession();
    const std::string_view currentPath =
        session != nullptr ? session->documentPathUtf8 : std::string_view{};
    auto location = makeSaveDialogLocation(
        currentPath, world2D ? "subtree.tworld" : "subtree.tprefab", false);
    if (!location) {
        return Tina::Core::failure(std::move(location.error()));
    }
    const Tina::EditorApp::Detail::EditorFileDialogFilter filter =
        world2D ? Tina::EditorApp::Detail::EditorFileDialogFilter{
                      .labelUtf8 = "Tina World2D Template",
                      .patternUtf8 = "*.tworld",
                  }
                : Tina::EditorApp::Detail::EditorFileDialogFilter{
                      .labelUtf8 = "Tina Prefab Template",
                      .patternUtf8 = "*.tprefab",
                  };
    const std::array filters{filter};
    auto selected = fileDialog_.openExistingFile({
        .titleUtf8 = world2D ? "Paste Tina World2D Subtree Template"
                             : "Paste Tina Prefab Subtree Template",
        .initialDirectoryUtf8 = location->initialDirectoryUtf8,
        .filters = filters,
    });
    if (!selected) {
        return Tina::Core::failure(std::move(selected.error()));
    }
    if (!selected->selected()) {
        return std::optional<std::string>{};
    }
    return std::optional<std::string>{std::move(selected->selectedPathUtf8)};
}

auto EditorWorkspaceState::saveSceneSubtreeTemplate(u32 stableId) -> Tina::Core::Status
{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    std::vector<std::byte> bytes;
    if (world2D) {
        if (prefab2DEditingContext()) {
            return reportAuthoringFailure(
                "Save as Prefab2D rejected: ",
                Tina::Core::Error{
                    Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                    "Prefab2D documents cannot nest PrefabInstance2D"});
        }
        auto copied = Tina::Editor::copyWorld2DNodeSubtree(document_, stableId);
        if (!copied) {
            return reportAuthoringFailure("Save as Prefab2D rejected: ",
                                          copied.error());
        }
        auto payload = Tina::Editor::makeWorld2DPrefab2DPayload(*copied);
        if (!payload) {
            return reportAuthoringFailure("Save as Prefab2D rejected: ",
                                          payload.error());
        }
        auto assetId = allocateUnusedCatalogAssetId(0xE8U);
        if (!assetId) {
            return reportAuthoringFailure("Save as Prefab2D rejected: ",
                                          assetId.error());
        }
        if (auto status = publishPrefab2DToCatalog(*assetId, *payload); !status) {
            if (isFatalSourceImportError(status.error())) return status;
            return reportAuthoringFailure("Save as Prefab2D failed: ", status.error());
        }
        auto replaced = Tina::Editor::replaceWorld2DSubtreeWithPrefabInstance(
            document_, stableId, *assetId);
        if (!replaced) {
            return reportAuthoringFailure(
                "Prefab2D published; scene replace rejected: ", replaced.error());
        }
        authoringFeedback_ =
            "Subtree saved as Prefab2D and replaced with a PrefabInstance2D";
        previewAssetBindingsRefreshPending_ = true;
        ++counters_.authoringEdits;
        return Tina::Core::success();
    } else {
        auto copied = Tina::Editor::copyWorld3DNodeSubtree(document3D_, stableId);
        if (!copied) {
            return reportAuthoringFailure("Save Subtree Template rejected: ",
                                          copied.error());
        }
        auto written = Tina::Editor::writeWorld3DSubtreeTemplateBytes(*copied);
        if (!written) {
            return reportAuthoringFailure("Save Subtree Template rejected: ",
                                          written.error());
        }
        bytes = std::move(*written);
    }
    auto selectedPath = requestSubtreeTemplateSavePath();
    if (!selectedPath) {
        return Tina::Core::failure(std::move(selectedPath.error()));
    }
    if (!selectedPath->has_value()) {
        authoringFeedback_ = "Save Subtree Template cancelled; scene preserved";
        return Tina::Core::success();
    }
    if (auto status = validateEditorDiagnosticInputPath(
            options_, **selectedPath, "the Scene Subtree Template"); !status) {
        return reportAuthoringFailure("Save Subtree Template rejected: ", status.error());
    }
    if (auto status = validateEditorSettingsPathSeparation(
            **selectedPath, "the Scene Subtree Template save target"); !status) {
        counters_.editorSettingsPathConflict = true;
        return reportAuthoringFailure("Save Subtree Template rejected: ", status.error());
    }
    if (activeProjectWorkspace_.has_value()) {
        if (auto status = validateEditorProjectWritePath(
                **selectedPath, "the Scene Subtree Template save target",
                activeProjectWorkspace_->projectRootUtf8(),
                activeProjectWorkspace_->cookedCatalogRootUtf8()); !status) {
            return reportAuthoringFailure("Save Subtree Template rejected: ", status.error());
        }
    }
    auto written = Tina::Core::writeFile(
        **selectedPath, bytes,
        Tina::Core::WriteFileConfig{.atomicReplace = true, .createParents = true});
    if (!written) {
        return reportAuthoringFailure("Save Subtree Template failed: ", written.error());
    }
    authoringFeedback_ = "Scene subtree template saved";
    return Tina::Core::success();
}

auto EditorWorkspaceState::pasteSceneSubtreeTemplate(u32 parentStableId)
    -> Tina::Core::Result<std::optional<u32>>
{
    if (workspaceMode_ == WorkspaceMode::World2D) {
        if (prefab2DEditingContext()) {
            authoringFeedback_ =
                "Prefab2D documents cannot place nested PrefabInstance2D nodes";
            return std::optional<u32>{};
        }
        const auto* asset = projectAssets_.selectedItem();
        if (asset == nullptr ||
            asset->assetKind != Tina::AssetFormat::AssetKind::Prefab2D) {
            authoringFeedback_ =
                "Select a Prefab2D in Project Assets, then Add Node PrefabInstance2D";
            return std::optional<u32>{};
        }
        Tina::Editor::World2DNodeTemplateAssets assets{};
        assets.resourceId = asset->assetId;
        auto added = Tina::Editor::addWorld2DNode(
            document_, Tina::Editor::World2DNodeTemplate::PrefabInstance2D,
            parentStableId, assets);
        if (!added) {
            if (auto status = reportAuthoringFailure(
                    "Place Prefab2D rejected: ", added.error());
                !status) {
                return Tina::Core::failure(std::move(status.error()));
            }
            return std::optional<u32>{};
        }
        authoringFeedback_ = "PrefabInstance2D placed as one canonical revision";
        return std::optional<u32>{added->primaryStableId};
    }
    auto selectedPath = requestSubtreeTemplateOpenPath();
    if (!selectedPath) {
        return Tina::Core::failure(std::move(selectedPath.error()));
    }
    if (!selectedPath->has_value()) {
        authoringFeedback_ = "Paste Template cancelled; scene preserved";
        return std::optional<u32>{};
    }
    if (auto status = validateEditorDiagnosticInputPath(
            options_, **selectedPath, "the Scene Subtree Template input"); !status) {
        counters_.diagnosticOutputInputConflict = true;
        if (auto feedback = reportAuthoringFailure(
                "Paste Template rejected: ", status.error()); !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        return std::optional<u32>{};
    }
    if (auto status = validateEditorSettingsPathSeparation(
            **selectedPath, "the Scene Subtree Template input"); !status) {
        counters_.editorSettingsPathConflict = true;
        if (auto feedback = reportAuthoringFailure(
                "Paste Template rejected: ", status.error()); !feedback) {
            return Tina::Core::failure(std::move(feedback.error()));
        }
        return std::optional<u32>{};
    }
    const Tina::Core::u64 maximumFileBytes =
        static_cast<Tina::Core::u64>(Tina::AssetFormat::PrefabWire::HeaderBytes) +
        static_cast<Tina::Core::u64>(Tina::AssetFormat::PrefabWire::MaxNodes) *
            Tina::AssetFormat::PrefabWire::NodeBytes;
    auto bytes = Tina::Core::readFile(
        **selectedPath,
        Tina::Core::ReadFileConfig{
            .maxBytes = maximumFileBytes,
            .memoryResource = std::pmr::new_delete_resource(),
        });
    if (!bytes) {
        if (auto status = reportAuthoringFailure("Paste Template rejected: ", bytes.error());
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        return std::optional<u32>{};
    }
    auto parsed = Tina::Editor::parseWorld3DSubtreeTemplate(*bytes);
    if (!parsed) {
        if (auto status =
                reportAuthoringFailure("Paste Template rejected: ", parsed.error());
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        return std::optional<u32>{};
    }
    auto pasted =
        Tina::Editor::pasteWorld3DNodeSubtree(document3D_, parentStableId, *parsed);
    if (!pasted) {
        if (auto status =
                reportAuthoringFailure("Paste Template rejected: ", pasted.error());
            !status) {
            return Tina::Core::failure(std::move(status.error()));
        }
        return std::optional<u32>{};
    }
    authoringFeedback_ = "Scene subtree template pasted as one canonical revision";
    return std::optional<u32>{pasted->primaryStableId};
}

auto EditorWorkspaceState::moveSelectedPositiveX() -> Tina::Core::Status{
    const u32 stableEntityId = stableEntityIdForHierarchyItem(selectionKey_);
    if (stableEntityId == 0U) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::NotFound,
                                   "editor selection has no authoring entity");
    }

    if (workspaceMode_ == WorkspaceMode::World3D) {
        std::vector<Tina::AssetFormat::PrefabNodeView> views;
        auto prefab = document3D_.parseCurrentPrefab(views);
        if (!prefab) {
            return Tina::Core::failure(std::move(prefab.error()));
        }
        const auto node = std::find_if(views.begin(), views.end(), [stableEntityId](const auto& candidate) {
            return candidate.stableNodeId == stableEntityId;
        });
        if (node == views.end()) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::NotFound,
                                       "editor selection is absent from the World3D document");
        }
        auto edited = Tina::AssetFormat::prefabNodeDescFromView(*node);
        edited.positionX += 1.0F;
        return document3D_.upsertNode(edited);
    }

    std::vector<Tina::AssetFormat::World2DEntityDesc> storage;
    auto snapshot = document_.parseCurrentSnapshot(storage);
    if (!snapshot) {
        return Tina::Core::failure(std::move(snapshot.error()));
    }
    const auto entity = std::find_if(storage.begin(), storage.end(), [stableEntityId](const auto& candidate) {
        return candidate.stableEntityId == stableEntityId;
    });
    if (entity == storage.end()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::NotFound,
                                   "editor selection is absent from the authoring document");
    }
    auto edited = *entity;
    edited.positionX += 1.0F;
    return document_.upsertEntity(edited);
}

void EditorWorkspaceState::copyTextToClipboard(std::string_view textUtf8,
                                               std::string_view label) noexcept
{
    try {
        if (clipboard_ == nullptr) {
            // A null clipboard is a permanent host property, and the context menu
            // already disables these items. Reaching here means a keyboard or
            // scripted path bypassed the gating, so still say why nothing happened.
            authoringFeedback_ = std::string("Copy ").append(label).append(
                " unavailable: this platform has no clipboard");
            return;
        }
        if (auto status = clipboard_->writeTextUtf8(textUtf8); !status) {
            authoringFeedback_ = std::string("Copy ").append(label).append(
                " failed: the system clipboard refused the write");
            return;
        }
        authoringFeedback_ = std::string("Copied ").append(label).append(" to the clipboard");
    } catch (const std::bad_alloc&) {
        // The clipboard write may already have succeeded; only the feedback line
        // could not be built. Leave the previous feedback rather than crash.
    }
}

} // namespace Tina::EditorApp::WorkspaceInternal
