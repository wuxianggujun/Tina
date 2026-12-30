#pragma once

#include "UIWidgetTraits.hpp"

#include <tina/ui/UIContent.hpp>
#include <tina/ui/UILayout.hpp>
#include <tina/ui/UINodeId.hpp>
#include <tina/ui/UIPopup.hpp>
#include <tina/ui/UIText.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <span>

namespace Tina::UI::Detail {

struct LayoutPassStatistics final {
    usize passCount = 0;
    usize measuredNodeCount = 0;
    usize arrangedNodeCount = 0;
    usize collectionTextMeasureCount = 0;
    usize collectionTextReuseCount = 0;
    usize percentMeasureFallbackCount = 0;
};

enum class ResolvedLayoutDeltaCategory : u8 {
    ResponsiveStyle,
    Visibility,
    FlexConstraint,
    TextMetrics,
    Count,
};

struct ResolvedLayoutDeltaSummary final {
    usize count = 0;
    u32 firstNodeIndex = 0;
};

struct ResolvedLayoutDelta final {
    static constexpr usize CategoryCount =
        static_cast<usize>(ResolvedLayoutDeltaCategory::Count);

    std::array<ResolvedLayoutDeltaSummary, CategoryCount> summaries{};

    void record(ResolvedLayoutDeltaCategory category, u32 nodeIndex) noexcept
    {
        ResolvedLayoutDeltaSummary& summary =
            summaries[static_cast<usize>(category)];
        if (summary.count == 0)
        {
            summary.firstNodeIndex = nodeIndex;
        }
        ++summary.count;
    }

    [[nodiscard]] bool changed() const noexcept
    {
        return std::any_of(
            summaries.begin(), summaries.end(),
            [](const ResolvedLayoutDeltaSummary& summary) noexcept {
                return summary.count != 0;
            });
    }

    [[nodiscard]] const ResolvedLayoutDeltaSummary& summary(
        ResolvedLayoutDeltaCategory category) const noexcept
    {
        return summaries[static_cast<usize>(category)];
    }
};

struct ResolvedLayoutStateFingerprint final {
    u64 first = 0;
    u64 second = 0;

    bool operator==(const ResolvedLayoutStateFingerprint&) const = default;
};

struct LayoutPreparedInputs final {
    UIVisibility effectiveVisibility = UIVisibility::Visible;
    UILayoutConstraints parentContentConstraints{};
    UILayoutConstraints contentConstraints{};

