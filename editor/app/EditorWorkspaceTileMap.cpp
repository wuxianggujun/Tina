#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::activeTileLayer() const noexcept -> const TileLayerRow* {
    const auto row = std::ranges::find(tileLayerRows_, tileLayers_.active, &TileLayerRow::id);
    return row == tileLayerRows_.end() ? nullptr : &*row;
}

bool EditorWorkspaceState::canReadActiveTiles() const noexcept {
    const auto* row = activeTileLayer();
    return row && row->visible && row->kind == AssetFormat::TileMapLayerKind::Tile;
}

bool EditorWorkspaceState::canWriteActiveTiles() const noexcept {
    const auto* row = activeTileLayer();
    return row && row->visible && !row->locked && row->kind == AssetFormat::TileMapLayerKind::Tile;
}

void EditorWorkspaceState::selectTileLayer(AssetFormat::TileMapLayerId id) noexcept {
    tileLayers_.active = id;
    tileLayers_.selectedObject = 0;
    tileLayerRowsRevision_ = 0;
    tileObjectPlacement_.reset();
    tileStroke_ = {};
    tileRegion_.cancelSelection();
    hoveredTileCell_.reset();
    lastPaintedTile_.reset();
    pendingTilePickFeedback_ = {};
    tileLayerRevealPending_ = true;
    viewportViewModeRefreshPending_ = true;
}

auto EditorWorkspaceState::refreshTileLayerUi(Tina::PrimaryWindowUITreeUpdater& tree) -> Core::Status
try {
    if (!tileMapEditingContext()) return Core::success();
    const auto list = tileLayerList_.root;
    if (tileLayerRowsRevision_ != tileMapDocument_.revision()) {
        // Compare only the root metadata. A stroke changes the revision, but
        // shouldn't allocate row strings, reset scroll or decode any chunks.
        auto root = AssetFormat::parseTileMapPayload(tileMapDocument_.rootPayloadBytes());
        if (!root) return Core::failure(std::move(root.error()));
        // The tab owner can change before its runtime preview is rebuilt.
        tileMapWidthCells_ = root->widthCells;
        tileMapHeightCells_ = root->heightCells;
        tileMapChunkSizeCells_ = root->chunkSizeCells;
        tileMapCellSize_ = root->cellSizeMeters;
        bool rebuild = tileLayerRows_.size() != root->layerCount;
        for (Core::u16 i = 0; !rebuild && i < root->layerCount; ++i) {
            const auto layer = root->layerAt(i);
            const auto& row = tileLayerRows_[i];
            rebuild = !layer || row.id != layer->stableLayerId || row.kind != layer->kind ||
                      row.visible != layer->visible || row.name != layer->name ||
                      row.locked != std::ranges::contains(tileLayers_.locked, row.id);
        }
        if (rebuild) {
            // Rebinding resets scroll. Keep the viewport anchored when a row
            // changes in place, then reveal the selection only if necessary.
            u64 firstVisible = 0;
            if (!tileLayerRevealPending_ && tileLayerRows_.size() == root->layerCount) {
                auto metrics = tree.listViewMetrics(list);
                if (!metrics) return Core::failure(std::move(metrics.error()));
                if (metrics->logicalItemCount == root->layerCount) firstVisible = metrics->firstVisibleIndex;
            }
            // ListView borrows labels. End the old borrow before replacing rows.
            if (!tileLayerRows_.empty()) {
                if (auto status = tree.clearListViewDataSource(list); !status) return status;
            }
            tileLayerRows_.clear();
            tileLayerRows_.reserve(root->layerCount);
            for (Core::u16 i = 0; i < root->layerCount; ++i) {
                const auto layer = root->layerAt(i);
                if (!layer) return Core::failure(Core::CoreErrorCode::Internal, "Missing TileMap layer");
                const bool locked = std::ranges::contains(tileLayers_.locked, layer->stableLayerId);
                const bool tile = layer->kind == AssetFormat::TileMapLayerKind::Tile;
                tileLayerRows_.push_back({
                    .id = layer->stableLayerId, .kind = layer->kind,
                    .visible = layer->visible, .locked = locked, .name = std::string(layer->name),
                    .label = std::format("{}{}{} #{}  {}", locked ? "Locked  " : "",
                        layer->visible ? "" : "Hidden  ", tile ? "Tile" : "Object",
                        layer->stableLayerId, layer->name),
                });
            }
            // Undoing Add can retire an id. A different layer added on a new
            // history branch may reuse that id and must start unlocked.
            std::erase_if(tileLayers_.locked, [this](auto id) {
                return std::ranges::find(tileLayerRows_, id, &TileLayerRow::id) == tileLayerRows_.end();
            });
            if (auto status = tree.setListViewDataSource(list, {
                    .state = &tileLayerRows_,
                    .itemCount = [](const void* state) noexcept -> u64 {
                        return static_cast<const std::vector<TileLayerRow>*>(state)->size();
                    },
                    .resolveItem = [](const void* state, u64 index, UI::UIListViewItemDescriptor& out) noexcept {
                        const auto& rows = *static_cast<const std::vector<TileLayerRow>*>(state);
                        if (index >= rows.size()) return false;
                        // Last rendered layer is the topmost row.
                        const auto& row = rows[rows.size() - 1U - index];
                        out = {.key = row.id, .label = row.label};
                        return true;
                    },
                }); !status) return status;
            if (firstVisible && firstVisible < tileLayerRows_.size()) {
                if (auto status = tree.scrollListViewToIndex(list, firstVisible,
                        UI::UIListViewScrollAlignment::Start); !status) return status;
            }
            tileLayerRevealPending_ = true;
            viewportViewModeRefreshPending_ = true;
        }
        if (tileLayerRows_.empty()) return Core::failure(Core::CoreErrorCode::Internal, "TileMap has no layers");
        if (!activeTileLayer()) {
            const auto tile = std::ranges::find(tileLayerRows_, AssetFormat::TileMapLayerKind::Tile, &TileLayerRow::kind);
            selectTileLayer(tile == tileLayerRows_.end() ? tileLayerRows_.front().id : tile->id);
        }
        resolveNavigationLayers();
        if (auto status = rebuildTileObjects(tree, *root); !status) return status;
        tileLayerRowsRevision_ = tileMapDocument_.revision();
    }
    const auto summary = std::format("{} x {}  |  {} layers  |  {} cells\n{} chunks  |  Rev {}  |  Nav {}",
        tileMapWidthCells_, tileMapHeightCells_, tileLayerRows_.size(), tileMapDocument_.nonEmptyCellCount(),
        tileMapDocument_.chunkCount(), tileMapDocument_.revision(),
        navigationBakeDirty() ? "Dirty" : "Current");
    if (auto status = tree.setText(tileMapStatus_, summary); !status) return status;
    if (auto status = refreshNavigationUi(tree); !status) return status;
    if (auto status = refreshTileObjectUi(tree); !status) return status;
    const auto& row = *activeTileLayer();
    if (tileLayerRevealPending_) {
        const auto index = static_cast<Core::usize>(&tileLayerRows_.back() - &row);
        if (auto status = tree.setListViewSelectedIndex(list, index); !status) return status;
    }
    if (!inspectorFieldIsBeingEdited(tileLayerName_)) {
        if (auto status = tree.setText(tileLayerName_, row.name); !status) return status;
    }
    if (auto status = tree.setText(toggleTileLayerButton_, row.visible ? "Hide" : "Show"); !status) return status;
    return tree.setText(lockTileLayerButton_, row.locked ? "Unlock" : "Lock");
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "TileMap layer list allocation failed");
}

