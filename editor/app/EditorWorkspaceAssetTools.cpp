#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>

#include <format>
#include <charconv>

namespace Tina::EditorApp::WorkspaceInternal {

Core::Status EditorWorkspaceState::bindInspectorTool(UiBuildContext& ui, UI::UINodeId parent,
    UI::UINodeId& button, std::string_view text, InspectorToolAction action)
{
    auto result = ui.createButton(parent, text, growingRegion());
    if (!result) return Core::failure(std::move(result.error()));
    button = *result;
    return ui.tree.setButtonAction(button, UI::UIButtonActionCallback{
        [this, action](const UI::UIButtonActionEvent&) noexcept {
            auto& tools = inspectorTools_;
            if (!tools.request) {
                tools.request = InspectorToolRequest{action, tools.assets.owner, tools.catalog, inspectorTarget()};
            }
        }});
}

Core::Status EditorWorkspaceState::buildAssetTools(UiBuildContext& ui, UI::UINodeId parent)
{
    auto& a = inspectorTools_.assets;
    auto& layout = a.layout;
    layout.size.width = UI::UILayoutLength::Percent(100.0F);
    layout.flexItem.shrink = 0.0F;
    layout.flexContainer.direction = UI::UIFlexDirection::Column;
    layout.flexContainer.gap.row = ui.productTheme.spacing.space4;
    layout.visibility = UI::UIVisibility::Collapsed;
    auto panel = ui.createPanel(parent, layout);
    if (!panel) return Core::failure(std::move(panel.error()));
    a.controls = *panel;
    auto info = ui.createLabel(*panel, {}, fillWidth(22.0F), ui.secondaryText);
    if (!info) return Core::failure(std::move(info.error()));
    a.importInfo = *info;
    if (auto s = ui.tree.setTextWrapMode(*info, UI::UITextWrapMode::NoWrap); !s) return s;
    if (auto s = ui.tree.setTextOverflow(*info, UI::UITextOverflow::Ellipsis); !s) return s;
    auto row = fillWidth(ui.productTheme.controls.buttonHeight);
    row.flexItem.shrink = 0.0F;
    row.flexContainer.direction = UI::UIFlexDirection::Row;
    row.flexContainer.gap.column = ui.productTheme.spacing.space4;
    a.importLayout = row;
    auto imports = ui.createPanel(*panel, row);
    if (!imports) return Core::failure(std::move(imports.error()));
    a.importRow = *imports;
    if (auto s = bindInspectorTool(ui, *imports, a.reimport, "Reimport", InspectorToolAction::Reimport); !s) return s;
    if (auto s = bindInspectorTool(ui, *imports, a.changeStorage, "Use stream",
                                  InspectorToolAction::ChangeAudioStorage); !s) return s;
    a.textureLayout = layout;
    auto textures = ui.createPanel(*panel, a.textureLayout);
    if (!textures) return Core::failure(std::move(textures.error()));
    a.texturePanel = *textures;
    auto sampler = ui.createPanel(*textures, row);
    if (!sampler) return Core::failure(std::move(sampler.error()));
    if (auto s = bindInspectorTool(ui, *sampler, a.filter, "Linear", InspectorToolAction::Filter); !s) return s;
    if (auto s = bindInspectorTool(ui, *sampler, a.wrap, "Clamp", InspectorToolAction::Wrap); !s) return s;
    auto storage = ui.createPanel(*textures, row);
    if (!storage) return Core::failure(std::move(storage.error()));
    if (auto s = bindInspectorTool(ui, *storage, a.color, "sRGB", InspectorToolAction::ColorSpace); !s) return s;
    if (auto s = bindInspectorTool(ui, *storage, a.compression, "RGBA8", InspectorToolAction::Compression); !s) return s;
    if (auto s = bindInspectorTool(ui, *storage, a.mips, "Mips on", InspectorToolAction::Mipmaps); !s) return s;
    auto grid = ui.createPanel(*textures, row);
    if (!grid) return Core::failure(std::move(grid.error()));
    auto labelStyle = growingRegion();
    labelStyle.flexItem.grow = 2.0F;
    auto label = ui.createLabel(*grid, "Columns × rows", labelStyle, ui.secondaryText);
    if (!label) return Core::failure(std::move(label.error()));
    for (auto* field : {&a.columns, &a.rowsInput}) {
        auto input = ui.createTextEdit(*grid, "1", growingRegion(), true);
        if (!input) return Core::failure(std::move(input.error()));
        *field = *input;
    }
    auto apply = ui.createPanel(*textures, row);
    if (!apply) return Core::failure(std::move(apply.error()));
    if (auto s = bindInspectorTool(ui, *apply, a.revert, "Revert", InspectorToolAction::RevertTexture); !s) return s;
    if (auto s = bindInspectorTool(ui, *apply, a.apply, "Apply / Slice", InspectorToolAction::ApplyTexture); !s) return s;
    auto refs = ui.createPanel(*panel, row);
    if (!refs) return Core::failure(std::move(refs.error()));
    if (auto s = bindInspectorTool(ui, *refs, a.toggleReferences, "Used by",
                                  InspectorToolAction::ToggleReferences); !s) return s;
    return bindInspectorTool(ui, *refs, a.locate, "Locate selected", InspectorToolAction::Locate);
}

// Opening an image in its own asset tab leaves the last scene in the
// hierarchy. Include exactly that document, never a suspended scene.
InspectorTarget EditorWorkspaceState::inspectorReferenceTarget() const noexcept
{
    auto target = inspectorTarget();
    target.selection = 0U;
    target.entity = 0U;
    if (target.document.kind == Editor::EditorDocumentKind::AssetInspector && hierarchyOwner_) {
        target.document = *hierarchyOwner_;
        target.revision = workspaceMode_ == WorkspaceMode::World2D ? document_.revision() : document3D_.revision();
    }
    return target;
}

Core::Status EditorWorkspaceState::refreshAssetTools(PrimaryWindowUITreeUpdater& tree,
    const Editor::ProjectAssetDescriptor* asset) try
{
    auto& a = inspectorTools_.assets;
    a.layout.visibility = asset ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto s = tree.setLayoutStyle(a.controls, a.layout); !s) return s;
    if (!asset) {
        if (!a.owner) return Core::success();
        a.owner = {};
        a.rows.clear();
        a.reverse = false;
        a.dirty = true;
        if (auto s = tree.clearListViewSelection(inspectorDependencyList_); !s) return s;
        return tree.invalidateListViewItems(inspectorDependencyList_);
    }
    const auto id = asset->assetId;
    const auto* unit = sourceImportUnitForAsset(id);
    const bool audio = unit && unit->kind == Detail::EditorSourceImportUnitKind::Audio;
    const bool stream = audio && unit->audioStorage == AssetFormat::AudioClipStorage::EncodedStream;
    auto storageLayout = growingRegion();
    storageLayout.visibility = audio ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    a.importLayout.visibility = unit ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto s = tree.setLayoutStyle(a.importRow, a.importLayout); !s) return s;
    if (auto s = tree.setLayoutStyle(a.changeStorage, storageLayout); !s) return s;
    if (auto s = tree.setText(a.changeStorage, stream ? "Use memory PCM" : "Use stream Opus"); !s) return s;
    a.textureVisible = unit && unit->kind == Detail::EditorSourceImportUnitKind::Texture &&
                       asset->assetKind == AssetFormat::AssetKind::Texture2D;
    a.textureLayout.visibility = a.textureVisible ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto s = tree.setLayoutStyle(a.texturePanel, a.textureLayout); !s) return s;
    if (a.textureVisible) {
        if (a.owner != id || a.catalog != inspectorTools_.catalog) {
            a.draft = unit->texture;
            if (auto s = tree.setText(a.columns, std::to_string(a.draft.columns)); !s) return s;
            if (auto s = tree.setText(a.rowsInput, std::to_string(a.draft.rows)); !s) return s;
        }
        const auto& settings = a.draft;
        using Wrap = AssetFormat::Texture2DWrapMode;
        if (auto s = tree.setText(a.wrap, settings.wrap == Wrap::Clamp ? "Clamp" :
                                  settings.wrap == Wrap::Repeat ? "Repeat" : "Mirror"); !s) return s;
        if (auto s = tree.setText(a.filter, settings.filter == AssetFormat::Texture2DFilterMode::Point ?
                                  "Point" : "Linear filter"); !s) return s;
        if (auto s = tree.setText(a.color, settings.colorSpace == AssetFormat::Texture2DColorSpace::Srgb ?
                                  "sRGB" : "Linear"); !s) return s;
        using Compression = Asset::TextureImportCompression;
        if (auto s = tree.setText(a.compression, settings.compression == Compression::Automatic ? "Auto" :
                                  settings.compression == Compression::Bc1 ? "BC1" :
                                  settings.compression == Compression::Bc3 ? "BC3" : "RGBA8"); !s) return s;
        if (auto s = tree.setText(a.mips, settings.mipmaps ? "Mips on" : "Mips off"); !s) return s;
    }
    std::string detail = unit ? "Source import" : "No import settings available";
    if (audio) detail += stream ? "  /  Stream Opus" : "  /  Memory PCM";
    if (asset->assetKind == AssetFormat::AssetKind::Texture2D && assetResources_.system) {
        const auto handle = loadedAsset(id, asset->assetKind);
        if (const auto* file = handle ? assetResources_.system->tryGet(handle) : nullptr) {
            if (auto texture = Asset::parseTexture2DFromCooked(*file); texture) {
                detail = std::format("{} × {}   /   {}   /   {}   /   {} mips", texture->width, texture->height,
                    texture->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc1Rgba ? "BC1" :
                    texture->pixelFormat == AssetFormat::Texture2DPixelFormat::Bc3Rgba ? "BC3" :
                    texture->pixelFormat == AssetFormat::Texture2DPixelFormat::Rgba8Unorm ? "RGBA8" : "Compressed",
                    texture->colorSpace == AssetFormat::Texture2DColorSpace::Srgb ? "sRGB" : "Linear",
                    texture->levelCount);
            }
        }
    }
    if (auto s = tree.setText(a.importInfo, detail); !s) return s;

    // Scan the unfiltered snapshot only for a new reverse query or revision.
    const auto target = inspectorReferenceTarget();
    if (!a.dirty && a.catalog == inspectorTools_.catalog && a.owner == id &&
        (!a.reverse || a.scene == target)) return Core::success();
    std::vector<InspectorReference> rows;
    const auto appendAsset = [&](const Editor::ProjectAssetDescriptor* other,
                                 const AssetFormat::AssetDependency& dependency) {
        const auto otherId = other ? other->assetId : dependency.assetId;
        const auto text = otherId.canonicalText();
        std::string label = other ? other->displayName : "Missing";
        label += "  /  ";
        label += Editor::projectAssetKindLabel(other ? other->assetKind : dependency.expectedKind);
        label += "  #";
        label.append(text.data(), 8U);
        if (AssetFormat::hasDependencyFlag(dependency.flags, AssetFormat::DependencyFlags::Deferred)) {
            label += "  (deferred)";
        }
        rows.push_back({other ? otherId : Core::AssetId{}, a.nextKey++, std::move(label)});
    };
    if (a.reverse) {
        const auto appendEntity = [&](u32 stableId) {
            if (const auto* node = hierarchyRow(stableId)) {
                rows.push_back({{}, a.nextKey++, std::format("Scene  /  {}  #{}", node->label, stableId), stableId});
            }
        };
        if (hierarchyOwner_ == target.document && documentTabs_.find(target.document)) {
            if (workspaceMode_ == WorkspaceMode::World2D) {
                std::vector<AssetFormat::World2DEntityDesc> entities;
                auto snapshot = document_.parseCurrentSnapshot(entities);
                if (!snapshot) return Core::failure(std::move(snapshot.error()));
                for (const auto& e : entities) {
                    if ((e.sprite && (e.sprite->spriteId == id || e.sprite->normalTextureId == id ||
                                      e.sprite->shaderId == id)) ||
                        (e.spriteAnimation && e.spriteAnimation->clipId == id) ||
                        (e.resource && e.resource->assetId == id)) appendEntity(e.stableEntityId);
                }
            } else {
                std::vector<AssetFormat::PrefabNodeView> nodes;
                auto snapshot = document3D_.parseCurrentPrefab(nodes);
                if (!snapshot) return Core::failure(std::move(snapshot.error()));
                for (const auto& node : nodes) {
                    if (node.meshId == id || node.materialId == id ||
                        (node.animation && node.animation->clipId == id)) appendEntity(node.stableNodeId);
                }
            }
        }
        for (const auto& candidate : projectAssets_.items()) {
            for (const auto& dep : candidate.dependencies) {
                if (dep.assetId != id) continue;
                appendAsset(&candidate, dep);
                break;
            }
        }
    } else {
        rows.reserve(asset->dependencies.size());
        for (const auto& dep : asset->dependencies) appendAsset(projectAssets_.inspectorSnapshot(dep.assetId), dep);
    }
    if (auto s = tree.setText(a.toggleReferences, a.reverse ? "Dependencies" : "Used by"); !s) return s;
    const auto title = std::format("{}  ({})", a.reverse ? "Used by · scene and assets" : "Dependencies", rows.size());
    if (auto s = tree.setText(inspectorDependencySummary_, title); !s) return s;
    if (auto s = tree.clearListViewSelection(inspectorDependencyList_); !s) return s;
    a.rows.swap(rows);
    a.owner = id;
    a.catalog = inspectorTools_.catalog;
    a.scene = target;
    a.dirty = false;
    if (auto s = tree.setEnabled(a.locate, false); !s) return s;
    if (auto s = tree.invalidateListViewItems(inspectorDependencyList_); !s) return s;
    return a.rows.empty() ? Core::success() : tree.scrollListViewToIndex(
        inspectorDependencyList_, 0U, UI::UIListViewScrollAlignment::Start);
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Inspector reference list allocation failed");
}

