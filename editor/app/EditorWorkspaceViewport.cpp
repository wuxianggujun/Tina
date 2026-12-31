#include "EditorWorkspaceState.hpp"
#include <tina/core/base/Types.hpp>

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::resetViewportInteractionState() noexcept -> void{
    hierarchyClick_.reset();
    projectAssetClick_.reset();
    outputClick_.reset();
    if (viewportTransformGizmo_.snapshot().dragging()) {
        (void)viewportTransformGizmo_.cancelDrag(ViewportPrimaryPointerToken);
    }
    viewportGizmo_ = {};
    viewportNavigationDrag_ = {};
    viewportMarquee_ = {};
    tileStroke_ = {};
    tileRegion_ = {};
    tileObjectPlacement_.reset();
    tileObjectProjection_.reset();
    hoveredTileCell_.reset();
    if (viewportSelectedEntityCount_ != 0U) {
        ++viewportSelectionRevision_;
    }
    viewportSelectedEntityCount_ = 0;
    viewportPreselectionStableId_ = 0U;
    viewportContextClick_ = {};
    pendingViewportContextMenuOpen_ = false;
    preserveViewportSelectionOnHierarchyPublish_ = false;
    pendingViewportNavigationCount_ = 0;
    viewportNavigationQueueOverflowed_ = false;
    pendingGizmoOrientationToggle_ = false;
    pendingGizmoSnapToggle_ = false;
    pendingMarqueeSelectionMode_.reset();
}

auto EditorWorkspaceState::queueViewportToolMode(ViewportToolMode mode) noexcept -> void{
    pendingViewportToolMode_ = mode;
}

auto EditorWorkspaceState::registerViewportPointerListeners(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    const auto registerListener = [&](u32 index, UI::UIRoutedPointerEventKind kind,
                                      UI::UIRoutedPointerCallback callback) -> Tina::Core::Status {
        auto listener = tree.addRoutedPointerListener(
            {
                .node = viewportPreviewLayer_,
                .kind = kind,
                .phases = UI::UIEventPhaseMask::Target,
            },
            std::move(callback));
        if (!listener) {
            return Tina::Core::failure(std::move(listener.error()));
        }
        viewportPointerListeners_[index] = std::move(*listener);
        return Tina::Core::success();
    };

    if (auto status = registerListener(
            0, UI::UIRoutedPointerEventKind::ButtonDown,
            UI::UIRoutedPointerCallback{[this](UI::UIRoutedPointerEvent& event) noexcept {
                handleViewportPointerDown(event);
            }});
        !status) {
        return status;
    }
    if (auto status = registerListener(
            1, UI::UIRoutedPointerEventKind::Move,
            UI::UIRoutedPointerCallback{[this](UI::UIRoutedPointerEvent& event) noexcept {
                handleViewportPointerMove(event);
            }});
        !status) {
        return status;
    }
    if (auto status = registerListener(
            2, UI::UIRoutedPointerEventKind::ButtonUp,
            UI::UIRoutedPointerCallback{[this](UI::UIRoutedPointerEvent& event) noexcept {
                handleViewportPointerUp(event);
            }});
        !status) {
        return status;
    }
    if (auto status = registerListener(
            3, UI::UIRoutedPointerEventKind::PointerCancel,
            UI::UIRoutedPointerCallback{[this](UI::UIRoutedPointerEvent& event) noexcept {
                handleViewportPointerCancel(event);
            }});
        !status) {
        return status;
    }
    return registerListener(
        4, UI::UIRoutedPointerEventKind::Wheel,
        UI::UIRoutedPointerCallback{[this](UI::UIRoutedPointerEvent& event) noexcept {
            handleViewportPointerWheel(event);
        }});
}

auto EditorWorkspaceState::viewportNavigationConfig() noexcept -> Tina::Editor::EditorViewportNavigationConfig{
    Tina::Editor::EditorViewportNavigationConfig config{};
    config.twoDWorldUnitsPerPixelAtZoomOne = 0.01F;
    config.minimumTwoDZoom = 0.25F;
    config.maximumTwoDZoom = 4.0F;
    config.minimumThreeDDistance = 0.5F;
    config.maximumThreeDDistance = 128.0F;
    return config;
}

auto EditorWorkspaceState::ensureViewportNavigation() -> Tina::Core::Status{
    if (viewportNavigation_.has_value()) {
        return Tina::Core::success();
    }
    auto navigation = Tina::Editor::EditorViewportNavigation::Create(
        viewportNavigationConfig(),
        viewport2DSessionState_, viewport3DSessionState_);
    if (!navigation) {
        return Tina::Core::failure(std::move(navigation.error()));
    }
    viewportNavigation_.emplace(std::move(*navigation));
    viewport2DSessionState_ = viewportNavigation_->twoD();
    viewport3DSessionState_ = viewportNavigation_->threeD();
    if (!viewport2DNavigationInitialized_) {
        viewport2DFrameAllState_ = viewport2DSessionState_;
    }
    if (!viewport3DNavigationInitialized_) {
        viewport3DFrameAllState_ = viewport3DSessionState_;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::viewportOrbitRotation(
    float yawRadians, float pitchRadians) noexcept -> Tina::Math::Quaternion{
    const float halfYaw = yawRadians * 0.5F;
    const float halfPitch = -pitchRadians * 0.5F;
    const Tina::Math::Quaternion yaw{
        .y = std::sin(halfYaw),
        .w = std::cos(halfYaw),
    };
    const Tina::Math::Quaternion pitch{
        .x = std::sin(halfPitch),
        .w = std::cos(halfPitch),
    };
    return Tina::Math::normalized(yaw * pitch);
}

auto EditorWorkspaceState::syncViewportZoomFromNavigation() noexcept -> void{
    if (!viewportNavigation_.has_value()) {
        return;
    }
    if (workspaceMode_ == WorkspaceMode::World2D) {
        viewportZoomPercent_ =
            std::clamp(viewportNavigation_->twoD().zoom * 100.0F, 25.0F, 400.0F);
    } else {
        const float referenceDistance =
            (std::max)(viewport3DFrameAllState_.distance, 0.5F);
        viewportZoomPercent_ = std::clamp(
            referenceDistance * 100.0F /
                viewportNavigation_->threeD().distance,
            25.0F, 400.0F);
    }
    counters_.viewportZoomPercent = viewportZoomPercent_;
}

auto EditorWorkspaceState::persistViewportNavigationState() noexcept -> void{
    if (!viewportNavigation_.has_value()) {
        return;
    }
    if (workspaceMode_ == WorkspaceMode::World2D) {
        viewport2DSessionState_ = viewportNavigation_->twoD();
    } else {
        viewport3DSessionState_ = viewportNavigation_->threeD();
    }
}

auto EditorWorkspaceState::applyViewportNavigationToPreview() -> Tina::Core::Status{
    if (playSessionActive() && workspaceMode_ == WorkspaceMode::World3D) return Tina::Core::success();
    if (!previewWorld_.has_value()) {
        return Tina::Core::success();
    }
    if (auto status = ensureViewportNavigation(); !status) {
        return status;
    }
    Tina::Scene::EntityId camera{};
    Tina::Scene::LocalTransform transform{};
    if (workspaceMode_ == WorkspaceMode::World2D) {
        camera = previewCamera2D_;
        if (!camera.hasValue()) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor viewport navigation has no independent Camera2D");
        }
        const Tina::Scene::LocalTransform* current =
            previewWorld_->localTransform(camera);
        if (current == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor viewport navigation cannot resolve Camera2D transform");
        }
        transform = *current;
        const auto projection = viewportProjection2D();
        const auto center = viewportNavigation_->twoD().center;
        const auto world = projection.isometric
            ? projection.isometric->unproject({center.x, center.y}, transform.position.z)
            : Tina::Render::IsometricGridPoint2D{center.x, center.y, transform.position.z};
        transform.position.x = world.x;
        transform.position.y = world.y;
        // Look-through keeps the authored Camera2D rotation; the editor pan
        // session is otherwise axis-aligned in its render plane.
        if (!cameraPreviewActive_) {
            transform.rotation = {};
        }
    } else {
        camera = previewCamera3D_;
        if (!camera.hasValue()) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor viewport navigation has no independent Camera3D");
        }
        const Tina::Scene::LocalTransform* current =
            previewWorld_->localTransform(camera);
        if (current == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor viewport navigation cannot resolve Camera3D transform");
        }
        transform = *current;
        const auto& navigation = viewportNavigation_->threeD();
        const float cosinePitch = std::cos(navigation.pitchRadians);
        transform.position = {
            .x = navigation.target.x +
                 std::sin(navigation.yawRadians) * cosinePitch *
                     navigation.distance,
            .y = navigation.target.y +
                 std::sin(navigation.pitchRadians) * navigation.distance,
            .z = navigation.target.z +
                 std::cos(navigation.yawRadians) * cosinePitch *
                     navigation.distance,
        };
        transform.rotation = viewportOrbitRotation(
            navigation.yawRadians, navigation.pitchRadians);
    }
    if (auto status = previewWorld_->setLocalTransform(camera, transform); !status) {
        return status;
    }
    if (auto status = previewWorld_->updateWorldTransforms(); !status) {
        return status;
    }
    syncViewportZoomFromNavigation();
    persistViewportNavigationState();
    return Tina::Core::success();
}

