#include "EditorWorkspaceState.hpp"

namespace Tina::EditorApp::WorkspaceInternal {
namespace {
using ObjectKind = AssetFormat::TileMapObjectKind;
using ObjectId = AssetFormat::TileMapObjectId;
constexpr Asset::TileMapNavigation2DDataBuildConfig NavigationDefaults{};

bool nearMarker(UI::UILogicalPoint pointer, UI::UILogicalPoint marker, float radius) noexcept {
    const float dx = pointer.x - marker.x;
    const float dy = pointer.y - marker.y;
    return dx * dx + dy * dy <= radius * radius;
}

// The wire format requires uniqueness across all layers, including hidden ones.
ObjectId nextObjectId(const Editor::TileMapAuthoringDesc& map) noexcept {
    std::bitset<TileMapAuthoringObjectCapacity + 1U> used;
    for (const auto& layer : map.layers) {
        for (const auto& object : layer.objects) {
            if (object.stableObjectId < used.size()) used.set(object.stableObjectId);
        }
    }
    for (ObjectId id = 1; id < used.size(); ++id) {
        if (!used.test(id)) return id;
    }
    return 0;
}

// Keep user-defined properties and object order intact on each edit. Only the
// final release or a submitted field decodes a complete map for replacement.
Editor::TileMapAuthoringObject* findObject(Editor::TileMapAuthoringDesc& map,
                                           AssetFormat::TileMapLayerId layerId, ObjectId id) noexcept {
    const auto layer = std::ranges::find(map.layers, layerId, &Editor::TileMapAuthoringLayer::stableLayerId);
    if (layer == map.layers.end()) return nullptr;
    const auto row = std::ranges::find(layer->objects, id, &Editor::TileMapAuthoringObject::stableObjectId);
    return row == layer->objects.end() ? nullptr : &*row;
}
} // namespace

bool EditorWorkspaceState::objectLayerActive() const noexcept {
    const auto* layer = activeTileLayer();
    return tileMapEditingContext() && layer && layer->kind == AssetFormat::TileMapLayerKind::Object;
}

AssetFormat::TileMapLayerId EditorWorkspaceState::gameplaySourceLayer() const noexcept {
    if (!tileMapEditingContext() || tileLayerRowsRevision_ != tileMapDocument_.revision()) return 0;
    if (objectLayerActive()) return activeTileLayer()->visible ? tileLayers_.active : 0U;
    // A tile selection is unambiguous only with a single visible source.
    AssetFormat::TileMapLayerId source = 0;
    for (const auto& layer : tileLayerRows_) {
        if (!layer.visible || layer.kind != AssetFormat::TileMapLayerKind::Object) continue;
        if (source) return 0;
        source = layer.id;
    }
    return source;
}

auto EditorWorkspaceState::tileObject(ObjectId id) const noexcept -> const TileObjectRow* {
    if (!id) return nullptr;
    const auto row = std::ranges::find(tileObjectRows_, id, &TileObjectRow::id);
    return row == tileObjectRows_.end() ? nullptr : &*row;
}

void EditorWorkspaceState::selectTileObject(ObjectId id) noexcept {
    tileLayers_.selectedObject = id;
    tileObjectPlacement_.reset();
    tileObjectRevealPending_ = id != 0U;
    tileObjectProjection_.reset();
    viewportViewModeRefreshPending_ = true;
}

Core::Status EditorWorkspaceState::rebuildTileObjects(PrimaryWindowUITreeUpdater& tree,
                                                      const AssetFormat::TileMapPayloadView& root) {
    tileObjectProjection_.reset();
    tileObjectPlacement_.reset();
    tileMapObjectCount_ = 0;
    const auto list = tileObjectList_.root;
    if (!objectLayerActive()) {
        tileLayers_.selectedObject = 0;
        tileObjectRevealPending_ = false;
        if (!tileObjectRows_.empty()) {
            if (auto status = tree.clearListViewDataSource(list); !status) return status;
            tileObjectRows_.clear();
        }
        return Core::success();
    }

    std::optional<AssetFormat::TileMapLayerPayloadView> active;
    for (Core::u16 i = 0; i < root.layerCount; ++i) {
        const auto layer = root.layerAt(i);
        if (!layer) return Core::failure(Core::CoreErrorCode::Internal, "Missing TileMap layer");
        tileMapObjectCount_ += layer->objectCount;
        if (layer->stableLayerId == tileLayers_.active) active = layer;
    }
    if (!active) return Core::failure(Core::CoreErrorCode::Internal, "Missing object layer");
    // Keep the ListView's borrowed labels and scroll position on geometry-only
    // changes. The map's payload and all of its string views expire on edit.
    bool rebind = tileObjectRows_.size() != active->objectCount;
    std::vector<TileObjectRow> rows;
    if (rebind) rows.reserve(active->objectCount);
    for (u32 i = 0; i < active->objectCount; ++i) {
        const auto object = active->objectAt(i);
        if (!object) return Core::failure(Core::CoreErrorCode::Internal, "Missing TileMap object");
        const auto archetype = object->findProperty("archetype");
        const auto value = archetype ? archetype->value : std::string_view{};
        const auto property = object->findProperty(NavigationDefaults.blockerPropertyKey);
        const auto navigation = !property ? NavigationProperty::Unset
            : property->value == NavigationDefaults.blockerPropertyValue ? NavigationProperty::Blocked
                                                                         : NavigationProperty::Custom;
        const TileObjectShape shape{object->kind, object->x, object->y, object->width, object->height};
        if (!rebind) {
            auto& old = tileObjectRows_[i];
            rebind = old.id != object->stableObjectId || old.visible != object->visible ||
                     old.shape.kind != shape.kind || old.name != object->name;
            if (!rebind) {
                old.shape = shape;
                old.archetype = value;
                old.navigation = navigation;
                continue;
            }
            rows.reserve(active->objectCount);
            rows.assign(tileObjectRows_.begin(), tileObjectRows_.begin() + i);
        }
        rows.push_back({.id = object->stableObjectId, .shape = shape, .visible = object->visible,
            .navigation = navigation,
            .name = std::string(object->name), .archetype = std::string(value),
            .label = std::format("{}{} #{}  {}", object->visible ? "" : "Hidden  ",
                shape.kind == ObjectKind::Point ? "Point" : "Rect", object->stableObjectId, object->name)});
    }
    if (rebind) {
        if (auto status = tree.clearListViewDataSource(list); !status) return status;
        tileObjectRows_ = std::move(rows);
        if (auto status = tree.setListViewDataSource(list, {
                .state = &tileObjectRows_,
                .itemCount = [](const void* state) noexcept -> u64 {
                    return static_cast<const std::vector<TileObjectRow>*>(state)->size();
                },
                .resolveItem = [](const void* state, u64 index, UI::UIListViewItemDescriptor& out) noexcept {
                    const auto& objects = *static_cast<const std::vector<TileObjectRow>*>(state);
                    if (index >= objects.size()) return false;
                    const auto& object = objects[index];
                    out = {.key = object.id, .label = object.label};
                    return true;
                },
            }); !status) return status;
        tileObjectRevealPending_ = true;
    }
    if (!tileObject(tileLayers_.selectedObject)) tileLayers_.selectedObject = 0;
    viewportViewModeRefreshPending_ = true;
    return Core::success();
}

Core::Status EditorWorkspaceState::refreshTileObjectUi(PrimaryWindowUITreeUpdater& tree) {
    if (!objectLayerActive()) return Core::success();
    const auto* row = tileObject(tileLayers_.selectedObject);
    if (!row) {
        if (auto status = tree.clearListViewSelection(tileObjectList_.root); !status) return status;
    } else if (tileObjectRevealPending_) {
        if (auto status = tree.setListViewSelectedIndex(tileObjectList_.root,
                static_cast<Core::usize>(row - tileObjectRows_.data())); !status) return status;
    }
    if (!inspectorFieldIsBeingEdited(tileObjectName_)) {
        if (auto status = tree.setText(tileObjectName_, row ? std::string_view(row->name) : std::string_view{});
            !status) return status;
    }
    if (!inspectorFieldIsBeingEdited(tileObjectArchetype_)) {
        if (auto status = tree.setText(tileObjectArchetype_, row ? std::string_view(row->archetype) : std::string_view{});
            !status) return status;
    }
    const auto blockerLabel = !row || tileObjectPlacement_ ? "Select a rectangle"
        : row->navigation == NavigationProperty::Blocked ? "Clear blocker"
        : row->navigation == NavigationProperty::Custom ? "Custom value"
        : row->shape.kind == ObjectKind::Rectangle ? "Mark as blocker" : "Rectangle only";
    if (auto status = tree.setText(tileObjectBlockerButton_, blockerLabel); !status) return status;
    if (auto status = tree.setText(toggleTileObjectButton_, row && !row->visible ? "Show" : "Hide"); !status) return status;
    if (auto status = tree.setText(tilePointButton_, tileObjectPlacement_ == ObjectKind::Point ? "Cancel" : "+ Point");
        !status) return status;
    return tree.setText(tileRectangleButton_, tileObjectPlacement_ == ObjectKind::Rectangle ? "Cancel" : "+ Rectangle");
}

Core::Status EditorWorkspaceState::editTileObject(PrimaryWindowUITreeUpdater& tree, EditorCommand command) {
    if (command == EditorCommand::PlaceTilePoint || command == EditorCommand::PlaceTileRectangle) {
        const auto kind = command == EditorCommand::PlaceTilePoint ? ObjectKind::Point : ObjectKind::Rectangle;
        if (tileObjectPlacement_ == kind) tileObjectPlacement_.reset();
        else tileObjectPlacement_ = kind;
        tileStroke_ = {};
        hoveredTileCell_.reset();
        tileObjectProjection_.reset();
        viewportViewModeRefreshPending_ = true;
        return Core::success();
    }
    const auto id = tileLayers_.selectedObject;
    if (command == EditorCommand::DeleteTileObject) return tileMapDocument_.eraseObject(tileLayers_.active, id);
    auto map = tileMapDocument_.snapshot();
    if (!map) return Core::failure(std::move(map.error()));
    auto* object = findObject(*map, tileLayers_.active, id);
    if (!object) return Core::failure(Editor::EditorErrorCode::ObjectNotFound, "Select an object first");
    if (command == EditorCommand::ToggleTileObject) {
        object->visible = !object->visible;
    } else if (command == EditorCommand::ToggleTileObjectBlocker) {
        auto& properties = object->properties;
        const auto found = std::ranges::find(properties, NavigationDefaults.blockerPropertyKey,
                                             &Editor::TileMapAuthoringProperty::key);
        // Never overwrite an imported game-specific value. An invalid marker
        // on an imported point can be cleared, but cannot be added here.
        if (found == properties.end() && object->kind == ObjectKind::Rectangle) {
            properties.push_back({.key = std::string(NavigationDefaults.blockerPropertyKey),
                                  .value = std::string(NavigationDefaults.blockerPropertyValue)});
        } else if (found != properties.end() && found->value == NavigationDefaults.blockerPropertyValue) {
            properties.erase(found);
        } else {
            return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
                                 "Select a rectangle without a custom navigation value");
        }
    } else {
        const bool name = command == EditorCommand::RenameTileObject;
        auto text = tree.text(name ? tileObjectName_ : tileObjectArchetype_);
        if (!text) return Core::failure(std::move(text.error()));
        if (text->size() > AssetFormat::TileMapWire::MaxStringBytes ||
            text->find_first_not_of(' ') == std::string_view::npos ||
            std::ranges::any_of(*text, [](unsigned char c) { return c < 0x20U || c == 0x7FU; })) {
            return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
                                 "Enter a non-blank, single-line value of at most 1024 UTF-8 bytes");
        }
        if (name) {
            object->name = *text;
        } else {
            auto& properties = object->properties;
            auto found = std::ranges::find(properties, "archetype", &Editor::TileMapAuthoringProperty::key);
            if (found != properties.end()) found->value = *text;
            else properties.push_back({.key = "archetype", .value = std::string(*text)});
        }
    }
    return tileMapDocument_.replace(*map);
}

