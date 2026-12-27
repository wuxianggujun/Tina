#include "EditorWorkspaceState.hpp"

#include <tina/asset/AssetTypedViews.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {
constexpr float CanvasWidth = 272.0F;
constexpr float CanvasHeight = 156.0F;
constexpr float MarkerMargin = 7.0F;
}

Core::Status EditorWorkspaceState::buildSpriteRegion(UiBuildContext& ui, UI::UINodeId parent)
{
    auto& control = inspectorTools_.sprite;
    auto& layout = control.layout;
    layout.size.width = UI::UILayoutLength::Percent(100.0F);
    layout.flexContainer.direction = UI::UIFlexDirection::Column;
    layout.flexContainer.alignItems = UI::UIAxisAlignment::Center;
    layout.flexContainer.gap.row = ui.productTheme.spacing.space4;
    layout.flexItem.shrink = 0.0F;
    layout.visibility = UI::UIVisibility::Collapsed;
    auto panel = ui.createPanel(parent, layout);
    if (!panel) return Core::failure(std::move(panel.error()));
    control.root = *panel;
    auto descriptor = UI::makePanelElement(fixedSize(CanvasWidth, CanvasHeight));
    descriptor.visual.boxPaint = UI::makeSolidBox(ui.productTheme.colors.surfaceContainerLow);
    descriptor.pointerHitPolicy = UI::UIPointerHitPolicy::Targetable;
    descriptor.semantics.mode = UI::UISemanticsMode::Publish;
    descriptor.semantics.name = "Sprite region and pivot preview";
    descriptor.semantics.description = "Drag to crop or move the pivot. Numeric UV and Pivot fields are below.";
    auto canvas = ui.tree.createElement(*panel, descriptor);
    if (!canvas) return Core::failure(std::move(canvas.error()));
    control.canvas = *canvas;
    if (auto s = bindInspectorDrag(ui, *canvas, EditorInspectorTools::AxisCount); !s) return s;
    auto summary = ui.createLabel(*panel, {}, fillWidth(22.0F), ui.secondaryText);
    if (!summary) return Core::failure(std::move(summary.error()));
    control.summary = *summary;
    if (auto s = ui.tree.setTextWrapMode(*summary, UI::UITextWrapMode::NoWrap); !s) return s;
    if (auto s = ui.tree.setTextOverflow(*summary, UI::UITextOverflow::Ellipsis); !s) return s;
    auto row = fillWidth(ui.productTheme.controls.buttonHeight);
    row.flexContainer.direction = UI::UIFlexDirection::Row;
    row.flexContainer.gap.column = ui.productTheme.spacing.space4;
    auto buttons = ui.createPanel(*panel, row);
    if (!buttons) return Core::failure(std::move(buttons.error()));
    if (auto s = bindInspectorTool(ui, *buttons, control.mode, "Edit pivot",
                                  InspectorToolAction::TogglePivotMode); !s) return s;
    if (auto s = bindInspectorTool(ui, *buttons, control.reset, "Full image",
                                  InspectorToolAction::ResetRegion); !s) return s;
    return bindInspectorTool(ui, *buttons, control.center, "Center pivot", InspectorToolAction::CenterPivot);
}

Core::Status EditorWorkspaceState::refreshSpriteRegion(PrimaryWindowUITreeUpdater& tree,
    const AssetFormat::World2DSpriteDesc& sprite, bool single, bool editable)
{
    auto& control = inspectorTools_.sprite;
    const auto textureId = [&]() -> Core::AssetId {
        if (!single || !assetResources_.system || !spriteBindings_) return {};
        const auto* asset = projectAssets_.inspectorSnapshot(sprite.spriteId);
        if (!asset) return {};
        if (asset->assetKind == AssetFormat::AssetKind::Texture2D) return sprite.spriteId;
        if (asset->assetKind == AssetFormat::AssetKind::Sprite) {
            for (const auto& dep : asset->dependencies) {
                if (dep.expectedKind == AssetFormat::AssetKind::Texture2D) return dep.assetId;
            }
        }
        return {};
    }();
    UI::UIImageSource source{};
    if (textureId) {
        const auto handle = loadedAsset(textureId, AssetFormat::AssetKind::Texture2D);
        const auto* file = handle && spriteBindings_->bindingKey(handle) != 0U
            ? assetResources_.system->tryGet(handle) : nullptr;
        if (file) {
            if (auto texture = Asset::parseTexture2DFromCooked(*file); texture && texture->width && texture->height) {
                source.texture = textureId;
                source.sourcePixels = {0U, 0U, texture->width, texture->height};
                source.texturePixelExtent = {texture->width, texture->height};
                source.intrinsicLogicalSize = {static_cast<float>(texture->width), static_cast<float>(texture->height)};
            }
        }
    }
    control.available = static_cast<bool>(source.texture);
    control.editable = control.available && editable;
    control.layout.visibility = control.available ? UI::UIVisibility::Visible : UI::UIVisibility::Collapsed;
    if (auto s = tree.setLayoutStyle(control.root, control.layout); !s) return s;
    if (!control.available) {
        control.image = {};
        return tree.setCanvasCommands(control.canvas, {});
    }
    for (const auto node : {control.canvas, control.mode, control.reset, control.center}) {
        if (auto s = tree.setEnabled(node, editable); !s) return s;
    }
    control.image = source;
    control.flipX = sprite.flipX;
    control.flipY = sprite.flipY;
    control.value = {};
    if (AssetFormat::hasFlag(sprite.overrides, AssetFormat::World2DSpriteOverrideFlags::UvRect)) {
        control.value = {sprite.uvU0, sprite.uvV0, sprite.uvU1, sprite.uvV1};
    }
    if (AssetFormat::hasFlag(sprite.overrides, AssetFormat::World2DSpriteOverrideFlags::Pivot)) {
        control.value.pivotX = sprite.pivotX;
        control.value.pivotY = sprite.pivotY;
    }
    const float w = source.intrinsicLogicalSize.width;
    const float h = source.intrinsicLogicalSize.height;
    const float scale = (std::min)((CanvasWidth - 2.0F * MarkerMargin) / w,
                                   (CanvasHeight - 2.0F * MarkerMargin) / h);
    control.imageRect = {(CanvasWidth - w * scale) * 0.5F, (CanvasHeight - h * scale) * 0.5F,
                         w * scale, h * scale};
    return paintSpriteRegion(tree, control.value);
}