auto EditorWorkspaceState::initializeOrApplyViewportNavigation() -> Tina::Core::Status{
    if (playSessionActive() && workspaceMode_ == WorkspaceMode::World3D) return Tina::Core::success();
    if (auto status = ensureViewportNavigation(); !status) {
        return status;
    }
    if (!previewWorld_.has_value()) {
        return Tina::Core::success();
    }
    auto twoD = viewportNavigation_->twoD();
    auto threeD = viewportNavigation_->threeD();
    bool initialize = false;
    if (workspaceMode_ == WorkspaceMode::World2D &&
        !viewport2DNavigationInitialized_) {
        const Tina::Scene::WorldTransform* camera =
            previewWorld_->worldTransform(previewCamera2D_);
        if (camera == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor could not initialize Camera2D navigation");
        }
        const auto center = viewportProjection2D().projectPoint(
            {camera->position.x, camera->position.y, camera->position.z});
        twoD.center = {.x = center.x, .y = center.y};
        twoD.zoom = 1.0F;
        viewport2DSessionState_ = twoD;
        viewport2DFrameAllState_ = twoD;
        viewport2DNavigationInitialized_ = true;
        initialize = true;
    } else if (workspaceMode_ == WorkspaceMode::World3D &&
               !viewport3DNavigationInitialized_) {
        const Tina::Scene::WorldTransform* camera =
            previewWorld_->worldTransform(previewCamera3D_);
        const Tina::Scene::EntityId focusEntity =
            findPreviewEntity(stableEntityIdForHierarchyItem(selectionKey_));
        const Tina::Scene::WorldTransform* focus =
            focusEntity.hasValue() ? previewWorld_->worldTransform(focusEntity)
                                   : nullptr;
        if (camera == nullptr) {
            return Tina::Core::failure(
                Tina::Core::CoreErrorCode::Internal,
                "editor could not initialize Camera3D navigation");
        }
        Tina::Math::Vec3 direction = Tina::Math::rotate(
            camera->rotation, {.x = 0.0F, .y = 0.0F, .z = -1.0F});
        float distance = PreviewWorld3DCameraDistance;
        if (focus != nullptr) {
            const Tina::Math::Vec3 offset = focus->position - camera->position;
            const float lengthSquared = Tina::Math::dot(offset, offset);
            if (std::isfinite(lengthSquared) && lengthSquared > 0.25F) {
                distance = std::sqrt(lengthSquared);
                const float inverseDistance = 1.0F / distance;
                direction = offset * inverseDistance;
            }
        }
        threeD.target = {
            .x = camera->position.x + direction.x * distance,
            .y = camera->position.y + direction.y * distance,
            .z = camera->position.z + direction.z * distance,
        };
        threeD.yawRadians = std::atan2(-direction.x, -direction.z);
        threeD.pitchRadians = std::asin(
            std::clamp(-direction.y, -1.0F, 1.0F));
        threeD.distance = distance;
        viewport3DSessionState_ = threeD;
        viewport3DFrameAllState_ = threeD;
        viewport3DNavigationInitialized_ = true;
        viewport3DViewPreset_.reset();
        initialize = true;
    }
    if (initialize) {
        if (workspaceMode_ == WorkspaceMode::World2D) {
            if (auto status = viewportNavigation_->set2DView(twoD); !status) {
                return status;
            }
        } else if (auto status = viewportNavigation_->set3DView(threeD); !status) {
            return status;
        }
    }
    return applyViewportNavigationToPreview();
}

auto EditorWorkspaceState::applyCameraPreviewNavigation() -> Tina::Core::Status{
    if (workspaceMode_ != WorkspaceMode::World2D || !viewportNavigation_.has_value() ||
        !previewWorld_.has_value()) {
        return Tina::Core::success();
    }
    if (!cameraPreviewActive_) {
        if (!cameraPreviewNavigationRestore_.has_value()) {
            return Tina::Core::success();
        }
        const auto restored = *cameraPreviewNavigationRestore_;
        cameraPreviewNavigationRestore_.reset();
        if (auto status = viewportNavigation_->set2DView(restored); !status) {
            return status;
        }
        viewport2DSessionState_ = restored;
        return applyViewportNavigationToPreview();
    }
    const Tina::Scene::WorldTransform* cameraTransform =
        previewWorld_->worldTransform(previewCamera2D_);
    const Tina::Scene::Camera2D* camera =
        previewWorld_->camera2D(previewCamera2D_);
    if (cameraTransform == nullptr || camera == nullptr) {
        return Tina::Core::success();
    }
    if (!cameraPreviewNavigationRestore_.has_value()) {
        cameraPreviewNavigationRestore_ = viewportNavigation_->twoD();
    }
    Tina::Editor::EditorViewport2DNavigationState view = viewportNavigation_->twoD();
    const auto center = viewportProjection2D().projectPoint(
        {cameraTransform->position.x, cameraTransform->position.y,
         cameraTransform->position.z});
    view.center = {.x = center.x, .y = center.y};
    float heightMeters = PreviewWorldHeight;
    if (const auto* isometric = std::get_if<Tina::Render::IsometricProjection2D>(
            &camera->projection)) {
        if (std::isfinite(isometric->viewHeightMeters) &&
            isometric->viewHeightMeters > 0.0F) {
            heightMeters = isometric->viewHeightMeters;
        }
    } else if (const auto* fixed = std::get_if<Tina::Render::FixedWorldHeight2D>(
                   &camera->projection)) {
        if (std::isfinite(fixed->heightMeters) && fixed->heightMeters > 0.0F) {
            heightMeters = fixed->heightMeters;
        }
    } else if (const auto* pixel = std::get_if<Tina::Render::PixelPerfect2D>(
                   &camera->projection)) {
        if (std::isfinite(pixel->referencePixelsPerMeter) &&
            pixel->referencePixelsPerMeter > 0.0F &&
            pixel->referenceHeightPixels != 0U) {
            heightMeters = static_cast<float>(pixel->referenceHeightPixels) /
                           pixel->referencePixelsPerMeter;
        }
    }
    view.zoom = std::clamp(PreviewWorldHeight / heightMeters, 0.25F, 4.0F);
    if (auto status = viewportNavigation_->set2DView(view); !status) {
        return status;
    }
    return applyViewportNavigationToPreview();
}

auto EditorWorkspaceState::focusViewportOnSelection() -> Tina::Core::Status{
    const u32 stableId = stableEntityIdForHierarchyItem(selectionKey_);
    if (stableId == 0U || !previewWorld_.has_value()) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Select a scene item before focusing the viewport");
    }
    const Tina::Scene::EntityId entity = findPreviewEntity(stableId);
    const Tina::Scene::WorldTransform* transform = entity.hasValue()
        ? previewWorld_->worldTransform(entity)
        : nullptr;
    if (transform == nullptr) {
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::EntityNotFound,
            "The selected scene item is unavailable in the viewport preview");
    }
    if (auto status = ensureViewportNavigation(); !status) {
        return status;
    }
    auto twoD = viewportNavigation_->twoD();
    auto threeD = viewportNavigation_->threeD();
    if (workspaceMode_ == WorkspaceMode::World2D) {
        const auto center = viewportProjection2D().projectPoint(
            {transform->position.x, transform->position.y, transform->position.z});
        twoD.center = {.x = center.x, .y = center.y};
        viewport2DNavigationInitialized_ = true;
    } else {
        threeD.target = {
            .x = transform->position.x,
            .y = transform->position.y,
            .z = transform->position.z,
        };
        viewport3DNavigationInitialized_ = true;
    }
    if (workspaceMode_ == WorkspaceMode::World2D) {
        if (auto status = viewportNavigation_->set2DView(twoD); !status) {
            return status;
        }
    } else if (auto status = viewportNavigation_->set3DView(threeD); !status) {
        return status;
    }
    return applyViewportNavigationToPreview();
}

auto EditorWorkspaceState::queueViewportNavigationInput(
    Tina::Editor::EditorViewportNavigationInput input) noexcept -> bool{
    using Kind = Tina::Editor::EditorViewportNavigationInputKind;
    if (pendingViewportNavigationCount_ != 0U) {
        auto& previous = pendingViewportNavigationInputs_[
            pendingViewportNavigationCount_ - 1U];
        if (previous.kind == input.kind && input.kind != Kind::Zoom2D) {
            if (input.kind == Kind::Dolly3D) {
                previous.wheelSteps += input.wheelSteps;
            } else {
                previous.pixelDelta.x += input.pixelDelta.x;
                previous.pixelDelta.y += input.pixelDelta.y;
            }
            return std::isfinite(previous.pixelDelta.x) &&
                   std::isfinite(previous.pixelDelta.y) &&
                   std::isfinite(previous.wheelSteps);
        }
    }
    if (pendingViewportNavigationCount_ ==
        pendingViewportNavigationInputs_.size()) {
        viewportNavigationQueueOverflowed_ = true;
        return false;
    }
    pendingViewportNavigationInputs_[pendingViewportNavigationCount_++] = input;
    return true;
}