bool EditorWorkspaceState::beginTileObjectStroke(Platform::PointerId pointer, UI::UILogicalPoint position) noexcept {
    if (!authoringEnabled() || viewportToolMode_ != ViewportToolMode::Select || !activeTileLayer()->visible ||
        tileLayerRowsRevision_ != tileMapDocument_.revision() || tileStroke_.captured ||
        viewportNavigationDrag_.captured || viewportGizmo_.captured || viewportMarquee_.captured) return false;
    const auto world = unprojectViewportPoint2D(position);
    if (!world) return false;
    hoveredTileCell_ = viewportTileCellAtPosition(position);
    TileObjectDrag drag{.start = position, .current = position};
    const auto* selected = tileObject(tileLayers_.selectedObject);
    if (tileObjectPlacement_) {
        if (activeTileLayer()->locked || !hoveredTileCell_) return false;
    } else {
        if (selected && selected->visible && !activeTileLayer()->locked && selected->shape.kind == ObjectKind::Rectangle) {
            const auto& s = selected->shape;
            const auto corner = projectViewportWorldPoint({s.x + s.width, s.y + s.height, 0.0F});
            if (nearMarker(position, corner.screen, 7.0F)) {
                drag.id = selected->id;
                drag.resize = true;
            }
        }
        // Match paint order. Inverse projection tests the true rectangle even
        // when it is a diamond on screen. Points have a zoom-independent hit area.
        for (auto it = tileObjectRows_.rbegin(); !drag.id && it != tileObjectRows_.rend(); ++it) {
            if (!it->visible) continue;
            const auto& s = it->shape;
            const bool hit = s.kind == ObjectKind::Point
                ? nearMarker(position, projectViewportWorldPoint({s.x, s.y, 0.0F}).screen, 9.0F)
                : world->x >= s.x && world->x <= s.x + s.width && world->y >= s.y && world->y <= s.y + s.height;
            if (hit) drag.id = it->id;
        }
    }
    tileStroke_ = {.gesture = TileGesture::Object, .pointer = pointer,
        .layerId = tileLayers_.active, .revision = tileMapDocument_.revision(),
        .anchorX = hoveredTileCell_ ? hoveredTileCell_->x : 0U,
        .anchorY = hoveredTileCell_ ? hoveredTileCell_->y : 0U,
        .captured = true, .object = drag};
    return true;
}

