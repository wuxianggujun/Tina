#include "UIPropertyNormalization.hpp"

#include "UIGridControlValidation.hpp"

#include <tina/ui/UIErrors.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace Tina::UI::Detail {
namespace {

[[nodiscard]] float normalizeFloat(float value) noexcept
{
    return value == 0.0F ? 0.0F : value;
}

[[nodiscard]] bool isFiniteNonNegative(float value) noexcept
{
    return std::isfinite(value) && value >= 0.0F;
}

[[nodiscard]] Core::Status normalizeLayoutLength(
    UILayoutLength& length, bool allowAuto)
{
    switch (length.unit)
    {
    case UILayoutLengthUnit::Auto:
    case UILayoutLengthUnit::MinContent:
    case UILayoutLengthUnit::MaxContent:
        if (!allowAuto)
        {
            return Core::failure(UIErrorCode::InvalidLayout,
                                 "UI intrinsic layout length is not allowed here");
        }
        length.value = 0.0F;
        return Core::success();
    case UILayoutLengthUnit::Px:
        if (!isFiniteNonNegative(length.value))
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI layout length must be finite and non-negative");
        }
        length.value = normalizeFloat(length.value);
        return Core::success();
    case UILayoutLengthUnit::Percent:
        if (!isFiniteNonNegative(length.value) || length.value > 100.0F)
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI layout percent must be finite and within 0..100");
        }
        length.value = normalizeFloat(length.value);
        return Core::success();
    }

    return Core::failure(UIErrorCode::InvalidLayout,
                         "UI layout length unit is invalid");
}

[[nodiscard]] Core::Status normalizeOverlayOffsetLength(
    UILayoutLength& length)
{
    switch (length.unit)
    {
    case UILayoutLengthUnit::Auto:
        return Core::failure(UIErrorCode::InvalidLayout,
                             "UI overlay offset cannot be Auto");
    case UILayoutLengthUnit::Px:
        if (!std::isfinite(length.value))
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI overlay pixel offset must be finite");
        }
        length.value = normalizeFloat(length.value);
        return Core::success();
    case UILayoutLengthUnit::Percent:
        if (!std::isfinite(length.value) ||
            length.value < -100.0F || length.value > 100.0F)
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI overlay percent offset must be finite and within -100..100");
        }
        length.value = normalizeFloat(length.value);
        return Core::success();
    case UILayoutLengthUnit::MinContent:
    case UILayoutLengthUnit::MaxContent:
        return Core::failure(
            UIErrorCode::InvalidLayout,
            "UI overlay offset cannot use an intrinsic content length");
    }

    return Core::failure(UIErrorCode::InvalidLayout,
                         "UI overlay offset unit is invalid");
}

[[nodiscard]] Core::Status normalizeSpacing(float& value)
{
    if (!isFiniteNonNegative(value))
    {
        return Core::failure(
            UIErrorCode::InvalidLayout,
            "UI layout spacing must be finite and non-negative");
    }
    value = normalizeFloat(value);
    return Core::success();
}

[[nodiscard]] Core::Status normalizeEdgeSpacing(UIEdgeSpacing& spacing)
{
    if (Core::Status status = normalizeSpacing(spacing.left); !status)
    {
        return status;
    }
    if (Core::Status status = normalizeSpacing(spacing.top); !status)
    {
        return status;
    }
    if (Core::Status status = normalizeSpacing(spacing.right); !status)
    {
        return status;
    }
    return normalizeSpacing(spacing.bottom);
}

[[nodiscard]] Core::Status normalizeGap(UILayoutGap& gap)
{
    if (Core::Status status = normalizeSpacing(gap.row); !status)
    {
        return status;
    }
    return normalizeSpacing(gap.column);
}

[[nodiscard]] Core::Status normalizeMinMaxSpec(UILayoutMinMaxSpec& minMax)
{
    if (Core::Status status = normalizeLayoutLength(minMax.minWidth, true);
        !status)
    {
        return status;
    }
    if (Core::Status status = normalizeLayoutLength(minMax.minHeight, true);
        !status)
    {
        return status;
    }
    if (Core::Status status = normalizeLayoutLength(minMax.maxWidth, true);
        !status)
    {
        return status;
    }
    return normalizeLayoutLength(minMax.maxHeight, true);
}

[[nodiscard]] Core::Status normalizeGridTracks(UIGridTrackList& tracks)
{
    if (tracks.count > UIGridTrackCapacity)
    {
        return Core::failure(
            UIErrorCode::InvalidLayout,
            "UI Grid track count exceeds the fixed per-axis capacity");
    }
    for (usize index = 0; index < tracks.count; ++index)
    {
        UIGridTrack& track = tracks.tracks[index];
        switch (track.unit)
        {
        case UIGridTrackUnit::Auto:
            track.value = 0.0F;
            break;
        case UIGridTrackUnit::Px:
            if (!isFiniteNonNegative(track.value))
            {
                return Core::failure(
                    UIErrorCode::InvalidLayout,
                    "UI Grid pixel track must be finite and non-negative");
            }
            track.value = normalizeFloat(track.value);
            break;
        case UIGridTrackUnit::Fraction:
            if (!std::isfinite(track.value) || track.value <= 0.0F)
            {
                return Core::failure(
                    UIErrorCode::InvalidLayout,
                    "UI Grid fraction track must be finite and positive");
            }
            track.value = normalizeFloat(track.value);
            break;
        default:
            return Core::failure(UIErrorCode::InvalidLayout,
                                 "UI Grid track unit is invalid");
        }
    }
    for (usize index = tracks.count; index < tracks.tracks.size(); ++index)
    {
        tracks.tracks[index] = UIGridTrack::Auto();
    }
    return Core::success();
}