auto EditorWorkspaceState::processTileLayerInput(Tina::PrimaryWindowUITreeUpdater& tree,
                                                 const Tina::UIUpdateContext& context) -> Core::Status {
    const auto list = tileLayerList_.root;
    auto selection = tree.listViewSelection(list);
    if (!selection) return Core::failure(std::move(selection.error()));
    AssetFormat::TileMapObjectId clickedObject = 0;
    if (objectLayerActive()) {
        auto object = tree.listViewSelection(tileObjectList_.root);
        if (!object) return Core::failure(std::move(object.error()));
        if (object->hasValue() && object->key != tileLayers_.selectedObject)
            clickedObject = static_cast<AssetFormat::TileMapObjectId>(object->key);
    }
    // Blur can commit a rename and rebuild the list. Snapshot the clicked key
    // first and finish the draft against the layer which owned the field.
    if (auto status = processInspectorFieldCommit(tree, context); !status) return status;
    if (selection->hasValue() && selection->key != tileLayers_.active && authoringEnabled() &&
        std::ranges::contains(tileLayerRows_, selection->key, &TileLayerRow::id)) {
        if (pendingEditorCommand_ && ((pendingEditorCommand_->command >= EditorCommand::PaintTile &&
            pendingEditorCommand_->command <= EditorCommand::DeleteTileObject) ||
            commandPending(EditorCommand::GenerateTileMapGameplay) ||
            commandPending(EditorCommand::BakeNavigation2D))) pendingEditorCommand_.reset();
        selectTileLayer(static_cast<AssetFormat::TileMapLayerId>(selection->key));
        if (auto status = refreshAuthoringUi(tree); !status) return status;
    } else if (clickedObject && tileObject(clickedObject) && authoringEnabled()) {
        if (pendingEditorCommand_ && pendingEditorCommand_->command >= EditorCommand::PlaceTilePoint &&
            pendingEditorCommand_->command <= EditorCommand::DeleteTileObject) pendingEditorCommand_.reset();
        tileStroke_ = {};
        tileRegion_.pending.reset();
        selectTileObject(clickedObject);
        if (auto status = refreshAuthoringUi(tree); !status) return status;
    }
    // Catalog work and preview rebinds can finish without a document edit.
    if (observedTilesetSource_ != selectedProjectAssetTarget() ||
        tilesetBindingAvailability().reason != tilesetUnavailableReason_ ||
        tileSolidsAvailability().reason != tileSolidsUnavailableReason_) {
        if (auto status = refreshTilesetUi(tree); !status) return status;
    }
    if (navigationBakeAvailability().reason != navigationUnavailableReason_) {
        if (auto status = refreshNavigationUi(tree); !status) return status;
    }
    if (tileObjectRevealPending_ && objectLayerActive()) {
        auto metrics = tree.listViewMetrics(tileObjectList_.root);
        if (!metrics) return Core::failure(std::move(metrics.error()));
        if (metrics->viewportSize.height > 0.0F && metrics->logicalItemCount == tileObjectRows_.size()) {
            if (const auto* row = tileObject(tileLayers_.selectedObject)) {
                if (auto status = tree.scrollListViewToIndex(tileObjectList_.root,
                        static_cast<Core::usize>(row - tileObjectRows_.data())); !status) return status;
            }
            tileObjectRevealPending_ = false;
        }
    }
    if (tileLayerRevealPending_) {
        auto metrics = tree.listViewMetrics(list);
        if (!metrics) return Core::failure(std::move(metrics.error()));
        if (metrics->viewportSize.height > 0.0F && metrics->logicalItemCount == tileLayerRows_.size()) {
            auto current = tree.listViewSelection(list);
            if (!current) return Core::failure(std::move(current.error()));
            if (current->hasValue()) {
                if (auto status = tree.scrollListViewToIndex(list, current->logicalIndex); !status) return status;
                tileLayerRevealPending_ = false;
            }
        }
    }
    return Core::success();
}

void EditorWorkspaceState::resolveNavigationLayers() noexcept {
    // The layer list is also the source picker. Selecting a tile layer keeps
    // the object choice and vice versa. Never infer a source from draw order.
    using Kind = AssetFormat::TileMapLayerKind;
    auto& sources = tileLayers_.navigation;
    const auto resolve = [this](Kind kind, AssetFormat::TileMapLayerId& id) {
        AssetFormat::TileMapLayerId only = 0;
        bool multiple = false;
        bool retained = false;
        for (const auto& row : tileLayerRows_) {
            if (row.kind != kind || !row.visible) continue;
            if (only) multiple = true;
            only = row.id;
            if (row.id == tileLayers_.active) id = row.id;
            if (row.id == id) retained = true;
        }
        if (!retained) id = multiple ? 0U : only;
        return multiple;
    };
    resolve(Kind::Tile, sources.solid);
    multipleBlockerLayers_ = resolve(Kind::Object, sources.blockers);
}

bool EditorWorkspaceState::navigationBakeDirty() const noexcept {
    return navigationDocument_.isDirtyFor(tileMapDocument_.revision()) ||
           tileLayers_.navigationPublication != navigationDocument_.revision() ||
           tileLayers_.navigation != publishedNavigation_;
}

auto EditorWorkspaceState::navigationBakeAvailability() const noexcept -> CommandAvailability {
    if (!authoringEnabled() || !tileMapEditingContext() || tileLayerRowsRevision_ != tileMapDocument_.revision())
        return {.reason = "Requires TileMap editing"};
    if (!tileLayers_.navigation.solid) return {.reason = "Select a visible tile layer"};
    if (multipleBlockerLayers_ && !tileLayers_.navigation.blockers)
        return {.reason = "Select a visible object layer"};
    if (tilesetUnassigned()) return {.reason = "Bind a Tileset first"};
    if (projectCatalogOperationPending() || publishedProjectCatalog_ || catalogRefreshPublished_)
        return {.reason = "Waiting for Catalog update"};
    if (previewAssetBindingsRefreshPending_ || !counters_.runtimePreviewValid || !previewTileMap_ ||
        counters_.tileMapDocumentRevision != tileMapDocument_.revision() ||
        previewTileMap_->tileMapAssetId() != tileMapDocument_.tileMapId() ||
        previewTileMap_->tilesetAssetId() != tileMapDocument_.tilesetId())
        return {.reason = "Waiting for TileMap preview"};
    return {.enabled = true};
}

Core::Status EditorWorkspaceState::refreshNavigationUi(PrimaryWindowUITreeUpdater& tree) {
    const auto available = navigationBakeAvailability();
    const auto layers = tileLayers_.navigation;
    if (auto status = tree.setEnabled(bakeNavigationButton_, available.enabled); !status) return status;
    const auto hint = !available.enabled ? std::format("Nav · {}", available.reason)
        : layers.blockers ? std::format("Solids #{}  ·  Blockers #{}", layers.solid, layers.blockers)
                          : std::format("Solids #{}  ·  No blockers", layers.solid);
    if (auto status = tree.setText(tileNavigationStatus_, hint); !status) return status;
    navigationUnavailableReason_ = available.reason;
    return Core::success();
}

