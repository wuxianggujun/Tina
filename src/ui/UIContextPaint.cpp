#include "detail/UIContextImpl.hpp"

namespace Tina::UI {

namespace {

struct CanvasGeometry final {
    UILogicalRect worldRect{};
    UILogicalPoint pivot{};
    const Detail::UICommittedLineGeometry* line = nullptr;
    const UINineSlicePatch* patch = nullptr;
};

// Test half-open logical bounds before projection. Keep the original geometry
// for partially visible primitives, including the exact shared NineSlice cuts.
struct CanvasClip final {
    UILogicalRect rect{};
    bool fixedDebugViewport = false;

    [[nodiscard]] bool overlaps(double left, double top, double right, double bottom) const noexcept
    {
        return fixedDebugViewport ||
               (left < static_cast<double>(rect.x) + rect.width && right > rect.x &&
                top < static_cast<double>(rect.y) + rect.height && bottom > rect.y);
    }

    [[nodiscard]] bool overlapsStroke(UILogicalPoint start, UILogicalPoint end, float thickness) const noexcept
    {
        const double radius = 0.5 * thickness;
        return overlaps((std::min)(start.x, end.x) - radius, (std::min)(start.y, end.y) - radius,
                        (std::max)(start.x, end.x) + radius, (std::max)(start.y, end.y) + radius);
    }