[[nodiscard]] bool isValidFlexDirection(UIFlexDirection value) noexcept
{
    return value == UIFlexDirection::Row ||
           value == UIFlexDirection::Column;
}

[[nodiscard]] bool isValidFlexWrap(UIFlexWrap value) noexcept
{
    return value == UIFlexWrap::NoWrap || value == UIFlexWrap::Wrap;
}

[[nodiscard]] bool isValidContainerLayout(UIContainerLayout value) noexcept
{
    return value == UIContainerLayout::Flex ||
           value == UIContainerLayout::Grid;
}

[[nodiscard]] bool isValidJustifyContent(UIJustifyContent value) noexcept
{
    return value == UIJustifyContent::Start ||
           value == UIJustifyContent::Center ||
           value == UIJustifyContent::End ||
           value == UIJustifyContent::SpaceBetween;
}

[[nodiscard]] bool isValidAlignContent(UIAlignContent value) noexcept
{
    return value == UIAlignContent::Start || value == UIAlignContent::Center ||
           value == UIAlignContent::End ||
           value == UIAlignContent::SpaceBetween ||
           value == UIAlignContent::Stretch;
}

[[nodiscard]] bool isValidAxisAlignment(UIAxisAlignment value) noexcept
{
    return value == UIAxisAlignment::Start || value == UIAxisAlignment::Center ||
           value == UIAxisAlignment::End || value == UIAxisAlignment::Stretch;
}

[[nodiscard]] bool isValidAlignSelf(UIAlignSelf value) noexcept
{
    return value == UIAlignSelf::Auto || value == UIAlignSelf::Start ||
           value == UIAlignSelf::Center || value == UIAlignSelf::End ||
           value == UIAlignSelf::Stretch;
}

[[nodiscard]] bool isValidPlacement(UILayoutPlacement value) noexcept
{
    return value == UILayoutPlacement::Flow || value == UILayoutPlacement::Overlay;
}

[[nodiscard]] bool isValidVisibility(UIVisibility value) noexcept
{
    return value == UIVisibility::Visible || value == UIVisibility::Hidden ||
           value == UIVisibility::Collapsed;
}

[[nodiscard]] bool isValidScrollAxes(UIScrollAxes axes) noexcept
{
    return axes == UIScrollAxes::None || axes == UIScrollAxes::Horizontal ||
           axes == UIScrollAxes::Vertical || axes == UIScrollAxes::Both;
}

[[nodiscard]] bool isValidScrollBarVisibility(
    UIScrollBarVisibility visibility) noexcept
{
    return visibility == UIScrollBarVisibility::Auto ||
           visibility == UIScrollBarVisibility::Always ||
           visibility == UIScrollBarVisibility::Hidden;
}

} // namespace