Core::Status EditorWorkspaceState::paintSpriteRegion(PrimaryWindowUITreeUpdater& tree, SpriteRegion region) try
{
    const auto& control = inspectorTools_.sprite;
    auto theme = tree.productTheme();
    if (!theme) return Core::failure(std::move(theme.error()));
    const auto& r = control.imageRect;
    const auto& extent = control.image.texturePixelExtent;
    std::array<UI::UICanvasCommand, 16> commands{};
    Core::usize count = 0;
    const auto box = [&](float x, float y, float w, float h, UI::UIStraightSrgba8Color color) {
        if (w > 0.0F && h > 0.0F) commands[count++] = {.bounds = {x, y, w, h}, .color = color};
    };
    commands[count++] = {.kind = UI::UICanvasCommandKind::Image, .bounds = r,
                         .color = {255, 255, 255, 255}, .imageSource = control.image,
                         .imageSampling = UI::UIImageSampling::Nearest};
    const float left = r.x + region.left * r.width;
    const float top = r.y + region.top * r.height;
    const float right = r.x + region.right * r.width;
    const float bottom = r.y + region.bottom * r.height;
    const auto shade = theme->colors.scrim;
    box(r.x, r.y, r.width, top - r.y, shade);
    box(r.x, bottom, r.width, r.y + r.height - bottom, shade);
    box(r.x, top, left - r.x, bottom - top, shade);
    box(right, top, r.x + r.width - right, bottom - top, shade);
    const auto color = theme->colors.primary;
    box(left - 1.0F, top - 1.0F, right - left + 2.0F, 1.5F, color);
    box(left - 1.0F, bottom - 0.5F, right - left + 2.0F, 1.5F, color);
    box(left - 1.0F, top, 1.5F, bottom - top, color);
    box(right - 0.5F, top, 1.5F, bottom - top, color);
    // UVs describe the unflipped source. Mark the point actually anchored in the scene.
    const float px = control.flipX ? 1.0F - region.pivotX : region.pivotX;
    const float py = control.flipY ? region.pivotY : 1.0F - region.pivotY;
    if (px >= 0.0F && px <= 1.0F && py >= 0.0F && py <= 1.0F) {
        const float x = left + px * (right - left);
        const float y = top + py * (bottom - top);
        commands[count++] = {.kind = UI::UICanvasCommandKind::SolidEllipse,
            .bounds = {x - 5.0F, y - 5.0F, 10.0F, 10.0F}, .color = theme->colors.surface};
        box(x - 6.0F, y - 1.0F, 12.0F, 2.0F, theme->colors.warning);
        box(x - 1.0F, y - 6.0F, 2.0F, 12.0F, theme->colors.warning);
    }
    const auto summary = control.pivotMode
        ? std::format("Move pivot   /   X {:.3f}   Y {:.3f}", region.pivotX, region.pivotY)
        : std::format("Drag to crop   /   {} × {} px",
                      std::lround((region.right - region.left) * static_cast<float>(extent.width)),
                      std::lround((region.bottom - region.top) * static_cast<float>(extent.height)));
    if (auto s = tree.setText(control.summary, summary); !s) return s;
    return tree.setCanvasCommands(control.canvas, {commands.data(), count});
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Sprite region summary allocation failed");
}

} // namespace Tina::EditorApp::WorkspaceInternal
