#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

#include <charconv>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

using Kind = AssetFormat::AssetKind;
namespace EditorErrorCode = Editor::EditorErrorCode;

// Grid identity is independent of the authored collision mask. Do not build a
// second payload just to find out whether this slice already exists.
struct TileGrid final {
    Core::AssetId id, texture;
    Core::u16 cellWidth, cellHeight;
    u32 columns, rows;

    AssetFormat::TilesetTileDesc tile(u32 index) const noexcept
    {
        const auto x = index % columns;
        const auto y = index / columns;
        const auto u = [this](u32 column) { return static_cast<float>(column) / static_cast<float>(columns); };
        const auto v = [this](u32 row) { return static_cast<float>(row) / static_cast<float>(rows); };
        return {.localId = static_cast<Core::u16>(index + 1U),
                .u0 = u(x), .v0 = v(y), .u1 = u(x + 1U), .v1 = v(y + 1U)};
    }

    bool matches(const AssetFormat::TilesetPayloadView& payload) const noexcept
    {
        if (payload.flags || payload.tilePixelWidth != cellWidth || payload.tilePixelHeight != cellHeight ||
            payload.tileCount != columns * rows) return false;
        for (u32 i = 0; i < payload.tileCount; ++i) {
            const auto item = payload.tile(i);
            const auto expected = tile(i);
            if (!item || item->localId != expected.localId ||
                (item->materialFlags & ~AssetFormat::TilesetWire::MaterialSolid) != 0 ||
                item->u0 != expected.u0 || item->v0 != expected.v0 ||
                item->u1 != expected.u1 || item->v1 != expected.v1) return false;
        }
        return true;
    }

    Core::Result<Asset::CatalogCookAssetSpec> cook(
        const std::bitset<AssetFormat::TilesetWire::MaxTiles>& solids = {}) const
    {
        std::vector<AssetFormat::TilesetTileDesc> tiles;
        tiles.reserve(columns * rows);
        for (u32 i = 0; i < columns * rows; ++i) {
            tiles.push_back(tile(i));
            if (solids[i]) tiles.back().materialFlags = AssetFormat::TilesetWire::MaterialSolid;
        }
        auto payload = AssetFormat::writeTilesetPayloadBytes({
            .tilePixelWidth = cellWidth, .tilePixelHeight = cellHeight, .tiles = tiles, .textureId = texture});
        if (!payload) return Core::failure(std::move(payload.error()));
        return Asset::CatalogCookAssetSpec{
            .assetKind = Kind::Tileset, .assetId = id, .assetTypeVersion = AssetFormat::TilesetWire::SchemaVersion,
            .payload = std::move(*payload),
            .dependencies = {{.assetId = texture, .expectedKind = Kind::Texture2D,
                              .flags = AssetFormat::DependencyFlags::Required}},
        };
    }
};

Core::Result<TileGrid> gridTileset(Core::AssetId texture, u32 width, u32 height,
                                  Core::u16 cellWidth, Core::u16 cellHeight)
{
    if (!width || !height || !cellWidth || !cellHeight || width % cellWidth || height % cellHeight) {
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation,
            std::format("Choose a tile size that divides the {} × {} image exactly", width, height));
    }
    const auto columns = width / cellWidth;
    const auto rows = height / cellHeight;
    if (columns > AssetFormat::TilesetWire::MaxTiles / rows) {
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation,
            std::format("Choose larger tiles. A Tileset holds up to {} tiles", AssetFormat::TilesetWire::MaxTiles));
    }
    const auto idText = texture.canonicalText();
    const auto key = std::format("tina.editor.tileset.grid.v1/{}/{}/{}/{}/{}",
        std::string_view{idText.data(), idText.size()}, width, height, cellWidth, cellHeight);
    auto hash = Core::digestContentHashV1(std::as_bytes(std::span{key}));
    if (!hash) return Core::failure(std::move(hash.error()));
    const auto id = Core::AssetId::fromBytes(hash->bytes());
    if (!id) return Core::failure(Core::CoreErrorCode::Internal, "Grid Tileset has an invalid identity");

    return TileGrid{*id, texture, cellWidth, cellHeight, columns, rows};
}

