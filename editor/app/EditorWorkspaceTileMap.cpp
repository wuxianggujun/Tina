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
    hoveredTileCell_ = cell;
    tileStrokeVisited_.reset();
    tileStroke_ = ViewportTileBrushStroke{
        .pointer = pointer,
        .layerId = activeTileMapLayerId_,
        .revision = tileMapDocument_.revision(),
        .localTileId = erase ? Tina::AssetFormat::TileMapWire::EmptyTileId
                             : selectedTileId_,
        .anchorX = cell->x,
        .anchorY = cell->y,
        .currentX = cell->x,
        .currentY = cell->y,
        .captured = true,
    };
    appendViewportTileStrokeCell(cell->x, cell->y);
    return true;
}

auto EditorWorkspaceState::updateViewportTileStroke(
    Tina::Platform::PointerId pointer,
    const std::optional<Tina::Editor::TileMapAuthoringCellEdit>& cell) noexcept -> bool{
    if (!tileStroke_.captured || pointer != tileStroke_.pointer ||
        tileStroke_.commitRequested || tileStroke_.cancelRequested) {
        return false;
    }
    if (!cell.has_value()) {
        // A trip outside the canvas breaks the line. Never draw a shortcut
        // between the exit and re-entry cells or clamp to a border cell.
        tileStroke_.continuous = false;
        return true;
    }
    const u32 fromX = std::exchange(tileStroke_.currentX, cell->x);
    const u32 fromY = std::exchange(tileStroke_.currentY, cell->y);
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
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status try {
    if (!tileStroke_.captured) {
        return Tina::Core::success();
    }
    // A document change owns its own feedback (for example Undo). For a
    // cancelled gesture on the same revision, clear the previous paint result.
    const bool sameDocument = tileMapEditingContext() && authoringEnabled() &&
                              tileStroke_.revision == tileMapDocument_.revision();
    if (tileStroke_.cancelRequested || !sameDocument || tileStroke_.layerId != activeTileMapLayerId_) {
        tileStroke_ = {};
        if (sameDocument) authoringFeedback_ = "Tile stroke cancelled. Map unchanged.";
        return refreshAuthoringUi(tree);
    }
    if (!tileStroke_.commitRequested) {
        return Tina::Core::success();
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
    const UI::UIStraightSrgba8Color edge = tileStroke_.captured && tileStroke_.exceedsCapacity()
        ? UI::rgb(0xFFB444, 255)
        : erase ? UI::rgb(0xFF9B91, 220) : UI::rgb(0x8BE8CC, 220);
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