    bool operator==(const LayoutPreparedInputs&) const = default;
};

struct LayoutScratchState final {
    UILayoutStyle resolvedStyle{};
    UITextMetrics resolvedTextMetrics{};
    UILogicalSize measuredSize{};
    // Natural border-box contributions, including this node's padding but not
    // its margin. Parents add margins while aggregating intrinsic content.
    UILogicalSize minContentSize{};
    UILogicalSize maxContentSize{};
    UILogicalRect localRect{};
    UILogicalRect worldRect{};
    UILogicalRect effectiveClip{};
    // Clip inherited from the nearest clipping container. Ordinary containers
    // pass it through; ScrollView replaces it with its content viewport.
    UILogicalRect descendantClip{};
    UIVisibility effectiveVisibility = UIVisibility::Visible;
    UIPaintLayer paintLayer = UIPaintLayer::Content;
    UILayoutConstraints parentContentConstraints{};
    UILayoutConstraints contentConstraints{};
    UILayoutConstraints measureConstraints{};
    u32 layoutOrdinal = 0;
    // Used by either a deferred layer or the active menu chain for this build.
    u32 nextInPaintLayer = 0;
    // Prepare inputs remain stable after Arrange. The corresponding working
    // fields above are intentionally updated to final geometry during Arrange.
    LayoutPreparedInputs preparedInputs{};
    UIFlexDirection measuredFlexWrapDirection = UIFlexDirection::Column;
    UIFlexDirection arrangedFlexWrapDirection = UIFlexDirection::Column;
    float measuredFlexWrapMain = 0.0F;
    float arrangedFlexWrapMain = 0.0F;
    bool hasMeasuredFlexWrapConstraint = false;
    bool hasArrangedFlexWrapConstraint = false;
    bool hasResolvedTextMetrics = false;
    bool hasResolvedTextIntrinsicWidths = false;
    float resolvedTextContentWidth = 0.0F;
    float resolvedTextMinContentWidth = 0.0F;
    float resolvedTextMaxContentWidth = 0.0F;
};

// Walk the validated menu relationships once, from leaf to root. An active
// menu never enters the ordinary popup FIFO, so its link can point at its
// active child instead. Arrange retired the work bytes; emission clears the
// borrowed marks before any later snapshot can fail or paint can reuse them.
template <typename ParentMenu>
[[nodiscard]] u32 linkActiveMenusForPaint(UINodeId menu, usize capacity, ParentMenu parentMenu,
                                          std::span<LayoutScratchState> scratch, std::span<u8> marks) noexcept
{
    u32 head = UINodeId{}.index();
    for (usize visited = 0; menu.hasValue() && visited < capacity; ++visited)
    {
        const u32 index = menu.index();
        if (marks[index] != 0)
        {
            break; // Never turn a repeated parent into a cyclic emission list.
        }
        assert(scratch[index].paintLayer == UIPaintLayer::Popup);
        marks[index] = 1;
        scratch[index].nextInPaintLayer = head;
        head = index;
        menu = parentMenu(menu);
    }
    assert(!menu.hasValue());
    return head;
}

// Classify each live slot once. Ordinary content can be emitted immediately.
// The other layers use the existing node scratch as stable FIFO links. Only
// follow links up to this build's tail, even when reusing scratch after a retry.
template <typename ScratchAt, typename AppendNode, typename IsActiveMenu, typename AppendActiveMenus>
void visitLayoutInPaintOrder(std::span<const u32> order, ScratchAt scratchAt, AppendNode appendNode,
                             IsActiveMenu isActiveMenu, AppendActiveMenus appendActiveMenus) noexcept
{
    struct Chain final {
        u32 first;
        u32 last;
    };
    constexpr u32 empty = UINodeId{}.index();
    std::array<Chain, UIPaintLayerCount> layers;
    layers.fill({empty, empty});
    for (const u32 index : order)
    {
        const UIPaintLayer layer = scratchAt(index).paintLayer;
        if (layer == UIPaintLayer::Content)
        {
            appendNode(index);
            continue;
        }
        if (layer == UIPaintLayer::Popup && isActiveMenu(index))
        {
            continue;
        }
        auto& chain = layers[static_cast<usize>(layer)];
        if (chain.last == empty)
        {
            chain.first = index;
        } else
        {
            scratchAt(chain.last).nextInPaintLayer = index;
        }
        chain.last = index;
    }
    const auto emit = [&](UIPaintLayer layer) noexcept {
        const auto& chain = layers[static_cast<usize>(layer)];
        for (u32 index = chain.first; index != empty; index = scratchAt(index).nextInPaintLayer)
        {
            appendNode(index);
            if (index == chain.last)
            {
                break;
            }
        }
    };
    emit(UIPaintLayer::Modal);
    emit(UIPaintLayer::Popup);
    appendActiveMenus();
    emit(UIPaintLayer::Tooltip);
}

inline constexpr u8 LayoutWorkMeasure = 1U << 0U;
inline constexpr u8 LayoutWorkArrange = 1U << 1U;
inline constexpr u8 LayoutWorkMeasureComplete = 1U << 2U;
inline constexpr u8 LayoutWorkArrangeComplete = 1U << 3U;
inline constexpr u8 LayoutWorkArrangePathComplete = 1U << 4U;
// Only a direct Style or Measure dirty invalidates cached text here. Work
// inherited from an ancestor still permits reuse at the same final width.
inline constexpr u8 LayoutWorkInvalidateText = 1U << 5U;

[[nodiscard]] constexpr bool hasLayoutWork(u8 work, u8 flag) noexcept
{
    return (work & flag) != 0;
}

[[nodiscard]] constexpr u8 layoutSubtreeCompletionMask(u8 work) noexcept
{
    u8 mask = 0;
    if ((work & LayoutWorkMeasure) != 0)
    {
        mask |= LayoutWorkMeasureComplete;
    }
    if ((work & LayoutWorkArrange) != 0)
    {
        mask |= LayoutWorkArrangeComplete;
    }
    return mask;
}

// Completion means the requested work is scheduled throughout the subtree.
// A local Arrange bit (or a path to the root) cannot cover descendants.
template <typename RecordByIndex>
void markLayoutSubtreeWork(std::span<u8> workByIndex, u32 rootIndex, u8 work, RecordByIndex recordByIndex) noexcept
{
    const u8 completion = layoutSubtreeCompletionMask(work);
    const auto covered = [completion](u8 flags) noexcept {
        return (flags & completion) == completion;
    };
    if (rootIndex >= workByIndex.size() || covered(workByIndex[rootIndex]))
    {
        return;
    }
    const auto* root = recordByIndex(rootIndex);
    if (root == nullptr)
    {
        return;
    }
    workByIndex[rootIndex] |= work | completion;
    u32 index = root->firstChildIndex;
    while (index < workByIndex.size())
    {
        const auto* record = recordByIndex(index);
        if (record == nullptr)
        {
            return;
        }
        if (!covered(workByIndex[index]))
        {
            workByIndex[index] |= work | completion;
            if (record->firstChildIndex < workByIndex.size())
            {
                index = record->firstChildIndex;
                continue;
            }
        }

        // A covered branch advances just like a leaf. Never follow the
        // requested root's sibling, even when climbing several levels.
        while (record->nextSiblingIndex >= workByIndex.size())
        {
            if (record->parentIndex == rootIndex)
            {
                return;
            }
            record = recordByIndex(record->parentIndex);
            if (record == nullptr)
            {
                return;
            }
        }
        index = record->nextSiblingIndex;
    }
}

// Local and subtree flags say nothing about ancestors. Only a previous walk
// in this preparation pass guarantees Arrange all the way to the root.
template <typename ParentIndexFor>
void markLayoutArrangePath(std::span<u8> workByIndex, u32 index, ParentIndexFor parentIndexFor) noexcept
{
    while (index < workByIndex.size())
    {
        u8& work = workByIndex[index];
        if (hasLayoutWork(work, LayoutWorkArrangePathComplete))
        {
            return;
        }
        work |= LayoutWorkArrange | LayoutWorkArrangePathComplete;
        index = parentIndexFor(index);
    }
}

struct ResolvedLength final {
    bool hasValue = false;
    float value = 0.0F;
};

[[nodiscard]] constexpr float normalizeFloat(float value) noexcept
{
    return value == 0.0F ? 0.0F : value;
}

[[nodiscard]] inline bool isFiniteNonNegative(float value) noexcept
{
    return std::isfinite(value) && value >= 0.0F;
}

[[nodiscard]] inline UILayoutStyle resolveResponsiveLayoutStyle(
    const UILayoutStyle& authored, float parentContentWidth) noexcept
{
    UILayoutStyle resolved = authored;
    resolved.responsiveRules = {};
    if (!isFiniteNonNegative(parentContentWidth))
    {
        return resolved;
    }
    for (usize index = 0; index < authored.responsiveRules.count; ++index)
    {
        const UIResponsiveLayoutRule& rule = authored.responsiveRules.rules[index];
        if (parentContentWidth < rule.minParentWidth ||
            parentContentWidth >= rule.maxParentWidth)
        {
            continue;
        }
        if (rule.overrides.containerLayout.has_value())
        {
            resolved.containerLayout = *rule.overrides.containerLayout;
        }
        if (rule.overrides.flexDirection.has_value())
        {
            resolved.flexContainer.direction = *rule.overrides.flexDirection;
        }
        if (rule.overrides.gridColumns.has_value())
        {
            resolved.gridContainer.columns = *rule.overrides.gridColumns;
        }
        if (rule.overrides.gridRows.has_value())
        {
            resolved.gridContainer.rows = *rule.overrides.gridRows;
        }
        if (rule.overrides.visibility.has_value())
        {
            resolved.visibility = *rule.overrides.visibility;
        }
        if (rule.overrides.gap.has_value())
        {
            if (resolved.containerLayout == UIContainerLayout::Grid)
            {
                resolved.gridContainer.gap = *rule.overrides.gap;
            }
            else
            {
                resolved.flexContainer.gap = *rule.overrides.gap;
            }
        }
        if (rule.overrides.padding.has_value())
        {
            resolved.padding = *rule.overrides.padding;
        }
        if (rule.overrides.minMax.has_value())
        {
            resolved.minMax = *rule.overrides.minMax;
        }
        break;
    }
    return resolved;
}

[[nodiscard]] inline bool isFiniteLayoutRect(UILogicalRect rect) noexcept
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           isFiniteNonNegative(rect.width) && isFiniteNonNegative(rect.height) &&
           std::isfinite(rect.right()) && std::isfinite(rect.bottom());
}