auto EditorWorkspaceState::frameViewportContents() -> Tina::Core::Status{
    if (auto status = ensureViewportNavigation(); !status) {
        return status;
    }
    auto twoD = viewportNavigation_->twoD();
    auto threeD = viewportNavigation_->threeD();
    if (workspaceMode_ == WorkspaceMode::World2D) {
        twoD = viewport2DFrameAllState_;
    } else {
        threeD = viewport3DFrameAllState_;
        viewport3DViewPreset_.reset();
    }
    if (workspaceMode_ == WorkspaceMode::World2D) {
        if (auto status = viewportNavigation_->set2DView(twoD); !status) {
            return status;
        }
    } else if (auto status = viewportNavigation_->set3DView(threeD); !status) {
        return status;
    }
    return applyViewportNavigationToPreview();
}

auto EditorWorkspaceState::processViewportNavigation() -> Tina::Core::Status{
    if (viewportNavigationQueueOverflowed_) {
        viewportNavigationQueueOverflowed_ = false;
        pendingViewportNavigationCount_ = 0;
        return Tina::Core::failure(
            Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
            "editor viewport navigation input exceeded its fixed batch capacity");
    }
    if (auto status = ensureViewportNavigation(); !status) {
        return status;
    }
    if (pendingViewportNavigationCount_ != 0U) {
        std::array<Tina::Editor::EditorViewportNavigationInput,
                   Tina::Editor::EditorViewportNavigationLimits::MaximumInputCommandsPerBatch>
            inputs{};
        std::copy_n(pendingViewportNavigationInputs_.begin(),
                    pendingViewportNavigationCount_, inputs.begin());
        const Tina::Core::usize inputCount =
            std::exchange(pendingViewportNavigationCount_, Tina::Core::usize{0});
        const float viewportHeight = viewportLogicalRect_.height;
        if (!std::isfinite(viewportHeight) || viewportHeight <= 0.0F) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::InvalidConfiguration,
                "editor viewport navigation requires a committed viewport height");
        }
        const auto& config = viewportNavigation_->config();
        bool orbitInputObserved = false;
        for (Tina::Core::usize index = 0; index < inputCount; ++index) {
            auto& input = inputs[index];
            if (input.kind ==
                    Tina::Editor::EditorViewportNavigationInputKind::Orbit3D &&
                (input.pixelDelta.x != 0.0F || input.pixelDelta.y != 0.0F)) {
                orbitInputObserved = true;
            }
            if (input.kind ==
                Tina::Editor::EditorViewportNavigationInputKind::Pan2D) {
                const float desiredWorldUnitsPerPixel =
                    viewportWorldHeight() / viewportHeight;
                const float moduleWorldUnitsPerPixel =
                    config.twoDWorldUnitsPerPixelAtZoomOne /
                    viewportNavigation_->twoD().zoom;
                const float scale = desiredWorldUnitsPerPixel /
                                    moduleWorldUnitsPerPixel;
                input.pixelDelta.x *= scale;
                input.pixelDelta.y *= scale;
            } else if (input.kind ==
                       Tina::Editor::EditorViewportNavigationInputKind::Pan3D) {
                const float desiredWorldUnitsPerPixel =
                    2.0F * viewportNavigation_->threeD().distance *
                    std::tan(ViewportPerspectiveFovDegrees * DegreesToRadians * 0.5F) /
                    viewportHeight;
                const float moduleWorldUnitsPerPixel =
                    viewportNavigation_->threeD().distance *
                    config.threeDPanWorldUnitsPerPixelAtUnitDistance;
                const float scale = desiredWorldUnitsPerPixel /
                                    moduleWorldUnitsPerPixel;
                input.pixelDelta.x *= scale;
                input.pixelDelta.y *= scale;
            }
        }
        if (auto status = viewportNavigation_->apply(
                std::span{inputs.data(), inputCount});
            !status) {
            return status;
        }
        ++counters_.viewportNavigationBatches;
        for (Tina::Core::usize index = 0; index < inputCount; ++index) {
            switch (inputs[index].kind) {
            case Tina::Editor::EditorViewportNavigationInputKind::Pan2D:
                ++counters_.viewportPan2DInputs;
                break;
            case Tina::Editor::EditorViewportNavigationInputKind::Zoom2D:
                ++counters_.viewportZoom2DInputs;
                break;
            case Tina::Editor::EditorViewportNavigationInputKind::Orbit3D:
                ++counters_.viewportOrbit3DInputs;
                break;
            case Tina::Editor::EditorViewportNavigationInputKind::Pan3D:
                ++counters_.viewportPan3DInputs;
                break;
            case Tina::Editor::EditorViewportNavigationInputKind::Dolly3D:
                ++counters_.viewportDolly3DInputs;
                break;
            }
        }
        if (orbitInputObserved) {
            viewport3DViewPreset_.reset();
            viewportViewModeRefreshPending_ = true;
        }
    }
    if (auto status = applyViewportNavigationToPreview(); !status) {
        return status;
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::queueAutomaticViewportNavigation() noexcept -> bool{
    if (pendingViewportNavigationCount_ != 0U ||
        viewportNavigationQueueOverflowed_ || viewportGizmo_.captured ||
        viewportNavigationDrag_.captured || viewportMarquee_.captured ||
        !std::isfinite(viewportLogicalRect_.width) ||
        !std::isfinite(viewportLogicalRect_.height) ||
        viewportLogicalRect_.width <= 0.0F ||
        viewportLogicalRect_.height <= 0.0F) {
        return false;
    }
    using Kind = Tina::Editor::EditorViewportNavigationInputKind;
    if (workspaceMode_ == WorkspaceMode::World2D) {
        const bool panQueued = queueViewportNavigationInput({
            .kind = Kind::Pan2D,
            .pixelDelta = {.x = 24.0F, .y = -12.0F},
        });
        const bool zoomQueued = queueViewportNavigationInput({
            .kind = Kind::Zoom2D,
            // Keep the fixed auto-demo TileMap fully inside the viewport while
            // still exercising the anchored zoom path.
            .wheelSteps = -1.0F,
            .viewportSizePixels = {
                .x = viewportLogicalRect_.width,
                .y = viewportLogicalRect_.height,
            },
            .anchorPixels = {
                .x = viewportLogicalRect_.width * 0.65F,
                .y = viewportLogicalRect_.height * 0.4F,
            },
        });
        return panQueued && zoomQueued;
    }
    return queueViewportNavigationInput({
               .kind = Kind::Orbit3D,
               .pixelDelta = {.x = 18.0F, .y = -8.0F},
           }) &&
           queueViewportNavigationInput({
               .kind = Kind::Pan3D,
               .pixelDelta = {.x = -10.0F, .y = 6.0F},
           }) &&
           queueViewportNavigationInput({
               .kind = Kind::Dolly3D,
               .wheelSteps = 1.0F,
           });
}

auto EditorWorkspaceState::beginViewportNavigation(
    Tina::Platform::PointerId pointer,
    Tina::Platform::PointerButton button) noexcept -> bool{
    const bool supported = button == Tina::Platform::PointerButton::Middle ||
                           (workspaceMode_ == WorkspaceMode::World3D &&
                            button == Tina::Platform::PointerButton::Secondary);
    if (!supported || viewportNavigationDrag_.captured || viewportGizmo_.captured ||
        viewportMarquee_.captured) {
        return false;
    }
    viewportNavigationDrag_ = {
        .pointer = pointer,
        .button = button,
        .captured = true,
    };
    return true;
}

auto EditorWorkspaceState::updateViewportNavigation(
    const UI::UIPointerInputEvent& input) noexcept -> bool{
    if (!viewportNavigationDrag_.captured ||
        input.pointer != viewportNavigationDrag_.pointer) {
        return false;
    }
    using Kind = Tina::Editor::EditorViewportNavigationInputKind;
    Kind kind = Kind::Pan2D;
    if (workspaceMode_ == WorkspaceMode::World3D) {
        kind = viewportNavigationDrag_.button ==
                       Tina::Platform::PointerButton::Secondary
                   ? Kind::Orbit3D
                   : Kind::Pan3D;
    }
    return queueViewportNavigationInput({
        .kind = kind,
        .pixelDelta = {.x = input.delta.x, .y = input.delta.y},
    });
}

auto EditorWorkspaceState::handleViewportPointerDown(UI::UIRoutedPointerEvent& event) noexcept -> void{
    const UI::UIPointerInputEvent& input = event.input();
    if (tileStroke_.captured && input.button != Tina::Platform::PointerButton::Primary) {
        // Panning or a context click must not take the brush's capture.
        (void)event.claimPointerButton(input.button);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    viewportPreselectionStableId_ =
        viewportStableIdAtPosition(input.position).value_or(0U);
    if (input.button == Tina::Platform::PointerButton::Secondary) {
        const u32 hit = viewportStableIdAtPosition(input.position).value_or(0U);
        viewportContextClick_ = {
            .pointer = input.pointer,
            .start = input.position,
            .hitStableId = hit,
            .active = true,
            .dragged = false,
        };
        viewportPreselectionStableId_ = hit;
        if (workspaceMode_ == WorkspaceMode::World3D) {
            (void)beginViewportNavigation(input.pointer, input.button);
        }
        event.capturePointer();
        (void)event.claimPointerButton(input.button);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (input.button != Tina::Platform::PointerButton::Primary) {
        viewportPreselectionStableId_ = 0U;
        if (!beginViewportNavigation(input.pointer, input.button)) {
            return;
        }
        event.capturePointer();
        (void)event.claimPointerButton(input.button);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    // The routed modifiers reflect this exact press, even if Alt is pressed
    // and released in the same frame. Frame actions are mapped after routing.
    if (input.modifiers.alt && (viewportToolMode_ == ViewportToolMode::TilePaint ||
                                viewportToolMode_ == ViewportToolMode::TileErase) &&
        pickViewportTileUnderCursor(input.position)) {
        viewportPreselectionStableId_ = 0U;
        (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (beginViewportTileStroke(input.pointer, input.position, input.modifiers.shift)) {
        viewportPreselectionStableId_ = 0U;
        event.capturePointer();
        (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    // A click outside the map cannot start a scene marquee behind it.
    if (tileMapEditingContext()) return;
    const bool began = beginViewportGizmo(input.pointer, input.position);
    const bool marqueeBegan = !began &&
                              beginViewportMarquee(input.pointer,
                                                   input.position);
    if (!began && !marqueeBegan && !viewportGizmo_.captured &&
        !viewportMarquee_.captured) {
        return;
    }
    if (began || marqueeBegan) {
        viewportPreselectionStableId_ = 0U;
        event.capturePointer();
    }
    (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
    event.consumeInputTransition();
    event.preventDefaultAction();
}

auto EditorWorkspaceState::handleViewportPointerMove(UI::UIRoutedPointerEvent& event) noexcept -> void{
    const UI::UIPointerInputEvent& input = event.input();
    if (viewportContextClick_.active &&
        input.pointer == viewportContextClick_.pointer) {
        const float dx = input.position.x - viewportContextClick_.start.x;
        const float dy = input.position.y - viewportContextClick_.start.y;
        if (dx * dx + dy * dy >= 25.0F) {
            viewportContextClick_.dragged = true;
        }
    }
    if (viewportNavigationDrag_.captured) {
        viewportPreselectionStableId_ = 0U;
        if (!updateViewportNavigation(input)) {
            return;
        }
        (void)event.claimPointerButton(viewportNavigationDrag_.button);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (updateViewportGizmo(input.pointer, input.position)) {
        viewportPreselectionStableId_ = 0U;
        (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (updateViewportMarquee(input.pointer, input.position)) {
        viewportPreselectionStableId_ = 0U;
        (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if ((viewportToolMode_ == ViewportToolMode::Select && tileMapEditingContext()) ||
        viewportToolMode_ == ViewportToolMode::TilePaint ||
        viewportToolMode_ == ViewportToolMode::TileErase) {
        // Hover tracking runs whether or not a stroke is active: the cursor must
        // follow the pointer before the first press, which is how the user aims.
        hoveredTileCell_ = viewportTileCellAtPosition(input.position);
        if (updateViewportTileStroke(input, hoveredTileCell_)) {
            viewportPreselectionStableId_ = 0U;
            (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
            event.consumeInputTransition();
            event.preventDefaultAction();
            return;
        }
    } else if (hoveredTileCell_.has_value()) {
        hoveredTileCell_.reset();
    }
    if (viewportToolMode_ == ViewportToolMode::Translate ||
        viewportToolMode_ == ViewportToolMode::Rotate ||
        viewportToolMode_ == ViewportToolMode::Scale) {
        (void)viewportTransformGizmo_.updateHover(
            {.x = input.position.x, .y = input.position.y});
    }
    if (!viewportGizmo_.captured && !viewportMarquee_.captured) {
        viewportPreselectionStableId_ =
            viewportStableIdAtPosition(input.position).value_or(0U);
    }
}

auto EditorWorkspaceState::handleViewportPointerUp(UI::UIRoutedPointerEvent& event) noexcept -> void{
    const UI::UIPointerInputEvent& input = event.input();
    if (viewportContextClick_.active &&
        input.pointer == viewportContextClick_.pointer &&
        input.button == Tina::Platform::PointerButton::Secondary) {
        const bool openMenu = !viewportContextClick_.dragged &&
                              authoringEnabled() && sceneDocumentActive();
        if (openMenu) {
            hierarchyContextStableId_ = viewportContextClick_.hitStableId;
            if (viewportContextClick_.hitStableId != 0U) {
                pendingSelectionStableId_ = viewportContextClick_.hitStableId;
            }
            pendingViewportContextMenuOpen_ = true;
        }
        viewportContextClick_ = {};
        if (viewportNavigationDrag_.captured &&
            input.pointer == viewportNavigationDrag_.pointer) {
            viewportNavigationDrag_ = {};
        }
        viewportPreselectionStableId_ = 0U;
        event.releasePointerCapture();
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (viewportNavigationDrag_.captured &&
        input.pointer == viewportNavigationDrag_.pointer &&
        input.button == viewportNavigationDrag_.button) {
        viewportNavigationDrag_ = {};
        viewportPreselectionStableId_ = 0U;
        event.releasePointerCapture();
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    if (input.button != Tina::Platform::PointerButton::Primary) {
        return;
    }
    if (tileStroke_.captured && input.pointer == tileStroke_.pointer) {
        hoveredTileCell_ = viewportTileCellAtPosition(input.position);
        (void)updateViewportTileStroke(input, hoveredTileCell_);
        // The key can change again before frame actions are mapped. The
        // release event decides which of the two previews is committed.
        tileStroke_.rectangle = tileStroke_.gesture == TileGesture::Brush && input.modifiers.shift;
        // Release only requests the commit; the document edit happens in
        // updateUI, where a failure can still be reported through the authoring
        // path rather than from inside a noexcept pointer callback.
        tileStroke_.commitRequested = true;
        event.releasePointerCapture();
        (void)event.claimPointerButton(Tina::Platform::PointerButton::Primary);
        event.consumeInputTransition();
        event.preventDefaultAction();
        return;
    }
    bool handled = requestViewportGizmoCommit(input.pointer, input.position);
    if (!handled && updateViewportMarquee(input.pointer, input.position)) {
        viewportMarquee_.commitRequested = true;
        handled = true;
    }
    if (!handled) {
        viewportPreselectionStableId_ =
            viewportStableIdAtPosition(input.position).value_or(0U);
        return;
    }
    viewportPreselectionStableId_ =
        viewportStableIdAtPosition(input.position).value_or(0U);
    event.releasePointerCapture();
    event.consumeInputTransition();
    event.preventDefaultAction();
}

auto EditorWorkspaceState::handleViewportPointerCancel(UI::UIRoutedPointerEvent& event) noexcept -> void{
    const UI::UIPointerInputEvent& input = event.input();
    bool handled = false;
    if (viewportContextClick_.active &&
        input.pointer == viewportContextClick_.pointer) {
        viewportContextClick_ = {};
        handled = true;
    }
    if (viewportNavigationDrag_.captured &&
        input.pointer == viewportNavigationDrag_.pointer) {
        viewportNavigationDrag_ = {};
        handled = true;
    }
    if (viewportGizmo_.captured && input.pointer == viewportGizmo_.pointer) {
        (void)viewportTransformGizmo_.cancelDrag(ViewportPrimaryPointerToken);
        viewportGizmo_.cancelRequested = true;
        handled = true;
    }
    if (viewportMarquee_.captured && input.pointer == viewportMarquee_.pointer) {
        viewportMarquee_.cancelRequested = true;
        handled = true;
    }
    if (tileStroke_.captured && input.pointer == tileStroke_.pointer) {
        // A cancelled stroke publishes nothing, so the accumulated cells are
        // discarded and the document keeps the revision it had before the drag.
        tileStroke_.cancelRequested = true;
        hoveredTileCell_.reset();
        handled = true;
    }
    viewportPreselectionStableId_ = 0U;
    if (!handled) {
        return;
    }
    event.releasePointerCapture();
    event.consumeInputTransition();
    event.preventDefaultAction();
}

auto EditorWorkspaceState::handleViewportPointerWheel(UI::UIRoutedPointerEvent& event) noexcept -> void{
    const UI::UIPointerInputEvent& input = event.input();
    if (viewportNavigationDrag_.captured || viewportGizmo_.captured ||
        viewportMarquee_.captured || tileStroke_.captured || viewportLogicalRect_.width <= 0.0F ||
        viewportLogicalRect_.height <= 0.0F) {
        return;
    }
    const float wheelSteps = input.delta.y != 0.0F
                                 ? input.delta.y
                                 : input.delta.x;
    if (!std::isfinite(wheelSteps) || wheelSteps == 0.0F) {
        return;
    }
    using Kind = Tina::Editor::EditorViewportNavigationInputKind;
    Tina::Editor::EditorViewportNavigationInput navigation{
        .kind = workspaceMode_ == WorkspaceMode::World2D
                    ? Kind::Zoom2D
                    : Kind::Dolly3D,
        .wheelSteps = wheelSteps,
    };
    if (workspaceMode_ == WorkspaceMode::World2D) {
        navigation.viewportSizePixels = {
            .x = viewportLogicalRect_.width,
            .y = viewportLogicalRect_.height,
        };
        navigation.anchorPixels = {
            .x = input.position.x - viewportLogicalRect_.x,
            .y = input.position.y - viewportLogicalRect_.y,
        };
    }
    if (!queueViewportNavigationInput(navigation)) {
        return;
    }
    event.consumeInputTransition();
    event.preventDefaultAction();
}

auto EditorWorkspaceState::viewportSelectionContains(u64 stableId) const noexcept -> bool{
    if (stableId == 0U) {
        return false;
    }
    return std::find(viewportSelectedEntityIds_.begin(),
                     viewportSelectedEntityIds_.begin() +
                         static_cast<Tina::Core::isize>(
                             viewportSelectedEntityCount_),
                     stableId) !=
           viewportSelectedEntityIds_.begin() +
               static_cast<Tina::Core::isize>(viewportSelectedEntityCount_);
}

auto EditorWorkspaceState::refreshViewportSnapTooltip(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto& snap = viewportTransformGizmo_.snap();
    return tree.setText(snapTooltip_, std::format(
        "Transform snapping: {}\nMove: {} world units\nRotate: {}°\nScale: {}x increment",
        snap.enabled ? "On" : "Off", snap.translationStep,
        snap.rotationStepDegrees, snap.scaleStep));
}

auto EditorWorkspaceState::refreshViewportToolUi(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    const bool authoring = authoringEnabled();
    const bool tileContext = tileMapEditingContext();
    const bool tileToolsAvailable = authoring && tileContext && canWriteActiveTiles();
    if (tileContext && (viewportToolMode_ == ViewportToolMode::Translate ||
                        viewportToolMode_ == ViewportToolMode::Rotate ||
                        viewportToolMode_ == ViewportToolMode::Scale)) {
        viewportToolMode_ = ViewportToolMode::Select;
        viewportViewModeRefreshPending_ = true;
    }
    const bool paintAvailable = tileToolsAvailable && tilePaletteReady();
    if ((!paintAvailable && viewportToolMode_ == ViewportToolMode::TilePaint) ||
        (!tileToolsAvailable && viewportToolMode_ == ViewportToolMode::TileErase)) {
        viewportToolMode_ = ViewportToolMode::Select;
        viewportViewModeRefreshPending_ = true;
    }
    const bool selectActive = viewportToolMode_ == ViewportToolMode::Select;
    const auto refreshToolButtons = [&tree](const auto& buttons, bool selected,
                                            bool enabled) -> Tina::Core::Status {
        for (const UI::UINodeId button : buttons) {
            if (auto status = tree.setRadioButtonSelected(button, selected); !status) {
                return status;
            }
            if (auto status = tree.setEnabled(button, enabled); !status) {
                return status;
            }
        }
        return Tina::Core::success();
    };
    if (auto status = refreshToolButtons(selectToolButtons_, selectActive, authoring); !status) {
        return status;
    }
    if (auto status = refreshToolButtons(
            translateToolButtons_, viewportToolMode_ == ViewportToolMode::Translate, authoring && !tileContext);
        !status) {
        return status;
    }
    if (auto status = refreshToolButtons(
            rotateToolButtons_, viewportToolMode_ == ViewportToolMode::Rotate, authoring && !tileContext);
        !status) {
        return status;
    }
    if (auto status = refreshToolButtons(
            scaleToolButtons_, viewportToolMode_ == ViewportToolMode::Scale, authoring && !tileContext);
        !status) {
        return status;
    }
    if (auto status = tree.setRadioButtonSelected(
            tilePaintToolButton_, viewportToolMode_ == ViewportToolMode::TilePaint); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(tilePaintToolButton_, paintAvailable); !status) {
        return status;
    }
    if (auto status = tree.setRadioButtonSelected(
            tileEraseToolButton_, viewportToolMode_ == ViewportToolMode::TileErase); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(tileEraseToolButton_, tileToolsAvailable); !status) {
        return status;
    }
    const bool transformTool = viewportToolMode_ == ViewportToolMode::Translate ||
                               viewportToolMode_ == ViewportToolMode::Rotate ||
                               viewportToolMode_ == ViewportToolMode::Scale;
    const bool interactionActive = viewportGizmo_.captured ||
                                   viewportNavigationDrag_.captured ||
                                   viewportMarquee_.captured ||
                                   tileStroke_.captured;
    if (auto status = tree.setEnabled(
            orientationButton_, authoring && transformTool && !interactionActive);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            snapButton_, authoring && transformTool && !interactionActive);
        !status) {
        return status;
    }

    const auto orientation = viewportTransformGizmo_.snapshot().orientation;
    const bool snapEnabled = viewportTransformGizmo_.snap().enabled;
    if (auto status = tree.setRadioButtonSelected(
            orientationButton_,
            orientation == Tina::Editor::EditorTransformGizmoOrientation::World);
        !status) {
        return status;
    }
    if (auto status = tree.setRadioButtonSelected(snapButton_, snapEnabled);
        !status) {
        return status;
    }

    constexpr std::array marqueeModes{
        Tina::Editor::EditorMarqueeSelectionMode::Replace,
        Tina::Editor::EditorMarqueeSelectionMode::Add,
        Tina::Editor::EditorMarqueeSelectionMode::Toggle,
    };
    const bool regionEnabled = authoring && tileContext && canReadActiveTiles() && selectActive &&
                               !interactionActive && !tileRegion_.placing;
    const bool objects = objectLayerActive();
    // Collapse whole groups including their tooltip hosts. Hidden controls
    // then occupy neither a flex slot nor a keyboard navigation stop.
    const auto show = [&tree](ViewportToolGroup& group, bool visible) -> Core::Status {
        const auto next = visible ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
        if (group.layout.visibility == next) return Core::success();
        auto layout = group.layout;
        layout.visibility = next;
        if (auto status = tree.setLayoutStyle(group.root, layout); !status) return status;
        group.layout = layout;
        return Core::success();
    };
    if (auto s = show(transformTools_, !tileContext); !s) return s;
    if (auto s = show(tileTools_, tileContext && !objects); !s) return s;
    if (auto s = show(transformOptions_, !tileContext && transformTool); !s) return s;
    if (auto s = show(marqueeOptions_, !tileContext && selectActive); !s) return s;
    if (auto s = show(tileRegionOptions_, tileContext && !objects && selectActive); !s) return s;
    const std::array regionAvailable{tileRegion_.selection.has_value(),
                                     tileToolsAvailable && !tileRegion_.clipboard.empty(),
                                     tileToolsAvailable && tileRegion_.selection.has_value()};
    for (Tina::Core::usize index = 0; index < marqueeModeButtons_.size();
         ++index) {
        if (auto status = tree.setEnabled(tileRegionButtons_[index], regionEnabled && regionAvailable[index]);
            !status) return status;
        const bool active = marqueeSelectionMode_ == marqueeModes[index];
        if (auto status = tree.setRadioButtonSelected(marqueeModeButtons_[index], active); !status) {
            return status;
        }
        if (auto status = tree.setEnabled(
                marqueeModeButtons_[index], !tileContext && selectActive && !interactionActive); !status) {
            return status;
        }
    }
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshViewportContextMenuUi(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const bool sceneEditable = authoringEnabled() && sceneDocumentActive();
    const u32 hit = hierarchyContextStableId_;
    const EditorHierarchyRow* hitRow = hierarchyRow(hit);
    const bool hitAvailable = sceneEditable && hit != 0U && hitRow != nullptr;
    const bool canDelete = hitAvailable &&
        (workspaceMode_ == WorkspaceMode::World2D || document3D_.nodeCount() > 1U);
    const bool sceneClipboardMatchesWorkspace =
        (workspaceMode_ == WorkspaceMode::World2D &&
         sceneClipboardKind_ == SceneClipboardKind::World2D) ||
        (workspaceMode_ == WorkspaceMode::World3D &&
         sceneClipboardKind_ == SceneClipboardKind::World3D);
    if (auto status = tree.setEnabled(viewportContextMenu_, sceneEditable); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportContextRenameItem_, hitAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportContextDuplicateItem_, hitAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportContextDeleteItem_, canDelete);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportContextFocusItem_, hitAvailable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            viewportContextMoveToRootItem_,
            hitAvailable && hitRow->parentStableId != 0U);
        !status) {
        return status;
    }
    if (auto status = tree.setText(viewportContextCreateItem_,
                                   hitAvailable ? "Create Node Here" : "Create Node");
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportContextCreateItem_, sceneEditable);
        !status) {
        return status;
    }
    if (auto status = tree.setEnabled(
            viewportContextPasteItem_, sceneEditable && sceneClipboardMatchesWorkspace);
        !status) {
        return status;
    }
    return tree.setEnabled(viewportContextFrameAllItem_, sceneDocumentActive());
}

auto EditorWorkspaceState::extractWorld3DViewport(Tina::RenderSceneExtractionContext& context) const -> Tina::Core::Status{
    if (!previewCamera3D_.hasValue()) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor World3D viewport is missing its camera");
    }
    const Tina::Scene::PerspectiveCamera3D* currentCamera =
        previewWorld_->perspectiveCamera3D(previewCamera3D_);
    if (currentCamera == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "editor World3D viewport camera component is unavailable");
    }
    Tina::Scene::PerspectiveCamera3D camera = *currentCamera;
    camera.normalizedViewport = *viewportNormalized_;
    camera.active = true;
    if (auto status = previewWorld_->setPerspectiveCamera3D(previewCamera3D_, camera); !status) {
        return status;
    }
    if (auto status = Tina::Scene::extractRenderSceneFromWorld(
            *previewWorld_, context.renderSceneWriter(), context.frameResourceSink(),
            Tina::Scene::ExtractRenderSceneParams{
                .surfaceViewport = {
                    .pixelWidth = surfacePixelWidth_,
                    .pixelHeight = surfacePixelHeight_,
                },
                // A Prefab authors no shader field yet, so the component pair only fires for
                // programmatically set components; the cooked-mesh pair is the 3D Editor's
                // actual custom fragment path.
                .shaderBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewShader,
                },
                .shaderUniformBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewShaderUniforms,
                },
                .mesh3DDefaultShaderBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewMeshDefaultShader,
                },
                .mesh3DDefaultShaderUniformBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve =
                        &EditorWorkspaceState::resolvePreviewMeshDefaultShaderUniforms,
                },
                .mesh3DBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewMesh,
                },
                .material3DBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewMaterial,
                },
                .skinnedMesh3DBindingResolver = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewSkinnedMesh,
                },
                .skinnedPose3DProvider = {
                    .userData = const_cast<EditorWorkspaceState*>(this),
                    .resolve = &EditorWorkspaceState::resolvePreviewSkinnedPose,
                },
            });
        !status) {
        return status;
    }
    counters_.gpuViewportMeshes = previewResolvedMeshCount_;
    counters_.gpuViewportDocumentRevision = previewRevision_;
    return Tina::Core::success();
}

auto EditorWorkspaceState::viewportWorldHeight() const noexcept -> float{
    return PreviewWorldHeight * 100.0F / viewportZoomPercent_;
}

auto EditorWorkspaceState::viewportProjection2D() const noexcept -> Tina::Render::Sprite2DProjection{
    Tina::Render::Sprite2DProjection projection{};
    const auto* camera = previewWorld_ ? previewWorld_->camera2D(previewCamera2D_) : nullptr;
    if (camera != nullptr) {
        if (const auto* isometric = std::get_if<Tina::Render::IsometricProjection2D>(&camera->projection)) {
            projection.isometric = *isometric;
            projection.isometric->viewHeightMeters = viewportWorldHeight();
        }
    }
    return projection;
}

auto EditorWorkspaceState::unprojectViewportPoint2D(UI::UILogicalPoint point, float elevation) const noexcept
    -> std::optional<Tina::Math::Vec3>{
    const auto* camera = previewWorld_ ? previewWorld_->worldTransform(previewCamera2D_) : nullptr;
    if (camera == nullptr || !(viewportLogicalRect_.width > 0.0F) || !(viewportLogicalRect_.height > 0.0F)) {
        return std::nullopt;
    }
    const auto projection = viewportProjection2D();
    const auto center = projection.projectPoint({camera->position.x, camera->position.y, camera->position.z});
    const Tina::Render::IsometricWorldPoint2D rendered{
        center.x + ((point.x - viewportLogicalRect_.x) / viewportLogicalRect_.width - 0.5F) * viewportWorldWidth(),
        center.y + (0.5F - (point.y - viewportLogicalRect_.y) / viewportLogicalRect_.height) * viewportWorldHeight(),
    };
    const auto world = projection.isometric ? projection.isometric->unproject(rendered, elevation)
        : Tina::Render::IsometricGridPoint2D{rendered.x, rendered.y, elevation};
    if (!std::isfinite(world.x) || !std::isfinite(world.y) || !std::isfinite(elevation)) {
        return std::nullopt;
    }
    return Tina::Math::Vec3{world.x, world.y, elevation};
}

auto EditorWorkspaceState::projectViewportRenderPoint2D(Tina::Render::IsometricWorldPoint2D point) const noexcept
    -> ViewportProjectedPoint{
    const auto* camera = previewWorld_ ? previewWorld_->worldTransform(previewCamera2D_) : nullptr;
    if (camera == nullptr || !(viewportLogicalRect_.width > 0.0F) || !(viewportLogicalRect_.height > 0.0F)) {
        return {};
    }
    const auto center = viewportProjection2D().projectPoint({camera->position.x, camera->position.y, camera->position.z});
    const float x = (point.x - center.x) / viewportWorldWidth() + 0.5F;
    const float y = 0.5F - (point.y - center.y) / viewportWorldHeight();
    return {
        .screen = {viewportLogicalRect_.x + x * viewportLogicalRect_.width,
                   viewportLogicalRect_.y + y * viewportLogicalRect_.height},
        .cameraDepth = 1.0F,
        .projectable = std::isfinite(x) && std::isfinite(y) && x >= -0.25F && x <= 1.25F && y >= -0.25F && y <= 1.25F,
    };
}

auto EditorWorkspaceState::viewportWorldWidth() const noexcept -> float{
    if (viewportLogicalRect_.width > 0.0F && viewportLogicalRect_.height > 0.0F) {
        return viewportWorldHeight() * viewportLogicalRect_.width /
               viewportLogicalRect_.height;
    }
    return PreviewWorldWidth * 100.0F / viewportZoomPercent_;
}

auto EditorWorkspaceState::viewportGridColor(
    Tina::Editor::EditorViewportGridSegmentKind kind) noexcept -> UI::UIStraightSrgba8Color{
    using Kind = Tina::Editor::EditorViewportGridSegmentKind;
    switch (kind) {
    case Kind::Major:
        return UI::rgb(0x9AA8B8, 82);
    case Kind::AxisX:
        return UI::rgb(0xE16060, 225);
    case Kind::AxisY:
        return UI::rgb(0x52BE7A, 225);
    case Kind::AxisZ:
        return UI::rgb(0x5894EA, 225);
    case Kind::Minor:
    default:
        return UI::rgb(0x748397, 42);
    }
}

auto EditorWorkspaceState::viewportGridLayout(
    const Tina::Editor::EditorViewportGridSegment& segment,
    float viewportWidth,
    float viewportHeight,
    UI::UILineGeometry& line) noexcept -> UI::UILayoutStyle{
    using Kind = Tina::Editor::EditorViewportGridSegmentKind;
    const bool axis = segment.kind == Kind::AxisX ||
                      segment.kind == Kind::AxisY ||
                      segment.kind == Kind::AxisZ;
    const float thickness = axis ? 2.0F
                                 : (segment.kind == Kind::Major ? 1.25F : 1.0F);
    const float startX = segment.startX * viewportWidth;
    const float startY = segment.startY * viewportHeight;
    const float endX = segment.endX * viewportWidth;
    const float endY = segment.endY * viewportHeight;
    const float deltaX = endX - startX;
    const float deltaY = endY - startY;
    const float length = std::hypot(deltaX, deltaY);
    if (!(std::isfinite(length) && length > 1.0e-4F) ||
        !(std::isfinite(viewportWidth) && std::isfinite(viewportHeight)) ||
        viewportWidth <= 0.0F || viewportHeight <= 0.0F) {
        // Collapsed nodes still carry a committed paint value. Keep that
        // value structurally valid even when clipping removes the segment.
        line = UI::UILineGeometry{
            .start = UI::UILogicalPoint{.x = 0.0F, .y = 0.5F},
            .end = UI::UILogicalPoint{.x = 1.0F, .y = 0.5F},
            .thickness = 1.0F,
        };
        UI::UILayoutStyle collapsed = fixedSize(1.0F, 1.0F);
        collapsed.placement = UI::UILayoutPlacement::Overlay;
        collapsed.visibility = UI::UIVisibility::Collapsed;
        return collapsed;
    }

    const float halfThickness = thickness * 0.5F;
    const float extentX = std::abs(deltaY / length) * halfThickness;
    const float extentY = std::abs(deltaX / length) * halfThickness;
    const float left = (std::min)(startX, endX) - extentX;
    const float top = (std::min)(startY, endY) - extentY;
    const float right = (std::max)(startX, endX) + extentX;
    const float bottom = (std::max)(startY, endY) + extentY;
    line = UI::UILineGeometry{
        .start = UI::UILogicalPoint{.x = startX - left, .y = startY - top},
        .end = UI::UILogicalPoint{.x = endX - left, .y = endY - top},
        .thickness = thickness,
    };
    UI::UILayoutStyle style{};
    style.placement = UI::UILayoutPlacement::Overlay;
    style.overlay.horizontal = UI::UIAxisAlignment::Start;
    style.overlay.vertical = UI::UIAxisAlignment::Start;
    style.overlay.offset.x = UI::UILayoutLength::Px(left);
    style.overlay.offset.y = UI::UILayoutLength::Px(top);
    style.size.width = UI::UILayoutLength::Px(right - left);
    style.size.height = UI::UILayoutLength::Px(bottom - top);
    return style;
}

auto EditorWorkspaceState::updateViewportGrid(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    if (!viewportNavigation_.has_value()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "editor viewport grid has no navigation state");
    }
    const auto& twoD = viewportNavigation_->twoD();
    const auto& threeD = viewportNavigation_->threeD();
    Tina::Editor::EditorViewportGridConfig gridConfig{
        .projection = workspaceMode_ == WorkspaceMode::World2D
                          ? Tina::Editor::EditorViewportGridProjection::Orthographic2D
                          : Tina::Editor::EditorViewportGridProjection::Perspective3D,
        .logicalWidth = viewportLogicalRect_.width,
        .logicalHeight = viewportLogicalRect_.height,
        .zoomPercent = viewportZoomPercent_,
        .cameraCenterX = twoD.center.x,
        .cameraCenterY = twoD.center.y,
        .cameraTargetX = threeD.target.x,
        .cameraTargetY = threeD.target.y,
        .cameraTargetZ = threeD.target.z,
        .cameraYawRadians = threeD.yawRadians,
        .cameraPitchRadians = threeD.pitchRadians,
        .cameraDistance = threeD.distance,
        .verticalFovDegrees = ViewportPerspectiveFovDegrees,
        .isometricProjection = workspaceMode_ == WorkspaceMode::World2D
            ? viewportProjection2D().isometric : std::nullopt,
    };
    auto updated = viewportGrid_.update(gridConfig);
    if (!updated) {
        return Tina::Core::failure(std::move(updated.error()));
    }
    if (!*updated) {
        return Tina::Core::success();
    }

    const std::span segments = viewportGrid_.segments();
    Tina::Core::usize visualNodeCount = 0;
    for (const auto& segment : segments) {
        if (visualNodeCount == viewportGridNodes_.size()) {
            return Tina::Core::failure(
                Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
                "editor viewport grid exceeded its fixed visual node capacity");
        }
        UI::UILineGeometry line{};
        const UI::UINodeId node = viewportGridNodes_[visualNodeCount++];
        if (auto status = tree.setLayoutStyle(
                node, viewportGridLayout(segment, viewportLogicalRect_.width,
                                         viewportLogicalRect_.height,
                                         line));
            !status) {
            return status;
        }
        UI::UIBoxPaint paint = UI::makeSolidLine(
            viewportGridColor(segment.kind), line.start, line.end, line.thickness);
        if (auto status = tree.setBoxPaint(node, paint); !status) {
            return status;
        }
    }
    for (Tina::Core::usize index = visualNodeCount;
         index < viewportGridVisibleNodeCount_; ++index) {
        UI::UILayoutStyle collapsed = fixedSize(1.0F, 1.0F);
        collapsed.placement = UI::UILayoutPlacement::Overlay;
        collapsed.visibility = UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(viewportGridNodes_[index], collapsed);
            !status) {
            return status;
        }
    }
    viewportGridVisibleNodeCount_ = visualNodeCount;

    const auto& stats = viewportGrid_.stats();
    counters_.viewportGridRevision = stats.revision;
    counters_.viewportGridSegments = stats.segmentCount;
    counters_.viewportGridMinorLines = stats.minorSegmentCount;
    counters_.viewportGridMajorLines = stats.majorSegmentCount;
    counters_.viewportGridAxisLines = stats.axisSegmentCount;
    counters_.viewportZoomPercent = viewportZoomPercent_;
    counters_.viewportGridReady = !segments.empty();
    if (workspaceMode_ == WorkspaceMode::World2D) {
        counters_.viewportGrid2DObserved = true;
    } else {
        counters_.viewportGrid3DObserved = true;
    }

    return Tina::Core::success();
}

auto EditorWorkspaceState::updateViewportOrientationCompass(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!viewportNavigation_.has_value()) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "editor viewport orientation compass has no navigation state");
    }
    const auto& navigation3D = viewportNavigation_->threeD();
    const ViewportOrientationCompassVisualState visualState{
        .workspace = workspaceMode_,
        .viewportWidth = viewportLogicalRect_.width,
        .viewportHeight = viewportLogicalRect_.height,
        .cameraYawRadians = workspaceMode_ == WorkspaceMode::World3D
                                ? navigation3D.yawRadians
                                : 0.0F,
        .cameraPitchRadians = workspaceMode_ == WorkspaceMode::World3D
                                  ? navigation3D.pitchRadians
                                  : 0.0F,
    };
    if (viewportOrientationCompassVisualState_ == visualState) {
        return Tina::Core::success();
    }
    const bool world3D = workspaceMode_ == WorkspaceMode::World3D;
    const float compassExtent = world3D ? ViewportOrientationCompassExtent
                                        : ViewportOrientationCompass2DExtent;
    const float axisLength = world3D ? ViewportOrientationAxisLength
                                     : ViewportOrientationAxis2DLength;
    if (!std::isfinite(visualState.viewportWidth) ||
        !std::isfinite(visualState.viewportHeight) ||
        visualState.viewportWidth <= 0.0F || visualState.viewportHeight <= 0.0F ||
        visualState.viewportWidth < compassExtent +
                                        ViewportOrientationCompassInset * 2.0F ||
        visualState.viewportHeight < compassExtent +
                                         ViewportOrientationCompassInset * 2.0F) {
        UI::UILayoutStyle collapsed = fixedSize(
            compassExtent, compassExtent);
        collapsed.placement = UI::UILayoutPlacement::Overlay;
        collapsed.visibility = UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(
                viewportOrientationCompass_, collapsed);
            !status) {
            return status;
        }
        viewportOrientationCompassVisualState_ = visualState;
        return Tina::Core::success();
    }

    UI::UILayoutStyle compassLayout = fixedSize(
        compassExtent, compassExtent);
    compassLayout.placement = UI::UILayoutPlacement::Overlay;
    compassLayout.overlay.horizontal = UI::UIAxisAlignment::Start;
    compassLayout.overlay.vertical = UI::UIAxisAlignment::Start;
    compassLayout.overlay.offset.x = UI::UILayoutLength::Px(
        visualState.viewportWidth - compassExtent -
        ViewportOrientationCompassInset);
    compassLayout.overlay.offset.y = UI::UILayoutLength::Px(
        ViewportOrientationCompassInset);
    if (auto status = tree.setLayoutStyle(
            viewportOrientationCompass_, compassLayout);
        !status) {
        return status;
    }
    if (auto status = tree.setBoxPaint(
            viewportOrientationCompass_,
            UI::makeSolidEllipse(
                world3D ? UI::rgb(0x10171C, 242)
                        : UI::rgb(0x000000, 0)));
        !status) {
        return status;
    }
    for (Tina::Core::usize layer = 0;
         layer < ViewportOrientationOrbLayerCount; ++layer) {
        UI::UILayoutStyle layerLayout =
            viewportOrientationOrbLayerLayouts_[layer];
        layerLayout.visibility = world3D ? UI::UIVisibility::Visible
                                         : UI::UIVisibility::Collapsed;
        if (auto status = tree.setLayoutStyle(
                viewportOrientationOrbLayers_[layer], layerLayout);
            !status) {
            return status;
        }
    }

    constexpr std::array worldDirections{
        Tina::Math::Vec3{1.0F, 0.0F, 0.0F},
        Tina::Math::Vec3{0.0F, 1.0F, 0.0F},
        Tina::Math::Vec3{0.0F, 0.0F, 1.0F},
    };
    constexpr std::array axisKinds{
        Tina::Editor::EditorViewportGridSegmentKind::AxisX,
        Tina::Editor::EditorViewportGridSegmentKind::AxisY,
        Tina::Editor::EditorViewportGridSegmentKind::AxisZ,
    };
    const float center = compassExtent * 0.5F;
    const Tina::Math::Quaternion inverseCameraRotation =
        Tina::Math::conjugate(viewportOrbitRotation(
            visualState.cameraYawRadians, visualState.cameraPitchRadians));

    for (Tina::Core::usize axis = 0; axis < ViewportOrientationAxisCount;
         ++axis) {
        const bool visible = world3D || axis < 2U;
        UI::UILayoutStyle lineLayout = fixedSize(
            compassExtent, compassExtent);
        lineLayout.placement = UI::UILayoutPlacement::Overlay;
        UI::UILayoutStyle endpointLayout = fixedSize(
            ViewportOrientationEndpointExtent,
            ViewportOrientationEndpointExtent);
        endpointLayout.placement = UI::UILayoutPlacement::Overlay;
        if (!visible) {
            lineLayout.visibility = UI::UIVisibility::Collapsed;
            endpointLayout.visibility = UI::UIVisibility::Collapsed;
            if (auto status = tree.setLayoutStyle(
                    viewportOrientationAxisLines_[axis], lineLayout);
                !status) {
                return status;
            }
            if (auto status = tree.setLayoutStyle(
                    viewportOrientationAxisEndpoints_[axis], endpointLayout);
                !status) {
                return status;
            }
            if (auto status = tree.setLayoutStyle(
                    viewportOrientationAxisLabels_[axis], endpointLayout);
                !status) {
                return status;
            }
            continue;
        }

        Tina::Math::Vec3 cameraDirection = worldDirections[axis];
        if (world3D) {
            cameraDirection = Tina::Math::rotate(
                inverseCameraRotation, worldDirections[axis]);
        }
        const UI::UILogicalPoint endpoint{
            .x = center + cameraDirection.x * axisLength,
            .y = center - cameraDirection.y * axisLength,
        };
        const float projectedLength = std::hypot(
            endpoint.x - center, endpoint.y - center);
        if (!(std::isfinite(projectedLength) && projectedLength > 0.5F)) {
            lineLayout.visibility = UI::UIVisibility::Collapsed;
        }
        if (auto status = tree.setLayoutStyle(
                viewportOrientationAxisLines_[axis], lineLayout);
            !status) {
            return status;
        }

        UI::UIStraightSrgba8Color axisColor = viewportGridColor(axisKinds[axis]);
        if (world3D && cameraDirection.z < 0.0F) {
            axisColor.alpha = 165U;
        } else {
            axisColor.alpha = 238U;
        }
        if (auto status = tree.setBoxPaint(
                viewportOrientationAxisLines_[axis],
                UI::makeSolidLine(
                    axisColor,
                    UI::UILogicalPoint{.x = center, .y = center}, endpoint,
                    2.0F));
            !status) {
            return status;
        }

        const float endpointHalf = ViewportOrientationEndpointExtent * 0.5F;
        endpointLayout.overlay.horizontal = UI::UIAxisAlignment::Start;
        endpointLayout.overlay.vertical = UI::UIAxisAlignment::Start;
        endpointLayout.overlay.offset.x = UI::UILayoutLength::Px(
            endpoint.x - endpointHalf);
        endpointLayout.overlay.offset.y = UI::UILayoutLength::Px(
            endpoint.y - endpointHalf);
        if (auto status = tree.setLayoutStyle(
                viewportOrientationAxisEndpoints_[axis], endpointLayout);
            !status) {
            return status;
        }
        if (auto status = tree.setBoxPaint(
                viewportOrientationAxisEndpoints_[axis],
                UI::makeSolidEllipse(axisColor));
            !status) {
            return status;
        }
        if (auto status = tree.setLayoutStyle(
                viewportOrientationAxisLabels_[axis], endpointLayout);
            !status) {
            return status;
        }
    }

    viewportOrientationCompassVisualState_ = visualState;
    return Tina::Core::success();
}