auto EditorWorkspaceState::bakeAndPublishNavigation2D() -> Tina::Core::Status{
    const auto available = navigationBakeAvailability();
    if (!available.enabled) {
        authoringFeedback_ = available.reason;
        return Tina::Core::success();
    }
    if (!assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Navigation bake requires an open Editor Catalog");
    }

    const auto layers = tileLayers_.navigation;
    if (auto status = navigationDocument_.bakeFromTileMap(
            *previewTileMap_,
            Tina::Asset::TileMapNavigation2DDataBuildConfig{
                .solidTileLayerId = layers.solid,
                .blockerObjectLayerId = layers.blockers,
            },
            editorAssetId(NavigationPreviewAssetMarker),
            tileMapDocument_.revision(), editorTargetPlatform());
        !status) {
        return status;
    }

    auto stageParent = activeProjectWorkspace_.has_value()
        ? createAuthoringStageRoot(*activeProjectWorkspace_)
        : createUniqueEditorTempDirectory();
    if (!stageParent) {
        return Tina::Core::failure(std::move(stageParent.error()));
    }
    auto cleanupStage = Tina::Core::makeScopeExit([&stageParent]() noexcept {
        Tina::EditorApp::Detail::removeRetiredCatalogStage(*stageParent, false);
    });
    const std::filesystem::path catalogPath = *stageParent / "catalog";
    std::string catalogRootUtf8 = pathToUtf8(catalogPath);
    std::pmr::unsynchronized_pool_resource operationMemory{};
    Tina::Asset::CatalogPackageStageConfig stageConfig =
        Tina::EditorApp::Detail::makeEditorSourceImportStageConfig(operationMemory);
    auto staged = navigationDocument_.stageCatalog(
        catalogRootUtf8, assetResources_.catalogRootUtf8,
        *assetResources_.system->catalog(), stageConfig);
    if (!staged) {
        return Tina::Core::failure(std::move(staged.error()));
    }

    cleanupStage.release();
    if (auto status = commitAuthoringCatalog(*stageParent, std::move(catalogRootUtf8), std::move(*staged));
        !status) {
        return status;
    }
    navigationDocument_.markCatalogPublished();
    publishedNavigation_ = layers;
    publishedNavigationTileset_ = tileMapDocument_.tilesetId();
    tileLayers_.navigationPublication = navigationDocument_.revision();
    ++counters_.navigationCatalogPublishes;
    authoringFeedback_ = layers.blockers
        ? std::format("Navigation published · Tiles #{} · Objects #{}", layers.solid, layers.blockers)
        : std::format("Navigation published · Tiles #{} only", layers.solid);
    return Tina::Core::success();
}

auto EditorWorkspaceState::viewportTileCellAtPosition(
    UI::UILogicalPoint position) const noexcept
    -> std::optional<Tina::Editor::TileMapAuthoringCellEdit>{
    if (!tileMapEditingContext() || !previewWorld_.has_value() ||
        tileMapWidthCells_ == 0U || tileMapHeightCells_ == 0U ||
        viewportLogicalRect_.width <= 0.0F || viewportLogicalRect_.height <= 0.0F) {
        return std::nullopt;
    }
    const Tina::Scene::WorldTransform* cameraTransform =
        previewWorld_->worldTransform(previewCamera2D_);
    if (cameraTransform == nullptr) {
        return std::nullopt;
    }
    const float normalizedX =
        (position.x - viewportLogicalRect_.x) / viewportLogicalRect_.width;
    const float normalizedY =
        (position.y - viewportLogicalRect_.y) / viewportLogicalRect_.height;
    if (!std::isfinite(normalizedX) || !std::isfinite(normalizedY) ||
        normalizedX < 0.0F || normalizedX >= 1.0F ||
        normalizedY < 0.0F || normalizedY >= 1.0F) {
        return std::nullopt;
    }
    const auto world = unprojectViewportPoint2D(position);
    const float cellSize = tileMapCellSize_;
    if (!world || !(cellSize > 0.0F)) {
        return std::nullopt;
    }
    const double x = static_cast<double>(world->x) / cellSize;
    const double y = static_cast<double>(world->y) / cellSize;
    if (x < 0.0 || y < 0.0 || x >= tileMapWidthCells_ || y >= tileMapHeightCells_) {
        return std::nullopt;
    }
    const u32 cellX = static_cast<u32>(std::floor(x));
    const u32 cellY = static_cast<u32>(std::floor(y));
    return Tina::Editor::TileMapAuthoringCellEdit{.x = cellX, .y = cellY};
}

auto EditorWorkspaceState::authoredTileAt(u32 x, u32 y) const noexcept
    -> Tina::Core::u16{
    constexpr auto empty = Tina::AssetFormat::TileMapWire::EmptyTileId;
    const u32 size = tileMapChunkSizeCells_;
    if (size == 0U || x >= tileMapWidthCells_ || y >= tileMapHeightCells_) {
        return empty;
    }
    // Borrow just the matching chunk of the current revision. Edge chunks
    // carry their own stride.
    const u32 chunkX = x / size;
    const u32 chunkY = y / size;
    for (Core::usize i = 0; i < tileMapDocument_.chunkCount(); ++i) {
        const auto chunk = tileMapDocument_.chunkPayloadAt(i);
        if (!chunk || chunk->layerId != tileLayers_.active ||
            chunk->chunkX != chunkX || chunk->chunkY != chunkY) {
            continue;
        }
        auto payload = Tina::AssetFormat::parseTileMapChunkPayload(chunk->payloadBytes);
        if (!payload) return empty;
        return payload->cellAt(static_cast<Core::u16>(x % size),
                               static_cast<Core::u16>(y % size)).value_or(empty);
    }
    return empty;
}

void EditorWorkspaceState::appendViewportTileStrokeCell(u32 x, u32 y) noexcept {
    // Both endpoints come from the validated map. The tile id is fixed at
    // press time, so revisiting a coordinate cannot change its intended value.
    const auto index = y * TileBrushMapStride + x;
    if (tileStrokeVisited_[index]) return;
    if (tileStroke_.cellCount == tileStrokeCells_.size()) {
        tileStroke_.freehandOverflow = true;
        return;
    }
    tileStrokeVisited_[index] = true;
    tileStrokeCells_[tileStroke_.cellCount++] = {
        .x = x,
        .y = y,
        .localTileId = tileStroke_.localTileId,
    };
}

auto EditorWorkspaceState::beginViewportTileStroke(
    Tina::Platform::PointerId pointer,
    UI::UILogicalPoint position, bool forceSelection) noexcept -> bool{
    if (objectLayerActive()) return beginTileObjectStroke(pointer, position);
    if (viewportToolMode_ == ViewportToolMode::TilePaint && !tilePaletteReady()) return false;
    if (!authoringEnabled() || !tileMapEditingContext() ||
        !canReadActiveTiles() || (viewportToolMode_ != ViewportToolMode::Select && !canWriteActiveTiles()) ||
        (viewportToolMode_ != ViewportToolMode::Select &&
         viewportToolMode_ != ViewportToolMode::TilePaint &&
         viewportToolMode_ != ViewportToolMode::TileErase) ||
        tileStroke_.captured || viewportNavigationDrag_.captured ||
        viewportGizmo_.captured || viewportMarquee_.captured) {
        return false;
    }
    const auto cell = viewportTileCellAtPosition(position);
    if (!cell.has_value()) {
        return false;
    }
    const bool erase = viewportToolMode_ == ViewportToolMode::TileErase;
    hoveredTileCell_ = cell;
    TileGesture gesture = TileGesture::Brush;
    if (viewportToolMode_ == ViewportToolMode::Select) {
        const bool inside = tileRegion_.selection && tileRegion_.selection->contains(cell->x, cell->y);
        gesture = tileRegion_.placing && canWriteActiveTiles() ? TileGesture::Paste :
                  inside && !forceSelection && canWriteActiveTiles() ? TileGesture::Move : TileGesture::Select;
    }
    tileStroke_ = ViewportTileBrushStroke{
        .gesture = gesture,
        .pointer = pointer,
        .layerId = tileLayers_.active,
        .revision = tileMapDocument_.revision(),
        .localTileId = erase ? Tina::AssetFormat::TileMapWire::EmptyTileId
                             : selectedTileId_,
        .anchorX = cell->x,
        .anchorY = cell->y,
        .currentX = cell->x,
        .currentY = cell->y,
        .captured = true,
    };
    if (gesture == TileGesture::Brush) {
        tileStrokeVisited_.reset();
        appendViewportTileStrokeCell(cell->x, cell->y);
    }
    return true;
}

