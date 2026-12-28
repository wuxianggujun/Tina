#include "EditorWorkspaceState.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {

InspectorTarget EditorWorkspaceState::inspectorTarget() const noexcept
{
    const auto* tab = documentTabs_.activeTab();
    return {tab ? tab->key : Editor::EditorDocumentKey{}, activeDocumentRevision(),
            viewportSelectionRevision_, stableEntityIdForHierarchyItem(selectionKey_), counters_.projectSwitches,
            counters_.documentTabSwitches};
}

Core::Status EditorWorkspaceState::bindInspectorDrag(UiBuildContext& ui, UI::UINodeId node,
    Core::usize index)
{
    using Kind = UI::UIRoutedPointerEventKind;
    constexpr std::array kinds{Kind::ButtonDown, Kind::Move, Kind::ButtonUp, Kind::PointerCancel};
    for (Core::usize i = 0; i < kinds.size(); ++i) {
        auto token = ui.tree.addRoutedPointerListener(
            {.node = node, .kind = kinds[i], .phases = UI::UIEventPhaseMask::Target},
            UI::UIRoutedPointerCallback{[this, index](UI::UIRoutedPointerEvent& event) noexcept {
                routeInspectorDrag(event, index);
            }});
        if (!token) return Core::failure(std::move(token.error()));
        inspectorTools_.listeners[index][i] = std::move(*token);
    }
    return Core::success();
}

void EditorWorkspaceState::routeInspectorDrag(UI::UIRoutedPointerEvent& event, Core::usize index) noexcept
{
    using Kind = UI::UIRoutedPointerEventKind;
    const auto& input = event.input();
    auto& tools = inspectorTools_;
    auto& drag = tools.gesture;
    if (input.kind == Kind::ButtonDown) {
        if (input.button != Platform::PointerButton::Primary || drag || !authoringEnabled() ||
            assetInspectorActive_ || !sceneDocumentActive() || tileMapEditingContext() ||
            !std::isfinite(input.position.x) || !std::isfinite(input.position.y)) return;
        const auto target = inspectorTarget();
        if (!target.entity) return;
        const bool axis = index < tools.AxisCount;
        if (axis ? !tools.values[index] : !tools.sprite.editable) return;
        drag.emplace(InspectorGesture{.target = target, .catalog = tools.catalog, .pointer = input.pointer,
            .start = input.position, .current = input.position, .index = index,
            .initial = axis ? *tools.values[index] : 0.0F,
            .region = tools.sprite.value, .pivot = tools.sprite.pivotMode});
        event.capturePointer();
    } else {
        if (!drag || drag->index != index || input.pointer != drag->pointer || drag->released) return;
        if (input.kind == Kind::ButtonUp && input.button != Platform::PointerButton::Primary) return;
        if (input.kind == Kind::PointerCancel || !std::isfinite(input.position.x) || !std::isfinite(input.position.y)) {
            drag->cancelled = true;
        } else {
            drag->needsPreview |= drag->current != input.position;
            drag->current = input.position;
            if (input.kind == Kind::ButtonUp) {
                drag->released = true;
                event.releasePointerCapture();
            }
        }
    }
    event.consumeInputTransition();
    event.preventDefaultAction();
}