[[nodiscard]] inline ResolvedLength resolveLength(
    UILayoutLength length, UILayoutAxisConstraint basis,
    LayoutPassStatistics* statistics = nullptr) noexcept
{
    if (length.unit == UILayoutLengthUnit::Px)
    {
        return ResolvedLength{.hasValue = true, .value = length.value};
    }
    if (length.unit == UILayoutLengthUnit::Percent)
    {
        if (basis.isDefinite() && isFiniteNonNegative(basis.maximum))
        {
            return ResolvedLength{
                .hasValue = true,
                .value = normalizeFloat(basis.maximum * (length.value * 0.01F)),
            };
        }
        if (statistics != nullptr) { ++statistics->percentMeasureFallbackCount; }
    }
    return {};
}

[[nodiscard]] inline ResolvedLength resolveIntrinsicLength(
    UILayoutLength length, UILayoutAxisConstraint basis,
    float minContent, float maxContent,
    LayoutPassStatistics* statistics = nullptr) noexcept
{
    if (length.isMinContent())
    {
        return ResolvedLength{
            .hasValue = true,
            .value = normalizeFloat((std::max)(0.0F, minContent)),
        };
    }
    if (length.isMaxContent())
    {
        return ResolvedLength{
            .hasValue = true,
            .value = normalizeFloat((std::max)(0.0F, maxContent)),
        };
    }
    return resolveLength(length, basis, statistics);
}

