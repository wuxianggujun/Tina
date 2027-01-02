#pragma once

#include <tina/ui/UIListView.hpp>
#include <tina/ui/UIProgressBar.hpp>
#include <tina/ui/UIScrollView.hpp>
#include <tina/ui/UIScrollBar.hpp>
#include <tina/ui/UISlider.hpp>
#include <tina/ui/UITreeView.hpp>

namespace Tina::UI::Detail {

struct ScrollBarGeometry final {
    UILogicalRect track{};
    UILogicalRect thumb{};
    bool visible = false;
};

struct ScrollBarPointerHit final {
    UINodeId scrollView{};
    UIScrollAxes axis = UIScrollAxes::None;
    ScrollBarGeometry geometry{};
    bool thumb = false;

    [[nodiscard]] bool hasValue() const noexcept;
};

struct SliderTrackGeometry final {
    bool vertical = false;
    float trackThickness = 0.0F;
    float thumbExtent = 0.0F;
    float startCenterX = 0.0F;
    float endCenterX = 0.0F;
    float startCenterY = 0.0F;
    float endCenterY = 0.0F;
};

struct SliderPaintGeometry final {
    UILogicalRect track{};
    UILogicalRect filledTrack{};
    UILogicalRect thumb{};
    float fraction = 0.0F;
};

struct TreeViewDisclosureStyle final {
    float indentation;
    float disclosureExtent;

    explicit constexpr TreeViewDisclosureStyle(const UITreeViewStyle& style) noexcept
        : indentation(style.indentation), disclosureExtent(style.disclosureExtent) {}
};

[[nodiscard]] ScrollBarGeometry makeScrollBarGeometry(
    const UIScrollViewMetrics& metrics, UILogicalRect viewportRect,
    const UIScrollViewPaint& paint, UIScrollAxes axis) noexcept;
[[nodiscard]] ScrollBarGeometry makeStandaloneScrollBarGeometry(
    UILogicalRect worldRect, float minValue, float maxValue, float value,
    const UIScrollBarConfig& config, UISliderOrientation orientation) noexcept;
[[nodiscard]] ScrollBarGeometry makeListViewScrollBarGeometry(
    const UIListViewMetrics& metrics, UILogicalRect viewportRect,
    const UIScrollViewPaint& paint) noexcept;
[[nodiscard]] ScrollBarGeometry makeTreeViewScrollBarGeometry(
    const UITreeViewMetrics& metrics, UILogicalRect viewportRect,
    const UIScrollViewPaint& paint) noexcept;
[[nodiscard]] UILogicalRect makeTreeViewDisclosureRect(
    UILogicalRect rowRect, TreeViewDisclosureStyle style, u32 level) noexcept;

[[nodiscard]] float normalizedRangeFraction(float value, float minValue,
                                            float maxValue) noexcept;
[[nodiscard]] UILogicalRect progressBarFillGeometry(
    UILogicalRect worldRect, float fraction,
    UIProgressBarOrientation orientation) noexcept;
[[nodiscard]] SliderTrackGeometry sliderTrackGeometry(
    UILogicalRect worldRect, const UISliderPaint& paint,
    UISliderOrientation orientation = UISliderOrientation::Horizontal) noexcept;
[[nodiscard]] SliderPaintGeometry sliderPaintGeometry(
    UILogicalRect worldRect, float minValue, float maxValue, float value,
    const UISliderPaint& paint,
    UISliderOrientation orientation = UISliderOrientation::Horizontal) noexcept;

} // namespace Tina::UI::Detail