Core::Status EditorWorkspaceState::revealProjectAsset(PrimaryWindowUITreeUpdater& tree,
    Core::AssetId id, std::string_view feedback)
{
    if (!projectAssets_.selectAsset(id)) {
        if (auto s = projectAssets_.setFilterAndSearchQuery(Editor::ProjectAssetTypeFilter::All, {}); !s) {
            return s;
        }
        if (auto s = tree.setText(projectAssetSearchInput_, {}); !s) return s;
        if (auto s = projectAssets_.selectAsset(id); !s) return s;
    }
    projectAssetRevealTarget_ = id;
    assetInspectorActive_ = true;
    return refreshProjectAssetCollection(tree, feedback);
}

Core::Status EditorWorkspaceState::revealInspectorNode(PrimaryWindowUITreeUpdater& tree, u32 stableId)
{
    const auto* node = hierarchyRow(stableId);
    if (!node) return Core::success();
    if (!node->visibleIndex) {
        if (!hierarchyFilterUtf8_.empty()) {
            if (auto s = tree.setText(hierarchySearchInput_, {}); !s) return s;
            hierarchyFilterUtf8_.clear();
        }
        for (const auto* current = node; current->stableId != 0U;) {
            auto& parent = hierarchyRows_[current->parentRow];
            parent.collapsed = false;
            current = &parent;
        }
        updateHierarchyVisibility();
        if (!node->visibleIndex) return Core::success();
        if (auto s = tree.invalidateTreeViewItems(hierarchyTree_); !s) return s;
        if (auto s = tree.setText(hierarchyCount_, hierarchyCountText()); !s) return s;
    }
    if (auto s = selectAndRevealHierarchyItem(tree, *node->visibleIndex); !s) return s;
    selectionKey_ = node->key;
    assetInspectorActive_ = false;
    synchronizeViewportSelectionFromHierarchy();
    if (auto s = syncCameraPreviewToSelection(); !s) return s;
    return refreshAuthoringUi(tree);
}

