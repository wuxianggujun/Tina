#include "EditorWorkspaceState.hpp"

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

// Sprite2D/AnimatedSprite2D accept an authored Sprite or an imported Texture2D
// used directly as the sprite source. Resource nodes accept exactly the kind
// their template declares. Anything else would author a reference the binding
// registry rejects.
[[nodiscard]] bool isPickableKind(
    Tina::AssetFormat::AssetKind candidate,
    Tina::AssetFormat::AssetKind required) noexcept
{
    if (required != Tina::AssetFormat::AssetKind::Invalid) {
        return candidate == required;
    }
    return candidate == Tina::AssetFormat::AssetKind::Sprite ||
           candidate == Tina::AssetFormat::AssetKind::Texture2D;
}

} // namespace

auto EditorWorkspaceState::showSpriteAssetPicker(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (spriteAssetPickerVisible_) {
        return Tina::Core::success();
    }
    // One Dialog per window: refuse instead of stacking modals.
    if (pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingProjectAssetRemoveConfirmation_.has_value() ||
        pendingDirtyCloseKey_.has_value() ||
        autosaveRestoreDialogVisible_ ||
        pendingAutosaveRestoreKey_.has_value()) {
        authoringFeedback_ =
            "Sprite picker unavailable: close the open dialog first";
        return Tina::Core::success();
    }
    if (spriteAssetPickerFx2D_) {
        if (!authoringEnabled() || !fxEditingContext()) {
            authoringFeedback_ = "Resource picker requires an open FX document";
            return Tina::Core::success();
        }
        spriteAssetPickerWorld3D_ = false;
        spriteAssetPickerKind_ = Tina::AssetFormat::AssetKind::Invalid;
        spriteAssetPickerSelectedAssetId_ = fx2DDocument_.value().spriteAssetId;
        spriteAssetPickerTargetStableId_ = 0U;
        return openSpriteAssetPickerResults(tree);
    }
    const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
    if (!authoringEnabled() || !sceneDocumentActive() || stableId == 0U) {
        authoringFeedback_ =
            "Resource picker requires an editable scene node selection";
        return Tina::Core::success();
    }
    spriteAssetPickerWorld3D_ = workspaceMode_ == WorkspaceMode::World3D;
    if (spriteAssetPickerWorld3D_) {
        std::vector<Tina::AssetFormat::PrefabNodeView> storage;
        auto prefab = document3D_.parseCurrentPrefab(storage);
        if (!prefab) return Tina::Core::failure(std::move(prefab.error()));
        const auto node = std::find_if(storage.begin(), storage.end(), [stableId](const auto& value) {
            return value.stableNodeId == stableId;
        });
        if (viewportSelectedEntityCount_ != 1U || node == storage.end() ||
            node->nodeKind != Tina::AssetFormat::PrefabNodeKind::SkinnedMesh3D) {
            authoringFeedback_ = "Animation picker requires one SkinnedMesh3D selection";
            return Tina::Core::success();
        }
        spriteAssetPickerKind_ = Tina::AssetFormat::AssetKind::AnimationClip3D;
        spriteAssetPickerSelectedAssetId_ = node->animation ? node->animation->clipId : Tina::Core::AssetId{};
    } else {
    // Seed the picker with the node's current binding so reopening it shows what
    // is bound instead of an empty selection.
    std::vector<Tina::AssetFormat::World2DEntityDesc> storage;
    auto snapshot = document_.parseCurrentSnapshot(storage);
    if (!snapshot) {
        return Tina::Core::failure(std::move(snapshot.error()));
    }
    const auto entity = std::find_if(
        storage.begin(), storage.end(), [stableId](const auto& candidate) {
            return candidate.stableEntityId == stableId;
        });
    if (entity == storage.end()) {
        authoringFeedback_ =
            "Resource picker cancelled: the selection is absent from the document";
        return Tina::Core::success();
    }
    auto nodeTemplate = Tina::Editor::classifyWorld2DNodeTemplate(*entity);
    if (!nodeTemplate) {
        return Tina::Core::failure(std::move(nodeTemplate.error()));
    }
    if (entity->sprite.has_value()) {
        spriteAssetPickerKind_ = Tina::AssetFormat::AssetKind::Invalid;
        spriteAssetPickerSelectedAssetId_ = entity->sprite->spriteId;
    } else if (entity->resource.has_value()) {
        spriteAssetPickerKind_ = requiredResourceAssetKind(*nodeTemplate);
        spriteAssetPickerSelectedAssetId_ = entity->resource->assetId;
    } else {
        authoringFeedback_ =
            "This node kind has no asset binding to pick";
        return Tina::Core::success();
    }
    }
    spriteAssetPickerTargetStableId_ = stableId;
    return openSpriteAssetPickerResults(tree);
}