Core::Result<NormalizedUIContextCapacityConfig>
normalizeUIContextCapacityConfig(UIContextCapacityConfig config)
{
    if (Core::Status status = validateUIContextCapacityConfig(config); !status)
    {
        return Core::failure(status.error());
    }

    const auto deriveFromNodeCapacity = [nodeCapacity = config.nodeCapacity](
                                            usize configuredCapacity) noexcept {
        return configuredCapacity == 0 ? nodeCapacity : configuredCapacity;
    };
    const auto deriveComponentCapacity = [nodeCapacity = config.nodeCapacity](
                                             usize configuredCapacity,
                                             usize defaultCapacity) noexcept {
        return configuredCapacity == 0
                   ? (std::min)(nodeCapacity, defaultCapacity)
                   : configuredCapacity;
    };
    return NormalizedUIContextCapacityConfig{
        .nodeCapacity = config.nodeCapacity,
        .rootCapacity = config.rootCapacity,
        .dirtyQueueCapacity = deriveFromNodeCapacity(config.dirtyQueueCapacity),
        .layoutSnapshotCapacity = deriveFromNodeCapacity(config.layoutSnapshotCapacity),
        .hitSnapshotCapacity = deriveFromNodeCapacity(config.hitSnapshotCapacity),
        .paintSnapshotCapacity = deriveFromNodeCapacity(config.paintSnapshotCapacity),
        .canvasCommandCapacity = deriveFromNodeCapacity(config.canvasCommandCapacity),
        .imageContentCapacity = deriveFromNodeCapacity(config.imageContentCapacity),
        .routePathCapacity = deriveFromNodeCapacity(config.routePathCapacity),
        .layoutDebuggerSnapshotCapacity = config.layoutDebuggerSnapshotCapacity,
        .routedPointerListenerCapacity =
            deriveFromNodeCapacity(config.routedPointerListenerCapacity),
        .buttonActionCapacity = deriveFromNodeCapacity(config.buttonActionCapacity),
        .textByteCapacity = config.textByteCapacity == 0
                                ? UIContextCapacityConfig::DefaultTextByteCapacity
                                : config.textByteCapacity,
        .glyphAtlas = config.glyphAtlas,
        .textEditVisualLineCapacity = config.textEditVisualLineCapacity == 0
                                          ? UIContextCapacityConfig::DefaultTextEditVisualLineCapacity
                                          : config.textEditVisualLineCapacity,
        .styleClassCapacity = config.styleClassCapacity,
        .styleTokenCapacity = config.styleTokenCapacity,
        .styleRuleCapacity = config.styleRuleCapacity,
        .styleBucketCapacity = config.styleBucketCapacity,
        .styleRulesPerBucketCapacity = config.styleRulesPerBucketCapacity,
        .nodeStyleClassLinkCapacity =
            config.nodeStyleClassLinkCapacity == 0
                ? config.nodeCapacity * 4U
                : config.nodeStyleClassLinkCapacity,
        .motionTrackCapacity = config.motionTrackCapacity == 0
                                   ? UIContextCapacityConfig::DefaultMotionTrackCapacity
                                   : config.motionTrackCapacity,
        .timelineCapacity = config.timelineCapacity == 0
                                ? UIContextCapacityConfig::DefaultTimelineCapacity
                                : config.timelineCapacity,
        .timelineTrackCapacity = config.timelineTrackCapacity == 0
                                     ? UIContextCapacityConfig::DefaultTimelineTrackCapacity
                                     : config.timelineTrackCapacity,
        .timelineKeyframeCapacity = config.timelineKeyframeCapacity == 0
                                        ? UIContextCapacityConfig::DefaultTimelineKeyframeCapacity
                                        : config.timelineKeyframeCapacity,
        .activeTimelineCapacity = config.activeTimelineCapacity == 0
                                      ? (std::min)(
                                            UIContextCapacityConfig::DefaultActiveTimelineCapacity,
                                            config.timelineCapacity == 0
                                                ? UIContextCapacityConfig::DefaultTimelineCapacity
                                                : config.timelineCapacity)
                                      : config.activeTimelineCapacity,
        .flowLayerCapacity = config.flowLayerCapacity == 0
                                 ? (std::min)(UIContextCapacityConfig::DefaultFlowLayerCapacity,
                                              config.nodeCapacity)
                                 : config.flowLayerCapacity,
        .flowScreenCapacity = config.flowScreenCapacity == 0
                                  ? (std::min)(UIContextCapacityConfig::DefaultFlowScreenCapacity,
                                               config.nodeCapacity)
                                  : config.flowScreenCapacity,
        .componentStates = {
            .tooltipCapacity = deriveComponentCapacity(
                config.componentStates.tooltipCapacity,
                UIComponentStateCapacityConfig::DefaultTooltipCapacity),
            .dialogCapacity = deriveComponentCapacity(
                config.componentStates.dialogCapacity,
                UIComponentStateCapacityConfig::DefaultDialogCapacity),
            .splitViewCapacity = deriveComponentCapacity(
                config.componentStates.splitViewCapacity,
                UIComponentStateCapacityConfig::DefaultSplitViewCapacity),
            .splitterCapacity = deriveComponentCapacity(
                config.componentStates.splitterCapacity,
                UIComponentStateCapacityConfig::DefaultSplitterCapacity),
            .tabViewCapacity = deriveComponentCapacity(
                config.componentStates.tabViewCapacity,
                UIComponentStateCapacityConfig::DefaultTabViewCapacity),
            .tabCapacity = deriveComponentCapacity(
                config.componentStates.tabCapacity,
                UIComponentStateCapacityConfig::DefaultTabCapacity),
            .menuCapacity = deriveComponentCapacity(
                config.componentStates.menuCapacity,
                UIComponentStateCapacityConfig::DefaultMenuCapacity),
            .menuItemCapacity = deriveComponentCapacity(
                config.componentStates.menuItemCapacity,
                UIComponentStateCapacityConfig::DefaultMenuItemCapacity),
            .virtualGridViewCapacity = deriveComponentCapacity(
                config.componentStates.virtualGridViewCapacity,
                UIComponentStateCapacityConfig::DefaultVirtualGridViewCapacity),
            .virtualGridItemCapacity = deriveComponentCapacity(
                config.componentStates.virtualGridItemCapacity,
                UIComponentStateCapacityConfig::DefaultVirtualGridItemCapacity),
            .dataGridCapacity = deriveComponentCapacity(
                config.componentStates.dataGridCapacity,
                UIComponentStateCapacityConfig::DefaultDataGridCapacity),
            .dataGridColumnCapacity = deriveComponentCapacity(
                config.componentStates.dataGridColumnCapacity,
                UIComponentStateCapacityConfig::DefaultDataGridColumnCapacity),
            .dataGridRowCapacity = deriveComponentCapacity(
                config.componentStates.dataGridRowCapacity,
                UIComponentStateCapacityConfig::DefaultDataGridRowCapacity),
            .dataGridCellCapacity = deriveComponentCapacity(
                config.componentStates.dataGridCellCapacity,
                UIComponentStateCapacityConfig::DefaultDataGridCellCapacity),
        },
        .applyDefaultProductChrome = config.applyDefaultProductChrome,
    };
}

bool isValidImageSource(const UIImageSource& source) noexcept
{
    const bool validExtent = source.texturePixelExtent.width != 0 &&
                             source.texturePixelExtent.height != 0;
    const bool validSourceRect = source.sourcePixels.width != 0 &&
                                 source.sourcePixels.height != 0 &&
                                 source.sourcePixels.x <= source.texturePixelExtent.width &&
                                 source.sourcePixels.y <= source.texturePixelExtent.height &&
                                 source.sourcePixels.width <=
                                     source.texturePixelExtent.width - source.sourcePixels.x &&
                                 source.sourcePixels.height <=
                                     source.texturePixelExtent.height - source.sourcePixels.y;
    const bool validIntrinsic = std::isfinite(source.intrinsicLogicalSize.width) &&
                                std::isfinite(source.intrinsicLogicalSize.height) &&
                                source.intrinsicLogicalSize.width > 0.0F &&
                                source.intrinsicLogicalSize.height > 0.0F;
    return source.texture.hasValue() && validExtent && validSourceRect && validIntrinsic;
}