[[nodiscard]] inline float clampWithMinMax(
    float value, UILayoutLength minLength, UILayoutLength maxLength,
    UILayoutAxisConstraint basis,
    LayoutPassStatistics& statistics, float minContent = 0.0F,
    float maxContent = 0.0F) noexcept
{
    const ResolvedLength minValue =
        resolveIntrinsicLength(
            minLength, basis, minContent, maxContent, &statistics);
    ResolvedLength maxValue =
        resolveIntrinsicLength(
            maxLength, basis, minContent, maxContent, &statistics);
    if (minValue.hasValue && maxValue.hasValue && maxValue.value < minValue.value)
    {
        maxValue.value = minValue.value;
    }
    if (maxValue.hasValue)
    {
        value = (std::min)(value, maxValue.value);
    }
    if (minValue.hasValue)
    {
        value = (std::max)(value, minValue.value);
    }
    return normalizeFloat((std::max)(0.0F, value));
}

[[nodiscard]] inline float resolvedWidth(
    const UILayoutStyle& style, const LayoutScratchState& scratch,
    LayoutPassStatistics& statistics) noexcept
{
    const ResolvedLength value = resolveLength(
        style.size.width, scratch.parentContentConstraints.width, &statistics);
    if (style.size.width.isMinContent())
    {
        return scratch.minContentSize.width;
    }
    if (style.size.width.isMaxContent())
    {
        return scratch.maxContentSize.width;
    }
    return value.hasValue ? value.value : -1.0F;
}