Core::Result<TileGrid> editableGrid(const Asset::CookedAssetFile& file, const UI::UIImageSource& atlas)
{
    const auto dep = file.dependency(0);
    if (!atlas.texture || file.header().dependencyCount != 1U || !dep || dep->assetId != atlas.texture ||
        dep->expectedKind != Kind::Texture2D || dep->flags != AssetFormat::DependencyFlags::Required)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Check the Tileset texture");
    auto payload = Asset::parseTilesetFromCooked(file);
    if (!payload) return Core::failure(std::move(payload.error()));
    auto grid = gridTileset(atlas.texture, atlas.texturePixelExtent.width, atlas.texturePixelExtent.height,
                            payload->tilePixelWidth, payload->tilePixelHeight);
    if (!grid) return Core::failure(std::move(grid.error()));
    if (grid->id != file.header().assetId || !grid->matches(*payload))
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Only Slice & Bind grids can be edited");
    return grid;
}

} // namespace

std::string tilesetDisplayName(const Asset::CatalogSnapshot& catalog, Core::AssetId tileset,
                               std::string_view atlasName)
{
    // Resolve once per browser snapshot. Scrolling, filtering and selection
    // can then use the same string without decoding the Tileset again.
    auto file = Asset::loadCookedAssetFromCatalog(catalog, tileset,
        {.memoryResource = std::pmr::new_delete_resource()});
    if (!file) return "Tileset";
    auto grid = Asset::parseTilesetFromCooked(*file);
    if (!grid) return "Tileset";
    const auto id = tileset.canonicalText();
    if (atlasName.empty()) atlasName = std::string_view{id.data(), id.size()}.substr(0, 8);
    return std::format("{}x{} · {}", grid->tilePixelWidth, grid->tilePixelHeight, atlasName);
}

bool EditorWorkspaceState::tilePaletteReady() const noexcept
{
    return !tilesetUnassigned() && tilePaletteTileCount_ && previewTileMap_ &&
           previewTileMap_->tilesetAssetId() == tileMapDocument_.tilesetId() &&
           observedTilePaletteTilesetAsset_ == previewTilesetAsset_ && previewTilesetAsset_;
}

std::string_view EditorWorkspaceState::tilesetRemovalBlocker(Core::AssetId id) const noexcept
{
    if (!activeProjectWorkspace_ || !assetResources_.system || !assetResources_.system->catalog() ||
        projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_ ||
        previewAssetBindingsRefreshPending_) return "Wait for the project update to finish";
    if (!authoringEnabled() || tileStroke_.captured || tileStroke_.commitRequested)
        return "Finish editing the map before removing a Tileset";

    for (Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (!tab) return "Could not verify the open documents";
        if (tab->key.assetId == id) return "Close the Tileset tab first";
        if (tab->key.kind != Editor::EditorDocumentKind::TileMap2D) continue;
        const auto* session = findDocumentSession(tab->key);
        const auto* suspended = findSuspendedAuthoringDocument(tab->key);
        const auto* map = tab->key == tileMapDocumentOwnerKey_ ? &tileMapDocument_
            : suspended ? std::get_if<Editor::TileMapAuthoringDocument>(&suspended->document) : nullptr;
        if (!map || !session) return "Could not verify an open TileMap";
        if (map->tilesetId() == id) return "A map still uses this Tileset. Change its binding first";
        if (session->savedBaseline.tileMapTilesetId == id)
            return "A saved map uses this Tileset. Save its new binding first";
        if (map->referencesTileset(id))
            return "TileMap undo or redo uses this Tileset. Save and reopen the project first";
    }
    // Hidden rows have dependencies too. Do not rely on the filtered view.
    for (const auto& item : projectAssets_.items()) {
        for (const auto& dependency : item.dependencies) {
            if (dependency.assetId == id) return "Another project asset uses this Tileset";
        }
    }
    return {};
}

Core::Status EditorWorkspaceState::checkLocalTileset(Core::AssetId id) const
{
    // A project may have a prebuilt Catalog without retained import rows.
    // Only an addition to the editing snapshot belongs to Slice & Bind.
    std::pmr::unsynchronized_pool_resource memory;
    auto source = openEditorProjectCatalogManifest(assetResources_.sourceImportCatalogRootUtf8, memory);
    if (!source) return Core::failure(std::move(source.error()));
    if (source->find(id))
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "This Tileset belongs to the source Catalog");
    return Core::success();
}