bool isValidImageSampling(UIImageSampling sampling) noexcept
{
    return sampling >= UIImageSampling::Linear && sampling <= UIImageSampling::Nearest;
}

Core::Result<UIImageContent> normalizeImageContent(UIImageContent content)
{
    const bool validFit = content.fit >= UIImageFit::Fill && content.fit <= UIImageFit::None;
    if (!isValidImageSource(content.source) || !validFit || !isValidImageSampling(content.sampling) ||
        !isValidContentAlignment(content.alignment))
    {
        return Core::failure(UIErrorCode::InvalidElementDescriptor,
                             "UI image source, geometry, fit, sampling, and alignment must be valid");
    }
    content.source.intrinsicLogicalSize.width = normalizeFloat(content.source.intrinsicLogicalSize.width);
    content.source.intrinsicLogicalSize.height = normalizeFloat(content.source.intrinsicLogicalSize.height);
    return content;
}

bool isValidLogicalCornerRadii(const UILogicalCornerRadii& radii) noexcept
{
    return std::isfinite(radii.topLeft) && radii.topLeft >= 0.0F &&
           std::isfinite(radii.topRight) && radii.topRight >= 0.0F &&
           std::isfinite(radii.bottomRight) && radii.bottomRight >= 0.0F &&
           std::isfinite(radii.bottomLeft) && radii.bottomLeft >= 0.0F;
}

UIBoxPaint normalizeBoxPaint(UIBoxPaint paint) noexcept
{
    const auto clearNonRectChrome = [&paint]() noexcept {
        paint.borderWidth = 0.0F;
        paint.borderLight = {};
        paint.borderDark = {};
        paint.shadow = {};
        paint.shadowOffsetX = 0.0F;
        paint.shadowOffsetY = 0.0F;
        paint.cornerRadii = {};
    };
    const auto clearPrimitiveGeometry = [&paint]() noexcept {
        paint.primitive = UIBoxPrimitiveKind::Rectangle;
        paint.line = {};
        paint.ellipseStrokeWidth = 0.0F;
    };
    switch (paint.primitive)
    {
    case UIBoxPrimitiveKind::Rectangle:
        paint.line = {};
        paint.ellipseStrokeWidth = 0.0F;
        break;
    case UIBoxPrimitiveKind::Ellipse:
        if (!std::isfinite(paint.ellipseStrokeWidth) || paint.ellipseStrokeWidth < 0.0F)
        {
            paint.solidFill.reset();
            clearPrimitiveGeometry();
            clearNonRectChrome();
        }
        else
        {
            paint.ellipseStrokeWidth = normalizeFloat(paint.ellipseStrokeWidth);
            paint.line = {};
            clearNonRectChrome();
        }
        break;
    case UIBoxPrimitiveKind::Line:
    {
        const float lineLength = std::hypot(
            paint.line.end.x - paint.line.start.x,
            paint.line.end.y - paint.line.start.y);
        if (!std::isfinite(paint.line.start.x) || !std::isfinite(paint.line.start.y) ||
            !std::isfinite(paint.line.end.x) || !std::isfinite(paint.line.end.y) ||
            !std::isfinite(paint.line.thickness) || paint.line.thickness <= 0.0F)
        {
            // Invalid geometry is deliberately blank rather than silently
            // becoming a rectangle over the entire layout envelope.
            paint.solidFill.reset();
            clearPrimitiveGeometry();
            clearNonRectChrome();
        }
        else if (!std::isfinite(lineLength) || lineLength <= 0.0F)
        {
            paint.solidFill.reset();
            clearPrimitiveGeometry();
            clearNonRectChrome();
        }
        else
        {
            paint.line.start.x = normalizeFloat(paint.line.start.x);
            paint.line.start.y = normalizeFloat(paint.line.start.y);
            paint.line.end.x = normalizeFloat(paint.line.end.x);
            paint.line.end.y = normalizeFloat(paint.line.end.y);
            paint.line.thickness = normalizeFloat(paint.line.thickness);
            paint.ellipseStrokeWidth = 0.0F;
            clearNonRectChrome();
        }
        break;
    }
    default:
        paint.solidFill.reset();
        clearPrimitiveGeometry();
        clearNonRectChrome();
        break;
    }
    if (paint.solidFill.has_value() && paint.solidFill->color.alpha == 0)
    {
        paint.solidFill.reset();
    }
    if (!(std::isfinite(paint.borderWidth) && paint.borderWidth > 0.0F))
    {
        paint.borderWidth = 0.0F;
        paint.borderLight = {};
        paint.borderDark = {};
    }
    if (paint.borderLight.alpha == 0 && paint.borderDark.alpha == 0)
    {
        paint.borderWidth = 0.0F;
    }
    if (!(std::isfinite(paint.shadowOffsetX) &&
          std::isfinite(paint.shadowOffsetY)) ||
        paint.shadow.alpha == 0)
    {
        paint.shadow = {};
        paint.shadowOffsetX = 0.0F;
        paint.shadowOffsetY = 0.0F;
    }
    const auto normalizeCornerRadius = [](float radius) noexcept {
        return std::isfinite(radius) && radius > 0.0F
                   ? normalizeFloat(radius)
                   : 0.0F;
    };
    paint.cornerRadii = {
        .topLeft = normalizeCornerRadius(paint.cornerRadii.topLeft),
        .topRight = normalizeCornerRadius(paint.cornerRadii.topRight),
        .bottomRight = normalizeCornerRadius(paint.cornerRadii.bottomRight),
        .bottomLeft = normalizeCornerRadius(paint.cornerRadii.bottomLeft),
    };
    return paint;
}