auto EditorWorkspaceState::updateViewportTileStroke(
    const UI::UIPointerInputEvent& input,
    const std::optional<Tina::Editor::TileMapAuthoringCellEdit>& cell) noexcept -> bool{
    if (!tileStroke_.captured || input.pointer != tileStroke_.pointer ||
        tileStroke_.commitRequested || tileStroke_.cancelRequested) {
        return false;
    }
    if (tileStroke_.gesture == TileGesture::Object) {
        tileStroke_.object.current = input.position;
        tileStroke_.object.fine = input.modifiers.shift;
        return true;
    }
    if (!cell.has_value()) {
        // A trip outside the canvas breaks the line. Never draw a shortcut
        // between the exit and re-entry cells or clamp to a border cell.
        tileStroke_.continuous = false;
        return true;
    }
    const u32 fromX = std::exchange(tileStroke_.currentX, cell->x);
    const u32 fromY = std::exchange(tileStroke_.currentY, cell->y);
    if (tileStroke_.gesture != TileGesture::Brush) {
        tileStroke_.continuous = true;
        return true;
    }
    if (tileStroke_.freehandOverflow) return true;
    if (!tileStroke_.continuous) {
        tileStroke_.continuous = true;
        appendViewportTileStrokeCell(cell->x, cell->y);
        return true;
    }

    // Platform moves may be coalesced. Step once per cell on the longer axis
    // and round absolute coordinates so a reversed segment hits the same cells.
    const u32 dx = fromX < cell->x ? cell->x - fromX : fromX - cell->x;
    const u32 dy = fromY < cell->y ? cell->y - fromY : fromY - cell->y;
    const u32 steps = (std::max)(dx, dy);
    for (u32 i = 1; i <= steps && !tileStroke_.freehandOverflow; ++i) {
        const auto interpolate = [i, steps](u32 from, u32 to) noexcept {
            return (from * (steps - i) + to * i + steps / 2U) / steps;
        };
        appendViewportTileStrokeCell(interpolate(fromX, cell->x), interpolate(fromY, cell->y));
    }
    return true;
}

auto EditorWorkspaceState::tileRegionTarget() const noexcept -> std::optional<TileRegion>{
    // A release and a subsequent pointer move may be routed in one frame.
    // Only the free-floating paste preview follows hover after release.
    if (!tileStroke_.captured) {
        if (!tileRegion_.placing || !hoveredTileCell_) return std::nullopt;
        return TileRegion{hoveredTileCell_->x, hoveredTileCell_->y,
                          tileRegion_.clipboardWidth, tileRegion_.clipboardHeight};
    }
    const auto& drag = tileStroke_;
    if (!drag.continuous) return std::nullopt;
    if (drag.gesture == TileGesture::Paste) {
        return TileRegion{drag.currentX, drag.currentY,
                          tileRegion_.clipboardWidth, tileRegion_.clipboardHeight};
    }
    if (drag.gesture == TileGesture::Move) {
        if (!tileRegion_.selection) return std::nullopt;
        const auto& source = *tileRegion_.selection;
        const u32 dx = drag.anchorX - source.x;
        const u32 dy = drag.anchorY - source.y;
        if (drag.currentX < dx || drag.currentY < dy) return std::nullopt;
        return TileRegion{drag.currentX - dx, drag.currentY - dy, source.width, source.height};
    }
    const auto [left, right] = (std::minmax)(drag.anchorX, drag.currentX);
    const auto [bottom, top] = (std::minmax)(drag.anchorY, drag.currentY);
    return TileRegion{left, bottom, right - left + 1U, top - bottom + 1U};
}

auto EditorWorkspaceState::readTileRegion(TileRegion region) const
    -> Core::Result<std::vector<Core::u16>>{
    // Missing chunks are empty. Decode each intersecting chunk once, even for
    // a 64 x 64 selection. Edge chunks use their stored dimensions.
    std::vector<Core::u16> cells(region.width * region.height, AssetFormat::TileMapWire::EmptyTileId);
    for (Core::usize i = 0; i < tileMapDocument_.chunkCount(); ++i) {
        const auto chunk = tileMapDocument_.chunkPayloadAt(i);
        if (!chunk || chunk->layerId != tileLayers_.active) continue;
        const u32 x0 = chunk->chunkX * tileMapChunkSizeCells_;
        const u32 y0 = chunk->chunkY * tileMapChunkSizeCells_;
        const u32 left = (std::max)(x0, region.x);
        const u32 bottom = (std::max)(y0, region.y);
        const u32 right = (std::min)(x0 + chunk->widthCells, region.x + region.width);
        const u32 top = (std::min)(y0 + chunk->heightCells, region.y + region.height);
        if (left >= right || bottom >= top) continue;
        auto payload = AssetFormat::parseTileMapChunkPayload(chunk->payloadBytes);
        if (!payload) return Core::failure(std::move(payload.error()));
        for (u32 y = bottom; y < top; ++y) {
            for (u32 x = left; x < right; ++x) {
                const auto cell = payload->cellAt(static_cast<Core::u16>(x - x0),
                                                  static_cast<Core::u16>(y - y0));
                if (!cell) return Core::failure(Core::CoreErrorCode::Internal,
                                                "Tile region exceeded its authored chunk");
                cells[(y - region.y) * region.width + x - region.x] = *cell;
            }
        }
    }
    return cells;
}

auto EditorWorkspaceState::tilePaletteIndex(Core::u16 localId) const noexcept
    -> std::optional<u32>{
    for (u32 index = 0; index < tilePaletteTileCount_; ++index) {
        if (tilePaletteTiles_[index].localId == localId) return index;
    }
    return std::nullopt;
}

