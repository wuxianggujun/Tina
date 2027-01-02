#include "UIControlGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Tina::UI::Detail {
namespace {

[[nodiscard]] float normalizeFloat(float value) noexcept
{
    return value == 0.0F ? 0.0F : value;
}

} // namespace

bool ScrollBarPointerHit::hasValue() const noexcept
{
    return scrollView.hasValue() && axis != UIScrollAxes::None;
}

ScrollBarGeometry makeScrollBarGeometry(const UIScrollViewMetrics& metrics,
                                        UILogicalRect viewportRect,
                                        const UIScrollViewPaint& paint,
                                        UIScrollAxes axis) noexcept
{
    const bool horizontal = axis == UIScrollAxes::Horizontal;
    const bool visible = horizontal ? metrics.horizontalScrollBarVisible
                                    : metrics.verticalScrollBarVisible;
    if (!visible)
    {
        return {};
    }

    const float viewportExtent =
        horizontal ? metrics.viewportSize.width : metrics.viewportSize.height;
    const float contentExtent =
        horizontal ? metrics.contentSize.width : metrics.contentSize.height;
    const float offset = horizontal ? metrics.offset.x : metrics.offset.y;
    const UILogicalRect track = horizontal
                                    ? UILogicalRect{
                                          .x = viewportRect.x,
                                          .y = normalizeFloat(viewportRect.bottom()),
                                          .width = viewportRect.width,
                                          .height = paint.thickness,
                                      }
                                    : UILogicalRect{
                                          .x = normalizeFloat(viewportRect.right()),
                                          .y = viewportRect.y,
                                          .width = paint.thickness,
                                          .height = viewportRect.height,
                                      };
    const float trackExtent = horizontal ? track.width : track.height;
    if (!(trackExtent > 0.0F))
    {
        return ScrollBarGeometry{.track = track, .visible = true};
    }
    const float proportionalExtent = contentExtent > 0.0F
                                         ? trackExtent * viewportExtent /
                                               contentExtent
                                         : trackExtent;
    const float thumbExtent = normalizeFloat((std::clamp)(
        proportionalExtent, (std::min)(paint.minThumbExtent, trackExtent),
        trackExtent));
    const float maxOffset =
        (std::max)(0.0F, contentExtent - viewportExtent);
    const float travel = (std::max)(0.0F, trackExtent - thumbExtent);
    const float thumbStart = maxOffset > 0.0F
                                 ? travel * ((std::clamp)(offset, 0.0F, maxOffset) /
                                             maxOffset)
                                 : 0.0F;
    const UILogicalRect thumb = horizontal
                                    ? UILogicalRect{
                                          .x = normalizeFloat(track.x + thumbStart),
                                          .y = track.y,
                                          .width = thumbExtent,
                                          .height = track.height,
                                      }
                                    : UILogicalRect{
                                          .x = track.x,
                                          .y = normalizeFloat(track.y + thumbStart),
                                          .width = track.width,
                                          .height = thumbExtent,
                                      };
    return ScrollBarGeometry{.track = track, .thumb = thumb, .visible = true};
}

ScrollBarGeometry makeStandaloneScrollBarGeometry(
    UILogicalRect worldRect, float minValue, float maxValue, float value,
    const UIScrollBarConfig& config, UISliderOrientation orientation) noexcept
{
    const bool vertical = orientation == UISliderOrientation::Vertical;
    const float extent = vertical ? worldRect.height : worldRect.width;
    if (!(extent > 0.0F) || !(worldRect.width > 0.0F) ||
        !(worldRect.height > 0.0F))
    {
        return {};
    }
    const double span = (std::max)(0.0, static_cast<double>(maxValue) - minValue);
    const double page = static_cast<double>(config.pageSize);
    const float proportional = span > 0.0
                                   ? static_cast<float>(extent * (page / (span + page)))
                                   : extent;
    const float thumbExtent = std::clamp(
        proportional, (std::min)(config.minimumThumbExtent, extent), extent);
    const float travel = extent - thumbExtent;
    const float start = travel * normalizedRangeFraction(value, minValue, maxValue);
    const UILogicalRect thumb = vertical
                                    ? UILogicalRect{worldRect.x, worldRect.y + start,
                                                    worldRect.width, thumbExtent}
                                    : UILogicalRect{worldRect.x + start, worldRect.y,
                                                    thumbExtent, worldRect.height};
    return {.track = worldRect, .thumb = thumb, .visible = true};
}