Core::Result<UIScrollViewStyle>
normalizeScrollViewStyle(UIScrollViewStyle style)
{
    if (!isValidScrollAxes(style.axes) ||
        !isValidScrollBarVisibility(style.scrollBarVisibility) ||
        !(std::isfinite(style.wheelStep) && style.wheelStep > 0.0F))
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI ScrollView axes/visibility must be valid and wheel step must be finite and positive");
    }
    style.wheelStep = normalizeFloat(style.wheelStep);
    return style;
}

Core::Result<UIScrollViewPaint>
normalizeScrollViewPaint(UIScrollViewPaint paint)
{
    if (!(std::isfinite(paint.thickness) && paint.thickness > 0.0F) ||
        !(std::isfinite(paint.minThumbExtent) &&
          paint.minThumbExtent > 0.0F))
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI ScrollView scrollbar thickness and minimum thumb extent must be finite and positive");
    }
    paint.thickness = normalizeFloat(paint.thickness);
    paint.minThumbExtent = normalizeFloat(paint.minThumbExtent);
    return paint;
}

Core::Result<UIScrollOffset> normalizeScrollOffset(UIScrollOffset offset)
{
    if (!std::isfinite(offset.x) || !std::isfinite(offset.y) ||
        offset.x < 0.0F || offset.y < 0.0F)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI ScrollView offset must contain finite non-negative coordinates");
    }
    offset.x = normalizeFloat(offset.x);
    offset.y = normalizeFloat(offset.y);
    return offset;
}

Core::Result<UIListViewCreateConfig>
normalizeListViewCreateConfig(UIListViewCreateConfig config)
{
    if (config.materializedItemCapacity == 0 ||
        config.materializedItemCapacity >
            UIListViewCreateConfig::MaximumMaterializedItemCapacity)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI ListView materialized item capacity must be within the supported range");
    }
    return config;
}

Core::Result<UIListViewStyle>
normalizeListViewStyle(UIListViewStyle style)
{
    if (!(std::isfinite(style.rowHeight) && style.rowHeight > 0.0F) ||
        !isValidScrollBarVisibility(style.scrollBarVisibility) ||
        !(std::isfinite(style.wheelStep) && style.wheelStep > 0.0F) ||
        !(std::isfinite(style.iconExtent) && style.iconExtent > 0.0F) ||
        !(std::isfinite(style.iconGap) && style.iconGap >= 0.0F) ||
        (style.rowTextOverflow != UITextOverflow::Clip &&
         style.rowTextOverflow != UITextOverflow::Ellipsis))
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI ListView requires valid row, scroll, icon and text overflow settings");
    }
    style.rowHeight = normalizeFloat(style.rowHeight);
    style.wheelStep = normalizeFloat(style.wheelStep);
    style.iconExtent = normalizeFloat(style.iconExtent);
    style.iconGap = normalizeFloat(style.iconGap);
    return style;
}

Core::Result<UIListViewPaint>
normalizeListViewPaint(UIListViewPaint paint)
{
    auto scrollBar = normalizeScrollViewPaint(paint.scrollBar);
    if (!scrollBar)
    {
        return Core::failure(scrollBar.error());
    }
    paint.scrollBar = *scrollBar;
    return paint;
}

bool isValidListViewScrollAlignment(
    UIListViewScrollAlignment alignment) noexcept
{
    return alignment == UIListViewScrollAlignment::Nearest ||
           alignment == UIListViewScrollAlignment::Start ||
           alignment == UIListViewScrollAlignment::Center ||
           alignment == UIListViewScrollAlignment::End;
}

Core::Result<UITreeViewCreateConfig>
normalizeTreeViewCreateConfig(UITreeViewCreateConfig config)
{
    if (config.materializedItemCapacity == 0 ||
        config.materializedItemCapacity >
            UITreeViewCreateConfig::MaximumMaterializedItemCapacity)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI TreeView materialized item capacity must be within the supported range");
    }
    return config;
}

Core::Result<UITreeViewStyle>
normalizeTreeViewStyle(UITreeViewStyle style)
{
    if (!(std::isfinite(style.rowHeight) && style.rowHeight > 0.0F) ||
        !isValidScrollBarVisibility(style.scrollBarVisibility) ||
        !(std::isfinite(style.wheelStep) && style.wheelStep > 0.0F) ||
        !(std::isfinite(style.indentation) && style.indentation >= 0.0F) ||
        !(std::isfinite(style.disclosureExtent) &&
          style.disclosureExtent > 0.0F) ||
        !(std::isfinite(style.disclosureGap) && style.disclosureGap >= 0.0F) ||
        !(std::isfinite(style.iconExtent) && style.iconExtent > 0.0F) ||
        !(std::isfinite(style.iconGap) && style.iconGap >= 0.0F) ||
        (style.rowTextOverflow != UITextOverflow::Clip &&
         style.rowTextOverflow != UITextOverflow::Ellipsis))
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI TreeView requires valid row, scroll, indentation, disclosure, icon and text overflow settings");
    }
    style.rowHeight = normalizeFloat(style.rowHeight);
    style.wheelStep = normalizeFloat(style.wheelStep);
    style.indentation = normalizeFloat(style.indentation);
    style.disclosureExtent = normalizeFloat(style.disclosureExtent);
    style.disclosureGap = normalizeFloat(style.disclosureGap);
    style.iconExtent = normalizeFloat(style.iconExtent);
    style.iconGap = normalizeFloat(style.iconGap);
    return style;
}

