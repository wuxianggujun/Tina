#include "detail/UIContextImpl.hpp"

namespace Tina::UI {

Core::Status UIContext::Impl::setScrollBarConfigFromUpdater(
    UINodeId root, UINodeId node, const UIScrollBarConfig& config)
{
    if (Core::Status owner = ensureOwnerThread(); !owner)
    {
        return owner;
    }
    drainDeferredRootDestroys();
    if (!root.hasValue() || !contains(root))
    {
        return fail(UIErrorCode::RootRequired, "UI tree updater requires a live root owner");
    }
    auto record = resolveSlider(node);
    if (!record)
    {
        return Core::failure(record.error());
    }
    if (!isNodeWithinRoot(root, node))
    {
        return fail(UIErrorCode::InvalidNode, "UI ScrollBar is not owned by the updater root");
    }
    auto* range = behaviorStateStorage.tryRangeInputState(node.index());
    if (range == nullptr || !range->scrollBar.has_value())
    {
        return fail(UIErrorCode::InvalidControlValue, "UI ScrollBar config requires a ScrollBar element");
    }
    if (!std::isfinite(config.pageSize) || config.pageSize < 0.0F ||
        !std::isfinite(config.minimumThumbExtent) || !(config.minimumThumbExtent > 0.0F))
    {
        return fail(UIErrorCode::InvalidControlValue, "UI ScrollBar page/thumb sizes are invalid");
    }
    if (*range->scrollBar == config)
    {
        return Core::success();
    }
    if (Core::Status dirty = markPaintDirty(node); !dirty)
    {
        return dirty;
    }
    range->scrollBar = config;
    return Core::success();
}

Core::Result<UIScrollBarConfig> UIContext::Impl::scrollBarConfigFromUpdater(
    UINodeId root, UINodeId node) const
{
    if (Core::Status owner = ensureOwnerThread(); !owner)
    {
        return Core::failure(owner.error());
    }
    if (!root.hasValue() || !contains(root))
    {
        return fail(UIErrorCode::RootRequired, "UI tree updater requires a live root owner");
    }
    auto record = const_cast<Impl*>(this)->resolveSlider(node);
    if (!record)
    {
        return Core::failure(record.error());
    }
    if (!isNodeWithinRoot(root, node))
    {
        return fail(UIErrorCode::InvalidNode, "UI ScrollBar is not owned by the updater root");
    }
    const auto* range = behaviorStateStorage.tryRangeInputState(node.index());
    if (range == nullptr || !range->scrollBar.has_value())
    {
        return fail(UIErrorCode::InvalidControlValue, "UI ScrollBar config requires a ScrollBar element");
    }
    return *range->scrollBar;
}

Core::Result<bool> UIContext::Impl::applyScrollBarValueFromPointer(
    UINodeId node, UILogicalPoint position, Platform::PlatformFrameId frame,
    u64 sequence, UIRoutedPointerEventKind kind, float grabOffset)
{
    if (!isInteractiveRangeInput(node) || node.index() >= sliderOrientationsByNodeIndex.size())
    {
        return false;
    }
    const auto* range = behaviorStateStorage.tryRangeInputState(node.index());
    if (range == nullptr || !range->scrollBar.has_value())
    {
        return false;
    }
    UILogicalRect rect{};
    for (const auto& entry : committedHit().entries())
    {
        if (entry.node == node)
        {
            rect = entry.worldRect;
            break;
        }
    }
    const auto orientation = sliderOrientationsByNodeIndex[node.index()];
    const bool vertical = orientation == UISliderOrientation::Vertical;
    const auto geometry = Detail::makeStandaloneScrollBarGeometry(
        rect, range->minValue, range->maxValue, range->value, *range->scrollBar, orientation);
    if (!geometry.visible)
    {
        return false;
    }
    const float pointer = vertical ? position.y : position.x;
    const float thumbStart = vertical ? geometry.thumb.y : geometry.thumb.x;
    const float thumbExtent = vertical ? geometry.thumb.height : geometry.thumb.width;
    if (kind == UIRoutedPointerEventKind::ButtonDown)
    {
        if (pointer >= thumbStart && pointer <= thumbStart + thumbExtent)
        {
            // A non-negative offset denotes thumb drag. A track click uses -1
            // for its entire capture, including the final ButtonUp.
            rangeDragGrabOffset = pointer - thumbStart;
            return false;
        }
        rangeDragGrabOffset = -1.0F;
        const double page = range->scrollBar->pageSize;
        return applySliderValue(node, static_cast<double>(range->value) +
                                          (pointer < thumbStart ? -page : page),
                                frame, sequence, true);
    }
    if (grabOffset < 0.0F)
    {
        return false;
    }
    const float trackStart = vertical ? geometry.track.y : geometry.track.x;
    const float trackExtent = vertical ? geometry.track.height : geometry.track.width;
    const double travel = static_cast<double>(trackExtent) - thumbExtent;
    if (!(travel > 0.0))
    {
        return false;
    }
    const double fraction = std::clamp(
        (static_cast<double>(pointer) - grabOffset - trackStart) / travel, 0.0, 1.0);
    const double value = range->minValue +
                         fraction * (static_cast<double>(range->maxValue) - range->minValue);
    return applySliderValue(node, value, frame, sequence, true);
}

bool UIContext::Impl::standaloneScrollBarWheelWouldChange(
    UINodeId node, UILogicalPoint delta) const noexcept
{
    if (!isInteractiveRangeInput(node) || node.index() >= sliderOrientationsByNodeIndex.size())
    {
        return false;
    }
    const auto* range = behaviorStateStorage.tryRangeInputState(node.index());
    return range != nullptr && range->scrollBar.has_value() &&
           Detail::resolveStandaloneScrollBarWheelValue(
               range->value, range->minValue, range->maxValue, range->step, delta,
               sliderOrientationsByNodeIndex[node.index()]) != range->value;
}

Core::Result<bool> UIContext::Impl::applyStandaloneScrollBarWheel(
    UINodeId node, UILogicalPoint delta, Platform::PlatformFrameId frame, u64 sequence)
{
    if (!isInteractiveRangeInput(node) || node.index() >= sliderOrientationsByNodeIndex.size())
    {
        return false;
    }
    const auto* range = behaviorStateStorage.tryRangeInputState(node.index());
    if (range == nullptr || !range->scrollBar.has_value())
    {
        return false;
    }
    const float next = Detail::resolveStandaloneScrollBarWheelValue(
        range->value, range->minValue, range->maxValue, range->step, delta,
        sliderOrientationsByNodeIndex[node.index()]);
    return applySliderValue(node, next, frame, sequence, true, false);
}

} // namespace Tina::UI