ScrollBarGeometry makeListViewScrollBarGeometry(
    const UIListViewMetrics& metrics, UILogicalRect viewportRect,
    const UIScrollViewPaint& paint) noexcept
{
    return makeScrollBarGeometry(
        UIScrollViewMetrics{
            .offset = {.x = 0.0F, .y = metrics.scrollOffset},
            .viewportSize = metrics.viewportSize,
            .contentSize = metrics.contentSize,
            .horizontalScrollBarVisible = false,
            .verticalScrollBarVisible = metrics.verticalScrollBarVisible,
        },
        viewportRect, paint, UIScrollAxes::Vertical);
}

ScrollBarGeometry makeTreeViewScrollBarGeometry(
    const UITreeViewMetrics& metrics, UILogicalRect viewportRect,
    const UIScrollViewPaint& paint) noexcept
{
    return makeScrollBarGeometry(
        UIScrollViewMetrics{
            .offset = {.x = 0.0F, .y = metrics.scrollOffset},
            .viewportSize = metrics.viewportSize,
            .contentSize = metrics.contentSize,
            .horizontalScrollBarVisible = false,
            .verticalScrollBarVisible = metrics.verticalScrollBarVisible,
        },
        viewportRect, paint, UIScrollAxes::Vertical);
}

UILogicalRect makeTreeViewDisclosureRect(UILogicalRect rowRect,
                                         TreeViewDisclosureStyle style,
                                         u32 level) noexcept
{
    const double logicalX = static_cast<double>(rowRect.x) + 8.0 +
                            static_cast<double>(level) *
                                static_cast<double>(style.indentation);
    const float extent =
        normalizeFloat((std::min)(style.disclosureExtent, rowRect.height));
    const float x = logicalX >=
                            static_cast<double>((std::numeric_limits<float>::max)())
                        ? (std::numeric_limits<float>::max)()
                        : normalizeFloat(static_cast<float>(logicalX));
    return UILogicalRect{
        .x = x,
        .y = normalizeFloat(rowRect.y + (rowRect.height - extent) * 0.5F),
        .width = extent,
        .height = extent,
    };
}

float normalizedRangeFraction(float value, float minValue,
                              float maxValue) noexcept
{
    if (!(std::isfinite(value) && std::isfinite(minValue) &&
          std::isfinite(maxValue) && maxValue > minValue))
    {
        return 0.0F;
    }
    const double numerator =
        static_cast<double>(value) - static_cast<double>(minValue);
    const double denominator =
        static_cast<double>(maxValue) - static_cast<double>(minValue);
    return static_cast<float>(std::clamp(numerator / denominator, 0.0, 1.0));
}

UILogicalRect progressBarFillGeometry(
    UILogicalRect worldRect, float fraction,
    UIProgressBarOrientation orientation) noexcept
{
    const float clampedFraction = std::isfinite(fraction)
                                      ? std::clamp(fraction, 0.0F, 1.0F)
                                      : 0.0F;
    if (orientation == UIProgressBarOrientation::Vertical)
    {
        const float fillHeight = worldRect.height * clampedFraction;
        return UILogicalRect{
            .x = worldRect.x,
            .y = normalizeFloat(worldRect.y + worldRect.height - fillHeight),
            .width = worldRect.width,
            .height = normalizeFloat(fillHeight),
        };
    }
    return UILogicalRect{
        .x = worldRect.x,
        .y = worldRect.y,
        .width = normalizeFloat(worldRect.width * clampedFraction),
        .height = worldRect.height,
    };
}