Core::Result<UITreeViewPaint>
normalizeTreeViewPaint(UITreeViewPaint paint)
{
    auto scrollBar = normalizeScrollViewPaint(paint.scrollBar);
    if (!scrollBar)
    {
        return Core::failure(scrollBar.error());
    }
    paint.scrollBar = *scrollBar;
    return paint;
}

bool isValidTreeViewScrollAlignment(
    UITreeViewScrollAlignment alignment) noexcept
{
    return alignment == UITreeViewScrollAlignment::Nearest ||
           alignment == UITreeViewScrollAlignment::Start ||
           alignment == UITreeViewScrollAlignment::Center ||
           alignment == UITreeViewScrollAlignment::End;
}

Core::Result<UIVirtualGridViewCreateConfig>
normalizeVirtualGridViewCreateConfig(UIVirtualGridViewCreateConfig config)
{
    const auto validated = validateVirtualGridViewCreateConfig(config);
    if (!validated)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI VirtualGridView materialized item capacity must be within the supported range");
    }
    return *validated;
}

Core::Result<UIVirtualGridViewStyle>
normalizeVirtualGridViewStyle(UIVirtualGridViewStyle style)
{
    const auto validated = validateVirtualGridViewStyle(style);
    if (!validated)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI VirtualGridView geometry/wheel step must be finite and valid, visibility must be valid, and item text overflow must be Clip or Ellipsis");
    }
    style.minimumItemWidth = normalizeFloat(style.minimumItemWidth);
    style.itemHeight = normalizeFloat(style.itemHeight);
    style.columnGap = normalizeFloat(style.columnGap);
    style.rowGap = normalizeFloat(style.rowGap);
    style.wheelStep = normalizeFloat(style.wheelStep);
    return style;
}

Core::Result<UIVirtualGridViewPaint>
normalizeVirtualGridViewPaint(UIVirtualGridViewPaint paint)
{
    auto scrollBar = normalizeScrollViewPaint(paint.scrollBar);
    if (!scrollBar)
    {
        return Core::failure(scrollBar.error());
    }
    paint.scrollBar = *scrollBar;
    return paint;
}

bool isValidVirtualGridViewScrollAlignment(
    UIVirtualGridViewScrollAlignment alignment) noexcept
{
    return alignment == UIVirtualGridViewScrollAlignment::Nearest ||
           alignment == UIVirtualGridViewScrollAlignment::Start ||
           alignment == UIVirtualGridViewScrollAlignment::Center ||
           alignment == UIVirtualGridViewScrollAlignment::End;
}

Core::Result<UIDataGridCreateConfig>
normalizeDataGridCreateConfig(UIDataGridCreateConfig config)
{
    const auto validated = validateDataGridCreateConfig(config);
    if (!validated)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI DataGrid column and materialized row capacities must be within the supported ranges");
    }
    return *validated;
}

Core::Result<UIDataGridStyle>
normalizeDataGridStyle(UIDataGridStyle style)
{
    const auto validated = validateDataGridStyle(style);
    if (!validated)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI DataGrid header/row geometry and wheel step must be finite and valid, visibility must be valid, and text overflow must be Clip or Ellipsis");
    }
    style.columnHeaderHeight = normalizeFloat(style.columnHeaderHeight);
    style.rowHeight = normalizeFloat(style.rowHeight);
    style.wheelStep = normalizeFloat(style.wheelStep);
    return style;
}

Core::Result<UIDataGridPaint>
normalizeDataGridPaint(UIDataGridPaint paint)
{
    auto scrollBar = normalizeScrollViewPaint(paint.scrollBar);
    if (!scrollBar)
    {
        return Core::failure(scrollBar.error());
    }
    paint.scrollBar = *scrollBar;
    return paint;
}

bool isValidDataGridScrollAlignment(
    UIDataGridScrollAlignment alignment) noexcept
{
    return alignment == UIDataGridScrollAlignment::Nearest ||
           alignment == UIDataGridScrollAlignment::Start ||
           alignment == UIDataGridScrollAlignment::Center ||
           alignment == UIDataGridScrollAlignment::End;
}

Core::Result<UIPopupStyle> normalizePopupStyle(UIPopupStyle style)
{
    if ((style.placement != UIPopupPlacement::Auto &&
         style.placement != UIPopupPlacement::Below &&
         style.placement != UIPopupPlacement::Above) ||
        !std::isfinite(style.anchorGap) || style.anchorGap < 0.0F)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI Popup placement must be valid and anchor gap must be finite and non-negative");
    }
    style.anchorGap = normalizeFloat(style.anchorGap);
    return style;
}

Core::Result<UIDropdownPaint>
normalizeDropdownPaint(UIDropdownPaint paint)
{
    if (!(std::isfinite(paint.indicatorWidth) &&
          paint.indicatorWidth > 0.0F) ||
        !(std::isfinite(paint.indicatorHeight) &&
          paint.indicatorHeight > 0.0F) ||
        !std::isfinite(paint.indicatorInset) || paint.indicatorInset < 0.0F)
    {
        return Core::failure(
            UIErrorCode::InvalidControlValue,
            "UI Dropdown indicator size must be finite and positive and inset must be non-negative");
    }
    paint.indicatorWidth = normalizeFloat(paint.indicatorWidth);
    paint.indicatorHeight = normalizeFloat(paint.indicatorHeight);
    paint.indicatorInset = normalizeFloat(paint.indicatorInset);
    return paint;
}