std::optional<TileObjectShape> EditorWorkspaceState::tileObjectPreview() const noexcept {
    const auto& stroke = tileStroke_;
    const float step = tileMapCellSize_;
    if (tileObjectPlacement_) {
        // A later hover in the same input batch must not move the release.
        const auto cell = stroke.captured ? viewportTileCellAtPosition(stroke.object.current) : hoveredTileCell_;
        if (!cell) return std::nullopt;
        const auto x = cell->x, y = cell->y;
        if (*tileObjectPlacement_ == ObjectKind::Point) {
            return TileObjectShape{ObjectKind::Point, (static_cast<float>(x) + 0.5F) * step,
                                   (static_cast<float>(y) + 0.5F) * step};
        }
        const auto x0 = stroke.captured ? stroke.anchorX : x;
        const auto y0 = stroke.captured ? stroke.anchorY : y;
        const auto [left, right] = (std::minmax)(x0, x);
        const auto [bottom, top] = (std::minmax)(y0, y);
        return TileObjectShape{ObjectKind::Rectangle, static_cast<float>(left) * step, static_cast<float>(bottom) * step,
                               static_cast<float>(right - left + 1U) * step, static_cast<float>(top - bottom + 1U) * step};
    }
    if (!stroke.captured || activeTileLayer()->locked) return std::nullopt;
    const auto& drag = stroke.object;
    const auto* row = tileObject(drag.id);
    const auto& rect = viewportLogicalRect_;
    if (!row || drag.current.x < rect.x || drag.current.x >= rect.x + rect.width ||
        drag.current.y < rect.y || drag.current.y >= rect.y + rect.height) return std::nullopt;
    if (nearMarker(drag.start, drag.current, 3.0F)) return row->shape;
    const auto from = unprojectViewportPoint2D(drag.start);
    const auto to = unprojectViewportPoint2D(drag.current);
    if (!from || !to) return std::nullopt;
    const auto delta = [step, fine = drag.fine](float d) { return fine ? d : std::round(d / step) * step; };
    auto shape = row->shape;
    (drag.resize ? shape.width : shape.x) += delta(to->x - from->x);
    (drag.resize ? shape.height : shape.y) += delta(to->y - from->y);
    return shape;
}