auto EditorWorkspaceState::updateGpuViewport(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    auto viewportRect = tree.committedLayoutRect(viewportPreviewLayer_);
    if (!viewportRect) {
        return Tina::Core::failure(std::move(viewportRect.error()));
    }
    auto rootRect = tree.committedLayoutRect(uiRoot_.rootNodeId());
    if (!rootRect) {
        return Tina::Core::failure(std::move(rootRect.error()));
    }
    if (!std::isfinite(rootRect->x) || !std::isfinite(rootRect->y) ||
        !std::isfinite(rootRect->width) || !std::isfinite(rootRect->height) ||
        !std::isfinite(viewportRect->x) || !std::isfinite(viewportRect->y) ||
        !std::isfinite(viewportRect->width) || !std::isfinite(viewportRect->height) ||
        rootRect->width <= 0.0F || rootRect->height <= 0.0F ||
        viewportRect->width <= 0.0F || viewportRect->height <= 0.0F) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport committed layout is not usable");
    }

    const double rootWidth = rootRect->width;
    const double rootHeight = rootRect->height;
    const double left = std::clamp(
        (static_cast<double>(viewportRect->x) - rootRect->x) / rootWidth, 0.0, 1.0);
    const double top = std::clamp(
        (static_cast<double>(viewportRect->y) - rootRect->y) / rootHeight, 0.0, 1.0);
    const double right = std::clamp(
        (static_cast<double>(viewportRect->x) + viewportRect->width - rootRect->x) /
            rootWidth,
        0.0, 1.0);
    const double bottom = std::clamp(
        (static_cast<double>(viewportRect->y) + viewportRect->height - rootRect->y) /
            rootHeight,
        0.0, 1.0);
    if (!(right > left) || !(bottom > top)) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport lies outside the committed UI root");
    }

    Tina::Render::RenderNormalizedViewport normalized{
        .x = static_cast<float>(left),
        .y = static_cast<float>(top),
        .width = static_cast<float>(right - left),
        .height = static_cast<float>(bottom - top),
    };
    if (static_cast<double>(normalized.x) + normalized.width > 1.0) {
        normalized.width = std::nextafter(normalized.width, 0.0F);
    }
    if (static_cast<double>(normalized.y) + normalized.height > 1.0) {
        normalized.height = std::nextafter(normalized.height, 0.0F);
    }
    if (normalized.width <= 0.0F || normalized.height <= 0.0F) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::Internal,
                                   "editor GPU viewport normalized extent is empty");
    }

    viewportLogicalRect_ = *viewportRect;
    viewportNormalized_ = normalized;
    const double maximumSurfaceExtent =
        static_cast<double>((std::numeric_limits<u32>::max)());
    surfacePixelWidth_ = static_cast<u32>(
        std::clamp(std::round(static_cast<double>(rootRect->width)), 1.0,
                   maximumSurfaceExtent));
    surfacePixelHeight_ = static_cast<u32>(
        std::clamp(std::round(static_cast<double>(rootRect->height)), 1.0,
                   maximumSurfaceExtent));
    counters_.viewportLogicalX = viewportRect->x;
    counters_.viewportLogicalY = viewportRect->y;
    counters_.viewportLogicalWidth = viewportRect->width;
    counters_.viewportLogicalHeight = viewportRect->height;
    counters_.viewportNormalizedX = normalized.x;
    counters_.viewportNormalizedY = normalized.y;
    counters_.viewportNormalizedWidth = normalized.width;
    counters_.viewportNormalizedHeight = normalized.height;
    counters_.gpuViewportReady = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::refreshViewportViewModeUi(Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status{
    const bool world2D = workspaceMode_ == WorkspaceMode::World2D;
    std::string label = "View: ";
    label += viewport3DViewPreset_.has_value()
                 ? viewportViewPresetName(*viewport3DViewPreset_)
                 : "Custom";
    if (auto status = tree.setText(viewportMode_, label); !status) {
        return status;
    }
    if (auto status = tree.setEnabled(viewportMode_, !world2D); !status) {
        return status;
    }
    viewportModeLayout_.visibility = world2D ? UI::UIVisibility::Collapsed
                                             : UI::UIVisibility::Visible;
    if (auto status = tree.setLayoutStyle(viewportMode_, viewportModeLayout_);
        !status) {
        return status;
    }
    if (!viewportStatusText_.hasValue()) {
        return Tina::Core::success();
    }
    if (tileMapEditingContext() && viewportToolMode_ == ViewportToolMode::Select) {
        if (const auto* layer = activeTileLayer()) {
            if (!layer->visible) return tree.setText(viewportStatusText_, "Hidden layer  |  Show it to edit");
            if (layer->kind == AssetFormat::TileMapLayerKind::Object) {
                if (layer->locked) return tree.setText(viewportStatusText_, "Locked  |  Inspect objects only");
                if (tileObjectPlacement_) return tree.setText(viewportStatusText_,
                    *tileObjectPlacement_ == AssetFormat::TileMapObjectKind::Point
                        ? "Click to place a point  |  Esc cancels" : "Drag a rectangle  |  Esc cancels");
                if (const auto* row = tileObject(tileLayers_.selectedObject)) {
                    if (!row->visible) return tree.setText(viewportStatusText_, "Hidden object  |  Show to move");
                    return tree.setText(viewportStatusText_, row->shape.kind == AssetFormat::TileMapObjectKind::Point
                        ? "Drag to move  |  Shift for fine moves" : "Drag corner to resize  |  Shift for fine");
                }
                return tree.setText(viewportStatusText_, "Select an object or add one in Inspector");
            }
            if (layer->locked) return tree.setText(viewportStatusText_, "Locked layer  |  Select and copy only");
        }
        if (tileRegion_.placing) {
            return tree.setText(viewportStatusText_, std::format("Paste {} x {} incl. blanks  |  Click / Esc",
                                                               tileRegion_.clipboardWidth, tileRegion_.clipboardHeight));
        }
        if (tileRegion_.selection) {
            const auto& region = *tileRegion_.selection;
            return tree.setText(viewportStatusText_, std::format("{} x {}  |  Drag to move  |  Shift: reselect",
                                                               region.width, region.height));
        }
        return tree.setText(viewportStatusText_, "Drag to select tiles  |  Ctrl+C / Ctrl+V");
    }
    if (tileMapEditingContext()) {
        return tree.setText(viewportStatusText_, viewportToolMode_ == ViewportToolMode::TileErase
            ? "Drag to erase tiles   /   Esc cancels" : "Drag to paint tiles   /   Esc cancels");
    }
    return tree.setText(viewportStatusText_, std::format("Zoom {:.0f}%    /    Grid {}    /    Snap {}    /    {} selected",
        viewportZoomPercent_, viewportGridVisibleNodeCount_ != 0U ? "on" : "off",
        viewportTransformGizmo_.snap().enabled ? "on" : "off", viewportSelectedEntityCount_));
}

} // namespace Tina::EditorApp::WorkspaceInternal