    [[nodiscard]] bool overlaps(const CanvasGeometry& geometry, const UICanvasCommand& command) const noexcept
    {
        const auto& bounds = geometry.worldRect;
        if (command.rotationRadians == 0.0F)
        {
            return overlaps(bounds.x, bounds.y, static_cast<double>(bounds.x) + bounds.width,
                            static_cast<double>(bounds.y) + bounds.height);
        }
        if (fixedDebugViewport) { return true; }

        // Use the same logical pivot and float endpoints as the Render bridge.
        const float cosine = std::cos(command.rotationRadians);
        const float sine = std::sin(command.rotationRadians);
        const auto rotate = [&](UILogicalPoint point) noexcept {
            const float dx = point.x - geometry.pivot.x;
            const float dy = point.y - geometry.pivot.y;
            return UILogicalPoint{geometry.pivot.x + cosine * dx - sine * dy,
                                  geometry.pivot.y + sine * dx + cosine * dy};
        };
        if (geometry.line != nullptr)
        {
            return overlapsStroke(rotate(geometry.line->worldStart), rotate(geometry.line->worldEnd),
                                  command.lineThickness);
        }
        const auto a = rotate({bounds.x, bounds.y});
        const auto b = rotate({bounds.right(), bounds.y});
        const auto c = rotate({bounds.right(), bounds.bottom()});
        const auto d = rotate({bounds.x, bounds.bottom()});
        return overlaps((std::min)({a.x, b.x, c.x, d.x}), (std::min)({a.y, b.y, c.y, d.y}),
                        (std::max)({a.x, b.x, c.x, d.x}), (std::max)({a.y, b.y, c.y, d.y}));
    }
};

// Counting and emission must walk the same primitives. Geometry borrows only
// the current command's stack data, and the count pass never builds paint entries.
template <typename Visitor>
void visitCanvasPaints(const Detail::UICanvasCommandStorage& storage, const UICommittedLayoutEntry& layout,
                       const UILogicalRect* fixedDebugViewport, Visitor&& visit) noexcept
{
    const auto& box = layout.worldRect;
    const auto rect = intersectRects(layout.effectiveClip, box);
    if (rect.width <= 0.0F || rect.height <= 0.0F) { return; }
    const CanvasClip clip{rect, fixedDebugViewport != nullptr && rect == *fixedDebugViewport};
    storage.forEach(layout.node.index(), [&](const UICanvasCommand& command) noexcept {
        if (command.color.alpha == 0) { return; }
        if (command.kind == UICanvasCommandKind::SolidLine)
        {
            // Reject distant segments before normalizing the line and rounding
            // its exact envelope outwards. Rotated lines need their final pivot.
            if (command.rotationRadians == 0.0F &&
                !clip.overlapsStroke({box.x + command.lineStart.x, box.y + command.lineStart.y},
                                     {box.x + command.lineEnd.x, box.y + command.lineEnd.y}, command.lineThickness))
            {
                return;
            }
            const auto line = resolveCommittedLineGeometry(
                {command.lineStart, command.lineEnd, command.lineThickness}, {box.x, box.y});
            if (!line) { return; }
            const CanvasGeometry geometry{
                .worldRect = line->worldEnvelope,
                .pivot = {command.lineStart.x + (command.lineEnd.x - command.lineStart.x) * command.rotationPivotX + box.x,
                          command.lineStart.y + (command.lineEnd.y - command.lineStart.y) * command.rotationPivotY + box.y},
                .line = &*line,
            };
            if (clip.overlaps(geometry, command)) { visit(command, geometry, rect); }
            return;
        }

        const auto bounds = command.boundsMode == UICanvasBoundsMode::ElementBorderBox
                                ? UILogicalRect{0.0F, 0.0F, box.width, box.height}
                                : command.bounds;
        if (bounds.width <= 0.0F || bounds.height <= 0.0F) { return; }
        const UILogicalRect world{normalizeFloat(box.x + bounds.x), normalizeFloat(box.y + bounds.y),
                                  bounds.width, bounds.height};
        if (command.kind == UICanvasCommandKind::NineSlice)
        {
            if (!clip.overlaps(world.x, world.y, world.right(), world.bottom())) { return; }
            auto resolved = command;
            resolved.bounds = bounds;
            const auto patches = makeNineSlicePatches(box, resolved);
            for (usize index = 0; index < patches.count; ++index)
            {
                const auto& patch = patches.patches[index];
                if (clip.overlaps(patch.worldRect.x, patch.worldRect.y, patch.worldEnd.x, patch.worldEnd.y))
                {
                    visit(command, CanvasGeometry{.worldRect = patch.worldRect, .patch = &patch}, rect);
                }
            }
            return;
        }
        const CanvasGeometry geometry{
            .worldRect = world,
            .pivot = {world.x + world.width * command.rotationPivotX, world.y + world.height * command.rotationPivotY},
        };
        if (clip.overlaps(geometry, command)) { visit(command, geometry, rect); }
    });
}

void appendCanvasPaint(UICommittedPaintEntry& entry, const UICanvasCommand& command,
                       const CanvasGeometry& geometry) noexcept
{
    entry.worldRect = geometry.worldRect;
    entry.solidFill = premultiply(command.color);
    if (geometry.patch == nullptr) { entry.blendMode = command.blendMode; }
    switch (command.kind)
    {
    case UICanvasCommandKind::SolidRect:
        entry.cornerRadii = command.cornerRadii;
        break;
    case UICanvasCommandKind::SolidEllipse:
        entry.kind = UICommittedPaintKind::SolidEllipse;
        entry.ellipseStrokeWidth = command.ellipseStrokeWidth;
        return;
    case UICanvasCommandKind::SolidLine:
        entry.kind = UICommittedPaintKind::SolidLine;
        entry.lineStart = geometry.line->worldStart;
        entry.lineEnd = geometry.line->worldEnd;
        entry.lineThickness = command.lineThickness;
        break;
    case UICanvasCommandKind::Image:
    case UICanvasCommandKind::NineSlice:
        entry.kind = UICommittedPaintKind::Image;
        entry.imageSource = command.imageSource;
        entry.imageSampling = command.imageSampling;
        if (geometry.patch != nullptr)
        {
            entry.imageSource.sourcePixels = geometry.patch->sourcePixels;
            entry.imageBoundsProjection = UICommittedImageBoundsProjection::SharedBoundary;
            entry.imageProjectionEnd = geometry.patch->worldEnd;
            return;
        }
        break;
    }
    entry.rotationRadians = command.rotationRadians;
    entry.rotationPivot = geometry.pivot;
}

} // namespace

[[nodiscard]] Core::Result<Detail::UIControlPaintBatch>
UIContext::Impl::resolveControlPaintBatch(const UICommittedLayoutEntry& layoutEntry, bool applyDisabledOpacity) const
{
    Detail::UIControlPaintBatch batch;
    bool batchCapacityExceeded = false;
    const auto add = [&](UILogicalRect worldRect, UIPremultipliedRgba8Color color,
                         UILogicalCornerRadii cornerRadii = {}) noexcept {
        batchCapacityExceeded = !batch.add(worldRect, color, cornerRadii) ||
                                batchCapacityExceeded;
    };
    const auto controlColor = [&](UIStraightSrgba8Color color) noexcept {
        const UIPremultipliedRgba8Color premultiplied = premultiply(color);
        return applyDisabledOpacity ? widgetPaintColor(layoutEntry.node, premultiplied) : premultiplied;
    };
    const auto addGridCell = [&](UIPremultipliedRgba8Color background,
                                 UIStraightSrgba8Color lineColor) noexcept {
        const auto addPart = [&](UICommittedGridPart part, UIPremultipliedRgba8Color color) {
            batchCapacityExceeded = !batch.add(layoutEntry.worldRect, color, {}, part) || batchCapacityExceeded;
        };
        addPart(UICommittedGridPart::Background, background);
        if (lineColor.alpha != 0)
        {
            const auto resolved = controlColor(lineColor);
            addPart(UICommittedGridPart::Right, resolved);
            addPart(UICommittedGridPart::Bottom, resolved);
        }
    };

    const u32 nodeIndex = layoutEntry.node.index();
    const NodeRecord* record = recordByIndex(nodeIndex);
    const u8* toggleValue = behaviorStateStorage.tryToggleValue(nodeIndex);
    if (record != nullptr && record->kind == BuiltinElementKind::Checkbox &&
        nodeIndex < checkboxPaintsByNodeIndex.size() && toggleValue != nullptr)
    {
        const UICheckboxPaint& paint = checkboxPaintsByNodeIndex[nodeIndex];
        const bool checked = *toggleValue != 0;
        if (paint.presentation == UIToggleIndicatorPresentation::Switch)
        {
            const Detail::UISwitchGeometry geometry =
                Detail::resolveSwitchGeometry(
                    layoutEntry.worldRect, paint.checkedIndicatorInset, checked);
            const UIStraightSrgba8Color thumbColor =
                checked ? paint.checkedIndicatorColor
                        : paint.uncheckedIndicatorColor;
            batchCapacityExceeded =
                !batch.add(geometry.thumb, controlColor(thumbColor),
                           geometry.thumbCornerRadii) ||
                batchCapacityExceeded;
        } else if (checked)
        {
            const float extent =
                (std::min)(layoutEntry.worldRect.width, layoutEntry.worldRect.height);
            const float inset = paint.checkedIndicatorInset;
            add(
                UILogicalRect{
                    .x = normalizeFloat(layoutEntry.worldRect.x + inset),
                    .y = normalizeFloat(layoutEntry.worldRect.y + inset),
                    .width = normalizeFloat(extent - inset * 2.0F),
                    .height = normalizeFloat(extent - inset * 2.0F),
                },
                controlColor(paint.checkedIndicatorColor));
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::Slider &&
               nodeIndex < sliderPaintsByNodeIndex.size() &&
               nodeIndex < sliderOrientationsByNodeIndex.size())
    {
        const Detail::UIRangeInputState* range = behaviorStateStorage.tryRangeInputState(nodeIndex);
        if (range == nullptr)
        {
            return fail(Core::CoreErrorCode::Internal, "UI Slider is missing RangeInput behavior state");
        }
        const UISliderPaint& paint = sliderPaintsByNodeIndex[nodeIndex];
        SliderPaintGeometry geometry{};
        if (range->scrollBar.has_value())
        {
            const auto scroll = Detail::makeStandaloneScrollBarGeometry(
                layoutEntry.worldRect, range->minValue, range->maxValue, range->value,
                *range->scrollBar, sliderOrientationsByNodeIndex[nodeIndex]);
            geometry.track = scroll.track;
            geometry.thumb = scroll.thumb;
        }
        else
        {
            geometry = sliderPaintGeometry(layoutEntry.worldRect, range->minValue,
                                            range->maxValue, range->value, paint,
                                            sliderOrientationsByNodeIndex[nodeIndex]);
        }
        const UILogicalCornerRadii trackRadii =
            UILogicalCornerRadii::uniform(paint.trackThickness * 0.5F);
        const UILogicalCornerRadii thumbRadii =
            UILogicalCornerRadii::uniform(paint.thumbExtent * 0.5F);
        add(geometry.track, controlColor(paint.trackColor), trackRadii);
        if (geometry.fraction > 0.0F)
        {
            add(geometry.filledTrack, controlColor(paint.filledTrackColor), trackRadii);
        }
        const UIStraightSrgba8Color thumbColor =
            isAnyPointerSliderArmed(layoutEntry.node) && paint.draggingThumbColor.alpha != 0
                ? paint.draggingThumbColor
                : isFocusVisible(layoutEntry.node) && paint.focusedThumbColor.alpha != 0
                    ? paint.focusedThumbColor
                    : isAnyPointerHovering(layoutEntry.node) &&
                              paint.hoveredThumbColor.alpha != 0
                        ? paint.hoveredThumbColor
                    : paint.thumbColor;
        add(geometry.thumb, controlColor(thumbColor), thumbRadii);
    } else if (record != nullptr && record->kind == BuiltinElementKind::Splitter &&
               splitViewStorage.containsSplitter(layoutEntry.node))
    {
        const UISplitterPaint& paint = splitViewStorage.splitterPaintByIndex(nodeIndex);
        const UINodeId splitView = splitViewStorage.splitViewForSplitter(layoutEntry.node);
        const SplitViewState* splitState = splitViewStorage.trySplitView(splitView);
        if (splitState != nullptr)
        {
            const bool horizontal =
                splitState->config.orientation == UISplitViewOrientation::Horizontal;
            const auto centeredLine = [&](float thickness) noexcept {
                const float resolvedThickness = (std::min)(
                    thickness, horizontal ? layoutEntry.worldRect.width
                                          : layoutEntry.worldRect.height);
                return horizontal
                           ? UILogicalRect{
                                 .x = normalizeFloat(layoutEntry.worldRect.x +
                                                     (layoutEntry.worldRect.width - resolvedThickness) * 0.5F),
                                 .y = layoutEntry.worldRect.y,
                                 .width = normalizeFloat(resolvedThickness),
                                 .height = layoutEntry.worldRect.height,
                             }
                           : UILogicalRect{
                                 .x = layoutEntry.worldRect.x,
                                 .y = normalizeFloat(layoutEntry.worldRect.y +
                                                     (layoutEntry.worldRect.height - resolvedThickness) * 0.5F),
                                 .width = layoutEntry.worldRect.width,
                                 .height = normalizeFloat(resolvedThickness),
                             };
            };
            if (isFocusVisible(layoutEntry.node) && paint.focusRingColor.alpha != 0)
            {
                add(centeredLine(paint.focusRingThickness),
                    controlColor(paint.focusRingColor));
            }
            UIStraightSrgba8Color lineColor = paint.lineColor;
            if (isCandidateNodeEnabled(layoutEntry.node))
            {
                if (isAnyPointerSliderArmed(layoutEntry.node) && paint.draggingLineColor.alpha != 0)
                {
                    lineColor = paint.draggingLineColor;
                } else if (isAnyPointerHovering(layoutEntry.node) &&
                           paint.hoveredLineColor.alpha != 0)
                {
                    lineColor = paint.hoveredLineColor;
                }
            }
            add(centeredLine(paint.lineThickness), controlColor(lineColor));
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::ScrollView &&
               nodeIndex < scrollViewPaintsByNodeIndex.size() &&
               nodeIndex < scrollViewLayoutScratchByNodeIndex.size())
    {
        const UIScrollViewPaint& scroll = scrollViewPaintsByNodeIndex[nodeIndex];
        const ScrollViewLayoutScratch& scrollLayout = scrollViewLayoutScratchByNodeIndex[nodeIndex];
        const auto addBar = [&](UIScrollAxes axis) noexcept {
            const ScrollBarGeometry geometry =
                makeScrollBarGeometry(scrollLayout.metrics, scrollLayout.viewportRect, scroll, axis);
            if (!geometry.visible)
            {
                return;
            }
            add(geometry.track, controlColor(scroll.trackColor));
            const UIStraightSrgba8Color thumbColor = isAnyPointerScrollDragging(layoutEntry.node, axis) &&
                                                             scroll.draggingThumbColor.alpha != 0
                                                         ? scroll.draggingThumbColor
                                                         : scroll.thumbColor;
            add(geometry.thumb, controlColor(thumbColor));
        };
        addBar(UIScrollAxes::Horizontal);
        addBar(UIScrollAxes::Vertical);
    } else if (record != nullptr && record->kind == BuiltinElementKind::ListView &&
               nodeIndex < listViewStatesByNodeIndex.size() && nodeIndex < listViewLayoutScratchByNodeIndex.size())
    {
        const ListViewState& list = listViewStatesByNodeIndex[nodeIndex];
        const ListViewLayoutScratch& listLayout = listViewLayoutScratchByNodeIndex[nodeIndex];
        const ScrollBarGeometry geometry =
            makeListViewScrollBarGeometry(listLayout.metrics, listLayout.viewportRect, list.paint.scrollBar);
        if (geometry.visible)
        {
            add(geometry.track, controlColor(list.paint.scrollBar.trackColor));
            const UIStraightSrgba8Color thumbColor = isAnyPointerScrollThumbDragging(layoutEntry.node) &&
                                                             list.paint.scrollBar.draggingThumbColor.alpha != 0
                                                         ? list.paint.scrollBar.draggingThumbColor
                                                         : list.paint.scrollBar.thumbColor;
            add(geometry.thumb, controlColor(thumbColor));
        }
    } else if (record != nullptr &&
               record->kind == BuiltinElementKind::VirtualGridView)
    {
        const VirtualGridViewState* state =
            virtualGridViewStorage.tryView(layoutEntry.node);
        const VirtualGridViewLayoutScratch* gridLayout =
            virtualGridViewStorage.tryLayoutScratch(layoutEntry.node);
        if (state != nullptr && gridLayout != nullptr)
        {
            const ScrollBarGeometry geometry =
                makeVirtualGridViewScrollBarGeometry(
                    gridLayout->metrics, gridLayout->viewportRect,
                    state->paint.scrollBar);
            if (geometry.visible)
            {
                add(geometry.track,
                    controlColor(state->paint.scrollBar.trackColor));
                const UIStraightSrgba8Color thumbColor =
                    isAnyPointerScrollThumbDragging(layoutEntry.node) &&
                            state->paint.scrollBar.draggingThumbColor.alpha != 0
                        ? state->paint.scrollBar.draggingThumbColor
                        : state->paint.scrollBar.thumbColor;
                add(geometry.thumb, controlColor(thumbColor));
            }
        }
    } else if (record != nullptr &&
               record->kind == BuiltinElementKind::DataGrid)
    {
        const DataGridState* state =
            dataGridStorage.tryGrid(layoutEntry.node);
        const DataGridLayoutScratch* gridLayout =
            dataGridStorage.tryLayoutScratch(layoutEntry.node);
        if (state != nullptr && gridLayout != nullptr)
        {
            const auto geometry = makeDataGridScrollBarGeometry(
                gridLayout->metrics, gridLayout->bodyViewportRect,
                state->paint.scrollBar);
            const auto addBar = [&](UIScrollAxes axis,
                                    const ScrollBarGeometry& bar) noexcept {
                if (!bar.visible)
                {
                    return;
                }
                add(bar.track,
                    controlColor(state->paint.scrollBar.trackColor));
                const UIStraightSrgba8Color thumbColor =
                    isAnyPointerScrollDragging(layoutEntry.node, axis) &&
                            state->paint.scrollBar.draggingThumbColor.alpha != 0
                        ? state->paint.scrollBar.draggingThumbColor
                        : state->paint.scrollBar.thumbColor;
                add(bar.thumb, controlColor(thumbColor));
            };
            addBar(UIScrollAxes::Horizontal, geometry.horizontal);
            addBar(UIScrollAxes::Vertical, geometry.vertical);
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::TreeView &&
               nodeIndex < treeViewStatesByNodeIndex.size() && nodeIndex < treeViewLayoutScratchByNodeIndex.size())
    {
        const TreeViewState& tree = treeViewStatesByNodeIndex[nodeIndex];
        const TreeViewLayoutScratch& treeLayout = treeViewLayoutScratchByNodeIndex[nodeIndex];
        const ScrollBarGeometry geometry =
            makeTreeViewScrollBarGeometry(treeLayout.metrics, treeLayout.viewportRect, tree.paint.scrollBar);
        if (geometry.visible)
        {
            add(geometry.track, controlColor(tree.paint.scrollBar.trackColor));
            const UIStraightSrgba8Color thumbColor = isAnyPointerScrollThumbDragging(layoutEntry.node) &&
                                                             tree.paint.scrollBar.draggingThumbColor.alpha != 0
                                                         ? tree.paint.scrollBar.draggingThumbColor
                                                         : tree.paint.scrollBar.thumbColor;
            add(geometry.thumb, controlColor(thumbColor));
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::Dropdown &&
               nodeIndex < dropdownStatesByNodeIndex.size())
    {
        const UIDropdownPaint& paint = dropdownStatesByNodeIndex[nodeIndex].paint;
        if (paint.indicatorWidth > 0.0F && paint.indicatorHeight > 0.0F)
        {
            constexpr usize StripeCount = 3;
            const float stripeHeight = paint.indicatorHeight / static_cast<float>(StripeCount);
            const float centerX =
                layoutEntry.worldRect.right() - paint.indicatorInset - paint.indicatorWidth * 0.5F;
            const float top =
                layoutEntry.worldRect.y + (layoutEntry.worldRect.height - paint.indicatorHeight) * 0.5F;
            const UIPremultipliedRgba8Color color = controlColor(paint.indicatorColor);
            for (usize stripe = 0; stripe < StripeCount; ++stripe)
            {
                const float width = paint.indicatorWidth * static_cast<float>(StripeCount - stripe) /
                                    static_cast<float>(StripeCount);
                add(
                    UILogicalRect{
                        .x = normalizeFloat(centerX - width * 0.5F),
                        .y = normalizeFloat(top + stripeHeight * static_cast<float>(stripe)),
                        .width = normalizeFloat(width),
                        .height = normalizeFloat(stripeHeight),
                    },
                    color);
            }
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::MenuItem)
    {
        const MenuItemState* item = menuStorage.tryItem(layoutEntry.node);
        if (item != nullptr && item->config.kind == UIMenuItemKind::Separator)
        {
            const float thickness = (std::min)(
                     productTheme.controls.menuSeparatorThickness,
                layoutEntry.contentPlacement.contentBox.height);
            if (thickness > 0.0F)
            {
                add(
                    UILogicalRect{
                        .x = layoutEntry.contentPlacement.contentBox.x,
                        .y = normalizeFloat(
                            layoutEntry.contentPlacement.contentBox.y +
                            (layoutEntry.contentPlacement.contentBox.height - thickness) * 0.5F),
                        .width = layoutEntry.contentPlacement.contentBox.width,
                        .height = thickness,
                    },
                    controlColor(productTheme.colors.outline));
            }
        } else if (item != nullptr && item->checked &&
                   (item->config.kind == UIMenuItemKind::Check ||
                    item->config.kind == UIMenuItemKind::Radio))
        {
            const float outerExtent = (std::min)(
                productTheme.controls.menuItemIndicatorExtent,
                layoutEntry.contentPlacement.contentBox.height);
            const float inset = item->config.kind == UIMenuItemKind::Radio
                                    ? outerExtent * 0.25F
                                    : 0.0F;
            const float extent = (std::max)(0.0F, outerExtent - inset * 2.0F);
            add(
                UILogicalRect{
                    .x = normalizeFloat(
                        layoutEntry.contentPlacement.contentBox.x + inset),
                    .y = normalizeFloat(
                        layoutEntry.contentPlacement.contentBox.y +
                        (layoutEntry.contentPlacement.contentBox.height - outerExtent) * 0.5F + inset),
                    .width = extent,
                    .height = extent,
                },
                controlColor(productTheme.colors.primary));
        } else if (item != nullptr &&
                   item->config.kind == UIMenuItemKind::Submenu)
        {
            constexpr usize StripeCount = 3;
            const UILayoutStyle itemLayout =
                resolvedLayoutStyle(nodeIndex);
            const float extent = (std::min)(
                productTheme.controls.menuItemIndicatorExtent,
                layoutEntry.worldRect.height);
            const float stripeExtent = extent /
                                       static_cast<float>(StripeCount);
            const float left = layoutEntry.worldRect.right() -
                               itemLayout.padding.right - extent;
            const float top = layoutEntry.worldRect.y +
                              (layoutEntry.worldRect.height - extent) * 0.5F;
            const UIPremultipliedRgba8Color color =
                controlColor(productTheme.colors.onSurface);
            for (usize stripe = 0; stripe < StripeCount; ++stripe)
            {
                const float offset = stripe == 1 ? stripeExtent : 0.0F;
                add(UILogicalRect{
                        .x = normalizeFloat(left + offset),
                        .y = normalizeFloat(
                            top + stripeExtent * static_cast<float>(stripe)),
                        .width = stripeExtent,
                        .height = stripeExtent,
                    },
                    color);
            }
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::DropdownItem)
    {
        add(layoutEntry.worldRect, resolvedDropdownSelectionColor(layoutEntry.node));
    } else if (record != nullptr && record->kind == BuiltinElementKind::ListViewItem)
    {
        add(layoutEntry.worldRect, resolvedListViewSelectionColor(layoutEntry.node));
    } else if (record != nullptr &&
               record->kind == BuiltinElementKind::VirtualGridViewItem)
    {
        add(layoutEntry.worldRect,
            resolvedVirtualGridViewSelectionColor(layoutEntry.node));
    } else if (record != nullptr &&
               record->kind == BuiltinElementKind::DataGridColumnHeader)
    {
        const DataGridColumnState* column =
            dataGridStorage.tryColumn(layoutEntry.node);
        const DataGridState* state = column != nullptr
                                         ? dataGridStorage.tryGrid(
                                               column->dataGrid)
                                         : nullptr;
        if (column != nullptr && column->bound && state != nullptr)
        {
            addGridCell(controlColor(state->paint.columnHeaderBackgroundColor), state->paint.gridLineColor);
        }
    } else if (record != nullptr &&
               record->kind == BuiltinElementKind::DataGridCell)
    {
        const DataGridCellState* cell =
            dataGridStorage.tryCell(layoutEntry.node);
        const DataGridState* state = cell != nullptr
                                         ? dataGridStorage.tryGrid(
                                               cell->dataGrid)
                                         : nullptr;
        if (cell != nullptr && cell->bound && state != nullptr)
        {
            addGridCell(resolvedDataGridRowSelectionColor(layoutEntry.node), state->paint.gridLineColor);
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::TreeViewItem &&
               nodeIndex < treeViewItemStatesByNodeIndex.size())
    {
        add(layoutEntry.worldRect, resolvedTreeViewSelectionColor(layoutEntry.node));
        const TreeViewItemState& item = treeViewItemStatesByNodeIndex[nodeIndex];
        const UINodeId treeView = treeViewForItem(layoutEntry.node);
        const UIPremultipliedRgba8Color disclosure = resolvedTreeViewDisclosureColor(layoutEntry.node);
        if (treeView.hasValue() && !disclosure.isTransparent())
        {
            const UITreeViewStyle& style = treeViewStatesByNodeIndex[treeView.index()].style;
            const UILogicalRect disclosureRect =
                makeTreeViewDisclosureRect(layoutEntry.worldRect, Detail::TreeViewDisclosureStyle{style}, item.level);
            const float stroke = normalizeFloat((std::max)(1.0F, disclosureRect.height / 6.0F));
            add(
                UILogicalRect{
                    .x = disclosureRect.x,
                    .y = normalizeFloat(disclosureRect.y + (disclosureRect.height - stroke) * 0.5F),
                    .width = disclosureRect.width,
                    .height = stroke,
                },
                disclosure);
            if (!item.expanded)
            {
                add(
                    UILogicalRect{
                        .x = normalizeFloat(disclosureRect.x + (disclosureRect.width - stroke) * 0.5F),
                        .y = disclosureRect.y,
                        .width = stroke,
                        .height = disclosureRect.height,
                    },
                    disclosure);
            }
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::ProgressBar &&
               nodeIndex < progressBarStatesByNodeIndex.size())
    {
        const ProgressBarState& progress = progressBarStatesByNodeIndex[nodeIndex];
        const float fraction = normalizedRangeFraction(progress.value, progress.minValue, progress.maxValue);
        if (fraction > 0.0F)
        {
            add(Detail::progressBarFillGeometry(layoutEntry.worldRect, fraction,
                                        progress.orientation),
                controlColor(progress.paint.fillColor));
        }
    } else if (record != nullptr && record->kind == BuiltinElementKind::RadioButton &&
               nodeIndex < radioButtonStatesByNodeIndex.size() &&
               radioButtonStatesByNodeIndex[nodeIndex].paint.indicatorVisible)
    {
        const RadioButtonState& radio = radioButtonStatesByNodeIndex[nodeIndex];
        const float extent = (std::min)({
            radio.paint.indicatorExtent,
            layoutEntry.worldRect.width,
            layoutEntry.worldRect.height,
        });
        const UILogicalRect indicatorRect{
            .x = layoutEntry.worldRect.x,
            .y = normalizeFloat(layoutEntry.worldRect.y +
                                (layoutEntry.worldRect.height - extent) * 0.5F),
            .width = normalizeFloat(extent),
            .height = normalizeFloat(extent),
        };
        add(indicatorRect, resolvedRadioIndicatorColor(layoutEntry.node, nodeIndex),
            UILogicalCornerRadii::uniform(extent * 0.5F));
        if (radio.selected)
        {
            const float inset = radio.paint.selectedIndicatorInset;
            add(
                UILogicalRect{
                    .x = normalizeFloat(indicatorRect.x + inset),
                    .y = normalizeFloat(indicatorRect.y + inset),
                    .width = normalizeFloat(extent - inset * 2.0F),
                    .height = normalizeFloat(extent - inset * 2.0F),
                },
                controlColor(radio.paint.selectedIndicatorColor),
                UILogicalCornerRadii::uniform((extent - inset * 2.0F) * 0.5F));
        }
    }

    if (batchCapacityExceeded)
    {
        return fail(Core::CoreErrorCode::Internal, "UI control paint primitive batch capacity has been exhausted");
    }
    return batch;
}

[[nodiscard]] std::optional<Detail::UITextEditPaintState> UIContext::Impl::resolveTextEditPaintStateFor(
    const UICommittedLayoutEntry& layoutEntry, const PaintPresentation& presentation,
    bool applyDisabledOpacity, bool useCandidateVisualState) const noexcept
{
    const UINodeId node = layoutEntry.node;
    const u32 nodeIndex = node.index();
    const bool focused = textInputFocus == node && isLiveTextEdit(node) && isNodeEnabled(node);
    const std::string_view presentedText = presentationTextViewFor(nodeIndex);
    if (presentedText.empty() && !focused)
    {
        return std::nullopt;
    }

    const WidgetTextState* textState =
        nodeIndex < textStatesByIndex.size() ? &textStatesByIndex[nodeIndex] : nullptr;
    const UITextStyle style = textState != nullptr ? textState->style : UITextStyle{};
    UIPremultipliedRgba8Color textColor{};
    if (textState != nullptr)
    {
        if (presentation.textColor)
        {
            textColor = premultiply(*presentation.textColor);
        }
        else
        {
            // A Dropdown may display its selected option without owning a
            // placeholder. Its local color cache is empty in that case.
            textColor = applyDisabledOpacity && textState->hasContent && nodeIndex < localTextColorCacheByIndex.size()
                            ? localTextColorCacheByIndex[nodeIndex]
                            : premultiply(style.color);
            if (applyDisabledOpacity) { textColor = widgetPaintColor(node, textColor); }
        }
        if (presentation.opacity != 255)
        {
            textColor = applyOpacity(textColor, presentation.opacity);
        }
    }
    const bool preeditActive = focused && imeComposition.active();
    const bool multilineEnabled = nodeIndex < textEditMultilineByNodeIndex.size() &&
                                  textEditMultilineByNodeIndex[nodeIndex].enabled;
    const UITextEditPaint paint =
        nodeIndex < textEditPaintsByNodeIndex.size() ? textEditPaintsByNodeIndex[nodeIndex]
                                                     : UITextEditPaint{};
    const Detail::UITextInputState* textInputState = behaviorStateStorage.tryTextInputState(nodeIndex);
    const auto& visualLinesByNodeIndex = useCandidateVisualState
                                             ? candidateTextEditVisualLinesByNodeIndex
                                             : textEditVisualLinesByNodeIndex;
    const auto& visualLayoutsByNodeIndex = useCandidateVisualState
                                               ? candidateTextEditVisualLayoutsByNodeIndex
                                               : textEditVisualLayoutsByNodeIndex;
    const auto& scrollYByNodeIndex = useCandidateVisualState
                                         ? candidateTextEditScrollYByNodeIndex
                                         : textEditScrollYByNodeIndex;
    return Detail::UITextEditPaintState{
        .focused = focused,
        .preeditActive = preeditActive,
        .committedText = presentedText,
        .selection = focused && textInputState != nullptr ? textInputState->selection : UITextSelection{},
        .caretAffinity = nodeIndex < textEditCaretAffinityByNodeIndex.size()
                             ? textEditCaretAffinityByNodeIndex[nodeIndex]
                             : Detail::UITextEditCaretAffinity::Downstream,
        .preeditText = preeditActive ? imeComposition.preeditUtf8() : std::string_view{},
        .preeditCursorCodepoint = preeditActive ? imeComposition.cursorCodepoint() : 0,
        .layoutRevision = committedLayoutRevision + (useCandidateVisualState ? 1u : 0u),
        .style = style,
        .alignment = textState != nullptr ? textState->alignment : UIContentAlignment{},
        .textColor = textColor,
        .selectionColor = premultiply(paint.selectionBackgroundColor),
        .caretColor = premultiply(paint.caretColor),
        .rasterSource =
            Detail::UITextPaintRasterSource{
                .rasterizer = textRasterizer.get(),
                .face = textFace,
                .atlas = glyphAtlas.get(),
                .scale = textRasterScale,
            },
        .overflow = textState != nullptr ? textState->overflow : UITextOverflow::Clip,
        .textWrapMode = textState != nullptr
                            ? textState->wrapMode
                            : UITextWrapMode::NoWrap,
        .textLineClamp = textState != nullptr
                             ? textState->lineClamp
                             : UITextLineClamp{},
        .availableWidth = layoutEntry.contentPlacement.contentBox.width,
        .intrinsicWidth = layoutEntry.contentPlacement.hasIntrinsicContent
                              ? layoutEntry.contentPlacement.intrinsicSize.width : 0.0F,
        .multilineEnabled = multilineEnabled,
        .wrapMode = nodeIndex < textEditMultilineByNodeIndex.size()
                        ? textEditMultilineByNodeIndex[nodeIndex].wrapMode
                        : UITextEditWrapMode::NoWrap,
        .visualLines = multilineEnabled && nodeIndex < visualLinesByNodeIndex.size()
                           ? std::span<const Detail::UITextEditVisualLine>(visualLinesByNodeIndex[nodeIndex])
                           : std::span<const Detail::UITextEditVisualLine>{},
        .visualLayout = multilineEnabled && nodeIndex < visualLayoutsByNodeIndex.size()
                            ? visualLayoutsByNodeIndex[nodeIndex]
                            : Detail::UITextEditVisualLayout{},
        .followCaretY = focused && multilineEnabled && textEditMultilineByNodeIndex[nodeIndex].verticalScrollEnabled &&
                        manuallyScrolledTextEdit != node,
        .scrollY = nodeIndex < scrollYByNodeIndex.size()
                       ? scrollYByNodeIndex[nodeIndex] : 0.0F,
        .scrollX = focused && committedTextInputScrollX.node == node
                       ? committedTextInputScrollX.documentOffset : 0.0F,
    };
}

[[nodiscard]] Core::Result<usize> UIContext::Impl::countPaintEntries(
    const UICommittedLayoutEntry& layoutEntry, const PaintSnapshotSourceContext& source) const
{
    if (!contains(layoutEntry.node))
    {
        return fail(UIErrorCode::InvalidNode, "UI paint snapshot layout references a stale node");
    }

    const u32 nodeIndex = layoutEntry.node.index();
    const auto presentation = resolvePaintPresentation(layoutEntry);
    usize paintEntryCount = countBoxChromePaintEntries(
        presentation.chrome, presentation.worldRect, !presentation.fill.isTransparent());
    if (canvasCommandStorage.hasCommands(nodeIndex))
    {
        visitCanvasPaints(canvasCommandStorage, layoutEntry, source.fixedDebugViewport,
                          [&](const UICanvasCommand&, const CanvasGeometry&, UILogicalRect) noexcept {
                              ++paintEntryCount;
                          });
    }
    std::optional<UICommittedLayoutEntry> splitLayout;
    if (const UIImageContent* image = imageContentStorage.get(nodeIndex); image != nullptr)
    {
        const auto placement = splitCollectionImage(splitLayout.emplace(layoutEntry));
        const UIStraightSrgba8Color tint = resolvedImageTintColor(nodeIndex, *image);
        if (tint.alpha != 0 && placement.contentBox.width > 0.0F && placement.contentBox.height > 0.0F)
        {
            ++paintEntryCount;
        }
    }
    auto controlPaintBatch = resolveControlPaintBatch(layoutEntry, false);
    if (!controlPaintBatch)
    {
        return Core::failure(controlPaintBatch.error());
    }
    paintEntryCount += controlPaintBatch->size();
    const auto& textLayout = splitLayout ? *splitLayout : layoutEntry;
    if (const auto state = resolveTextEditPaintStateFor(
            textLayout, presentation, false, source.useCandidateTextEditVisualState))
    {
        auto textCount = Detail::UITextEditPaintEmitter::countEntries(textPaintScratch, textLayout, *state);
        if (!textCount) { return Core::failure(textCount.error()); }
        paintEntryCount += *textCount;
    }
    return paintEntryCount;
}

void UIContext::Impl::refreshLocalPaintCache(u32 nodeIndex) noexcept
{
    const UIBoxPaint& paint = boxPaintsByIndex[nodeIndex];
    localSolidFillCacheByIndex[nodeIndex] =
        paint.solidFill.has_value() ? premultiply(paint.solidFill->color) : UIPremultipliedRgba8Color{};
    localTextColorCacheByIndex[nodeIndex] =
        nodeIndex < textStatesByIndex.size() && textStatesByIndex[nodeIndex].hasContent
            ? premultiply(textStatesByIndex[nodeIndex].style.color)
            : UIPremultipliedRgba8Color{};
}

[[nodiscard]] UIContext::Impl::PaintCacheRebuildStatistics
UIContext::Impl::rebuildDirtyPaintCaches(StyleInteractionNodeSet& interactionCandidates) noexcept
{
    PaintCacheRebuildStatistics statistics{};
    interactionCandidates = committedStyleInteractionNodes;
    interactionCandidates.merge(currentStyleInteractionNodes());
    const auto rebuildNode = [this, &statistics](u32 nodeIndex) noexcept {
        ++statistics.styleInspectedNodeCount;
        refreshLocalPaintCache(nodeIndex);
        statistics.styleCandidateRuleCount += refreshResolvedStyleCache(nodeIndex);
        ++statistics.paintCacheRebuildCount;
        ++statistics.styleResolvedNodeCount;
    };
    // Cache updates are node-local. Paint order belongs to the snapshot passes.
    // Keep the queue intact until every candidate has succeeded, including
    // updates to hidden rows that may become visible on a later layout.
    for (const UINodeId node : dirtyQueueStorage.queuedNodes())
    {
        if (classifyDirtyQueueEntry(node) != Detail::UIDirtyQueueEntryDisposition::Keep)
        {
            continue;
        }

        const u32 nodeIndex = node.index();
        const UIDirty dirty = dirtyQueueStorage.flags(nodeIndex);
        paintSnapshotBuilder.invalidateEntry(committedLayoutIndexByNodeIndex[nodeIndex]);
        if (!hasDirty(dirty, UIDirty::Style | UIDirty::Paint) ||
            nodeIndex >= styleStatesByNodeIndex.size())
        {
            continue;
        }
        if (hasDirty(dirty, UIDirty::Paint))
        {
            rebuildNode(nodeIndex);
        }

        const NodeRecord* record = nodes.tryGet(node.storageId());
        const bool virtualCollectionOwner =
            record != nullptr &&
            (record->kind == BuiltinElementKind::ListView ||
             record->kind == BuiltinElementKind::TreeView ||
             record->kind == BuiltinElementKind::VirtualGridView ||
             record->kind == BuiltinElementKind::DataGrid);
        if (!virtualCollectionOwner)
        {
            continue;
        }

        // Virtual collection selection and row rebinding dirty the owner.
        // Refresh its bounded materialized row pool without turning every
        // paint-only state update into a full-tree style scan.
        for (u32 childIndex = record->firstChildIndex;
             childIndex != InvalidNodeIndex;)
        {
            const NodeRecord* child = recordByIndex(childIndex);
            if (child == nullptr)
            {
                break;
            }
            const u32 nextSiblingIndex = child->nextSiblingIndex;
            const bool materializedRow =
                child->kind == BuiltinElementKind::ListViewItem ||
                child->kind == BuiltinElementKind::TreeViewItem ||
                child->kind == BuiltinElementKind::VirtualGridViewItem;
            const bool childAlreadyDirty =
                childIndex < dirtyQueueStorage.nodeCapacity() &&
                hasDirty(dirtyQueueStorage.flags(childIndex), UIDirty::Paint);
            if (materializedRow && !childAlreadyDirty)
            {
                rebuildNode(childIndex);
            }
            childIndex = nextSiblingIndex;
        }
    }

    for (usize index = 0; index < interactionCandidates.count; ++index)
    {
        const UINodeId node = interactionCandidates.nodes[index];
        if (!contains(node) || node.index() >= styleStatesByNodeIndex.size())
        {
            continue;
        }
        // Both ends of a focus/hover change matter even when their style
        // selectors agree (e.g. the pressed chrome changes independently).
        paintSnapshotBuilder.invalidateEntry(committedLayoutIndexByNodeIndex[node.index()]);
        const UIStyleState states = deriveStyleState(node, node.index());
        if (styleStatesByNodeIndex[node.index()] != states)
        {
            rebuildNode(node.index());
        }
    }
    return statistics;
}

Core::Status UIContext::Impl::appendTextGlyphPaints(
    std::pmr::vector<UICommittedPaintEntry>& output, const UICommittedLayoutEntry& textLayoutEntry,
    const PaintPresentation& presentation, u32& nextPaintOrdinal, bool useCandidateTextEditVisualState) noexcept
{
    const auto state = resolveTextEditPaintStateFor(
        textLayoutEntry, presentation, true, useCandidateTextEditVisualState);
    if (!state) { return Core::success(); }
    const auto appended = Detail::UITextEditPaintEmitter::append(
        textPaintScratch, output, textLayoutEntry, nextPaintOrdinal, *state);
    if (!appended) { return Core::failure(appended.error()); }
    const auto& caretGeometry = appended->caret;
    // Preedit only exists in paint scratch. Keep its temporary offsets out of
    // the document viewport so cancellation restores the same view.
    if (state->followCaretY && !state->preeditActive)
    {
        candidateTextInputScrollY = {textLayoutEntry.node, appended->scrollY};
    }
    if (state->focused)
    {
        const float documentX = state->preeditActive ? state->scrollX : appended->scrollX;
        candidateTextInputScrollX = {textLayoutEntry.node, appended->scrollX, documentX};
    }
    if (caretGeometry.has_value() && caretGeometry->effectiveClip.width > 0.0F &&
        caretGeometry->effectiveClip.height > 0.0F &&
        caretGeometry->worldRect.x < caretGeometry->effectiveClip.right() &&
        caretGeometry->worldRect.right() > caretGeometry->effectiveClip.x &&
        caretGeometry->worldRect.y < caretGeometry->effectiveClip.bottom() &&
        caretGeometry->worldRect.bottom() > caretGeometry->effectiveClip.y)
    {
        candidateTextInputCaretRect = caretGeometry->worldRect;
    }
    return Core::success();
}

[[nodiscard]] UILogicalRect UIContext::Impl::resolveImageDestination(
    const UICommittedContentPlacement& placement, const UIImageContent& image) noexcept
{
    const UILogicalRect box = placement.contentBox;
    const UILogicalSize intrinsic = image.source.intrinsicLogicalSize;
    if (box.width <= 0.0F || box.height <= 0.0F)
    {
        return {};
    }
    if (image.fit == UIImageFit::Fill)
    {
        return box;
    }

    float scale = 1.0F;
    if (image.fit == UIImageFit::Contain || image.fit == UIImageFit::Cover)
    {
        const float horizontalScale = box.width / intrinsic.width;
        const float verticalScale = box.height / intrinsic.height;
        scale = image.fit == UIImageFit::Contain
                    ? (std::min)(horizontalScale, verticalScale)
                    : (std::max)(horizontalScale, verticalScale);
    }
    const float width = normalizeFloat(intrinsic.width * scale);
    const float height = normalizeFloat(intrinsic.height * scale);
    const auto alignedOffset = [](UIAxisAlignment axis, float freeSpace) noexcept {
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
    return UILogicalRect{
        .x = normalizeFloat(box.x + alignedOffset(image.alignment.horizontal, box.width - width)),
        .y = normalizeFloat(box.y + alignedOffset(image.alignment.vertical, box.height - height)),
        .width = width,
        .height = height,
    };
}

void UIContext::Impl::appendImagePaint(std::pmr::vector<UICommittedPaintEntry>& output,
                      const UICommittedLayoutEntry& layoutEntry,
                      const UICommittedContentPlacement& imagePlacement, const UIImageContent& image,
                      u32& nextPaintOrdinal) const noexcept
{
    const u32 nodeIndex = layoutEntry.node.index();
    const NodeRecord* record = recordByIndex(nodeIndex);
    if (record == nullptr)
    {
        return;
    }
    const UIStraightSrgba8Color tint = resolvedImageTintColor(nodeIndex, image);
    if (tint.alpha == 0)
    {
        return;
    }
    const UILogicalRect destination = resolveImageDestination(imagePlacement, image);
    if (destination.width <= 0.0F || destination.height <= 0.0F)
    {
        return;
    }
    output.push_back(UICommittedPaintEntry{
        .node = layoutEntry.node,
        .root = idForIndex(record->rootIndex),
        .worldRect = destination,
        .effectiveClip = intersectRects(layoutEntry.effectiveClip,
                                        imagePlacement.contentBox),
        .paintOrdinal = nextPaintOrdinal,
        .solidFill = premultiply(tint),
        .kind = UICommittedPaintKind::Image,
        .imageSource = image.source,
        .imageSampling = image.sampling,
    });
    ++nextPaintOrdinal;
}

[[nodiscard]] Core::Status UIContext::Impl::appendPaintEntries(std::pmr::vector<UICommittedPaintEntry>& output,
                                              const UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal,
                                              const PaintSnapshotSourceContext& source)
{
    const usize firstPaintEntry = output.size();
    const u32 nodeIndex = layoutEntry.node.index();
    const auto presentation = resolvePaintPresentation(layoutEntry);
    const NodeRecord* record = recordByIndex(nodeIndex);
    // A themed cell can emit a fill and several edges before its grid rules.
    // Keep intentional visual offsets independent of the cell projection.
    const bool cellBox = record &&
        (record->kind == BuiltinElementKind::DataGridCell || record->kind == BuiltinElementKind::DataGridColumnHeader) &&
        presentation.worldRect == layoutEntry.worldRect;
    appendBoxChromePaints(output, layoutEntry.node, presentation.worldRect, layoutEntry.effectiveClip,
                          nextPaintOrdinal, presentation.chrome, presentation.fill,
                          cellBox ? UICommittedGridPart::Background : UICommittedGridPart::None);
    if (canvasCommandStorage.hasCommands(nodeIndex))
    {
        const UINodeId root = record != nullptr ? idForIndex(record->rootIndex) : UINodeId{};
        visitCanvasPaints(canvasCommandStorage, layoutEntry, source.fixedDebugViewport,
            [&](const UICanvasCommand& command, const CanvasGeometry& geometry, UILogicalRect clip) noexcept {
                auto& entry = output.emplace_back();
                entry.node = layoutEntry.node;
                entry.root = root;
                entry.effectiveClip = clip;
                entry.paintOrdinal = nextPaintOrdinal++;
                appendCanvasPaint(entry, command, geometry);
            });
    }
    auto controlPaintBatch = resolveControlPaintBatch(layoutEntry, true);
    if (!controlPaintBatch)
    {
        return Core::failure(controlPaintBatch.error());
    }
    const bool collectionItem = record != nullptr && ownsCollectionImage(record->kind);
    if (collectionItem)
    {
        // Opaque selection backgrounds belong behind row icons and thumbnails.
        controlPaintBatch->appendTo(
            output, layoutEntry.node, layoutEntry.effectiveClip,
            nextPaintOrdinal);
    }
    std::optional<UICommittedLayoutEntry> splitLayout;
    if (const auto* image = imageContentStorage.get(nodeIndex))
    {
        const auto imagePlacement = splitCollectionImage(splitLayout.emplace(layoutEntry));
        appendImagePaint(output, layoutEntry, imagePlacement, *image, nextPaintOrdinal);
    }
    if (!collectionItem)
    {
        controlPaintBatch->appendTo(
            output, layoutEntry.node, layoutEntry.effectiveClip,
            nextPaintOrdinal);
    }
    if (auto status = appendTextGlyphPaints(output, splitLayout ? *splitLayout : layoutEntry,
            presentation, nextPaintOrdinal, source.useCandidateTextEditVisualState); !status) { return status; }
    for (usize paintEntryIndex = firstPaintEntry;
         paintEntryIndex < output.size(); ++paintEntryIndex)
    {
        output[paintEntryIndex].layoutOrdinal = layoutEntry.layoutOrdinal;
    }
    return Core::success();
}

UIContext::Impl::PaintSnapshotSourceContext UIContext::Impl::paintSnapshotSource(
    std::span<const UICommittedLayoutEntry> layoutEntries, bool useCandidateTextEditVisualState) noexcept
{
    // The first root supplies the fixed viewport to the layout debugger. A
    // frame-local translation can bring primitives back into this clip without
    // another paint commit. All other clips translate with their primitives.
    return {
        .impl = this,
        .useCandidateTextEditVisualState = useCandidateTextEditVisualState,
        .fixedDebugViewport = capacityConfig.layoutDebuggerSnapshotCapacity != 0 && !layoutEntries.empty()
                                  ? &layoutEntries.front().effectiveClip : nullptr,
    };
}

[[nodiscard]] constexpr Detail::UIPaintSnapshotSourceAdapter UIContext::Impl::paintSnapshotSourceAdapter() noexcept
{
    return Detail::UIPaintSnapshotSourceAdapter{
        .countEntries = [](const void* context, const UICommittedLayoutEntry& layoutEntry) -> Core::Result<usize> {
            const auto& source = *static_cast<const PaintSnapshotSourceContext*>(context);
            return source.impl->countPaintEntries(layoutEntry, source);
        },
        .appendEntries = [](void* context, std::pmr::vector<UICommittedPaintEntry>& output,
                            const UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal) -> Core::Status {
            auto& source = *static_cast<PaintSnapshotSourceContext*>(context);
            return source.impl->appendPaintEntries(output, layoutEntry, nextPaintOrdinal, source);
        },
        .requiresRefresh = [](const void* context, const UICommittedLayoutEntry& entry) noexcept {
            const auto& source = *static_cast<const PaintSnapshotSourceContext*>(context);
            const auto* record = source.impl->recordByIndex(entry.node.index());
            // Composite controls can depend on owners/siblings. TextEdit also
            // publishes caret geometry as a side effect of paint assembly.
            return record == nullptr || (record->kind != BuiltinElementKind::Root &&
                   record->kind != BuiltinElementKind::Panel && record->kind != BuiltinElementKind::Label &&
                   record->kind != BuiltinElementKind::Button);
        },
    };
}

[[nodiscard]] Core::Status UIContext::Impl::buildCommittedPaint(std::pmr::vector<UICommittedPaintEntry>& output,
                                               std::span<const UICommittedLayoutEntry> layoutEntries,
                                               bool useCandidateTextEditVisualState)
{
    candidateTextInputCaretRect.reset();
    candidateTextInputScrollX = {};
    candidateTextInputScrollY = {};
    if (useCandidateTextEditVisualState || motionTrackStorage.lastSampledCount() != 0 ||
        timelineStorage.lastSampledTimelineCount() != 0 || motionTrackStorage.activeCount() != 0 ||
        timelineStorage.activeCount() != 0)
    {
        paintSnapshotBuilder.invalidate();
    }
    auto source = paintSnapshotSource(layoutEntries, useCandidateTextEditVisualState);
    auto adapter = paintSnapshotSourceAdapter();
    // Even a fully clipped edit publishes its scroll offsets with this snapshot.
    adapter.appendEvenIfEmpty = textInputFocus;
    return paintSnapshotBuilder.build(output, layoutEntries, publishedPaint, &source, adapter);
}

} // namespace Tina::UI