namespace {
bool fitsMap(const TileObjectShape& s, float width, float height) noexcept {
    if (!std::isfinite(s.x) || !std::isfinite(s.y) || !std::isfinite(s.width) || !std::isfinite(s.height) ||
        s.x < 0.0F || s.y < 0.0F) return false;
    if (s.kind == ObjectKind::Point) return s.x < width && s.y < height;
    // A rectangle ending on the last cell can differ from widthCells * step
    // by a rounding unit when its origin and extent were multiplied separately.
    return s.width > 0.0F && s.height > 0.0F && s.x < width && s.y < height &&
           s.x + s.width <= std::nextafter(width, std::numeric_limits<float>::infinity()) &&
           s.y + s.height <= std::nextafter(height, std::numeric_limits<float>::infinity());
}
} // namespace

Core::Status EditorWorkspaceState::processTileObjectStroke(PrimaryWindowUITreeUpdater& tree) {
    const bool sameLayer = objectLayerActive() && tileStroke_.layerId == tileLayers_.active &&
                           tileStroke_.revision == tileMapDocument_.revision();
    if (tileStroke_.cancelRequested || !sameLayer || !authoringEnabled() || !activeTileLayer()->visible) {
        tileStroke_ = {};
        selectTileObject(tileLayers_.selectedObject);
        return refreshAuthoringUi(tree);
    }
    if (!tileStroke_.commitRequested) return Core::success();
    const auto candidate = tileObjectPreview();
    const auto drag = std::exchange(tileStroke_, {}).object;
    const bool creating = tileObjectPlacement_.has_value();
    const auto* source = tileObject(drag.id);
    if (!creating) selectTileObject(drag.id);
    if (activeTileLayer()->locked || (!creating && (!source || candidate == source->shape))) {
        return refreshAuthoringUi(tree);
    }
    if (!candidate || !fitsMap(*candidate, static_cast<float>(tileMapWidthCells_) * tileMapCellSize_,
                               static_cast<float>(tileMapHeightCells_) * tileMapCellSize_)) {
        authoringFeedback_ = "Keep the entire object inside the map with a positive rectangle size.";
        return refreshAuthoringUi(tree);
    }
    auto map = tileMapDocument_.snapshot();
    if (!map) return Core::failure(std::move(map.error()));
    const auto id = creating ? nextObjectId(*map) : drag.id;
    const bool point = candidate->kind == ObjectKind::Point;
    if (creating) {
        if (!id || tileMapObjectCount_ >= tileMapDocument_.config().objectCapacity) {
            selectTileObject(tileLayers_.selectedObject);
            authoringFeedback_ = "Object limit reached. Map unchanged.";
            return refreshAuthoringUi(tree);
        }
        auto layer = std::ranges::find(map->layers, tileLayers_.active, &Editor::TileMapAuthoringLayer::stableLayerId);
        if (layer == map->layers.end()) return Core::failure(Core::CoreErrorCode::Internal, "Missing object layer");
        layer->objects.push_back({.stableObjectId = id, .kind = candidate->kind,
            .name = std::format("{} {}", point ? "Point" : "Rectangle", id),
            .properties = {{.key = "archetype", .value = point ? "player" : "crate"}}});
    }
    auto* object = findObject(*map, tileLayers_.active, id);
    if (!object) return Core::failure(Core::CoreErrorCode::Internal, "Missing TileMap object");
    object->x = candidate->x;
    object->y = candidate->y;
    object->width = candidate->width;
    object->height = candidate->height;
    const auto* label = creating ? (point ? "Add point" : "Add rectangle") :
                        drag.resize ? "Resize object" : "Move object";
    stageActiveDocumentHistoryLabel(label);
    if (auto commit = tileMapDocument_.replace(*map); !commit) {
        tileMapDocument_.clearPendingHistoryLabel();
        if (commit.error().code == Core::CoreErrorCode::OutOfMemory ||
            commit.error().code == Core::CoreErrorCode::Internal) return commit;
        if (auto feedback = reportAuthoringFailure("Object unchanged. ", commit.error()); !feedback) return feedback;
    } else {
        selectTileObject(id);
        ++counters_.authoringEdits;
        ++counters_.tileMapEdits;
        if (auto status = validateRuntimePreview(); !status) return status;
        authoringFeedback_ = std::format("{} #{}", label, id);
        if (auto status = stageUndoableFeedback(); !status) return status;
    }
    return refreshAuthoringUi(tree);
}