Core::Status validateProductTheme(const UITheme& theme)
{
    const UIControlMetrics& controls = theme.controls;
    const UISpacingTokens& spacing = theme.spacing;
    const UIShapeTokens& shapes = theme.shapes;
    const UIElevationTokens& elevations = theme.elevations;
    const auto allFiniteNonNegative = [](std::initializer_list<float> values) noexcept {
        return std::ranges::all_of(values, [](float value) noexcept {
            return isFiniteNonNegative(value);
        });
    };
    const auto allFinitePositive = [](std::initializer_list<float> values) noexcept {
        return std::ranges::all_of(values, [](float value) noexcept {
            return std::isfinite(value) && value > 0.0F;
        });
    };
    const bool validScheme = theme.colorScheme == UIColorScheme::Dark ||
                             theme.colorScheme == UIColorScheme::Light;
    const bool validDensity = theme.density == UIDensity::Compact ||
                              theme.density == UIDensity::Comfortable;
    if (!validScheme || !validDensity ||
        !allFinitePositive({controls.commandBarHeight, controls.contextToolbarHeight,
                            controls.buttonHeight, controls.iconButtonExtent,
                            controls.iconExtent, controls.textEditHeight,
                            controls.checkboxHitExtent, controls.checkboxMarkExtent,
                            controls.radioIndicatorExtent, controls.switchWidth,
                            controls.switchHeight, controls.sliderHeight,
                            controls.sliderTrackThickness, controls.sliderThumbExtent,
                            controls.progressBarHeight, controls.tabHeight,
                            controls.menuItemHeight, controls.listRowHeight,
                            controls.treeRowHeight, controls.statusBarHeight,
                            controls.splitterHitExtent, controls.splitterLineThickness,
                            controls.tooltipMaxWidth, controls.dialogMinWidth,
                            controls.dropdownIndicatorWidth,
                            controls.dropdownIndicatorHeight,
                            controls.menuItemIndicatorExtent,
                            controls.menuSeparatorThickness,
                            controls.scrollBarThickness,
                            controls.scrollBarMinThumbExtent}) ||
        !allFiniteNonNegative({controls.panelBorderWidth, controls.panelCornerRadius,
                               controls.controlCornerRadius,
                               controls.checkboxIndicatorInset,
                               controls.switchThumbInset,
                               controls.switchCornerRadius,
                               controls.radioSelectedInset, controls.radioLabelGap,
                               controls.sliderContentInset,
                               controls.dropdownIndicatorInset,
                               controls.menuItemIndicatorGap}) ||
        !std::isfinite(controls.panelShadowOffsetX) ||
        !std::isfinite(controls.panelShadowOffsetY) ||
        !allFiniteNonNegative({shapes.none, shapes.extraSmall, shapes.smallRadius,
                               shapes.medium, shapes.large, shapes.full,
                               elevations.raisedOffsetY, elevations.floatingOffsetY,
                               elevations.modalOffsetY,
                               spacing.space0, spacing.space1, spacing.space2,
                               spacing.space3, spacing.space4, spacing.space5,
                               spacing.space6, spacing.space7, spacing.space8,
                               spacing.space9}) ||
        !(spacing.space0 <= spacing.space1 && spacing.space1 <= spacing.space2 &&
          spacing.space2 <= spacing.space3 && spacing.space3 <= spacing.space4 &&
          spacing.space4 <= spacing.space5 && spacing.space5 <= spacing.space6 &&
          spacing.space6 <= spacing.space7 && spacing.space7 <= spacing.space8 &&
          spacing.space8 <= spacing.space9) ||
        !(shapes.none <= shapes.extraSmall && shapes.extraSmall <= shapes.smallRadius &&
          shapes.smallRadius <= shapes.medium && shapes.medium <= shapes.large &&
          shapes.large <= shapes.full) ||
        controls.checkboxMarkExtent > controls.checkboxHitExtent ||
        controls.checkboxIndicatorInset * 2.0F >= controls.checkboxMarkExtent ||
        controls.radioSelectedInset * 2.0F >= controls.radioIndicatorExtent ||
        controls.switchHeight > controls.switchWidth ||
        controls.switchThumbInset * 2.0F >= controls.switchHeight ||
        controls.sliderTrackThickness > controls.sliderHeight ||
        controls.sliderThumbExtent > controls.sliderHeight ||
        controls.sliderContentInset < controls.sliderThumbExtent * 0.5F ||
        controls.progressBarHeight > controls.buttonHeight ||
        controls.splitterLineThickness > controls.splitterHitExtent ||
        controls.dropdownIndicatorHeight > controls.textEditHeight ||
        !(std::isfinite(theme.typography.display) && theme.typography.display > 0.0F) ||
        !(std::isfinite(theme.typography.title) && theme.typography.title > 0.0F) ||
        !(std::isfinite(theme.typography.section) && theme.typography.section > 0.0F) ||
        !(std::isfinite(theme.typography.body) && theme.typography.body > 0.0F) ||
        !(std::isfinite(theme.typography.control) && theme.typography.control > 0.0F) ||
        !(std::isfinite(theme.typography.caption) && theme.typography.caption > 0.0F))
    {
        return Core::failure(
            UIErrorCode::InvalidTheme,
            "UI Theme semantic tokens must be valid, finite, ordered and non-negative");
    }
    return Core::success();
}

