#include "EditorWorkspaceState.hpp"

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::bakeAndPublishNavigation2D() -> Tina::Core::Status{
    if (projectCatalogOperationPending()) {
        authoringFeedback_ = "Finish the current Catalog update before baking navigation";
        return Tina::Core::success();
    }
    if (!tileMapEditingContext() || !previewTileMap_.has_value()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Navigation bake requires a resident 2D TileMap preview");
    }
    if (!assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Navigation bake requires an open Editor Catalog");
    }

    if (auto status = navigationDocument_.bakeFromTileMap(
            *previewTileMap_,
            Tina::Asset::TileMapNavigation2DDataBuildConfig{
                .solidTileLayerId = InitialTileMapLayerId,
                .blockerObjectLayerId = InitialGameplayObjectLayerId,
                .blockerPropertyKey = "navigation",
                .blockerPropertyValue = "blocked",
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
        if (isFatalSourceImportError(status.error())) return status;
        return reportAuthoringFailure("Navigation bake not published: ", status.error());
    }
    navigationDocument_.markCatalogPublished();
    ++counters_.navigationCatalogPublishes;
    authoringFeedback_ =
        "Navigation2D baked and published; preview rebuild scheduled";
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
    const float cellSize = previewTileMap_ ? previewTileMap_->cellSizeMeters() : 1.0F;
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
        if (!chunk || chunk->layerId != activeTileMapLayerId_ ||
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

auto EditorWorkspaceState::appendViewportTileStrokeCell(u32 x, u32 y) noexcept -> bool{
    for (Tina::Core::usize index = 0; index < tileStroke_.cellCount; ++index) {
        if (tileStroke_.cells[index].x == x && tileStroke_.cells[index].y == y) {
            // Already covered. Rewriting in place keeps the batch free of the
            // duplicate coordinates setCells rejects, which is what a drag that
            // wanders back over its own path would otherwise produce.
            tileStroke_.cells[index].localTileId = tileStroke_.localTileId;
            return true;
        }
    }
    if (tileStroke_.cellCount == tileStroke_.cells.size()) {
        tileStroke_.truncated = true;
        return false;
    }
    tileStroke_.cells[tileStroke_.cellCount++] = Tina::Editor::TileMapAuthoringCellEdit{
        .x = x,
        .y = y,
        .localTileId = tileStroke_.localTileId,
    };
    return true;
}

auto EditorWorkspaceState::rebuildViewportTileStrokeRectangle() noexcept -> void{
    tileStroke_.cellCount = 0;
    tileStroke_.truncated = false;
    const u32 minX = (std::min)(tileStroke_.anchorX, tileStroke_.currentX);
    const u32 maxX = (std::max)(tileStroke_.anchorX, tileStroke_.currentX);
    const u32 minY = (std::min)(tileStroke_.anchorY, tileStroke_.currentY);
    const u32 maxY = (std::max)(tileStroke_.anchorY, tileStroke_.currentY);
    for (u32 y = minY; y <= maxY; ++y) {
        for (u32 x = minX; x <= maxX; ++x) {
            if (!appendViewportTileStrokeCell(x, y)) {
                return;
            }
        }
    }
}

auto EditorWorkspaceState::beginViewportTileStroke(
    Tina::Platform::PointerId pointer,
    UI::UILogicalPoint position) noexcept -> bool{
    if (!authoringEnabled() || !tileMapEditingContext() ||
        (viewportToolMode_ != ViewportToolMode::TilePaint &&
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
    tileStroke_ = ViewportTileBrushStroke{
        .pointer = pointer,
        .layerId = activeTileMapLayerId_,
        .localTileId = erase ? Tina::AssetFormat::TileMapWire::EmptyTileId
                             : selectedTileId_,
        .anchorX = cell->x,
        .anchorY = cell->y,
        .currentX = cell->x,
        .currentY = cell->y,
        .captured = true,
    };
    // Start with one cell. processViewportTileStroke tracks Shift throughout
    // the gesture, including changes after this press.
    return appendViewportTileStrokeCell(cell->x, cell->y);
}

auto EditorWorkspaceState::updateViewportTileStroke(
    Tina::Platform::PointerId pointer,
    UI::UILogicalPoint position) noexcept -> bool{
    if (!tileStroke_.captured || pointer != tileStroke_.pointer ||
        tileStroke_.commitRequested || tileStroke_.cancelRequested) {
        return false;
    }
    const auto cell = viewportTileCellAtPosition(position);
    if (!cell.has_value()) {
        // Leaving the map does not end the gesture: the pointer can travel back
        // in. It just contributes no cell, so no clamped edge cell is painted.
        return true;
    }
    tileStroke_.currentX = cell->x;
    tileStroke_.currentY = cell->y;
    if (tileStroke_.rectangle) {
        rebuildViewportTileStrokeRectangle();
        return true;
    }
    (void)appendViewportTileStrokeCell(cell->x, cell->y);
    return true;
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
    // Changing tabs changes whether rows are enabled, but does not require
    // decoding the tileset or formatting all its labels again.
    if (changed) {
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
                tilePaletteLabels_[tilePaletteTileCount_] = "Tile " + std::to_string(tile->localId);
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
    if (!authoringEnabled() || !tileMapEditingContext()) {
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

auto EditorWorkspaceState::processViewportTileStroke(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    if (!tileStroke_.captured) {
        return Tina::Core::success();
    }
    if (tileStroke_.cancelRequested) {
        tileStroke_ = {};
        return refreshAuthoringUi(tree);
    }
    // Resolve the gesture's mode now that this frame's chord is mapped. Promoting
    // mid-gesture is deliberate: the user may press Shift after starting to drag,
    // and the rectangle then spans from the original anchor.
    if (tileBrushShiftActive_ != tileStroke_.rectangle) {
        tileStroke_.rectangle = tileBrushShiftActive_;
        if (tileStroke_.rectangle) {
            rebuildViewportTileStrokeRectangle();
        }
    }
    if (!tileStroke_.commitRequested) {
        return Tina::Core::success();
    }

    const ViewportTileBrushStroke stroke = tileStroke_;
    tileStroke_ = {};
    if (stroke.cellCount == 0U) {
        return Tina::Core::success();
    }

    const u64 revisionBefore = tileMapDocument_.revision();
    stageActiveDocumentHistoryLabel(
        stroke.localTileId == Tina::AssetFormat::TileMapWire::EmptyTileId
            ? "Erase"
            : "Paint");
    if (auto status = tileMapDocument_.setCells(
            stroke.layerId,
            std::span{stroke.cells.data(), stroke.cellCount});
        !status) {
        return status;
    }
    const bool erase =
        stroke.localTileId == Tina::AssetFormat::TileMapWire::EmptyTileId;
    if (tileMapDocument_.revision() == revisionBefore) {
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
        lastPaintedTile_ = stroke.cells[stroke.cellCount - 1U];
    }
    // One stroke is one edit, regardless of how many cells it covered: the
    // counters track undoable revisions, and the document published exactly one.
    ++counters_.authoringEdits;
    ++counters_.tileMapEdits;
    if (auto status = validateRuntimePreview(); !status) {
        return status;
    }
    try {
        authoringFeedback_ = erase ? "Viewport tile erase committed: "
                                   : "Viewport tile paint committed: ";
        authoringFeedback_ += std::to_string(stroke.cellCount);
        authoringFeedback_ += stroke.cellCount == 1U ? " cell" : " cells";
        if (stroke.rectangle) {
            authoringFeedback_ += " (rectangle)";
        }
        if (stroke.truncated) {
            authoringFeedback_ += "; stroke reached its cell limit";
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::OutOfMemory,
            "Editor tile brush feedback allocation failed");
    }
    if (auto status = stageUndoableFeedback(); !status) return status;
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::editTileMapBrushCell(bool erase) -> Tina::Core::Status{
    if (!tileMapEditingContext()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "TileMap brush requires the 2D TileMap selection");
    }
    auto authored = tileMapDocument_.snapshot();
    if (!authored) {
        return Tina::Core::failure(std::move(authored.error()));
    }
    auto layer = std::find_if(
        authored->layers.begin(), authored->layers.end(), [this](const auto& candidate) {
            return candidate.stableLayerId == activeTileMapLayerId_ &&
                   candidate.kind == Tina::AssetFormat::TileMapLayerKind::Tile;
        });
    if (layer == authored->layers.end()) {
        layer = std::find_if(authored->layers.begin(), authored->layers.end(),
                             [](const auto& candidate) {
                                 return candidate.kind ==
                                        Tina::AssetFormat::TileMapLayerKind::Tile;
                             });
    }
    if (layer == authored->layers.end()) {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::LayerNotFound,
                                   "TileMap document has no tile layer for the brush");
    }
    activeTileMapLayerId_ = layer->stableLayerId;

    u32 x = tileBrushX_ % authored->widthCells;
    u32 y = tileBrushY_ % authored->heightCells;
    if (erase && lastPaintedTile_.has_value()) {
        x = lastPaintedTile_->x;
        y = lastPaintedTile_->y;
        // authoredTileAt reads the active layer, which the line above just set to
        // this layer, so the lookup matches the layer being edited here.
    } else if (erase && authoredTileAt(x, y) ==
                            Tina::AssetFormat::TileMapWire::EmptyTileId) {
        bool found = false;
        for (const auto& chunk : layer->chunks) {
            const u32 originX = chunk.chunkX * authored->chunkSizeCells;
            const u32 originY = chunk.chunkY * authored->chunkSizeCells;
            const u32 width = (std::min)(
                static_cast<u32>(authored->chunkSizeCells), authored->widthCells - originX);
            for (Tina::Core::usize index = 0; index < chunk.cells.size(); ++index) {
                if (chunk.cells[index] == 0U) {
                    continue;
                }
                x = originX + static_cast<u32>(index % width);
                y = originY + static_cast<u32>(index / width);
                found = true;
                break;
            }
            if (found) {
                break;
            }
        }
    }

    Tina::Core::u16 tileId = erase ? 0U : selectedTileId_;
    const auto revisionBefore = tileMapDocument_.revision();
    if (auto status = tileMapDocument_.paintCell(layer->stableLayerId, x, y, tileId);
        !status) {
        return status;
    }
    if (tileMapDocument_.revision() == revisionBefore) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "TileMap brush operation did not change the selected cell");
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
        tileBrushX_ = (x + 1U) % authored->widthCells;
        tileBrushY_ = y + (tileBrushX_ == 0U ? 1U : 0U);
        tileBrushY_ %= authored->heightCells;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::toggleActiveTileMapLayer() -> Tina::Core::Status{
    if (!tileMapEditingContext()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "TileMap layer controls require the 2D TileMap selection");
    }
    auto authored = tileMapDocument_.snapshot();
    if (!authored) {
        return Tina::Core::failure(std::move(authored.error()));
    }
    auto layer = std::find_if(
        authored->layers.begin(), authored->layers.end(), [this](const auto& candidate) {
            return candidate.stableLayerId == activeTileMapLayerId_ &&
                   candidate.kind == Tina::AssetFormat::TileMapLayerKind::Tile;
        });
    if (layer == authored->layers.end()) {
        layer = std::find_if(authored->layers.begin(), authored->layers.end(),
                             [](const auto& candidate) {
                                 return candidate.kind ==
                                        Tina::AssetFormat::TileMapLayerKind::Tile;
                             });
    }
    if (layer == authored->layers.end()) {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::LayerNotFound,
                                   "TileMap document has no tile layer to toggle");
    }
    activeTileMapLayerId_ = layer->stableLayerId;
    return tileMapDocument_.setLayerVisibility(layer->stableLayerId, !layer->visible);
}

auto EditorWorkspaceState::addTileMapLayer(Tina::AssetFormat::TileMapLayerKind kind) -> Tina::Core::Status{
    if (!tileMapEditingContext()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "TileMap layer controls require the 2D TileMap selection");
    }
    auto authored = tileMapDocument_.snapshot();
    if (!authored) {
        return Tina::Core::failure(std::move(authored.error()));
    }
    u32 layerId = 1U;
    while (std::any_of(authored->layers.begin(), authored->layers.end(),
                       [layerId](const auto& candidate) {
                           return candidate.stableLayerId == layerId;
                       })) {
        if (layerId == (std::numeric_limits<u32>::max)()) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
                "TileMap layer identity space is exhausted");
        }
        ++layerId;
    }
    if (kind == Tina::AssetFormat::TileMapLayerKind::Tile) {
        if (auto status = tileMapDocument_.addTileLayer(
                layerId, "Tile Layer " + std::to_string(layerId)); !status) {
            return status;
        }
        activeTileMapLayerId_ = layerId;
        return Tina::Core::success();
    }
    return tileMapDocument_.addObjectLayer(
        layerId, "Object Layer " + std::to_string(layerId));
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
    if (!tileTool || !tileMapEditingContext() || !hoveredTileCell_.has_value() ||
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
    const bool erase = viewportToolMode_ == ViewportToolMode::TileErase;
    const UI::UIStraightSrgba8Color edge =
        erase ? UI::rgb(0xFF9B91, 220) : UI::rgb(0x8BE8CC, 220);
    const float cellSize = previewTileMap_ ? previewTileMap_->cellSizeMeters() : 1.0F;
    // Project all four corners. An axis-aligned screen rectangle is not the
    // outline of a logical rectangle under an isometric basis.
    const auto outline = [&](u32 minX, u32 minY, u32 maxX, u32 maxY) -> Tina::Core::Status {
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
    if (auto status = outline(hoveredTileCell_->x, hoveredTileCell_->y,
                               hoveredTileCell_->x, hoveredTileCell_->y);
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
            (std::max)(tileStroke_.anchorY, tileStroke_.currentY));
            !status) {
            return status;
        }
    }
    return hideRemaining();
}

} // namespace Tina::EditorApp::WorkspaceInternal