auto EditorWorkspaceState::syncTilePalette(Tina::PrimaryWindowUITreeUpdater& tree)
    -> Tina::Core::Status{
    if (!pendingTilePickFeedback_.empty()) {
        authoringFeedback_ = pendingTilePickFeedback_;
        pendingTilePickFeedback_ = {};
    }
    const auto* file = previewTilesetAsset_ && assetResources_.system
        ? assetResources_.system->tryGet(previewTilesetAsset_) : nullptr;
    const auto hash = file ? file->header().contentHash : Core::ContentHash{};
    const bool editing = tileMapEditingContext();
    const bool changed = !tilePaletteProjectionInitialized_ ||
        observedTilePaletteTilesetAsset_ != previewTilesetAsset_ ||
        observedTilePaletteTilesetHash_ != hash;
    // A texture reimport may resize the atlas without changing the Tileset.
    const auto previousAtlas = tilePaletteAtlas_;
    if (changed || tilePaletteAtlasCatalog_ != inspectorTools_.catalog) {
        tilePaletteAtlas_ = {};
        if (file) {
            for (u32 i = 0; i < file->header().dependencyCount; ++i) {
                const auto dep = file->dependency(i);
                if (!dep || dep->expectedKind != AssetFormat::AssetKind::Texture2D) continue;
                const auto handle = loadedAsset(dep->assetId, dep->expectedKind);
                if (const auto* atlas = handle ? assetResources_.system->tryGet(handle) : nullptr) {
                    if (const auto texture = Asset::parseTexture2DFromCooked(*atlas)) {
                        tilePaletteAtlas_.texture = dep->assetId;
                        tilePaletteAtlas_.texturePixelExtent = {texture->width, texture->height};
                    }
                }
                break;
            }
        }
        // Source ownership lookups can traverse import rows. Keep them out
        // of the per-frame availability checks and virtual item callbacks.
        tilePaletteLocalGrid_ = file && projectAssetCommandTarget(file->header().assetId).localTileset;
        tilePaletteAtlasCatalog_ = inspectorTools_.catalog;
    }
    // Changing tabs changes whether rows are enabled, but does not require
    // decoding the tileset or formatting all its labels again.
    if (changed) {
        if (tilePaletteProjectionInitialized_ && !tileRegion_.clipboard.empty()) {
            // Tile ids are local to one version of a Tileset.
            if (tileStroke_.gesture == TileGesture::Paste) tileStroke_.cancelRequested = true;
            tileRegion_.clipboard.clear();
            tileRegion_.placing = false;
            if (auto status = refreshViewportToolUi(tree); !status) return status;
            viewportViewModeRefreshPending_ = true;
        }
        tilePaletteTileCount_ = 0U;
        if (file) {
            auto payload = Tina::AssetFormat::parseTilesetPayload(file->payload());
            if (!payload) return Core::failure(std::move(payload.error()));
            const u32 count = (std::min)(payload->tileCount,
                                         static_cast<u32>(tilePaletteTiles_.size()));
            for (u32 index = 0; index < count; ++index) {
                const auto tile = payload->tile(index);
                if (!tile) continue;
                tilePaletteTiles_[tilePaletteTileCount_] = *tile;
                const bool solid = (tile->materialFlags & AssetFormat::TilesetWire::MaterialSolid) != 0U;
                tilePaletteLabels_[tilePaletteTileCount_] = std::format("{} {}", solid ? "Solid" : "Tile", tile->localId);
                ++tilePaletteTileCount_;
            }
        }
    }
    if (changed || observedTilePaletteEditingContext_ != editing) {
        pendingTilePaletteReveal_.reset();
        if (tilePaletteTileCount_ != 0U && (editing || changed)) {
            // A different tileset may reorder its entries or omit the last
            // brush entirely. Preserve an available brush by local id.
            const u32 index = tilePaletteIndex(selectedTileId_).value_or(0U);
            selectedTileId_ = tilePaletteTiles_[index].localId;
            if (editing) pendingTilePaletteReveal_ = index;
        }
        if (auto status = tree.clearVirtualGridViewSelection(tilePaletteGrid_); !status) {
            return status;
        }
        if (auto status = tree.invalidateVirtualGridViewItems(tilePaletteGrid_); !status) {
            return status;
        }
        observedTilePaletteTilesetAsset_ = previewTilesetAsset_;
        observedTilePaletteTilesetHash_ = hash;
        observedTilePaletteEditingContext_ = editing;
        tilePaletteProjectionInitialized_ = true;
        // The preview can arrive a frame after the map command. Republish the
        // grid and both paint entry points even if no selection event follows.
        if (editing && changed) {
            if (auto status = refreshAuthoringUi(tree); !status) return status;
        }
    } else if (previousAtlas != tilePaletteAtlas_) {
        if (auto status = tree.invalidateVirtualGridViewItems(tilePaletteGrid_); !status) return status;
    }
    if (!editing || tilePaletteTileCount_ == 0U) return Core::success();

    if (pendingTilePaletteReveal_) {
        // The old grid selection is still live just after a viewport pick.
        // Publish the brush first, waiting for layout if the grid just opened.
        auto metrics = tree.virtualGridViewMetrics(tilePaletteGrid_);
        if (!metrics) return Core::failure(std::move(metrics.error()));
        if (metrics->logicalColumnCount == 0U || metrics->logicalItemCount != tilePaletteTileCount_ ||
            metrics->viewportSize.height <= 0.0F) {
            return Core::success();
        }
        const u32 index = *pendingTilePaletteReveal_;
        if (auto status = tree.setVirtualGridViewSelectedIndex(tilePaletteGrid_, index); !status) {
            return status;
        }
        if (auto status = tree.scrollVirtualGridViewToIndex(tilePaletteGrid_, index); !status) {
            return status;
        }
        pendingTilePaletteReveal_.reset();
        return Core::success();
    }
    auto selection = tree.virtualGridViewSelection(tilePaletteGrid_);
    if (!selection) return Core::failure(std::move(selection.error()));
    if (selection->hasValue() && selection->logicalIndex < tilePaletteTileCount_) {
        selectedTileId_ = tilePaletteTiles_[selection->logicalIndex].localId;
    }
    return Core::success();
}

auto EditorWorkspaceState::pickViewportTileUnderCursor(
    UI::UILogicalPoint position) noexcept -> bool{
    if (!authoringEnabled() || !tileMapEditingContext() || !canReadActiveTiles()) {
        return false;
    }
    const auto cell = viewportTileCellAtPosition(position);
    if (!cell.has_value()) {
        return false;
    }
    const Tina::Core::u16 sampled = authoredTileAt(cell->x, cell->y);
    if (sampled == Tina::AssetFormat::TileMapWire::EmptyTileId) {
        // Picking empty would set an unpaintable brush: id 0 is the erase value,
        // so adopting it would silently turn Paint into Erase.
        pendingTilePickFeedback_ = "Tile pick found an empty cell; brush unchanged";
        return true;
    }
    // The palette can be scrolled away or still show the previous selection.
    // Resolve by local id, including sparse ids, before changing the brush.
    if (const auto index = tilePaletteIndex(sampled)) {
        selectedTileId_ = sampled;
        pendingTilePaletteReveal_ = index;
        pendingTilePickFeedback_ = {};
        return true;
    }
    pendingTilePickFeedback_ = "Picked tile is unavailable in the palette; brush unchanged";
    return true;
}