Core::Status EditorWorkspaceState::updateTileObjectOverlay(PrimaryWindowUITreeUpdater& tree) try {
    auto& commands = tileObjectCanvas_;
    const auto& rect = viewportLogicalRect_;
    if (!objectLayerActive() || !activeTileLayer()->visible || (!tileObjectPlacement_ && tileObjectRows_.empty()) ||
        rect.width <= 0.0F || rect.height <= 0.0F || !previewWorld_ || !previewWorld_->worldTransform(previewCamera2D_)) {
        tileObjectProjection_.reset();
        if (commands.empty()) return Core::success();
        commands.clear();
        return tree.setCanvasCommands(tileObjectOverlay_, {});
    }
    const auto project = [&](float x, float y) {
        const auto p = projectViewportWorldPoint({x, y, 0.0F}).screen;
        return UI::UILogicalPoint{p.x - rect.x, p.y - rect.y};
    };
    // Map edits invalidate this in rebuildTileObjects. During a gesture only
    // the resulting shape matters, even if the pointer moved within a cell.
    const TileObjectProjection projection{
        .basis = {project(0, 0), project(1, 0), project(0, 1)},
        .preview = tileObjectPreview(),
        .selected = tileStroke_.captured ? tileStroke_.object.id : tileLayers_.selectedObject,
        .replaced = tileStroke_.object.id,
    };
    if (tileObjectProjection_ == projection) return Core::success();
    commands.clear();
    commands.reserve((tileObjectRows_.size() + 1U) * 4U + 2U);
    const auto draw = [&](const TileObjectShape& shape, UI::UIStraightSrgba8Color color, bool selected) {
        const auto a = project(shape.x, shape.y);
        if (!std::isfinite(a.x) || !std::isfinite(a.y)) return;
        if (shape.kind == ObjectKind::Point) {
            const float r = selected ? 8.0F : 6.0F;
            commands.push_back(UI::makeCanvasEllipse({a.x - r, a.y - r, 2 * r, 2 * r}, color, 2.0F));
            commands.push_back(UI::makeCanvasEllipse({a.x - 2, a.y - 2, 4, 4}, color));
            return;
        }
        const auto right = shape.x + shape.width, top = shape.y + shape.height;
        const std::array corners{a, project(right, shape.y), project(right, top), project(shape.x, top)};
        for (const auto& p : corners) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
        }
        for (Core::usize i = 0; i < corners.size(); ++i) {
            const auto& from = corners[i];
            const auto& to = corners[(i + 1U) % corners.size()];
            if (!nearMarker(from, to, 0.001F))
                commands.push_back(UI::makeCanvasLine(from, to, selected ? 2.5F : 1.5F, color));
        }
        if (selected && !activeTileLayer()->locked) {
            commands.push_back({.bounds = {corners[2].x - 4, corners[2].y - 4, 8, 8}, .color = color});
        }
    };
    const auto& preview = projection.preview;
    const auto normal = activeTileLayer()->locked ? UI::rgb(0xA8B4C0, 215) : UI::rgb(0x8BE8CC, 235);
    for (const auto& row : tileObjectRows_) {
        if (!row.visible || (preview && row.id == projection.replaced)) continue;
        const bool selected = row.id == projection.selected;
        draw(row.shape, selected ? UI::rgb(0x80BFFF, 255) : normal, selected);
    }
    if (preview) {
        const bool valid = fitsMap(*preview, static_cast<float>(tileMapWidthCells_) * tileMapCellSize_,
                                   static_cast<float>(tileMapHeightCells_) * tileMapCellSize_);
        draw(*preview, valid ? UI::rgb(0x80BFFF, 255) : UI::rgb(0xFFB444, 255), true);
    }
    if (auto status = tree.setCanvasCommands(tileObjectOverlay_, commands); !status) return status;
    tileObjectProjection_ = projection;
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "TileMap object overlay allocation failed");
}

} // namespace Tina::EditorApp::WorkspaceInternal