Core::Status EditorWorkspaceState::removeSlicedTileset(Core::AssetId id, u64 catalog)
{
    if (catalog != inspectorTools_.catalog || !projectAssetCommandTarget(id).localTileset)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "The asset changed. Select it again");
    if (const auto reason = tilesetRemovalBlocker(id); !reason.empty())
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, reason);
    if (auto status = checkLocalTileset(id); !status) return status;
    if (auto status = checkTilesetBackups(id); !status) return status;
    return stageAuthoringChange(id, {.targetPlatform = editorTargetPlatform()});
}

auto EditorWorkspaceState::tilesetBindingAvailability() const noexcept -> CommandAvailability
{
    if (!tileMapEditingContext() || !authoringEnabled() || objectLayerActive())
        return {.reason = "Select a tile layer"};
    if (tileMapDocument_.nonEmptyCellCount()) return {.reason = "Map already painted"};
    if (tileStroke_.captured) return {.reason = "Finish the stroke"};
    if (projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_ ||
        previewAssetBindingsRefreshPending_) return {.reason = "Updating assets"};
    const auto id = selectedProjectAssetTarget();
    const auto* asset = id ? projectAssets_.selectedItem() : nullptr;
    if (!asset || (asset->assetKind != Kind::Texture2D && asset->assetKind != Kind::Tileset))
        return {.reason = "Select a texture or Tileset"};
    if (id == tileMapDocument_.tilesetId() && !tilesetUnassigned()) return {.reason = "Already bound"};
    return {.enabled = true};
}

Core::Status EditorWorkspaceState::refreshTilesetUi(PrimaryWindowUITreeUpdater& tree)
{
    const auto available = tilesetBindingAvailability();
    const auto selected = selectedProjectAssetTarget();
    const auto* asset = selected ? projectAssets_.selectedItem() : nullptr;
    const bool visible = tileMapEditingContext() && !objectLayerActive();
    const bool texture = asset && asset->assetKind == Kind::Texture2D && !tileMapDocument_.nonEmptyCellCount();
    const auto show = [&](InspectorLayoutNodeUi& row, bool showRow) {
        row.layout.visibility = showRow ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
        return tree.setLayoutStyle(row.root, row.layout);
    };
    if (auto status = show(tilesetSourceRow_, visible); !status) return status;
    if (auto status = show(tilesetSizeRow_, visible && texture); !status) return status;
    if (visible) {
        const auto label = available.enabled ? std::string_view{asset->displayName} : available.reason;
        if (auto status = tree.setText(tilesetSourceLabel_, label); !status) return status;
        if (auto status = tree.setText(bindTilesetButton_, texture ? "Slice & Bind" : "Bind Tileset"); !status) return status;
    }
    if (auto status = tree.setEnabled(bindTilesetButton_, available.enabled); !status) return status;
    const auto solids = tileSolidsAvailability();
    if (auto status = tree.setEnabled(editTileSolidsButton_, solids.enabled); !status) return status;
    tileSolidsUnavailableReason_ = solids.reason;
    observedTilesetSource_ = selected;
    tilesetUnavailableReason_ = available.reason;
    return Core::success();
}