[[nodiscard]] inline float resolvedHeight(
    const UILayoutStyle& style, const LayoutScratchState& scratch,
    LayoutPassStatistics& statistics) noexcept
{
    const ResolvedLength value = resolveLength(
        style.size.height, scratch.parentContentConstraints.height, &statistics);
    if (style.size.height.isMinContent())
    {
        return scratch.minContentSize.height;
    }
    if (style.size.height.isMaxContent())
    {
        return scratch.maxContentSize.height;
    }
    return value.hasValue ? value.value : -1.0F;
}

[[nodiscard]] inline float clampWidth(
    float value, const UILayoutStyle& style, const LayoutScratchState& scratch,
    LayoutPassStatistics& statistics) noexcept
{
    return clampWithMinMax(
        value, style.minMax.minWidth, style.minMax.maxWidth,
        scratch.parentContentConstraints.width,
        statistics, scratch.minContentSize.width,
        scratch.maxContentSize.width);
}

[[nodiscard]] inline float clampHeight(
    float value, const UILayoutStyle& style, const LayoutScratchState& scratch,
    LayoutPassStatistics& statistics) noexcept
{
    return clampWithMinMax(
        value, style.minMax.minHeight, style.minMax.maxHeight,
        scratch.parentContentConstraints.height,
        statistics, scratch.minContentSize.height,
        scratch.maxContentSize.height);
}


inline void applyAspectRatio(
    const UILayoutStyle& style, float& width, float& height) noexcept
{
    if (!style.aspectRatio.has_value() ||
        !std::isfinite(*style.aspectRatio) || *style.aspectRatio <= 0.0F ||
        style.size.width.isAuto() == style.size.height.isAuto())
    {
        return;
    }
    if (style.size.width.isAuto())
    {
        width = normalizeFloat((std::max)(0.0F, height * *style.aspectRatio));
    }
    else
    {
        height = normalizeFloat((std::max)(0.0F, width / *style.aspectRatio));
    }
}

[[nodiscard]] inline UILogicalSize resolveIntrinsicContribution(
    const UILayoutStyle& style, UILogicalSize naturalMinContent,
    UILogicalSize naturalMaxContent, bool maximumContribution) noexcept
{
    const UILogicalSize natural =
        maximumContribution ? naturalMaxContent : naturalMinContent;
    const ResolvedLength authoredWidth = resolveIntrinsicLength(
        style.size.width, {}, naturalMinContent.width,
        naturalMaxContent.width);
    const ResolvedLength authoredHeight = resolveIntrinsicLength(
        style.size.height, {}, naturalMinContent.height,
        naturalMaxContent.height);
    float width = authoredWidth.hasValue ? authoredWidth.value : natural.width;
    float height = authoredHeight.hasValue ? authoredHeight.value : natural.height;
    applyAspectRatio(style, width, height);

    const auto clampAxis = [](float value, UILayoutLength minLength,
                              UILayoutLength maxLength, float minContent,
                              float maxContent) noexcept {
        const ResolvedLength minimum = resolveIntrinsicLength(minLength, {}, minContent, maxContent);
        ResolvedLength maximum = resolveIntrinsicLength(maxLength, {}, minContent, maxContent);
        if (minimum.hasValue && maximum.hasValue &&
            maximum.value < minimum.value)
        {
            maximum.value = minimum.value;
        }
        if (maximum.hasValue)
        {
            value = (std::min)(value, maximum.value);
        }
        if (minimum.hasValue)
        {
            value = (std::max)(value, minimum.value);
        }
        return normalizeFloat((std::max)(0.0F, value));
    };

    return UILogicalSize{
        .width = clampAxis(
            width, style.minMax.minWidth, style.minMax.maxWidth,
            naturalMinContent.width, naturalMaxContent.width),
        .height = clampAxis(
            height, style.minMax.minHeight, style.minMax.maxHeight,
            naturalMinContent.height, naturalMaxContent.height),
    };
}