Core::Result<UILayoutStyle> normalizeLayoutStyle(UILayoutStyle style)
{
    if (Core::Status status = normalizeLayoutLength(style.size.width, true);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeLayoutLength(style.size.height, true);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeMinMaxSpec(style.minMax); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeEdgeSpacing(style.margin); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeEdgeSpacing(style.padding); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeSpacing(style.flexItem.grow); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeSpacing(style.flexItem.shrink); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeLayoutLength(style.flexItem.basis, true);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeGap(style.flexContainer.gap); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeGridTracks(style.gridContainer.columns);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeGridTracks(style.gridContainer.rows);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeGap(style.gridContainer.gap); !status)
    {
        return Core::failure(status.error());
    }
    if (style.aspectRatio.has_value())
    {
        if (!std::isfinite(*style.aspectRatio) || *style.aspectRatio <= 0.0F)
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI aspect ratio must be finite and positive");
        }
        *style.aspectRatio = normalizeFloat(*style.aspectRatio);
    }
    if (style.responsiveRules.count > UIResponsiveLayoutRuleCapacity)
    {
        return Core::failure(
            UIErrorCode::InvalidLayout,
            "UI responsive layout rule count exceeds the fixed capacity");
    }
    float previousMaximum = 0.0F;
    for (usize index = 0; index < style.responsiveRules.count; ++index)
    {
        UIResponsiveLayoutRule& rule = style.responsiveRules.rules[index];
        if (!std::isfinite(rule.minParentWidth) ||
            !std::isfinite(rule.maxParentWidth) ||
            rule.minParentWidth < 0.0F ||
            rule.maxParentWidth <= rule.minParentWidth ||
            (index != 0 && rule.minParentWidth < previousMaximum))
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI responsive layout intervals must be finite, non-negative, ordered and non-overlapping");
        }
        rule.minParentWidth = normalizeFloat(rule.minParentWidth);
        rule.maxParentWidth = normalizeFloat(rule.maxParentWidth);
        previousMaximum = rule.maxParentWidth;
        if ((rule.overrides.containerLayout.has_value() &&
             !isValidContainerLayout(*rule.overrides.containerLayout)) ||
            (rule.overrides.flexDirection.has_value() &&
             !isValidFlexDirection(*rule.overrides.flexDirection)) ||
            (rule.overrides.visibility.has_value() &&
             !isValidVisibility(*rule.overrides.visibility)))
        {
            return Core::failure(
                UIErrorCode::InvalidLayout,
                "UI responsive layout override enum value is invalid");
        }
        if (rule.overrides.gridColumns.has_value())
        {
            if (Core::Status status = normalizeGridTracks(*rule.overrides.gridColumns);
                !status)
            {
                return Core::failure(status.error());
            }
        }
        if (rule.overrides.gridRows.has_value())
        {
            if (Core::Status status = normalizeGridTracks(*rule.overrides.gridRows);
                !status)
            {
                return Core::failure(status.error());
            }
        }
        if (rule.overrides.gap.has_value())
        {
            if (Core::Status status = normalizeGap(*rule.overrides.gap); !status)
            {
                return Core::failure(status.error());
            }
        }
        if (rule.overrides.padding.has_value())
        {
            if (Core::Status status =
                    normalizeEdgeSpacing(*rule.overrides.padding);
                !status)
            {
                return Core::failure(status.error());
            }
        }
        if (rule.overrides.minMax.has_value())
        {
            if (Core::Status status =
                    normalizeMinMaxSpec(*rule.overrides.minMax);
                !status)
            {
                return Core::failure(status.error());
            }
        }
    }
    for (usize index = style.responsiveRules.count;
         index < style.responsiveRules.rules.size(); ++index)
    {
        style.responsiveRules.rules[index] = {};
    }
    const auto validGridIndexAndSpan = [](u8 index, u8 span) noexcept {
        if (span == 0U || span > UIGridTrackCapacity)
        {
            return false;
        }
        return index == UIGridAutoIndex ||
               static_cast<usize>(index) + static_cast<usize>(span) <=
                   UIGridTrackCapacity;
    };
    if (!validGridIndexAndSpan(style.gridItem.row,
                               style.gridItem.rowSpan) ||
        !validGridIndexAndSpan(style.gridItem.column,
                               style.gridItem.columnSpan))
    {
        return Core::failure(
            UIErrorCode::InvalidLayout,
            "UI Grid item index or span exceeds the fixed track capacity");
    }
    if (Core::Status status = normalizeOverlayOffsetLength(style.overlay.offset.x);
        !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = normalizeOverlayOffsetLength(style.overlay.offset.y);
        !status)
    {
        return Core::failure(status.error());
    }
    if (!isValidContainerLayout(style.containerLayout) ||
        !isValidFlexDirection(style.flexContainer.direction) ||
        !isValidFlexWrap(style.flexContainer.wrap) ||
        !isValidJustifyContent(style.flexContainer.justifyContent) ||
        !isValidAlignContent(style.flexContainer.alignContent) ||
        !isValidAxisAlignment(style.flexContainer.alignItems) ||
        !isValidAlignSelf(style.flexItem.alignSelf) ||
        !isValidAxisAlignment(style.gridContainer.justifyItems) ||
        !isValidAxisAlignment(style.gridContainer.alignItems) ||
        !isValidAlignSelf(style.gridItem.justifySelf) ||
        !isValidAlignSelf(style.gridItem.alignSelf) ||
        !isValidAxisAlignment(style.overlay.horizontal) ||
        !isValidAxisAlignment(style.overlay.vertical) ||
        !isValidPlacement(style.placement) ||
        !isValidVisibility(style.visibility))
    {
        return Core::failure(UIErrorCode::InvalidLayout,
                             "UI layout enum value is invalid");
    }

    return style;
}

bool isValidContentAlignment(UIContentAlignment alignment) noexcept
{
    const auto validAxis = [](UIAxisAlignment axis) noexcept {
        return axis == UIAxisAlignment::Start ||
               axis == UIAxisAlignment::Center ||
               axis == UIAxisAlignment::End;
    };
    return validAxis(alignment.horizontal) && validAxis(alignment.vertical);
}

} // namespace Tina::UI::Detail