Core::Status EditorWorkspaceState::processAssetTool(PrimaryWindowUITreeUpdater& tree,
    InspectorToolRequest request, std::optional<Core::u64> activatedKey) try
{
    auto& a = inspectorTools_.assets;
    const auto* asset = inspectedProjectAsset();
    if (!assetInspectorActive_ || !asset || request.asset != asset->assetId || request.asset != a.owner ||
        request.catalog != inspectorTools_.catalog || a.catalog != request.catalog ||
        projectBrowserUiRefreshPending_ || pendingProjectSwitch_ || !authoringEnabled()) return Core::success();
    if (request.action == InspectorToolAction::ToggleReferences) {
        a.reverse = !a.reverse;
        a.dirty = true;
        return refreshAssetTools(tree, asset);
    }
    if (request.action == InspectorToolAction::Locate) {
        auto selection = tree.listViewSelection(inspectorDependencyList_);
        if (!selection) return Core::failure(std::move(selection.error()));
        if (!selection->hasValue() || selection->logicalIndex >= a.rows.size()) return Core::success();
        const auto& row = a.rows[static_cast<Core::usize>(selection->logicalIndex)];
        if (row.key != selection->key || (activatedKey && *activatedKey != row.key)) return Core::success();
        if (row.entity != 0U) {
            if (a.scene != inspectorReferenceTarget() || hierarchyRefreshPending_) return Core::success();
            const auto entity = row.entity; // Switching tabs republishes and clears the list.
            const auto tab = documentTabs_.find(a.scene.document);
            if (!tab || hierarchyOwner_ != a.scene.document) return Core::success();
            if (*tab != documentTabs_.activeIndex()) {
                if (auto s = activateDocumentTab(tree, static_cast<u32>(*tab)); !s) return s;
            }
            return revealInspectorNode(tree, entity);
        }
        if (!row.asset || !projectAssets_.inspectorSnapshot(row.asset)) return Core::success();
        return revealProjectAsset(tree, row.asset, "Reference located in Project Assets");
    }
    if (projectCatalogOperationPending() || previewAssetBindingsRefreshPending_) return Core::success();
    if (request.action == InspectorToolAction::Reimport || request.action == InspectorToolAction::ChangeAudioStorage)
        return reimportProjectAsset(request.asset, request.action == InspectorToolAction::ChangeAudioStorage);
    const auto* unit = sourceImportUnitForAsset(request.asset);
    if (!a.textureVisible || !unit || unit->kind != Detail::EditorSourceImportUnitKind::Texture) return Core::success();
    auto& draft = a.draft;
    using Filter = AssetFormat::Texture2DFilterMode;
    using Color = AssetFormat::Texture2DColorSpace;
    using Wrap = AssetFormat::Texture2DWrapMode;
    switch (request.action) {
    case InspectorToolAction::Filter:
        draft.filter = draft.filter == Filter::Linear ? Filter::Point : Filter::Linear;
        break;
    case InspectorToolAction::ColorSpace:
        draft.colorSpace = draft.colorSpace == Color::Srgb ? Color::Linear : Color::Srgb;
        break;
    case InspectorToolAction::Wrap:
        draft.wrap = draft.wrap == Wrap::Clamp ? Wrap::Repeat : draft.wrap == Wrap::Repeat ? Wrap::Mirror : Wrap::Clamp;
        break;
    case InspectorToolAction::Mipmaps: draft.mipmaps = !draft.mipmaps; break;
    case InspectorToolAction::Compression: {
        using Compression = Asset::TextureImportCompression;
        draft.compression = draft.compression == Compression::Automatic ? Compression::Rgba8 :
                            draft.compression == Compression::Rgba8 ? Compression::Bc1 :
                            draft.compression == Compression::Bc1 ? Compression::Bc3 : Compression::Automatic;
        break;
    }
    case InspectorToolAction::RevertTexture:
        draft = unit->texture;
        if (auto s = tree.setText(a.columns, std::to_string(draft.columns)); !s) return s;
        if (auto s = tree.setText(a.rowsInput, std::to_string(draft.rows)); !s) return s;
        break;
    case InspectorToolAction::ApplyTexture: {
        auto columns = tree.text(a.columns);
        auto rows = tree.text(a.rowsInput);
        if (!columns) return Core::failure(std::move(columns.error()));
        if (!rows) return Core::failure(std::move(rows.error()));
        auto settings = draft;
        const auto parse = [](std::string_view value, Core::u16& count) {
            if (value.empty()) return false;
            const auto result = std::from_chars(value.data(), value.data() + value.size(), count);
            return result.ec == std::errc{} && result.ptr == value.data() + value.size() && count != 0;
        };
        if (!parse(*columns, settings.columns) || !parse(*rows, settings.rows) ||
            static_cast<u32>(settings.columns) * settings.rows > Asset::TextureImportSettings::MaxCells) {
            authoringFeedback_ = "Enter positive columns and rows for at most 1024 sprites";
            return Core::success();
        }
        if (settings.sheet()) settings.mipmaps = false;
        if (settings == unit->texture) {
            draft = settings;
            authoringFeedback_ = settings.sheet() ? "Sheet settings unchanged. Grid cells use no mipmaps" : "Import settings unchanged";
            return refreshAssetTools(tree, asset);
        }
        if (const auto handle = loadedAsset(request.asset, asset->assetKind); handle && assetResources_.system) {
            if (const auto* file = assetResources_.system->tryGet(handle)) {
                auto texture = Asset::parseTexture2DFromCooked(*file);
                if (texture && (texture->width % settings.columns || texture->height % settings.rows)) {
                    authoringFeedback_ = "Choose a grid that divides the image width and height exactly";
                    return Core::success();
                }
            }
        }
        auto units = sourceImportUnits_;
        units[static_cast<Core::usize>(unit - sourceImportUnits_.data())].texture = settings;
        return startSourceImport(units, {});
    }
    default: return Core::success();
    }
    return refreshAssetTools(tree, asset);
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Inspector resource action allocation failed");
}