[[nodiscard]] inline float flexBaseMainSize(
    const UILayoutStyle& style, const LayoutScratchState& scratch,
    bool row, float contentMain,
    LayoutPassStatistics& statistics) noexcept
{
    float base = row ? scratch.measuredSize.width : scratch.measuredSize.height;
    const ResolvedLength basis = resolveIntrinsicLength(
        style.flexItem.basis, UILayoutAxisConstraint::Tight(contentMain),
        row ? scratch.minContentSize.width : scratch.minContentSize.height,
        row ? scratch.maxContentSize.width : scratch.maxContentSize.height,
        &statistics);
    if (basis.hasValue)
    {
        base = basis.value;
    }
    return row ? clampWidth(base, style, scratch, statistics)
               : clampHeight(base, style, scratch, statistics);
}

[[nodiscard]] constexpr bool isCrossAxisAuto(
    const UILayoutStyle& style, UIFlexDirection direction) noexcept
{
    return direction == UIFlexDirection::Row ? style.size.height.isAuto()
                                             : style.size.width.isAuto();
}

[[nodiscard]] constexpr UIAxisAlignment resolvedItemAlignment(
    UIAxisAlignment parentAlignment, UIAlignSelf alignSelf) noexcept
{
    switch (alignSelf)
    {
    case UIAlignSelf::Start:
        return UIAxisAlignment::Start;
    case UIAlignSelf::Center:
        return UIAxisAlignment::Center;
    case UIAlignSelf::End:
        return UIAxisAlignment::End;
    case UIAlignSelf::Stretch:
        return UIAxisAlignment::Stretch;
    case UIAlignSelf::Auto:
        return parentAlignment;
    }
    return parentAlignment;
}

[[nodiscard]] inline float resolveInset(
    UILayoutLength length, float basis,
    LayoutPassStatistics& statistics) noexcept
{
    const ResolvedLength resolved = resolveLength(length, UILayoutAxisConstraint::Tight(basis), &statistics);
    return resolved.hasValue ? resolved.value : -1.0F;
}

[[nodiscard]] constexpr float horizontalMargin(
    const UIEdgeSpacing& margin) noexcept
{
    return margin.left + margin.right;
}

[[nodiscard]] constexpr float verticalMargin(
    const UIEdgeSpacing& margin) noexcept
{
    return margin.top + margin.bottom;
}