Core::Status EditorWorkspaceState::bindTileset(PrimaryWindowUITreeUpdater& tree, Core::AssetId source) try
{
    const auto available = tilesetBindingAvailability();
    if (!available.enabled || source != selectedProjectAssetTarget()) {
        authoringFeedback_ = available.enabled ? "Selection changed. Choose the Tileset again" : available.reason;
        return Core::success();
    }
    auto& system = *assetResources_.system;
    const auto& catalog = *system.catalog();
    Core::AssetId target = source;
    std::optional<TileGrid> generated;
    if (projectAssets_.selectedItem()->assetKind == Kind::Texture2D) {
        const auto size = [&](UI::UINodeId input) -> Core::Result<Core::u16> {
            auto text = tree.text(input);
            if (!text) return Core::failure(std::move(text.error()));
            if (text->empty()) return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Enter a tile size in pixels");
            Core::u16 value = 0;
            const auto end = text->data() + text->size();
            const auto parsed = std::from_chars(text->data(), end, value);
            if (!value || parsed.ec != std::errc{} || parsed.ptr != end)
                return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Enter a positive whole tile size in pixels");
            return value;
        };
        auto width = size(tilesetWidth_);
        if (!width) return Core::failure(std::move(width.error()));
        auto height = size(tilesetHeight_);
        if (!height) return Core::failure(std::move(height.error()));
        auto handle = system.loadOne(source);
        if (!handle) return Core::failure(std::move(handle.error()));
        const auto* file = system.tryGet(*handle);
        if (!file) return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Texture is unavailable");
        auto texture = Asset::parseTexture2DFromCooked(*file);
        if (!texture) return Core::failure(std::move(texture.error()));
        auto spec = gridTileset(source, texture->width, texture->height, *width, *height);
        if (!spec) return Core::failure(std::move(spec.error()));
        target = spec->id;
        generated.emplace(std::move(*spec));
    }
    if (target == tileMapDocument_.tileMapId() || (tileMapFromBlank_ && target == UnassignedTilesetId))
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Tileset identity conflicts with this map");
    const bool publish = generated && !catalog.find(target);
    if (!publish) {
        auto loaded = system.loadOne(target);
        if (!loaded) return Core::failure(std::move(loaded.error()));
        const auto* file = system.tryGet(*loaded);
        if (!file) return Core::failure(Asset::AssetErrorCode::AssetNotReady, "Tileset is unavailable");
        auto payload = Asset::parseTilesetFromCooked(*file);
        if (!payload) return Core::failure(std::move(payload.error()));
        if (generated) {
            const auto dep = file->dependency(0);
            if (file->header().dependencyCount != 1U || !dep || dep->assetId != source ||
                dep->expectedKind != Kind::Texture2D || dep->flags != AssetFormat::DependencyFlags::Required ||
                !generated->matches(*payload))
                return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "A different asset owns this grid identity");
        }
        if (target == tileMapDocument_.tilesetId()) {
            authoringFeedback_ = "This grid is already bound";
            return Core::success();
        }
        // Cooked payloads can still contain duplicate ids or tile zero. Reject
        // them before changing history, just as the runtime map would.
        auto root = AssetFormat::parseTileMapPayload(tileMapDocument_.rootPayloadBytes());
        if (!root) return Core::failure(std::move(root.error()));
        auto map = Asset::TileMapInstance::Create(*root, *payload, tileMapDocument_.tileMapId(), target,
            {.residentChunkCapacity = 1U, .memoryResource = &assetResources_.memory});
        if (!map) return Core::failure(std::move(map.error()));
        if (auto status = ensurePreviewAsset(target, Kind::Tileset); !status) return status;
    }
    auto next = tileMapDocument_.snapshot();
    if (!next) return Core::failure(std::move(next.error()));
    next->tilesetId = target;
    // A blank map has no chunks. Its root is byte-identical across the edit.
    if (tileMapDocument_.rootPayloadBytes().size() > tileMapDocument_.config().historyByteCapacity / 2U)
        return Core::failure(EditorErrorCode::HistoryCapacityExceeded, "Cannot retain an undoable Tileset change");
    if (publish) {
        auto asset = generated->cook();
        if (!asset) return Core::failure(std::move(asset.error()));
        if (auto status = publishAuthoringAsset(std::move(*asset)); !status) return status;
    }
    if (auto status = tileMapDocument_.replace(*next); !status) return status;
    tileRegion_ = {};
    pendingTilePickFeedback_ = {};
    lastPaintedTile_.reset();
    authoringFeedback_ = publish ? "Tileset created and bound" : "Tileset bound";
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Tileset allocation failed");
}

auto EditorWorkspaceState::tileSolidsAvailability() const noexcept -> CommandAvailability
{
    if (!tileMapEditingContext() || !authoringEnabled() || objectLayerActive())
        return {.reason = "Select a tile layer"};
    if (tileStroke_.captured || tileStroke_.commitRequested || tileRegion_.placing)
        return {.reason = "Finish the map gesture"};
    if (projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_ ||
        previewAssetBindingsRefreshPending_ || tilePaletteAtlasCatalog_ != inspectorTools_.catalog)
        return {.reason = "Updating assets"};
    if (!activeProjectWorkspace_ || !tilePaletteReady() || !tilePaletteLocalGrid_ || !tilePaletteAtlas_.texture)
        return {.reason = "Requires a Slice & Bind Tileset"};
    return {.enabled = true};
}

bool EditorWorkspaceState::tileSolidsCurrent() const noexcept
{
    return tileSolids_ && tileSolids_->catalog == inspectorTools_.catalog &&
        tileSolids_->tileset == tileMapDocument_.tilesetId() &&
        tileSolids_->hash == observedTilePaletteTilesetHash_ &&
        tileSolids_->selected < tilePaletteTileCount_ && tileSolidsAvailability().enabled;
}