Core::Status EditorWorkspaceState::reimportProjectAsset(Core::AssetId asset, bool changeStorage) try
{
    if (!activeProjectWorkspace_ || projectCatalogOperationPending()) {
        authoringFeedback_ = "Reimport unavailable while source import is busy";
        return Core::success();
    }
    const auto* unit = sourceImportUnitForAsset(asset);
    if (!unit) {
        authoringFeedback_ = "Reimport unavailable: the Catalog asset has no source-import mapping";
        return Core::success();
    }
    auto storage = unit->audioStorage;
    if (changeStorage) {
        if (unit->kind != Detail::EditorSourceImportUnitKind::Audio) return Core::success();
        storage = storage == AssetFormat::AudioClipStorage::EncodedStream
            ? AssetFormat::AudioClipStorage::MemoryPcm : AssetFormat::AudioClipStorage::EncodedStream;
    }
    // Use the staged merge. The live unit retains its old settings on failure.
    auto status = startSourceImport(sourceImportUnits_, {.pathsUtf8 = {unit->sourcePathUtf8}, .audioStorage = {storage}});
    if (status && sourceImportState() == Detail::EditorSourceImportServiceState::Running) {
        authoringFeedback_ = "Reimporting the selected Project Asset";
    }
    return status;
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Editor could not stage the selected Project Asset for reimport");
}

} // namespace Tina::EditorApp::WorkspaceInternal