[[nodiscard]] inline UILogicalRect resolveOverlayRect(
    const UILayoutStyle& style, const LayoutScratchState& scratch,
    UILogicalRect parentContentRect,
    LayoutPassStatistics& statistics) noexcept
{
    float width = scratch.measuredSize.width;
    float height = scratch.measuredSize.height;

    if (style.overlay.horizontal == UIAxisAlignment::Stretch)
    {
        width = (std::max)(0.0F, parentContentRect.width -
                                    horizontalMargin(style.margin));
    }
    if (style.overlay.vertical == UIAxisAlignment::Stretch)
    {
        height = (std::max)(0.0F, parentContentRect.height -
                                     verticalMargin(style.margin));
    }
    applyAspectRatio(style, width, height);
    width = clampWidth(width, style, scratch, statistics);
    height = clampHeight(height, style, scratch, statistics);

    const float availableWidth =
        (std::max)(0.0F, parentContentRect.width - horizontalMargin(style.margin));
    const float availableHeight =
        (std::max)(0.0F, parentContentRect.height - verticalMargin(style.margin));
    const ResolvedLength horizontalOffset =
        resolveLength(style.overlay.offset.x, UILayoutAxisConstraint::Tight(parentContentRect.width), &statistics);
    const ResolvedLength verticalOffset =
        resolveLength(style.overlay.offset.y, UILayoutAxisConstraint::Tight(parentContentRect.height), &statistics);
    float x = parentContentRect.x + style.margin.left;
    float y = parentContentRect.y + style.margin.top;
    switch (style.overlay.horizontal)
    {
    case UIAxisAlignment::Center:
        x += (availableWidth - width) * 0.5F;
        break;
    case UIAxisAlignment::End:
        x += availableWidth - width;
        break;
    case UIAxisAlignment::Start:
    case UIAxisAlignment::Stretch:
        break;
    }
    switch (style.overlay.vertical)
    {
    case UIAxisAlignment::Center:
        y += (availableHeight - height) * 0.5F;
        break;
    case UIAxisAlignment::End:
        y += availableHeight - height;
        break;
    case UIAxisAlignment::Start:
    case UIAxisAlignment::Stretch:
        break;
    }
    x += horizontalOffset.hasValue ? horizontalOffset.value : 0.0F;
    y += verticalOffset.hasValue ? verticalOffset.value : 0.0F;

    return UILogicalRect{
        .x = normalizeFloat(x),
        .y = normalizeFloat(y),
        .width = normalizeFloat((std::max)(0.0F, width)),
        .height = normalizeFloat((std::max)(0.0F, height)),
    };
}

struct ResolvedPopupPlacement final {
    UILogicalRect rect{};
    UIPopupPlacement placement = UIPopupPlacement::Below;
};

[[nodiscard]] inline ResolvedPopupPlacement resolvePopupPlacement(
    const UILayoutStyle& layoutStyle, const LayoutScratchState& scratch,
    const UIPopupStyle& popupStyle, UILogicalRect anchorRect,
    UILogicalRect viewportRect,
    LayoutPassStatistics& statistics) noexcept
{
    float width = scratch.measuredSize.width;
    float height = scratch.measuredSize.height;
    if (popupStyle.matchAnchorWidth)
    {
        width = anchorRect.width;
    }
    applyAspectRatio(layoutStyle, width, height);
    width = (std::min)(clampWidth(width, layoutStyle, scratch, statistics),
                       viewportRect.width);
    height = (std::min)(clampHeight(height, layoutStyle, scratch, statistics),
                        viewportRect.height);

    const float belowY = anchorRect.bottom() + popupStyle.anchorGap;
    const float aboveY = anchorRect.y - popupStyle.anchorGap - height;
    const bool fitsBelow = belowY + height <= viewportRect.bottom();
    const bool fitsAbove = aboveY >= viewportRect.y;
    const float availableBelow =
        (std::max)(0.0F, viewportRect.bottom() - belowY);
    const float availableAbove =
        (std::max)(0.0F, anchorRect.y - popupStyle.anchorGap - viewportRect.y);

    UIPopupPlacement resolved = popupStyle.placement;
    if (resolved == UIPopupPlacement::Auto)
    {
        resolved = fitsBelow || (!fitsAbove && availableBelow >= availableAbove)
                       ? UIPopupPlacement::Below
                       : UIPopupPlacement::Above;
    } else if (resolved == UIPopupPlacement::Below && !fitsBelow && fitsAbove)
    {
        resolved = UIPopupPlacement::Above;
    } else if (resolved == UIPopupPlacement::Above && !fitsAbove && fitsBelow)
    {
        resolved = UIPopupPlacement::Below;
    }

    const float maximumX =
        (std::max)(viewportRect.x, viewportRect.right() - width);
    const float maximumY =
        (std::max)(viewportRect.y, viewportRect.bottom() - height);
    const float x = (std::clamp)(anchorRect.x, viewportRect.x, maximumX);
    const float requestedY =
        resolved == UIPopupPlacement::Above ? aboveY : belowY;
    const float y = (std::clamp)(requestedY, viewportRect.y, maximumY);

    return ResolvedPopupPlacement{
        .rect = UILogicalRect{
            .x = normalizeFloat(x),
            .y = normalizeFloat(y),
            .width = normalizeFloat((std::max)(0.0F, width)),
            .height = normalizeFloat((std::max)(0.0F, height)),
        },
        .placement = resolved,
    };
}