auto EditorWorkspaceState::openSpriteAssetPickerResults(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto* tab = documentTabs_.activeTab();
    if (!tab) {
        return Tina::Core::success();
    }
    std::vector<EditorPickerItem> items;
    std::vector<Tina::Core::AssetId> ids;
    std::optional<Tina::Core::usize> initial;
    try {
        for (const auto& asset : projectAssets_.items()) {
            if (!isPickableKind(asset.assetKind, spriteAssetPickerKind_)) {
                continue;
            }
            if (asset.assetId == spriteAssetPickerSelectedAssetId_) {
                initial = ids.size();
            }
            items.push_back({.label = asset.displayName,
                             .category = Tina::Editor::projectAssetKindLabel(asset.assetKind)});
            ids.push_back(asset.assetId);
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Asset picker snapshot allocation failed");
    }
    if (auto status = spriteAssetPicker_.open(tree, std::move(items), initial, false); !status) {
        return status;
    }
    spriteAssetPickerIds_.swap(ids);
    if (auto status = refreshSpriteAssetPickerStatus(tree); !status) {
        return status;
    }
    if (auto status = tree.setText(
            spriteAssetPickerDialog_.title,
            spriteAssetPickerKind_ == Tina::AssetFormat::AssetKind::Invalid
                ? std::string_view{"Select Sprite or Texture2D"}
                : Tina::Editor::projectAssetKindLabel(spriteAssetPickerKind_));
        !status) {
        return status;
    }
    if (auto status = tree.openDialog(spriteAssetPickerDialog_.modal); !status) {
        return status;
    }
    spriteAssetPickerDocument_ = tab->key;
    spriteAssetPickerRevision_ = activeDocumentRevision();
    spriteAssetPickerVisible_ = true;
    spriteAssetPickerFocusPending_ = true;
    authoringFeedback_ = "Select an asset to assign";
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideSpriteAssetPicker(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!spriteAssetPickerVisible_) {
        return Tina::Core::success();
    }
    if (auto status = tree.dismissDialog(spriteAssetPickerDialog_.modal);
        !status) {
        return status;
    }
    if (auto status = spriteAssetPicker_.close(tree); !status) {
        return status;
    }
    spriteAssetPickerVisible_ = false;
    spriteAssetPickerFocusPending_ = false;
    spriteAssetPickerDocument_ = {};
    spriteAssetPickerRevision_ = 0U;
    spriteAssetPickerTargetStableId_ = 0U;
    spriteAssetPickerWorld3D_ = false;
    spriteAssetPickerFx2D_ = false;
    spriteAssetPickerSelectedAssetId_ = {};
    spriteAssetPickerKind_ = Tina::AssetFormat::AssetKind::Invalid;
    spriteAssetPickerIds_.clear();
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::refreshSpriteAssetPickerStatus(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto index = spriteAssetPicker_.selected();
    spriteAssetPickerSelectedAssetId_ = index && *index < spriteAssetPickerIds_.size()
        ? spriteAssetPickerIds_[*index] : Tina::Core::AssetId{};
    try {
        if (spriteAssetPicker_.count() == 0U) {
            const bool hasQuery = spriteAssetPicker_.filtered();
            const auto& empty = spriteAssetPicker_.emptyState();
            if (auto status = tree.setText(empty.title, hasQuery
                    ? "No matching assets" : "No compatible assets"); !status) {
                return status;
            }
            if (auto status = tree.setText(empty.description, hasQuery
                    ? "Try a different search or clear the search field."
                    : "Add a compatible asset to Project Assets, then reopen the picker."); !status) {
                return status;
            }
            spriteAssetPickerStatusUtf8_ = "0 assets  |  Required: ";
            spriteAssetPickerStatusUtf8_ += spriteAssetPickerKind_ == Tina::AssetFormat::AssetKind::Invalid
                ? std::string_view{"Sprite or Texture2D"}
                : Tina::Editor::projectAssetKindLabel(spriteAssetPickerKind_);
        } else {
            spriteAssetPickerStatusUtf8_.assign(
                std::to_string(spriteAssetPicker_.count()));
            spriteAssetPickerStatusUtf8_ +=
                spriteAssetPicker_.count() == 1U ? " asset" : " assets";
            if (spriteAssetPickerSelectedAssetId_) {
                const auto* selected = projectAssets_.inspectorSnapshot(
                    spriteAssetPickerSelectedAssetId_);
                if (selected != nullptr) {
                    spriteAssetPickerStatusUtf8_ += "  |  Selected: ";
                    spriteAssetPickerStatusUtf8_ += selected->displayName;
                }
            } else {
                spriteAssetPickerStatusUtf8_ += "  |  Select an asset to assign";
            }
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Sprite picker status allocation failed");
    }
    if (auto status = tree.setText(spriteAssetPickerStatus_,
                                   spriteAssetPickerStatusUtf8_);
        !status) {
        return status;
    }
    return tree.setEnabled(spriteAssetPickerConfirmButton_,
                           spriteAssetPickerSelectedAssetId_.operator bool());
}

auto EditorWorkspaceState::updateSpriteAssetPickerSearch(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!spriteAssetPickerVisible_) {
        return Tina::Core::success();
    }
    auto update = spriteAssetPicker_.update(tree);
    if (!update) {
        return Tina::Core::failure(std::move(update.error()));
    }
    if (update->changed) {
        if (auto status = refreshSpriteAssetPickerStatus(tree); !status) {
            return status;
        }
    }
    updateSearchConfirmation(EditorCommand::SpriteAssetPickerConfirm,
        {.changed = update->changed, .activated = update->activated && spriteAssetPickerSelectedAssetId_});
    return Tina::Core::success();
}

auto EditorWorkspaceState::confirmSpriteAssetPicker(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!spriteAssetPickerVisible_) {
        return Tina::Core::success();
    }
    const Tina::Core::AssetId assetId = spriteAssetPickerSelectedAssetId_;
    const u32 stableId = spriteAssetPickerTargetStableId_;
    const bool fxPicker = spriteAssetPickerFx2D_;
    const auto* tab = documentTabs_.activeTab();
    if (!tab || tab->key != spriteAssetPickerDocument_ ||
        activeDocumentRevision() != spriteAssetPickerRevision_) {
        authoringFeedback_ = "Assign cancelled because the target document changed. Reopen the picker.";
        return hideSpriteAssetPicker(tree);
    }
    if (!assetId) {
        authoringFeedback_ = "Select a compatible asset first";
        return Tina::Core::success();
    }
    const auto* current = projectAssets_.inspectorSnapshot(assetId);
    if (current == nullptr || !isPickableKind(current->assetKind, spriteAssetPickerKind_)) {
        authoringFeedback_ = "Assign cancelled: the selected asset changed. Reopen the picker.";
        return hideSpriteAssetPicker(tree);
    }
    if (!fxPicker && stableId == 0U) {
        authoringFeedback_ = "Assign cancelled: the target node is unavailable";
        return hideSpriteAssetPicker(tree);
    }
    if (fxPicker) {
        if (!authoringEnabled() || !fxEditingContext()) {
            authoringFeedback_ =
                "Assign cancelled: the FX document is no longer active";
            return hideSpriteAssetPicker(tree);
        }
        if (auto status = hideSpriteAssetPicker(tree); !status) {
            return status;
        }
        auto next = fx2DDocument_.value();
        next.spriteAssetId = assetId;
        const u64 revisionBefore = fx2DDocument_.revision();
        if (auto status = fx2DDocument_.replace(next); !status) {
            return reportAuthoringFailure("Assign rejected: ", status.error());
        }
        if (fx2DDocument_.revision() != revisionBefore) {
            ++counters_.authoringEdits;
            ++counters_.inspectorTransactions;
            fxPreviewRevision_ = 0;
            authoringFeedback_ = "Fx2D sprite assigned as one document revision";
        } else {
            authoringFeedback_ =
                "Resource unchanged; no document revision was published";
        }
        return refreshAuthoringUi(tree);
    }
    // The picker was opened against one node; if selection moved while it was
    // open the edit no longer belongs to that node.
    if (!authoringEnabled() || !sceneDocumentActive() ||
        spriteAssetPickerWorld3D_ != (workspaceMode_ == WorkspaceMode::World3D) ||
        stableEntityIdForHierarchyItem(selectionKey_) != stableId) {
        authoringFeedback_ =
            "Assign cancelled: the scene selection changed while the picker was open";
        return hideSpriteAssetPicker(tree);
    }
    const bool spriteBinding =
        spriteAssetPickerKind_ == Tina::AssetFormat::AssetKind::Invalid;
    const bool world3D = spriteAssetPickerWorld3D_;
    if (auto status = hideSpriteAssetPicker(tree); !status) {
        return status;
    }
    const std::array<u32, 1> ids{stableId};
    Tina::Core::Result<Tina::Editor::EditorSceneOperationResult> result = Tina::Editor::EditorSceneOperationResult{};
    if (world3D) {
        std::vector<Tina::AssetFormat::PrefabNodeView> storage;
        auto prefab = document3D_.parseCurrentPrefab(storage);
        if (!prefab) return Tina::Core::failure(std::move(prefab.error()));
        const auto node = std::find_if(storage.begin(), storage.end(), [stableId](const auto& value) {
            return value.stableNodeId == stableId;
        });
        if (node == storage.end())
            return Tina::Core::failure(Tina::Editor::EditorErrorCode::EntityNotFound,
                                      "Animation picker target no longer exists");
        auto animation = node->animation.value_or(Tina::AssetFormat::PrefabAnimation3DDesc{});
        animation.clipId = assetId;
        Tina::Editor::World3DGameplayNodeProperties input;
        input.animation.emplace(animation);
        result = Tina::Editor::applyWorld3DGameplayNodeProperties(document3D_, ids, input);
    } else result = spriteBinding
        ? Tina::Editor::applyWorld2DSpriteNodeProperties(
              document_, ids, {.spriteId = assetId})
        : Tina::Editor::applyWorld2DResourceNodeProperties(
              document_, ids, {.assetId = assetId});
    if (!result) {
        return reportAuthoringFailure("Assign rejected: ", result.error());
    }
    if (result->affectedItemCount == 0U) {
        authoringFeedback_ =
            "Resource unchanged; no document revision was published";
        return refreshAuthoringUi(tree);
    }
    ++counters_.authoringEdits;
    ++counters_.inspectorTransactions;
    // Keep Project Assets pointing at what was just assigned without letting the
    // Asset Inspector take the panel from the node being edited.
    if (auto status = projectAssets_.selectAsset(assetId); status) {
        projectAssetSelectionSyncPending_ = true;
        preserveNodeInspectorOnProjectAssetSelection_ = true;
        assetInspectorActive_ = false;
    }
    authoringFeedback_ = "Resource assigned as one document revision";
    if (auto previewStatus = validateRuntimePreview(); !previewStatus) {
        return previewStatus;
    }
    return refreshAuthoringUi(tree);
}

} // namespace Tina::EditorApp::WorkspaceInternal