Core::Status EditorWorkspaceState::processInspectorTools(PrimaryWindowUITreeUpdater& tree)
{
    auto& tools = inspectorTools_;
    auto request = std::exchange(tools.request, std::nullopt);
    auto& a = tools.assets;
    std::optional<u64> activatedKey;
    if (assetInspectorActive_ && a.owner) {
        auto activation = tree.takeListViewActivation(inspectorDependencyList_);
        if (!activation) return Core::failure(std::move(activation.error()));
        auto selection = tree.listViewSelection(inspectorDependencyList_);
        if (!selection) return Core::failure(std::move(selection.error()));
        const bool enabled = authoringEnabled() && !pendingProjectSwitch_ && !projectBrowserUiRefreshPending_;
        const bool canImport = enabled && activeProjectWorkspace_ && !projectCatalogOperationPending() &&
                               !previewAssetBindingsRefreshPending_;
        if (auto s = tree.setEnabled(a.reimport, canImport); !s) return s;
        if (auto s = tree.setEnabled(a.changeStorage, canImport); !s) return s;
        if (a.textureVisible) {
            for (const auto field : {a.filter, a.wrap, a.color, a.compression, a.mips, a.columns,
                                     a.rowsInput, a.apply, a.revert}) {
                if (auto s = tree.setEnabled(field, canImport); !s) return s;
            }
        }
        if (auto s = tree.setEnabled(a.toggleReferences, enabled); !s) return s;
        if (auto s = tree.setEnabled(a.locate, enabled && selection->hasValue()); !s) return s;
        if (!request && activation->hasValue() && *activation == *selection) {
            activatedKey = activation->key;
            request = InspectorToolRequest{InspectorToolAction::Locate, a.owner, a.catalog, a.scene};
        }
    }
    if (tools.gesture) return processInspectorDrag(tree);
    if (!request || pendingEditorCommand_ || request->catalog != tools.catalog) return Core::success();
    if (request->action != InspectorToolAction::TogglePivotMode && request->action != InspectorToolAction::ResetRegion &&
        request->action != InspectorToolAction::CenterPivot) {
        return processAssetTool(tree, *request, activatedKey);
    }
    auto& sprite = tools.sprite;
    if (request->target != inspectorTarget() || assetInspectorActive_ || !authoringEnabled() ||
        !sprite.editable || !sceneDocumentActive() || workspaceMode_ != WorkspaceMode::World2D) return Core::success();
    if (request->action == InspectorToolAction::TogglePivotMode) {
        sprite.pivotMode = !sprite.pivotMode;
        if (auto s = tree.setText(sprite.mode, sprite.pivotMode ? "Edit region" : "Edit pivot"); !s) return s;
        return paintSpriteRegion(tree, sprite.value);
    }
    SpriteRegion value = sprite.value;
    if (request->action == InspectorToolAction::CenterPivot) {
        value.pivotX = value.pivotY = 0.5F;
        return commitSpriteRegion(tree, value, true);
    }
    value.left = value.top = 0.0F;
    value.right = value.bottom = 1.0F;
    return commitSpriteRegion(tree, value, false);
}