Core::Status EditorWorkspaceState::showTileSolids(PrimaryWindowUITreeUpdater& tree)
{
    if (workspaceShortcutsBlocked()) return Core::success();
    const auto available = tileSolidsAvailability();
    if (!available.enabled) {
        authoringFeedback_ = available.reason;
        return Core::success();
    }
    const auto id = tileMapDocument_.tilesetId();
    if (auto status = checkLocalTileset(id); !status) return status;
    const auto* file = assetResources_.system->tryGet(previewTilesetAsset_);
    if (!file || file->header().assetId != id || file->header().contentHash != observedTilePaletteTilesetHash_)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "Wait for the Tileset preview");
    if (auto grid = editableGrid(*file, tilePaletteAtlas_); !grid) return Core::failure(std::move(grid.error()));

    // The modal reads the same immutable palette and atlas as the brush.
    // Only the changed bits and their captions need their own storage.
    auto data = tilePaletteDataSource();
    data.resolveItem = [](const void* state, u64 i, UI::UIVirtualGridViewItemDescriptor& out) noexcept {
        const auto* self = static_cast<const EditorWorkspaceState*>(state);
        if (!self || !self->tileSolids_ || !resolveTilePaletteItem(state, i, out)) return false;
        const auto& draft = *self->tileSolids_;
        if (draft.changes[i]) {
            const auto label = draft.alternateLabels.find(static_cast<u32>(i));
            if (label == draft.alternateLabels.end()) return false;
            out.label = label->second;
            out.presentation.secondaryLabel = (self->tilePaletteTiles_[i].materialFlags &
                AssetFormat::TilesetWire::MaterialSolid) ? "Tile" : "Solid";
        }
        return true;
    };
    auto& draft = tileSolids_.emplace();
    draft.tileset = id;
    draft.hash = file->header().contentHash;
    draft.catalog = inspectorTools_.catalog;
    draft.selected = tilePaletteIndex(selectedTileId_).value_or(0U);
    auto status = refreshTileSolids(tree);
    if (status) status = tree.setVirtualGridViewDataSource(tileSolidsGrid_, data);
    if (status) {
        status = tree.openDialog(tileSolidsDialog_.modal);
        if (!status) {
            if (auto cleared = tree.clearVirtualGridViewDataSource(tileSolidsGrid_); !cleared) return cleared;
        }
    }
    if (!status) tileSolids_.reset();
    return status;
}

Core::Status EditorWorkspaceState::refreshTileSolids(PrimaryWindowUITreeUpdater& tree)
{
    const auto& draft = *tileSolids_;
    const auto& tile = tilePaletteTiles_[draft.selected];
    const bool solid = ((tile.materialFlags & AssetFormat::TilesetWire::MaterialSolid) != 0U) !=
        draft.changes[draft.selected];
    if (auto status = tree.setText(tileSolidsDialog_.actions[0], solid ? "Clear solid" : "Mark solid");
        !status) return status;
    if (auto status = tree.setEnabled(tileSolidsDialog_.actions[2], draft.changes.any()); !status) return status;
    const auto* asset = projectAssets_.inspectorSnapshot(draft.tileset);
    return tree.setText(tileSolidsStatus_, std::format("#{} · {}   |   {} changed   |   {}",
        tile.localId, solid ? "Solid" : "Open", draft.changes.count(), asset ? asset->displayName : "Tileset"));
}

Core::Status EditorWorkspaceState::updateTileSolids(PrimaryWindowUITreeUpdater& tree)
{
    if (!tileSolidsCurrent()) {
        if (auto status = closeTileSolids(tree, false); !status) return status;
        authoringFeedback_ = "Project changed. Reopen Edit solids to review the Tileset";
        return Core::success();
    }
    auto& draft = *tileSolids_;
    auto activation = tree.takeVirtualGridViewActivation(tileSolidsGrid_);
    if (!activation) return Core::failure(std::move(activation.error()));
    auto selection = tree.virtualGridViewSelection(tileSolidsGrid_);
    if (!selection) return Core::failure(std::move(selection.error()));
    if (draft.focusPending) {
        auto metrics = tree.virtualGridViewMetrics(tileSolidsGrid_);
        if (!metrics) return Core::failure(std::move(metrics.error()));
        if (!metrics->logicalColumnCount || metrics->logicalItemCount != tilePaletteTileCount_) return Core::success();
        if (!selection->hasValue()) {
            if (auto status = tree.setVirtualGridViewSelectedIndex(tileSolidsGrid_, draft.selected); !status) return status;
            if (auto status = tree.scrollVirtualGridViewToIndex(tileSolidsGrid_, draft.selected); !status) return status;
        }
        if (auto status = tree.requestFocus(tileSolidsGrid_); !status) return status;
        draft.focusPending = false;
    }
    if (!selection->hasValue() || selection->logicalIndex >= tilePaletteTileCount_ ||
        selection->key != tilePaletteTiles_[selection->logicalIndex].localId + 1U) return Core::success();
    const auto index = static_cast<u32>(selection->logicalIndex);
    const bool changed = draft.selected != index;
    draft.selected = index;
    if (activation->key == selection->key && activation->logicalIndex == index && !pendingEditorCommand_)
        return toggleTileSolid(tree);
    return changed ? refreshTileSolids(tree) : Core::success();
}