SliderTrackGeometry sliderTrackGeometry(UILogicalRect worldRect,
                                        const UISliderPaint& paint,
                                        UISliderOrientation orientation) noexcept
{
    const float width = (std::max)(0.0F, worldRect.width);
    const float height = (std::max)(0.0F, worldRect.height);
    const bool vertical = orientation == UISliderOrientation::Vertical;
    const float primaryExtent = vertical ? height : width;
    const float crossExtent = vertical ? width : height;
    const float primaryInset = (std::min)(paint.contentInset, primaryExtent * 0.5F);
    const float trackThickness = (std::min)(paint.trackThickness, crossExtent);
    const float thumbExtent = (std::min)({paint.thumbExtent, width, height});
    const float minimumCenter = thumbExtent * 0.5F;
    const float maximumCenter = (std::max)(minimumCenter, primaryExtent - thumbExtent * 0.5F);
    const float startCenter = vertical
                                  ? std::clamp(primaryExtent - primaryInset, minimumCenter, maximumCenter)
                                  : std::clamp(primaryInset, minimumCenter, maximumCenter);
    const float endCenter = vertical
                                ? std::clamp(primaryInset, minimumCenter, maximumCenter)
                                : std::clamp(primaryExtent - primaryInset, minimumCenter, maximumCenter);
    return SliderTrackGeometry{
        .vertical = vertical,
        .trackThickness = trackThickness,
        .thumbExtent = thumbExtent,
        .startCenterX = vertical ? worldRect.x + width * 0.5F : worldRect.x + startCenter,
        .endCenterX = vertical ? worldRect.x + width * 0.5F : worldRect.x + endCenter,
        .startCenterY = vertical ? worldRect.y + startCenter : worldRect.y + height * 0.5F,
        .endCenterY = vertical ? worldRect.y + endCenter : worldRect.y + height * 0.5F,
    };
}

SliderPaintGeometry sliderPaintGeometry(UILogicalRect worldRect,
                                        float minValue, float maxValue,
                                        float value,
                                        const UISliderPaint& paint,
                                        UISliderOrientation orientation) noexcept
{
    const float fraction = normalizedRangeFraction(value, minValue, maxValue);
    const SliderTrackGeometry track = sliderTrackGeometry(worldRect, paint, orientation);
    const float centerSpan = track.vertical
                                 ? (std::max)(0.0F, track.startCenterY - track.endCenterY)
                                 : (std::max)(0.0F, track.endCenterX - track.startCenterX);
    const float thumbCenterX = track.vertical
                                   ? track.startCenterX
                                   : track.startCenterX + centerSpan * fraction;
    const float thumbCenterY = track.vertical
                                   ? track.startCenterY - centerSpan * fraction
                                   : track.startCenterY;
    const float crossCenter = track.vertical ? worldRect.x + worldRect.width * 0.5F
                                             : worldRect.y + worldRect.height * 0.5F;
    const float trackStart = track.vertical ? track.endCenterY : track.startCenterX;
    const float trackExtent = centerSpan;
    const float filledStart = track.vertical ? thumbCenterY : track.startCenterX;
    const float filledExtent = track.vertical ? track.startCenterY - thumbCenterY
                                              : centerSpan * fraction;
    return SliderPaintGeometry{
        .track =
            UILogicalRect{
                .x = normalizeFloat(track.vertical ? crossCenter - track.trackThickness * 0.5F
                                                   : trackStart),
                .y = normalizeFloat(track.vertical ? trackStart : crossCenter - track.trackThickness * 0.5F),
                .width = normalizeFloat(track.vertical ? track.trackThickness : trackExtent),
                .height = normalizeFloat(track.vertical ? trackExtent : track.trackThickness),
            },
        .filledTrack =
            UILogicalRect{
                .x = normalizeFloat(track.vertical ? crossCenter - track.trackThickness * 0.5F
                                                   : filledStart),
                .y = normalizeFloat(track.vertical ? filledStart
                                                   : crossCenter - track.trackThickness * 0.5F),
                .width = normalizeFloat(track.vertical ? track.trackThickness : filledExtent),
                .height = normalizeFloat(track.vertical ? filledExtent : track.trackThickness),
            },
        .thumb =
            UILogicalRect{
                .x = normalizeFloat(thumbCenterX - track.thumbExtent * 0.5F),
                .y = normalizeFloat(thumbCenterY - track.thumbExtent * 0.5F),
                .width = normalizeFloat(track.thumbExtent),
                .height = normalizeFloat(track.thumbExtent),
            },
        .fraction = fraction,
    };
}

} // namespace Tina::UI::Detail