[[nodiscard]] inline UICommittedContentPlacement resolveContentPlacement(
    UILogicalRect worldRect, const UIEdgeSpacing& padding,
    float leadingReservedWidth, float trailingReservedWidth,
    UIContentAlignment alignment,
    const UILogicalSize* intrinsicSize) noexcept
{
    UILogicalRect contentBox{
        .x = normalizeFloat(worldRect.x + padding.left),
        .y = normalizeFloat(worldRect.y + padding.top),
        .width = normalizeFloat((std::max)(
            0.0F, worldRect.width - horizontalMargin(padding))),
        .height = normalizeFloat((std::max)(
            0.0F, worldRect.height - verticalMargin(padding))),
    };

    contentBox.width = normalizeFloat((std::max)(
        0.0F, contentBox.width - trailingReservedWidth));
    contentBox.x = normalizeFloat(contentBox.x + leadingReservedWidth);
    contentBox.width = normalizeFloat((std::max)(
        0.0F, contentBox.width - leadingReservedWidth));

    UICommittedContentPlacement placement{
        .contentBox = contentBox,
        .origin = contentBox.origin(),
    };
    if (intrinsicSize == nullptr)
    {
        return placement;
    }

    const float horizontalFree =
        (std::max)(0.0F, contentBox.width - intrinsicSize->width);
    const float verticalFree =
        (std::max)(0.0F, contentBox.height - intrinsicSize->height);
    const auto alignedOffset = [](UIAxisAlignment axis,
                                  float freeSpace) noexcept {
        switch (axis)
        {
        case UIAxisAlignment::Center:
            return freeSpace * 0.5F;
        case UIAxisAlignment::End:
            return freeSpace;
        case UIAxisAlignment::Start:
        case UIAxisAlignment::Stretch:
            return 0.0F;
        }
        return 0.0F;
    };
    placement.origin = UILogicalPoint{
        .x = normalizeFloat(contentBox.x +
                            alignedOffset(alignment.horizontal, horizontalFree)),
        .y = normalizeFloat(contentBox.y +
                            alignedOffset(alignment.vertical, verticalFree)),
    };
    placement.intrinsicSize = *intrinsicSize;
    placement.hasIntrinsicContent = true;
    return placement;
}

[[nodiscard]] constexpr UILogicalRect intersectRects(
    UILogicalRect first, UILogicalRect second) noexcept
{
    const float left = (std::max)(first.x, second.x);
    const float top = (std::max)(first.y, second.y);
    const float right = (std::min)(first.right(), second.right());
    const float bottom = (std::min)(first.bottom(), second.bottom());
    return UILogicalRect{
        .x = normalizeFloat(left),
        .y = normalizeFloat(top),
        .width = normalizeFloat((std::max)(0.0F, right - left)),
        .height = normalizeFloat((std::max)(0.0F, bottom - top)),
    };
}

[[nodiscard]] constexpr UIVisibility combineVisibility(
    UIVisibility parent, UIVisibility local) noexcept
{
    if (parent == UIVisibility::Collapsed || local == UIVisibility::Collapsed)
    {
        return UIVisibility::Collapsed;
    }
    if (parent == UIVisibility::Hidden || local == UIVisibility::Hidden)
    {
        return UIVisibility::Hidden;
    }
    return UIVisibility::Visible;
}

[[nodiscard]] constexpr bool containsPointHalfOpen(
    UILogicalRect rect, UILogicalPoint point) noexcept
{
    return rect.width > 0.0F && rect.height > 0.0F && point.x >= rect.x &&
           point.y >= rect.y && point.x < rect.right() && point.y < rect.bottom();
}

} // namespace Tina::UI::Detail