Core::Status EditorWorkspaceState::toggleTileSolid(PrimaryWindowUITreeUpdater& tree)
{
    if (!tileSolidsCurrent()) return Core::success();
    auto& draft = *tileSolids_;
    const auto index = draft.selected;
    const auto& tile = tilePaletteTiles_[index];
    const bool originallySolid = (tile.materialFlags & AssetFormat::TilesetWire::MaterialSolid) != 0U;
    if (!draft.alternateLabels.contains(index))
        draft.alternateLabels.emplace(index, std::format("{} {}", originallySolid ? "Tile" : "Solid", tile.localId));
    draft.changes.flip(index);
    if (auto status = tree.invalidateVirtualGridViewItems(tileSolidsGrid_); !status) return status;
    return refreshTileSolids(tree);
}

Core::Status EditorWorkspaceState::publishTileSolids()
{
    if (!tileSolidsCurrent() || !projectAssetCommandTarget(tileSolids_->tileset).localTileset)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "The Tileset changed. Open it again");
    const auto& draft = *tileSolids_;
    if (auto status = checkLocalTileset(draft.tileset); !status) return status;
    const auto* file = assetResources_.system->tryGet(previewTilesetAsset_);
    if (!file || file->header().assetId != draft.tileset || file->header().contentHash != draft.hash)
        return Core::failure(EditorErrorCode::InvalidAuthoringOperation, "The Tileset preview changed");
    auto grid = editableGrid(*file, tilePaletteAtlas_);
    if (!grid) return Core::failure(std::move(grid.error()));
    auto solids = draft.changes;
    for (u32 i = 0; i < tilePaletteTileCount_; ++i) {
        if (tilePaletteTiles_[i].materialFlags & AssetFormat::TilesetWire::MaterialSolid) solids.flip(i);
    }
    auto asset = grid->cook(solids);
    if (!asset) return Core::failure(std::move(asset.error()));
    if (auto status = publishAuthoringAsset(std::move(*asset)); !status) return status;
    // Map bytes and undo records have not changed. The last baked grid can
    // still be stale, including when its owner is a different map tab.
    if (publishedNavigationTileset_ == draft.tileset) navigationDocument_.markCatalogDirty();
    ++counters_.authoringEdits;
    authoringFeedback_ = std::format("Tileset saved · {} changed. Bake navigation again for maps using it",
                                     draft.changes.count());
    return Core::success();
}

Core::Status EditorWorkspaceState::closeTileSolids(PrimaryWindowUITreeUpdater& tree, bool apply)
{
    if (!tileSolids_) return Core::success();
    if (apply && tileSolids_->changes.any()) {
        if (auto status = publishTileSolids(); !status) {
            if (isFatalSourceImportError(status.error())) return status;
            if (auto feedback = reportAuthoringFailure("Tileset unchanged. ", status.error()); !feedback) return feedback;
            // Keep the draft available for a retry after a transient lock or I/O failure.
            if (tileSolidsCurrent()) return tree.setText(tileSolidsStatus_, authoringFeedback_);
        }
    } else {
        authoringFeedback_ = "Solid tile edits cancelled";
    }
    if (auto status = tree.dismissDialog(tileSolidsDialog_.modal); !status) return status;
    if (auto status = tree.clearVirtualGridViewDataSource(tileSolidsGrid_); !status) return status;
    tileSolids_.reset();
    return Core::success();
}

} // namespace Tina::EditorApp::WorkspaceInternal