auto EditorWorkspaceState::processTileRegionAction(Tina::PrimaryWindowUITreeUpdater& tree)
    -> Core::Status{
    const auto action = std::exchange(tileRegion_.pending, std::nullopt);
    if (!action || !tileMapEditingContext() || !authoringEnabled() || workspaceShortcutsBlocked() ||
        viewportToolMode_ != ViewportToolMode::Select || viewportNavigationDrag_.captured) return Core::success();
    auto dialogOpen = hasOpenWorkspaceDialog(tree);
    if (!dialogOpen) return Core::failure(std::move(dialogOpen.error()));
    if (*dialogOpen) return Core::success();

    if (objectLayerActive()) {
        if (*action == TileRegionAction::Cancel) {
            selectTileObject(tileObjectPlacement_ ? tileLayers_.selectedObject : 0U);
            return refreshAuthoringUi(tree);
        }
        if (*action == TileRegionAction::Clear && tileLayerCommandAvailability(EditorCommand::DeleteTileObject).enabled)
            return executeEditorCommand(tree, EditorCommand::DeleteTileObject);
        return Core::success();
    }
    if (!canReadActiveTiles() || ((*action == TileRegionAction::Paste || *action == TileRegionAction::Clear) &&
        !canWriteActiveTiles())) return Core::success();

    if (*action == TileRegionAction::Cancel) {
        if (tileRegion_.placing) {
            tileRegion_.placing = false;
        } else {
            tileRegion_.selection.reset();
        }
    } else if (tileRegion_.placing) {
        return Core::success();
    } else if (*action == TileRegionAction::Paste) {
        if (tileRegion_.clipboard.empty()) return Core::success();
        tileRegion_.revision = tileMapDocument_.revision();
        tileRegion_.placing = true;
        // Placement instructions belong to the live viewport. Queuing them in
        // Output or the Snackbar can display them after a tab switch or cancel.
    } else if (tileRegion_.selection) {
        const auto region = *tileRegion_.selection;
        if (*action == TileRegionAction::Clear) return commitTileRegion(tree, region, {});
        auto cells = readTileRegion(region);
        if (!cells) return Core::failure(std::move(cells.error()));
        if (std::ranges::all_of(*cells, [](auto id) { return id == AssetFormat::TileMapWire::EmptyTileId; })) {
            authoringFeedback_ = "Empty tile selection. Clipboard unchanged.";
        } else {
            tileRegion_.clipboard = std::move(*cells);
            tileRegion_.clipboardWidth = region.width;
            tileRegion_.clipboardHeight = region.height;
            authoringFeedback_ = std::format("Copied {} x {} tiles", region.width, region.height);
        }
    } else {
        return Core::success();
    }
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::commitTileRegion(Tina::PrimaryWindowUITreeUpdater& tree,
                                             TileRegion target, std::span<const Core::u16> cells,
                                             std::optional<TileRegion> source) -> Core::Status{
    if (!canWriteActiveTiles()) return Core::success();
    const bool clear = cells.empty();
    const auto count = target.width * target.height;
    if (!target.fits(tileMapWidthCells_, tileMapHeightCells_) || (!clear && cells.size() != count)) {
        return Core::failure(Core::CoreErrorCode::Internal, "Invalid TileMap region edit");
    }
    std::vector<Editor::TileMapAuthoringCellEdit> edits;
    edits.reserve(source ? count * 2U : count);
    if (source) {
        // Only clear the part left behind. All intersections are owned by the
        // destination, so the transaction never contains duplicate coordinates.
        for (u32 y = source->y; y < source->y + source->height; ++y) {
            for (u32 x = source->x; x < source->x + source->width; ++x) {
                if (!target.contains(x, y)) edits.push_back({.x = x, .y = y});
            }
        }
    }
    for (u32 y = 0; y < target.height; ++y) {
        for (u32 x = 0; x < target.width; ++x) {
            edits.push_back({.x = target.x + x, .y = target.y + y,
                             .localTileId = clear ? AssetFormat::TileMapWire::EmptyTileId
                                                  : cells[y * target.width + x]});
        }
    }
    const auto before = tileMapDocument_.revision();
    const auto label = clear ? "Clear tiles" : source ? "Move tiles" : "Paste tiles";
    stageActiveDocumentHistoryLabel(label);
    if (auto status = tileMapDocument_.setCells(tileLayers_.active, edits); !status) {
        tileMapDocument_.clearPendingHistoryLabel();
        if (status.error().code != Editor::EditorErrorCode::DocumentCapacityExceeded &&
            status.error().code != Editor::EditorErrorCode::HistoryCapacityExceeded) return status;
        if (auto feedback = reportAuthoringFailure("Tile region unchanged. ", status.error());
            !feedback) return feedback;
        return refreshAuthoringUi(tree);
    }
    if (tileMapDocument_.revision() != before) {
        lastPaintedTile_.reset();
        ++counters_.authoringEdits;
        ++counters_.tileMapEdits;
        if (auto status = validateRuntimePreview(); !status) return status;
        authoringFeedback_ = std::format("{} ({} x {})", label, target.width, target.height);
        if (auto status = stageUndoableFeedback(); !status) return status;
    } else {
        authoringFeedback_ = "Tile region already matches. Map unchanged.";
    }
    tileRegion_.placing = false;
    tileRegion_.selection = target;
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::processViewportTileStroke(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status try {
    if (!tileStroke_.captured) {
        return processTileRegionAction(tree);
    }
    tileRegion_.pending.reset();
    if (tileStroke_.gesture == TileGesture::Object) return processTileObjectStroke(tree);
    // A document change owns its own feedback (for example Undo). For a
    // cancelled gesture on the same revision, clear the previous paint result.
    const bool sameDocument = tileMapEditingContext() && authoringEnabled() &&
                              tileStroke_.revision == tileMapDocument_.revision();
    const bool allowed = tileStroke_.gesture == TileGesture::Select ? canReadActiveTiles() : canWriteActiveTiles();
    if (tileStroke_.cancelRequested || !sameDocument || !allowed || tileStroke_.layerId != tileLayers_.active) {
        const bool brush = tileStroke_.gesture == TileGesture::Brush;
        tileStroke_ = {};
        tileRegion_.placing = false;
        if (sameDocument) authoringFeedback_ = brush ? "Tile stroke cancelled. Map unchanged."
                                                    : "Tile gesture cancelled. Map unchanged.";
        return refreshAuthoringUi(tree);
    }
    if (!tileStroke_.commitRequested) {
        return Tina::Core::success();
    }

    if (tileStroke_.gesture != TileGesture::Brush) {
        const auto target = tileRegionTarget();
        const auto gesture = std::exchange(tileStroke_, {}).gesture;
        if (!target || !target->fits(tileMapWidthCells_, tileMapHeightCells_)) {
            authoringFeedback_ = target && target->width * target->height > TileBrushStrokeCellCapacity
                ? std::format("Select at most {} tiles.", TileBrushStrokeCellCapacity)
                : "Keep the entire tile region inside the map. Map unchanged.";
        } else if (gesture == TileGesture::Select) {
            tileRegion_.revision = tileMapDocument_.revision();
            tileRegion_.selection = target;
        } else if (gesture == TileGesture::Paste) {
            if (tileRegion_.clipboard.empty()) return refreshAuthoringUi(tree);
            return commitTileRegion(tree, *target, tileRegion_.clipboard);
        } else {
            const auto source = *tileRegion_.selection;
            if (source.x == target->x && source.y == target->y) return refreshViewportToolUi(tree);
            auto cells = readTileRegion(source);
            if (!cells) return Core::failure(std::move(cells.error()));
            if (std::ranges::any_of(*cells, [](auto id) { return id != AssetFormat::TileMapWire::EmptyTileId; })) {
                return commitTileRegion(tree, *target, *cells, source);
            }
            authoringFeedback_ = "Cannot move an empty tile selection. Map unchanged.";
        }
        return refreshAuthoringUi(tree);
    }
    auto stroke = std::exchange(tileStroke_, {});
    if (stroke.exceedsCapacity()) {
        authoringFeedback_ = "Tile stroke cancelled. Limit each stroke to " +
                             std::to_string(TileBrushStrokeCellCapacity) + " cells.";
        return refreshAuthoringUi(tree);
    }
    if (stroke.rectangle) {
        // The preview only needs the corners. Materialize the final rectangle
        // once, after checking its full area. Each coordinate is already unique.
        const auto [left, right] = (std::minmax)(stroke.anchorX, stroke.currentX);
        const auto [bottom, top] = (std::minmax)(stroke.anchorY, stroke.currentY);
        stroke.cellCount = 0;
        for (u32 y = bottom; y <= top; ++y) {
            for (u32 x = left; x <= right; ++x) {
                tileStrokeCells_[stroke.cellCount++] = {
                    .x = x, .y = y, .localTileId = stroke.localTileId};
            }
        }
    }

    const bool erase = stroke.localTileId == Tina::AssetFormat::TileMapWire::EmptyTileId;
    stageActiveDocumentHistoryLabel(erase ? "Erase" : "Paint");
    if (auto status = tileMapDocument_.setCells(
            stroke.layerId,
            std::span{tileStrokeCells_.data(), stroke.cellCount});
        !status) {
        tileMapDocument_.clearPendingHistoryLabel();
        if (status.error().code != Tina::Editor::EditorErrorCode::DocumentCapacityExceeded &&
            status.error().code != Tina::Editor::EditorErrorCode::HistoryCapacityExceeded) {
            return status;
        }
        if (auto feedback = reportAuthoringFailure("Tile stroke cancelled. ", status.error());
            !feedback) return feedback;
        return refreshAuthoringUi(tree);
    }
    if (tileMapDocument_.revision() == stroke.revision) {
        // Every cell already held this value. That is a successful no-op, and it
        // must not consume an undo step or report an edit.
        authoringFeedback_ = erase
                                 ? "Tile erase left already-empty cells unchanged"
                                 : "Tile paint left the existing tiles unchanged";
        return refreshAuthoringUi(tree);
    }
    if (erase) {
        lastPaintedTile_.reset();
    } else {
        lastPaintedTile_ = Tina::Editor::TileMapAuthoringCellEdit{
            .x = stroke.currentX, .y = stroke.currentY, .localTileId = stroke.localTileId};
    }
    // One stroke is one edit, regardless of how many cells it covered: the
    // counters track undoable revisions, and the document published exactly one.
    ++counters_.authoringEdits;
    ++counters_.tileMapEdits;
    if (auto status = validateRuntimePreview(); !status) {
        return status;
    }
    authoringFeedback_ = erase ? "Viewport tile erase committed: "
                               : "Viewport tile paint committed: ";
    authoringFeedback_ += std::to_string(stroke.cellCount);
    authoringFeedback_ += stroke.cellCount == 1U ? " cell" : " cells";
    if (stroke.rectangle) {
        authoringFeedback_ += " (rectangle)";
    }
    if (auto status = stageUndoableFeedback(); !status) return status;
    return refreshAuthoringUi(tree);
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(
        Tina::Core::CoreErrorCode::OutOfMemory,
        "Editor tile brush commit allocation failed");
}

auto EditorWorkspaceState::editTileMapBrushCell(bool erase) -> Core::Status {
    if (!tileMapEditingContext() || !canWriteActiveTiles() || !tileMapWidthCells_ || !tileMapHeightCells_) {
        return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
                             "Select a visible, unlocked tile layer");
    }
    u32 x = tileBrushX_ % tileMapWidthCells_;
    u32 y = tileBrushY_ % tileMapHeightCells_;
    if (erase && lastPaintedTile_ && authoredTileAt(lastPaintedTile_->x, lastPaintedTile_->y) !=
                                       AssetFormat::TileMapWire::EmptyTileId) {
        x = lastPaintedTile_->x;
        y = lastPaintedTile_->y;
    } else if (erase && authoredTileAt(x, y) ==
                            Tina::AssetFormat::TileMapWire::EmptyTileId) {
        // Canonical chunks are non-empty. Only inspect the first chunk on
        // this layer instead of materializing the entire map for one cell.
        for (Core::usize i = 0; i < tileMapDocument_.chunkCount(); ++i) {
            const auto chunk = tileMapDocument_.chunkPayloadAt(i);
            if (!chunk || chunk->layerId != tileLayers_.active) continue;
            auto payload = AssetFormat::parseTileMapChunkPayload(chunk->payloadBytes);
            if (!payload) return Core::failure(std::move(payload.error()));
            for (Core::u16 cy = 0; cy < chunk->heightCells; ++cy) {
                for (Core::u16 cx = 0; cx < chunk->widthCells; ++cx) {
                    if (!payload->cellAt(cx, cy).value_or(0U)) continue;
                    lastPaintedTile_.reset();
                    return tileMapDocument_.paintCell(tileLayers_.active, chunk->chunkX * tileMapChunkSizeCells_ + cx,
                                                      chunk->chunkY * tileMapChunkSizeCells_ + cy, 0U);
                }
            }
        }
        return Core::success();
    }

    Tina::Core::u16 tileId = erase ? 0U : selectedTileId_;
    const auto revisionBefore = tileMapDocument_.revision();
    if (auto status = tileMapDocument_.paintCell(tileLayers_.active, x, y, tileId);
        !status) {
        return status;
    }
    if (tileMapDocument_.revision() == revisionBefore) {
        return Core::success();
    }
    if (erase) {
        lastPaintedTile_.reset();
    } else {
        lastPaintedTile_ = Tina::Editor::TileMapAuthoringCellEdit{
            .x = x,
            .y = y,
            .localTileId = tileId,
        };
        selectedTileId_ = tileId;
        tileBrushX_ = (x + 1U) % tileMapWidthCells_;
        tileBrushY_ = y + (tileBrushX_ == 0U ? 1U : 0U);
        tileBrushY_ %= tileMapHeightCells_;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::tileLayerCommandAvailability(EditorCommand command) const noexcept
    -> CommandAvailability {
    if (!authoringEnabled() || !tileMapEditingContext() || tileLayerRowsRevision_ != tileMapDocument_.revision()) {
        return {.reason = "Requires TileMap editing"};
    }
    if (command == EditorCommand::AddTileLayer || command == EditorCommand::AddObjectLayer) {
        if (tileMapDocument_.layerCount() >= tileMapDocument_.config().layerCapacity)
            return {.reason = "Layer limit reached"};
        return {.enabled = true};
    }
    const auto* row = activeTileLayer();
    if (!row) return {.reason = "Select a layer"};
    if (command == EditorCommand::ToggleTileLayerLock) return {.enabled = true};
    if (row->locked) return {.reason = "Unlock the selected layer first"};
    if (command >= EditorCommand::PlaceTilePoint && command <= EditorCommand::DeleteTileObject) {
        if (!row->visible || !objectLayerActive()) return {.reason = "Select a visible object layer"};
        if (command == EditorCommand::PlaceTilePoint || command == EditorCommand::PlaceTileRectangle) {
            if (tileMapObjectCount_ >= tileMapDocument_.config().objectCapacity) return {.reason = "Object limit reached"};
        } else if (const auto* object = tileObject(tileLayers_.selectedObject); tileObjectPlacement_ || !object) {
            return {.reason = "Select an object first"};
        } else if (command == EditorCommand::ToggleTileObjectBlocker) {
            if (object->navigation == NavigationProperty::Custom) return {.reason = "Custom navigation value"};
            if (object->navigation != NavigationProperty::Blocked &&
                object->shape.kind != AssetFormat::TileMapObjectKind::Rectangle)
                return {.reason = "Select a rectangle"};
        }
        return {.enabled = true};
    }
    if (command == EditorCommand::RaiseTileLayer && row == &tileLayerRows_.back())
        return {.reason = "Already at the top"};
    if (command == EditorCommand::LowerTileLayer && row == &tileLayerRows_.front())
        return {.reason = "Already at the bottom"};
    if (command == EditorCommand::PaintTile || command == EditorCommand::EraseTile) {
        if (!canWriteActiveTiles()) return {.reason = "Select a visible tile layer"};
        if (command == EditorCommand::PaintTile && !tilePaletteReady())
            return {.reason = "No tiles available"};
    }
    return {.enabled = true};
}

auto EditorWorkspaceState::editTileLayer(Tina::PrimaryWindowUITreeUpdater& tree,
                                          EditorCommand command) -> Core::Status try {
    const auto available = tileLayerCommandAvailability(command);
    if (!available.enabled) {
        authoringFeedback_ = available.reason;
        return Core::success();
    }
    if (command == EditorCommand::AddTileLayer) return addTileMapLayer(AssetFormat::TileMapLayerKind::Tile);
    if (command == EditorCommand::AddObjectLayer) return addTileMapLayer(AssetFormat::TileMapLayerKind::Object);
    if (command >= EditorCommand::PlaceTilePoint && command <= EditorCommand::DeleteTileObject)
        return editTileObject(tree, command);
    const auto& row = *activeTileLayer();
    switch (command) {
    case EditorCommand::PaintTile:
    case EditorCommand::EraseTile:
        return editTileMapBrushCell(command == EditorCommand::EraseTile);
    case EditorCommand::ToggleTileLayerLock:
        if (row.locked) std::erase(tileLayers_.locked, row.id);
        else tileLayers_.locked.push_back(row.id);
        tileLayerRowsRevision_ = 0;
        tileStroke_ = {};
        tileRegion_.placing = false;
        tileRegion_.pending.reset();
        hoveredTileCell_.reset();
        authoringFeedback_ = row.locked ? "Layer unlocked" : "Layer locked";
        return Core::success();
    case EditorCommand::ToggleTileLayer:
        return tileMapDocument_.setLayerVisibility(row.id, !row.visible);
    case EditorCommand::RenameTileLayer: {
        auto name = tree.text(tileLayerName_);
        if (!name) return Core::failure(std::move(name.error()));
        if (name->size() > AssetFormat::TileMapWire::MaxStringBytes ||
            name->find_first_not_of(' ') == std::string_view::npos ||
            std::ranges::any_of(*name, [](unsigned char c) { return c < 0x20U || c == 0x7FU; })) {
            return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
                                 "Enter a non-blank, single-line layer name of at most 1024 UTF-8 bytes");
        }
        if (*name == row.name) return Core::success();
        return tileMapDocument_.renameLayer(row.id, std::string(*name));
    }
    case EditorCommand::RaiseTileLayer:
    case EditorCommand::LowerTileLayer: {
        auto map = tileMapDocument_.snapshot();
        if (!map) return Core::failure(std::move(map.error()));
        const auto index = static_cast<Core::usize>(&row - tileLayerRows_.data());
        const auto other = command == EditorCommand::RaiseTileLayer ? index + 1U : index - 1U;
        if (index >= map->layers.size() || other >= map->layers.size() || map->layers[index].stableLayerId != row.id)
            return Core::failure(Editor::EditorErrorCode::LayerNotFound, "TileMap layer order changed");
        // Move the entire layer, preserving object ids, chunk identities and properties.
        std::swap(map->layers[index], map->layers[other]);
        return tileMapDocument_.replace(*map);
    }
    default:
        return Core::failure(Core::CoreErrorCode::Internal, "Unexpected TileMap layer command");
    }
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "TileMap layer edit allocation failed");
}

auto EditorWorkspaceState::addTileMapLayer(AssetFormat::TileMapLayerKind kind) -> Core::Status {
    u32 layerId = 1U;
    while (std::ranges::contains(tileLayerRows_, layerId, &TileLayerRow::id)) ++layerId;
    auto status = kind == AssetFormat::TileMapLayerKind::Tile
        ? tileMapDocument_.addTileLayer(layerId, std::format("Tile Layer {}", layerId))
        : tileMapDocument_.addObjectLayer(layerId, std::format("Object Layer {}", layerId));
    if (status) selectTileLayer(layerId);
    return status;
}

auto EditorWorkspaceState::updateViewportTileCursorVisual(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    Tina::Core::usize nodeCount = 0;
    const auto hideRemaining = [&]() -> Tina::Core::Status {
        UI::UILayoutStyle collapsed = fixedSize(1.0F, 1.0F);
        collapsed.placement = UI::UILayoutPlacement::Overlay;
        collapsed.visibility = UI::UIVisibility::Collapsed;
        for (Tina::Core::usize index = nodeCount;
             index < viewportTileCursorVisibleNodeCount_; ++index) {
            if (auto status = tree.setLayoutStyle(
                    viewportTileCursorNodes_[index], collapsed);
                !status) {
                return status;
            }
        }
        viewportTileCursorVisibleNodeCount_ = nodeCount;
        return Tina::Core::success();
    };

    const bool tileTool = viewportToolMode_ == ViewportToolMode::TilePaint ||
                          viewportToolMode_ == ViewportToolMode::TileErase;
    const bool select = viewportToolMode_ == ViewportToolMode::Select;
    if ((!tileTool && !select) || !tileMapEditingContext() || !canReadActiveTiles() ||
        (tileTool && !hoveredTileCell_) ||
        tileMapWidthCells_ == 0U || tileMapHeightCells_ == 0U ||
        !previewWorld_.has_value() ||
        viewportLogicalRect_.width <= 0.0F ||
        viewportLogicalRect_.height <= 0.0F) {
        return hideRemaining();
    }
    const Tina::Scene::WorldTransform* cameraTransform =
        previewWorld_->worldTransform(previewCamera2D_);
    if (cameraTransform == nullptr) {
        return hideRemaining();
    }
    const float cellSize = tileMapCellSize_;
    // Project all four corners. An axis-aligned screen rectangle is not the
    // outline of a logical rectangle under an isometric basis.
    const auto outline = [&](u32 minX, u32 minY, u32 maxX, u32 maxY,
                             UI::UIStraightSrgba8Color edge) -> Tina::Core::Status {
        const float left = static_cast<float>(minX) * cellSize;
        const float bottom = static_cast<float>(minY) * cellSize;
        const float right = static_cast<float>(maxX + 1U) * cellSize;
        const float top = static_cast<float>(maxY + 1U) * cellSize;
        const std::array corners{
            projectViewportWorldPoint({left, bottom, 0.0F}).screen,
            projectViewportWorldPoint({right, bottom, 0.0F}).screen,
            projectViewportWorldPoint({right, top, 0.0F}).screen,
            projectViewportWorldPoint({left, top, 0.0F}).screen,
        };
        for (Tina::Core::usize index = 0; index < corners.size(); ++index) {
            if (nodeCount == viewportTileCursorNodes_.size()) {
                return Tina::Core::failure(Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
                                           "Tile cursor exceeded its edge capacity");
            }
            const auto& a = corners[index];
            const auto& b = corners[(index + 1U) % corners.size()];
            Tina::Editor::EditorViewportGridSegment segment{
                .startX = (a.x - viewportLogicalRect_.x) / viewportLogicalRect_.width,
                .startY = (a.y - viewportLogicalRect_.y) / viewportLogicalRect_.height,
                .endX = (b.x - viewportLogicalRect_.x) / viewportLogicalRect_.width,
                .endY = (b.y - viewportLogicalRect_.y) / viewportLogicalRect_.height,
                .kind = Tina::Editor::EditorViewportGridSegmentKind::AxisX,
            };
            UI::UILineGeometry line{};
            const auto node = viewportTileCursorNodes_[nodeCount++];
            if (auto status = tree.setLayoutStyle(node, viewportGridLayout(
                    segment, viewportLogicalRect_.width, viewportLogicalRect_.height, line)); !status) {
                return status;
            }
            if (auto status = tree.setBoxPaint(node, UI::makeSolidLine(edge, line.start, line.end, line.thickness)); !status) {
                return status;
            }
        }
        return Tina::Core::success();
    };
    const auto warning = UI::rgb(0xFFB444, 255);
    const auto mint = UI::rgb(0x8BE8CC, 220);
    if (select) {
        const auto regionOutline = [&](const TileRegion& region, UI::UIStraightSrgba8Color color) {
            return outline(region.x, region.y, region.x + region.width - 1U,
                           region.y + region.height - 1U, color);
        };
        // Reuse the eight brush edges for the source and candidate destination.
        // Project both independently, including under an isometric camera.
        const auto target = tileRegionTarget();
        const auto blue = UI::rgb(0x80BFFF, 255);
        if (tileRegion_.selection && (!tileStroke_.captured || tileStroke_.gesture != TileGesture::Select)) {
            if (auto status = regionOutline(*tileRegion_.selection, blue); !status) return status;
        }
        if (target) {
            const auto color = !target->fits(tileMapWidthCells_, tileMapHeightCells_) ? warning :
                               tileStroke_.captured && tileStroke_.gesture == TileGesture::Select ? blue : mint;
            if (auto status = regionOutline(*target, color); !status) return status;
        } else if (tileStroke_.captured && hoveredTileCell_) {
            // The grab offset would place the origin below or left of the map.
            if (auto status = regionOutline({hoveredTileCell_->x, hoveredTileCell_->y, 1U, 1U}, warning);
                !status) return status;
        }
        return hideRemaining();
    }
    const auto edge = tileStroke_.captured && tileStroke_.exceedsCapacity() ? warning :
                      viewportToolMode_ == ViewportToolMode::TileErase ? UI::rgb(0xFF9B91, 220) : mint;
    if (auto status = outline(hoveredTileCell_->x, hoveredTileCell_->y,
                               hoveredTileCell_->x, hoveredTileCell_->y, edge);
        !status) {
        return status;
    }

    // A rectangle stroke in progress also outlines the region it would commit,
    // which is the only way to see the extent before releasing.
    if (tileStroke_.captured && tileStroke_.rectangle) {
        if (auto status = outline(
            (std::min)(tileStroke_.anchorX, tileStroke_.currentX),
            (std::min)(tileStroke_.anchorY, tileStroke_.currentY),
            (std::max)(tileStroke_.anchorX, tileStroke_.currentX),
            (std::max)(tileStroke_.anchorY, tileStroke_.currentY), edge);
            !status) {
            return status;
        }
    }
    return hideRemaining();
}

} // namespace Tina::EditorApp::WorkspaceInternal