Core::Status EditorWorkspaceState::processInspectorDrag(PrimaryWindowUITreeUpdater& tree)
{
    auto& tools = inspectorTools_;
    auto& drag = *tools.gesture;
    const auto index = drag.index;
    const bool axis = index < tools.AxisCount;
    const auto cancel = [&]() -> Core::Status {
        const bool restore = drag.changed;
        tools.gesture.reset();
        if (!restore) return Core::success();
        return axis ? publishInspector(tree, selectionKey_) : refreshNodePropertySectionsUi(tree);
    };
    if (drag.cancelled || pendingEditorCommand_ || drag.target != inspectorTarget() ||
        drag.catalog != tools.catalog || assetInspectorActive_ || !authoringEnabled() ||
        !sceneDocumentActive() || tileMapEditingContext() || pendingProjectSwitch_ ||
        inspectorFieldEdit_.field.hasValue()) return cancel();
    if (!drag.released && !std::exchange(drag.needsPreview, false)) return Core::success();
    if (axis) {
        if (!tools.values[index] || *tools.values[index] != drag.initial) return cancel();
        const float delta = drag.current.x - drag.start.x;
        if (!drag.changed && std::abs(delta) < 3.0F) return drag.released ? cancel() : Core::success();
        const float step = index < 3U ? 0.05F : index < 6U ? 0.5F : 0.01F;
        const float value = drag.initial + delta * step;
        if (!std::isfinite(value)) return cancel();
        if (!drag.released) {
            auto text = formatEditorNumber(value);
            if (!text) return Core::failure(std::move(text.error()));
            drag.changed = true;
            return tree.setText(tools.fields[index], text->view());
        }
        if (!inspectorTransformValueDiffers(drag.initial, value)) return cancel();
        // Patch only the dragged axis. Mixed values and unrounded components
        // on the other axes must survive exactly as they were authored.
        constexpr std::array members{
            &InspectorTransformInput::positionX, &InspectorTransformInput::positionY, &InspectorTransformInput::positionZ,
            &InspectorTransformInput::rotationX, &InspectorTransformInput::rotationY, &InspectorTransformInput::rotationZ,
            &InspectorTransformInput::scaleX, &InspectorTransformInput::scaleY, &InspectorTransformInput::scaleZ};
        tools.gesture.reset();
        auto& patch = inspectorDragInput_.emplace();
        patch.*members[index] = value;
        queueEditorCommand(EditorCommand::ApplyTransform);
        return Core::success();
    }

    const auto& sprite = tools.sprite;
    if (!sprite.editable || sprite.value != drag.region) return cancel();
    const auto bounds = tree.committedLayoutRect(sprite.canvas);
    if (!bounds || bounds->width <= 0.0F || bounds->height <= 0.0F) return cancel();
    if (drag.canvas.width == 0.0F) drag.canvas = *bounds;
    if (drag.canvas != *bounds) return cancel();
    const auto normalize = [&](UI::UILogicalPoint p) {
        return UI::UILogicalPoint{(p.x - bounds->x - sprite.imageRect.x) / sprite.imageRect.width,
                                  (p.y - bounds->y - sprite.imageRect.y) / sprite.imageRect.height};
    };
    const auto start = normalize(drag.start);
    const auto end = normalize(drag.current);
    if (start.x < 0.0F || start.x > 1.0F || start.y < 0.0F || start.y > 1.0F) return cancel();
    auto value = drag.region;
    if (drag.pivot) {
        if (start.x < value.left || start.x > value.right || start.y < value.top || start.y > value.bottom) {
            return cancel();
        }
        const float x = std::clamp((end.x - value.left) / (value.right - value.left), 0.0F, 1.0F);
        const float y = std::clamp((end.y - value.top) / (value.bottom - value.top), 0.0F, 1.0F);
        // The source uses top-left UVs and the scene uses a bottom-left pivot.
        value.pivotX = sprite.flipX ? 1.0F - x : x;
        value.pivotY = sprite.flipY ? y : 1.0F - y;
    } else {
        const auto snap = [](float uv, u32 size) {
            const auto pixels = static_cast<float>(size);
            return std::round(std::clamp(uv, 0.0F, 1.0F) * pixels) / pixels;
        };
        const auto extent = sprite.image.texturePixelExtent;
        value.left = snap((std::min)(start.x, end.x), extent.width);
        value.top = snap((std::min)(start.y, end.y), extent.height);
        value.right = snap((std::max)(start.x, end.x), extent.width);
        value.bottom = snap((std::max)(start.y, end.y), extent.height);
        if (value.left >= value.right || value.top >= value.bottom) {
            if (drag.released) return cancel();
            return drag.changed ? paintSpriteRegion(tree, drag.region) : Core::success();
        }
    }
    if (!drag.released) {
        drag.changed = true;
        return paintSpriteRegion(tree, value);
    }
    const bool pivot = drag.pivot;
    tools.gesture.reset();
    return commitSpriteRegion(tree, value, pivot);
}

Core::Status EditorWorkspaceState::commitSpriteRegion(PrimaryWindowUITreeUpdater& tree,
    SpriteRegion value, bool pivot)
{
    if (value == inspectorTools_.sprite.value) return paintSpriteRegion(tree, value);
    auto& patch = inspectorRegionInput_.emplace();
    if (pivot) {
        patch.pivotX = value.pivotX;
        patch.pivotY = value.pivotY;
    } else {
        patch.uvU0 = value.left;
        patch.uvV0 = value.top;
        patch.uvU1 = value.right;
        patch.uvV1 = value.bottom;
    }
    queueEditorCommand(EditorCommand::NodeApplySprite);
    return Core::success();
}

} // namespace Tina::EditorApp::WorkspaceInternal
