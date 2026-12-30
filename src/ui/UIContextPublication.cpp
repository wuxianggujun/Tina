#include "detail/UIContextImpl.hpp"

namespace Tina::UI {

namespace {

[[nodiscard]] constexpr std::string_view resolvedLayoutDeltaOperation(
    Detail::ResolvedLayoutDeltaCategory category) noexcept
{
    switch (category)
    {
    case Detail::ResolvedLayoutDeltaCategory::ResponsiveStyle:
        return "ResponsiveStyle";
    case Detail::ResolvedLayoutDeltaCategory::Visibility:
        return "Visibility";
    case Detail::ResolvedLayoutDeltaCategory::FlexConstraint:
        return "FlexConstraint";
    case Detail::ResolvedLayoutDeltaCategory::TextMetrics:
        return "TextMetrics";
    case Detail::ResolvedLayoutDeltaCategory::Count:
        break;
    }
    return "ResolvedLayout";
}

[[nodiscard]] Core::Status resolvedLayoutConvergenceFailure(
    std::string_view message,
    const Detail::ResolvedLayoutDelta& delta)
{
    std::string diagnostic(message);
    for (usize categoryIndex = 0;
         categoryIndex < Detail::ResolvedLayoutDelta::CategoryCount;
         ++categoryIndex)
    {
        const auto category =
            static_cast<Detail::ResolvedLayoutDeltaCategory>(categoryIndex);
        const Detail::ResolvedLayoutDeltaSummary& summary =
            delta.summary(category);
        if (summary.count == 0)
        {
            continue;
        }
        diagnostic += " [";
        diagnostic += resolvedLayoutDeltaOperation(category);
        diagnostic += " count=";
        diagnostic += std::to_string(summary.count);
        diagnostic += ", firstNodeIndex=";
        diagnostic += std::to_string(summary.firstNodeIndex);
        diagnostic += "]";
    }
    Core::Error error{UIErrorCode::InvalidLayout, diagnostic};
    for (usize categoryIndex = 0;
         categoryIndex < Detail::ResolvedLayoutDelta::CategoryCount;
         ++categoryIndex)
    {
        const auto category =
            static_cast<Detail::ResolvedLayoutDeltaCategory>(categoryIndex);
        const Detail::ResolvedLayoutDeltaSummary& summary =
            delta.summary(category);
        if (summary.count == 0)
        {
            continue;
        }
        error.addContext(
            resolvedLayoutDeltaOperation(category),
            "count=" + std::to_string(summary.count) +
                ", firstNodeIndex=" +
                std::to_string(summary.firstNodeIndex));
    }
    return Core::failure(std::move(error));
}

} // namespace

[[nodiscard]] Core::Status UIContext::Impl::commitStructure()
{
    if (Core::Status ownerThread = ensureOwnerThread(); !ownerThread)
    {
        return ownerThread;
    }
    if (routeDispatchDepth != 0)
    {
        return fail(UIErrorCode::PointerRouteAlreadyInProgress,
                    "UI structure cannot be committed during pointer routing");
    }
    if (activeBuildTransactionCount != 0)
    {
        return fail(UIErrorCode::BuildTransactionInProgress,
                    "UI structure cannot be committed while a component build transaction is active");
    }
    drainDeferredRootDestroys();
    return publishStructureIfDirty();
}

[[nodiscard]] Core::Status UIContext::Impl::validateViewport(UILogicalSize viewportSize) const
{
    if (!isFiniteNonNegative(viewportSize.width) || !isFiniteNonNegative(viewportSize.height))
    {
        return fail(UIErrorCode::InvalidLayout, "UI layout viewport must be finite and non-negative");
    }
    return Core::success();
}

[[nodiscard]] Core::Status UIContext::Impl::validateSafeInsets(UILogicalSize viewportSize,
                                              UIEdgeSpacing safeInsets) const
{
    if (!isFiniteNonNegative(safeInsets.left) || !isFiniteNonNegative(safeInsets.top) ||
        !isFiniteNonNegative(safeInsets.right) || !isFiniteNonNegative(safeInsets.bottom))
    {
        return fail(UIErrorCode::InvalidLayout, "UI safe insets must be finite and non-negative");
    }
    if (safeInsets.left + safeInsets.right > viewportSize.width ||
        safeInsets.top + safeInsets.bottom > viewportSize.height)
    {
        return fail(UIErrorCode::InvalidLayout, "UI safe insets exceed the layout viewport");
    }
    return Core::success();
}

void UIContext::Impl::publishControlLayoutState(const std::pmr::vector<u32>& order) noexcept
{
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::ScrollView ||
            index >= scrollViewLayoutScratchByNodeIndex.size())
        {
            continue;
        }
        UIScrollBehaviorState* state = behaviorStateStorage.tryScrollState(index);
        if (state == nullptr)
        {
            continue;
        }
        const ScrollViewLayoutScratch& layout = scrollViewLayoutScratchByNodeIndex[index];
        state->requestedOffset = layout.metrics.offset;
        state->committedMetrics = layout.metrics;
        state->committedViewportRect = layout.viewportRect;
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::Popup || index >= popupStatesByNodeIndex.size() ||
            index >= popupLayoutScratchByNodeIndex.size())
        {
            continue;
        }
        popupStatesByNodeIndex[index].committedMetrics = popupLayoutScratchByNodeIndex[index].metrics;
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::Tooltip ||
            !tooltipStorage.containsTooltip(idForIndex(index)))
        {
            continue;
        }
        tooltipStorage.publishMetrics(index);
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::SplitView ||
            !splitViewStorage.containsSplitView(idForIndex(index)))
        {
            continue;
        }
        splitViewStorage.publishMetrics(index);
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::TabView ||
            !tabViewStorage.containsTabView(idForIndex(index)))
        {
            continue;
        }
        tabViewStorage.publishMetrics(index);
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr || record->kind != BuiltinElementKind::Menu ||
            !menuStorage.containsMenu(idForIndex(index)))
        {
            continue;
        }
        menuStorage.publishMetrics(index);
    }
    for (const u32 index : order)
    {
        const NodeRecord* record = recordByIndex(index);
        if (record == nullptr)
        {
            continue;
        }
        if (record->kind == BuiltinElementKind::ListView && index < listViewStatesByNodeIndex.size() &&
            index < listViewLayoutScratchByNodeIndex.size())
        {
            ListViewState& state = listViewStatesByNodeIndex[index];
            state.requestedScrollOffset = listViewLayoutScratchByNodeIndex[index].metrics.scrollOffset;
            state.committedMetrics = listViewLayoutScratchByNodeIndex[index].metrics;
            state.committedViewportRect = listViewLayoutScratchByNodeIndex[index].viewportRect;
        } else if (record->kind == BuiltinElementKind::ListViewItem && index < listViewItemStatesByNodeIndex.size())
        {
            ListViewItemState& item = listViewItemStatesByNodeIndex[index];
            item.committedKey = item.key;
            item.committedLogicalIndex = item.logicalIndex;
            item.committedBound = item.bound;
            item.committedEnabled = item.enabled;
        } else if (record->kind == BuiltinElementKind::VirtualGridView)
        {
            VirtualGridViewState* state =
                virtualGridViewStorage.tryView(idForIndex(index));
            VirtualGridViewLayoutScratch* layout =
                virtualGridViewStorage.tryLayoutScratch(idForIndex(index));
            if (state != nullptr && layout != nullptr)
            {
                state->requestedScrollOffset =
                    layout->metrics.scrollOffset;
                virtualGridViewStorage.publishMetrics(idForIndex(index));
                virtualGridViewStorage.publishItemBindings(
                    idForIndex(index));
            }
        } else if (record->kind == BuiltinElementKind::DataGrid)
        {
            const UINodeId dataGrid = idForIndex(index);
            DataGridState* state = dataGridStorage.tryGrid(dataGrid);
            DataGridLayoutScratch* layout =
                dataGridStorage.tryLayoutScratch(dataGrid);
            if (state != nullptr && layout != nullptr)
            {
                state->requestedScrollOffset = layout->metrics.scrollOffset;
                dataGridStorage.publishMetrics(dataGrid);
                dataGridStorage.publishBindings(dataGrid);
            }
        } else if (record->kind == BuiltinElementKind::TreeView && index < treeViewStatesByNodeIndex.size() &&
                   index < treeViewLayoutScratchByNodeIndex.size())
        {
            TreeViewState& state = treeViewStatesByNodeIndex[index];
            state.requestedScrollOffset = treeViewLayoutScratchByNodeIndex[index].metrics.scrollOffset;
            state.committedMetrics = treeViewLayoutScratchByNodeIndex[index].metrics;
            state.committedViewportRect = treeViewLayoutScratchByNodeIndex[index].viewportRect;
        } else if (record->kind == BuiltinElementKind::TreeViewItem && index < treeViewItemStatesByNodeIndex.size())
        {
            TreeViewItemState& item = treeViewItemStatesByNodeIndex[index];
            item.committedKey = item.key;
            item.committedLogicalIndex = item.logicalIndex;
            item.committedLevel = item.level;
            item.committedBound = item.bound;
            item.committedEnabled = item.enabled;
            item.committedExpandable = item.expandable;
            item.committedExpanded = item.expanded;
        }
    }
}

[[nodiscard]] Core::Status UIContext::Impl::commitLayout(UILogicalSize viewportSize, UIEdgeSpacing safeInsets)
{
    if (Core::Status ownerThread = ensureOwnerThread(); !ownerThread)
    {
        return ownerThread;
    }
    if (routeDispatchDepth != 0)
    {
        return fail(UIErrorCode::PointerRouteAlreadyInProgress,
                    "UI layout cannot be committed during pointer routing");
    }
    if (activeBuildTransactionCount != 0)
    {
        return fail(UIErrorCode::BuildTransactionInProgress,
                    "UI layout cannot be committed while a component build transaction is active");
    }
    drainDeferredRootDestroys();
    if (Core::Status viewportStatus = validateViewport(viewportSize); !viewportStatus)
    {
        return viewportStatus;
    }
    if (Core::Status insetStatus = validateSafeInsets(viewportSize, safeInsets); !insetStatus)
    {
        return insetStatus;
    }
    // Timeline layout tracks remain a candidate until every Layout/Hit/Paint
    // builder below succeeds. M==0 remains a pure no-op.
    const Core::MonotonicTimePoint frameNow = motionNow();
    if (Core::Status motionStatus = sampleMotion(frameNow); !motionStatus)
    {
        return motionStatus;
    }

    tooltipStorage.beginCommitTransaction();
    auto tooltipAdvanceRollback = Core::makeScopeExit([&]() noexcept {
        tooltipStorage.rollbackCommitTransaction();
    });
    advanceTooltips(frameNow);
    const bool hasTransactionalTimelineSample = timelineStorage.hasCandidateSample();
    const bool hasTransactionalDirectMotionSample = motionTrackStorage.hasCandidateSample();
    const bool hasLayoutTimelineCandidate = !timelineStorage.candidateLayoutNodes().empty();
    auto timelineSampleRollback = Core::makeScopeExit([&]() noexcept {
        if (!timelineStorage.hasCandidateSample() &&
            !motionTrackStorage.hasCandidateSample())
        {
            return;
        }
        motionTrackStorage.rollbackCandidateSample();
        timelineStorage.discardCandidateSample();
        if (hasLayoutTimelineCandidate)
        {
            ++layoutTimelineCommitFailureCount;
        }
    });
    viewportSize.width = normalizeFloat(viewportSize.width);
    viewportSize.height = normalizeFloat(viewportSize.height);
    safeInsets.left = normalizeFloat(safeInsets.left);
    safeInsets.top = normalizeFloat(safeInsets.top);
    safeInsets.right = normalizeFloat(safeInsets.right);
    safeInsets.bottom = normalizeFloat(safeInsets.bottom);
    const bool viewportChanged = !hasCommittedViewport || viewportSize != committedViewportSize;
    const bool insetsChanged = !hasCommittedViewport || safeInsets != committedSafeInsets_;
    const bool structureNeedsCommit = isPhaseDirty(PhaseStructure);
    const bool layoutNeedsCommit =
        structureNeedsCommit || isPhaseDirty(PhaseLayout) || viewportChanged || insetsChanged;
    const bool hitNeedsCommit = isPhaseDirty(PhaseHit) || layoutNeedsCommit || committedHitRevision == 0;
    bool paintNeedsCommit = isPhaseDirty(PhasePaint) || layoutNeedsCommit || committedPaintRevision == 0;
    bool semanticsNeedsCommit =
        isPhaseDirty(PhaseSemantics) || layoutNeedsCommit || committedSemanticsRevision == 0;
    // Wait for new geometry to publish before hit testing a scroll step.
    const auto textEditDragScroll = layoutNeedsCommit ? std::nullopt : findTextEditDragScroll(frameNow);

    if (!layoutNeedsCommit && !hitNeedsCommit && !paintNeedsCommit && !semanticsNeedsCommit && !textEditDragScroll)
    {
        lastLayoutPass = {};
        lastHitRebuildCount = 0;
        lastPaintCacheRebuildCount = 0;
        lastPaintSnapshotRebuildCount = 0;
        lastStyleInspectedNodeCount = 0;
        lastStyleResolvedNodeCount = 0;
        lastStyleCandidateRuleCount = 0;
        tooltipAdvanceRollback.release();
        return Core::success();
    }
    if (layoutNeedsCommit && nodes.activeCount() > capacityConfig.layoutSnapshotCapacity)
    {
        return fail(UIErrorCode::CapacityExceeded, "UI committed layout snapshot capacity has been exhausted");
    }
    if (layoutNeedsCommit && capacityConfig.layoutDebuggerSnapshotCapacity != 0 &&
        nodes.activeCount() > capacityConfig.layoutDebuggerSnapshotCapacity)
    {
        return fail(UIErrorCode::CapacityExceeded,
                    "UI layout debugger snapshot capacity has been exhausted");
    }

    const usize writeStructureBufferIndex = 1 - publishedBufferIndex;
    if (structureNeedsCommit)
    {
        buildCommittedStructure(committedBuffers[writeStructureBufferIndex]);
    }

    usize writeLayoutBufferIndex = publishedLayoutBufferIndex;
    usize writeLayoutDebugBufferIndex = publishedLayoutDebugBufferIndex;
    LayoutPassStatistics pass{};
    std::span<const UICommittedLayoutEntry> candidateLayoutEntries{};
    bool imageCandidateTransactionActive = false;
    auto imageCandidateRollback = Core::makeScopeExit([&]() noexcept {
        if (imageCandidateTransactionActive)
        {
            imageContentStorage.rollbackCandidateTransaction();
        }
    });
    if (layoutNeedsCommit)
    {
        imageContentStorage.beginCandidateTransaction();
        imageCandidateTransactionActive = true;
        const bool allowLayoutReuse =
            !structureNeedsCommit && !viewportChanged && !insetsChanged && layoutReuseCacheValid;
        layoutReuseCacheValid = false;
        layoutReuseInProgress = allowLayoutReuse;
        auto layoutReuseGuard = Core::makeScopeExit([this]() noexcept { layoutReuseInProgress = false; });
        writeLayoutBufferIndex = 1 - publishedLayoutBufferIndex;
        std::pmr::vector<UICommittedLayoutEntry>& writeLayout = committedLayoutBuffers[writeLayoutBufferIndex];
        writeLayout.clear();

        buildLayoutOrder(layoutOrderScratch);
        pass.passCount = 0U;
        layoutSafeInsets_ = safeInsets;
        prepareLayoutState(viewportSize, layoutOrderScratch, allowLayoutReuse);
        constexpr usize MaximumResolvedLayoutPasses = 8U;
        std::array<Detail::ResolvedLayoutStateFingerprint,
                   MaximumResolvedLayoutPasses + 1U>
            resolvedStateHistory{};
        usize resolvedStateHistoryCount = 1U;
        resolvedStateHistory[0] =
            resolvedLayoutStateFingerprint(layoutOrderScratch);
        Detail::ResolvedLayoutDelta lastResolvedDelta{};
        bool layoutStabilized = layoutOrderScratch.empty();
        for (usize resolvedPass = 0U;
             resolvedPass < MaximumResolvedLayoutPasses && !layoutStabilized;
             ++resolvedPass)
        {
            if (resolvedPass != 0U)
            {
                for (const u32 index : layoutOrderScratch)
                {
                    layoutWorkByIndex[index] =
                        LayoutWorkMeasure | LayoutWorkArrange;
                }
            }
            ++pass.passCount;
            measureLayout(layoutOrderScratch, pass);
            if (Core::Status arranged =
                    arrangeLayout(viewportSize, layoutOrderScratch, pass);
                !arranged)
            {
                return arranged;
            }
            auto delta = refreshResolvedLayoutAfterArrange(layoutOrderScratch);
            if (!delta)
            {
                return Core::failure(delta.error());
            }
            lastResolvedDelta = *delta;
            if (!delta->changed())
            {
                layoutStabilized = true;
                continue;
            }

            const Detail::ResolvedLayoutStateFingerprint fingerprint =
                resolvedLayoutStateFingerprint(layoutOrderScratch);
            usize repeatedStateIndex = resolvedStateHistoryCount;
            for (usize historyIndex = 0;
                 historyIndex < resolvedStateHistoryCount;
                 ++historyIndex)
            {
                if (resolvedStateHistory[historyIndex] == fingerprint)
                {
                    repeatedStateIndex = historyIndex;
                    break;
                }
            }
            if (repeatedStateIndex != resolvedStateHistoryCount)
            {
                const bool noProgress =
                    repeatedStateIndex + 1U == resolvedStateHistoryCount;
                return resolvedLayoutConvergenceFailure(
                    noProgress
                        ? "UI resolved layout convergence made no progress"
                        : "UI resolved layout convergence cycle detected",
                    *delta);
            }
            resolvedStateHistory[resolvedStateHistoryCount++] = fingerprint;
        }
        if (!layoutStabilized)
        {
            return resolvedLayoutConvergenceFailure(
                "UI resolved layout convergence pass budget exhausted",
                lastResolvedDelta);
        }
        if (Core::Status candidateStatus = validateLayoutCandidate(layoutOrderScratch); !candidateStatus)
        {
            return candidateStatus;
        }
        buildCommittedLayout(writeLayout, layoutOrderScratch);
        candidateLayoutEntries = std::span<const UICommittedLayoutEntry>(writeLayout.data(), writeLayout.size());
        // Text, font metrics and content geometry all invalidate layout. A
        // paint-only commit can read the published rows without reshaping.
        if (Core::Status textVisualStatus = buildTextEditVisualState(candidateLayoutEntries); !textVisualStatus)
        {
            return textVisualStatus;
        }
        if (capacityConfig.layoutDebuggerSnapshotCapacity != 0)
        {
            writeLayoutDebugBufferIndex = 1 - publishedLayoutDebugBufferIndex;
            buildCommittedLayoutDebug(committedLayoutDebugBuffers[writeLayoutDebugBufferIndex],
                                      candidateLayoutEntries);
        }
    } else
    {
        const std::pmr::vector<UICommittedLayoutEntry>& currentLayout =
            committedLayoutBuffers[publishedLayoutBufferIndex];
        candidateLayoutEntries =
            std::span<const UICommittedLayoutEntry>(currentLayout.data(), currentLayout.size());
    }

    const u64 candidateStructureRevision = committedRevision + (structureNeedsCommit ? 1u : 0u);
    const u64 candidateLayoutRevision = committedLayoutRevision + (layoutNeedsCommit ? 1u : 0u);
    // C1c-a derives paint order solely from committed tree preorder. A
    // future independent Order mutation must advance this stamp without
    // conflating it with hit-only policy changes.
    const u64 candidatePaintOrderRevision = candidateStructureRevision;
    usize writeHitBufferIndex = publishedHitBufferIndex;
    usize candidateHitTargetCount = committedHitTargetCount;
    u32 candidateActiveModalEntryIndex = committedActiveModalEntryIndex;
    if (hitNeedsCommit)
    {
        writeHitBufferIndex = 1 - publishedHitBufferIndex;
        auto hitResult = buildCommittedHit(committedHitBuffers[writeHitBufferIndex], candidateLayoutEntries);
        if (!hitResult)
        {
            return Core::failure(hitResult.error());
        }
        candidateHitTargetCount = hitResult->targetCount;
        candidateActiveModalEntryIndex = hitResult->activeModalEntryIndex;
    }
    const std::pmr::vector<UICommittedHitEntry>& candidateHitBuffer = committedHitBuffers[writeHitBufferIndex];
    const std::span<const UICommittedHitEntry> candidateHitEntries(candidateHitBuffer.data(),
                                                                   candidateHitBuffer.size());
    const UINodeId candidateActiveModalNode = candidateActiveModalEntryIndex < candidateHitEntries.size()
                                                  ? candidateHitEntries[candidateActiveModalEntryIndex].node
                                                  : UINodeId{};

    const UINodeId previousDefaultActionFocus = defaultActionFocusButton;
    const UINodeId previousTextInputFocus = textInputFocus;
    const UINodeId previousArmedPrimaryButton = armedPrimaryButton;
    const bool previousArmedPrimaryButtonPressed = armedPrimaryButtonPressed;
    const UINodeId previousHoveredPrimaryControl = hoveredPrimaryControl;
    const Detail::UIDefaultActionPressState previousDefaultActionPressState =
        defaultActionPressState;
    const UINodeId previousArmedSlider = armedSlider;
    const UINodeId previousArmedScrollView = armedScrollView;
    const UIScrollAxes previousArmedScrollAxis = armedScrollAxis;
    const float previousScrollDragGrabOffset = scrollDragGrabOffset;
    const bool previousScrollThumbDragActive = scrollThumbDragActive;
    const UINodeId previousArmedTextEdit = armedTextEdit;
    const UINodeId previousCapturedPointer = capturedPointerNode;
    const auto previousPointerInteractionStates = pointerInteractionStates;
    const Platform::PointerId previousActivePointerState = activePointerState;
    const usize previousPublishedHitBufferIndex = publishedHitBufferIndex;
    const Detail::UIImeCompositionState previousImeComposition = imeComposition;
    StyleInteractionNodeSet styleInteractionCandidates{};
    bool styleInteractionCachesMayNeedRollback = false;
    struct FocusRestoreRollbackEntry final {
        u32 index = InvalidNodeIndex;
        UINodeId value{};
    };
    std::array<FocusRestoreRollbackEntry, 2> focusRestoreRollbackEntries{};
    usize focusRestoreRollbackCount = 0;
    const auto setFocusRestore = [&](u32 index, UINodeId value) noexcept {
        if (index >= focusRestoreByNodeIndex.size())
        {
            return;
        }
        bool alreadySaved = false;
        for (usize saved = 0; saved < focusRestoreRollbackCount; ++saved)
        {
            alreadySaved = alreadySaved || focusRestoreRollbackEntries[saved].index == index;
        }
        if (!alreadySaved && focusRestoreRollbackCount < focusRestoreRollbackEntries.size())
        {
            focusRestoreRollbackEntries[focusRestoreRollbackCount++] = {
                .index = index,
                .value = focusRestoreByNodeIndex[index],
            };
        }
        focusRestoreByNodeIndex[index] = value;
    };
    auto focusRollback = Core::makeScopeExit([&]() noexcept {
        defaultActionFocusButton = previousDefaultActionFocus;
        textInputFocus = previousTextInputFocus;
        armedPrimaryButton = previousArmedPrimaryButton;
        armedPrimaryButtonPressed = previousArmedPrimaryButtonPressed;
        hoveredPrimaryControl = previousHoveredPrimaryControl;
        defaultActionPressState = previousDefaultActionPressState;
        armedSlider = previousArmedSlider;
        armedScrollView = previousArmedScrollView;
        armedScrollAxis = previousArmedScrollAxis;
        scrollDragGrabOffset = previousScrollDragGrabOffset;
        scrollThumbDragActive = previousScrollThumbDragActive;
        armedTextEdit = previousArmedTextEdit;
        capturedPointerNode = previousCapturedPointer;
        pointerInteractionStates = previousPointerInteractionStates;
        activePointerState = previousActivePointerState;
        imeComposition = previousImeComposition;
        for (usize saved = 0; saved < focusRestoreRollbackCount; ++saved)
        {
            const FocusRestoreRollbackEntry& entry = focusRestoreRollbackEntries[saved];
            if (entry.index < focusRestoreByNodeIndex.size())
            {
                focusRestoreByNodeIndex[entry.index] = entry.value;
            }
        }
        if (styleInteractionCachesMayNeedRollback)
        {
            for (usize index = 0; index < styleInteractionCandidates.count; ++index)
            {
                const UINodeId node = styleInteractionCandidates.nodes[index];
                if (contains(node))
                {
                    static_cast<void>(refreshResolvedStyleCache(node.index()));
                }
            }
        }
    });

    const auto firstFocusCandidateWithin = [&](u32 scopeEntryIndex) noexcept {
        for (u32 entryIndex = 0; entryIndex < candidateHitEntries.size(); ++entryIndex)
        {
            const UICommittedHitEntry& entry = candidateHitEntries[entryIndex];
            if (entry.policy == UIPointerHitPolicy::Targetable && contains(entry.node) &&
                isNodeEnabled(entry.node) && hasBehavior(entry.behaviors, UIElementBehavior::Focusable) &&
                hitEntryAllowedByModal(entry, candidateActiveModalEntryIndex) &&
                hitEntryIsWithinScope(entryIndex, scopeEntryIndex, candidateHitEntries))
            {
                return entry.node;
            }
        }
        return UINodeId{};
    };

    UINodeId desiredFocus = defaultActionFocusButton;
    const bool modalChanged = candidateActiveModalNode != activeModalNode;
    if (modalChanged)
    {
        UINodeId restoreFocus = defaultActionFocusButton;
        if (activeModalNode.hasValue())
        {
            if (contains(activeModalNode) && activeModalNode.index() < focusRestoreByNodeIndex.size())
            {
                restoreFocus = focusRestoreByNodeIndex[activeModalNode.index()];
            } else if (hasPendingDestroyedModalRestoreFocus)
            {
                restoreFocus = pendingDestroyedModalRestoreFocus;
            }
        }

        const u32 previousModalCandidateEntry = findHitEntryIndex(activeModalNode, candidateHitEntries);
        const bool openingNestedModal =
            candidateActiveModalEntryIndex < candidateHitEntries.size() &&
            previousModalCandidateEntry < candidateHitEntries.size() &&
            hitEntryIsWithinScope(candidateActiveModalEntryIndex, previousModalCandidateEntry, candidateHitEntries);
        if (openingNestedModal)
        {
            restoreFocus = defaultActionFocusButton;
        }

        if (activeModalNode.hasValue() && contains(activeModalNode) && !openingNestedModal)
        {
            setFocusRestore(activeModalNode.index(), {});
        }

        if (candidateActiveModalNode.hasValue())
        {
            const bool returningToExistingModal =
                candidateActiveModalNode.index() < focusRestoreByNodeIndex.size() &&
                focusRestoreByNodeIndex[candidateActiveModalNode.index()].hasValue() && !openingNestedModal;
            if (!returningToExistingModal)
            {
                setFocusRestore(candidateActiveModalNode.index(), restoreFocus);
            }
            desiredFocus = returningToExistingModal ? restoreFocus : defaultActionFocusButton;
        } else
        {
            desiredFocus = restoreFocus;
        }
    }

    if (!isKeyboardFocusCandidate(desiredFocus, candidateHitEntries, candidateActiveModalEntryIndex))
    {
        desiredFocus = candidateActiveModalNode.hasValue()
                           ? firstFocusCandidateWithin(candidateActiveModalEntryIndex)
                           : UINodeId{};
    }

    const u32 desiredFocusEntryIndex = findHitEntryIndex(desiredFocus, candidateHitEntries);
    const bool desiredFocusIsTextEdit = desiredFocusEntryIndex < candidateHitEntries.size() &&
                                        hasBehavior(candidateHitEntries[desiredFocusEntryIndex].behaviors,
                                                    UIElementBehavior::TextInput);
    const UINodeId desiredTextFocus = desiredFocusIsTextEdit ? desiredFocus : UINodeId{};
    const bool focusChanged = desiredFocus != defaultActionFocusButton || desiredTextFocus != textInputFocus;
    if (focusChanged)
    {
        defaultActionFocusButton = desiredFocus;
        textInputFocus = desiredTextFocus;
        defaultActionPressState.clearAll();
        if (desiredTextFocus != previousTextInputFocus)
        {
            resetImeCompositionState();
        }
        paintNeedsCommit = true;
        semanticsNeedsCommit = true;
    }

    savePointerInteractionState(activePointerState);
    std::array<bool, Platform::PointerCapacity> clearPointerCaptureByPointer{};
    bool anyPointerInteractionCleared = false;
    for (usize pointerIndex = 0; pointerIndex < Platform::PointerCapacity; ++pointerIndex)
    {
        PointerInteractionState& pointerState = pointerInteractionStates[pointerIndex];
        const bool clearTextEdit =
            pointerState.armedTextEdit.hasValue() &&
            (!isLiveTextEdit(pointerState.armedTextEdit) ||
             !isKeyboardFocusCandidate(pointerState.armedTextEdit, candidateHitEntries,
                                       candidateActiveModalEntryIndex) ||
             pointerState.armedTextEdit != desiredFocus);
        const bool clearButton =
            pointerState.armedPrimaryButton.hasValue() &&
            !isPointerInteractionCandidate(pointerState.armedPrimaryButton, candidateHitEntries,
                                            candidateActiveModalEntryIndex);
        const bool clearSlider =
            pointerState.armedSlider.hasValue() &&
            !isPointerInteractionCandidate(pointerState.armedSlider, candidateHitEntries,
                                            candidateActiveModalEntryIndex);
        const bool clearScroll =
            pointerState.armedScrollView.hasValue() &&
            !isPointerInteractionCandidate(pointerState.armedScrollView, candidateHitEntries,
                                            candidateActiveModalEntryIndex);
        const bool clearHover =
            pointerState.hoveredPrimaryControl.hasValue() &&
            !isPointerInteractionCandidate(pointerState.hoveredPrimaryControl, candidateHitEntries,
                                            candidateActiveModalEntryIndex);
        const bool clearCapture =
            pointerState.capturedPointerNode.hasValue() &&
            !isPointerCaptureCandidate(pointerState.capturedPointerNode, candidateHitEntries,
                                        candidateActiveModalEntryIndex);
        if (clearTextEdit)
        {
            pointerState.armedTextEdit = {};
        }
        if (clearButton)
        {
            pointerState.armedPrimaryButton = {};
            pointerState.armedPrimaryButtonPressed = false;
            pointerState.armedTreeDisclosure = false;
        }
        if (clearSlider)
        {
            pointerState.armedSlider = {};
            pointerState.splitterDragGrabOffset = 0.0F;
        }
        if (clearScroll)
        {
            pointerState.armedScrollView = {};
            pointerState.armedScrollAxis = UIScrollAxes::None;
            pointerState.scrollDragGrabOffset = 0.0F;
            pointerState.scrollThumbDragActive = false;
        }
        if (clearHover)
        {
            pointerState.hoveredPrimaryControl = {};
        }
        if (clearCapture)
        {
            clearPointerCaptureByPointer[pointerIndex] = true;
        }
        anyPointerInteractionCleared = anyPointerInteractionCleared || clearTextEdit || clearButton ||
                                       clearSlider || clearScroll || clearHover;
    }
    restorePointerInteractionState(pointerInteractionStates[activePointerState]);

    const bool clearTextEditArm =
        armedTextEdit.hasValue() &&
        (!isLiveTextEdit(armedTextEdit) ||
         !isKeyboardFocusCandidate(armedTextEdit, candidateHitEntries, candidateActiveModalEntryIndex) ||
         armedTextEdit != desiredFocus);
    const bool clearPrimaryButtonArm =
        armedPrimaryButton.hasValue() &&
        !isPointerInteractionCandidate(armedPrimaryButton, candidateHitEntries, candidateActiveModalEntryIndex);
    const bool clearSliderArm =
        armedSlider.hasValue() &&
        !isPointerInteractionCandidate(armedSlider, candidateHitEntries, candidateActiveModalEntryIndex);
    const bool clearScrollViewArm =
        armedScrollView.hasValue() &&
        !isPointerInteractionCandidate(armedScrollView, candidateHitEntries, candidateActiveModalEntryIndex);
    const bool clearControlHover =
        hoveredPrimaryControl.hasValue() &&
        !isPointerInteractionCandidate(hoveredPrimaryControl, candidateHitEntries, candidateActiveModalEntryIndex);
    const bool clearPointerCapture =
        capturedPointerNode.hasValue() &&
        !isPointerCaptureCandidate(capturedPointerNode, candidateHitEntries, candidateActiveModalEntryIndex);
    if (anyPointerInteractionCleared)
    {
        paintNeedsCommit = true;
    }
    if (clearTextEditArm)
    {
        armedTextEdit = {};
        paintNeedsCommit = true;
    }
    if (clearPrimaryButtonArm || clearSliderArm || clearScrollViewArm || clearControlHover)
    {
        if (clearPrimaryButtonArm)
        {
            clearArmedPrimaryButton();
        }
        if (clearSliderArm)
        {
            clearArmedSlider();
        }
        if (clearScrollViewArm)
        {
            clearArmedScrollView();
        }
        if (clearControlHover)
        {
            clearHoveredPrimaryControl();
        }
        paintNeedsCommit = true;
    }

    struct TextEditDragRollback final {
        UINodeId node;
        Detail::UITextInputState* state;
        UITextSelection selection;
        Detail::UITextEditCaretAffinity affinity;
        std::optional<float> preferredX;
        float scrollY;
        UINodeId manuallyScrolledNode;
    };
    std::optional<TextEditDragRollback> previousDragState;
    auto dragRollback = Core::makeScopeExit([&]() noexcept {
        if (previousDragState)
        {
            const auto& previous = *previousDragState;
            const u32 index = previous.node.index();
            previous.state->selection = previous.selection;
            textEditCaretAffinityByNodeIndex[index] = previous.affinity;
            textEditPreferredXByNodeIndex[index] = previous.preferredX;
            textEditScrollYByNodeIndex[index] = previous.scrollY;
            manuallyScrolledTextEdit = previous.manuallyScrolledNode;
        }
    });
    if (textEditDragScroll && textInputFocus == previousTextInputFocus &&
        !clearPointerCaptureByPointer[textEditDragScroll->pointer])
    {
        const auto& step = *textEditDragScroll;
        const auto& pointer = pointerInteractionStates[step.pointer];
        const UINodeId node = pointer.armedTextEdit;
        if (node.hasValue() && node == textInputFocus && node == pointer.capturedPointerNode)
        {
            const u32 index = node.index();
            if (auto* state = behaviorStateStorage.tryTextInputState(index))
            {
                const auto hit = textEditHitFromPointer(node, step.position, step.offset);
                previousDragState = TextEditDragRollback{
                    node, state, state->selection, textEditCaretAffinityByNodeIndex[index],
                    textEditPreferredXByNodeIndex[index], textEditScrollYByNodeIndex[index],
                    manuallyScrolledTextEdit,
                };
                UITextSelection selection = state->selection;
                selection.caretCodepoint = hit.codepoint;
                applyTextEditPointerSelection(node, *state, selection, hit.affinity);
                resetImeCompositionState();
                textEditScrollYByNodeIndex[index] = step.offset;
                manuallyScrolledTextEdit = node;
                paintNeedsCommit = true;
            }
        }
    }

    usize writePaintBufferIndex = publishedPaintBufferIndex;
    PaintCacheRebuildStatistics candidatePaintCacheStatistics{};
    if (paintNeedsCommit)
    {
        styleInteractionCachesMayNeedRollback = true;
        candidatePaintCacheStatistics =
            rebuildDirtyPaintCaches(candidateLayoutEntries, styleInteractionCandidates);
        auto paintCapacity = validatePaintCandidateCapacity(candidateLayoutEntries, layoutNeedsCommit);
        if (!paintCapacity)
        {
            return Core::failure(paintCapacity.error());
        }
        writePaintBufferIndex = 1 - publishedPaintBufferIndex;
        if (Core::Status status =
                buildCommittedPaint(
                    committedPaintBuffers[writePaintBufferIndex], candidateLayoutEntries, layoutNeedsCommit);
            !status)
        {
            return status;
        }
    }

    usize writeSemanticsBufferIndex = publishedSemanticsBufferIndex;
    if (semanticsNeedsCommit)
    {
        writeSemanticsBufferIndex = 1 - publishedSemanticsBufferIndex;
        if (Core::Status status = buildCommittedSemantics(committedSemanticsBuffers[writeSemanticsBufferIndex],
                                                          committedSemanticsTextBuffers[writeSemanticsBufferIndex],
                                                          candidateLayoutEntries,
                                                          layoutNeedsCommit);
            !status)
        {
            return status;
        }
    }

    // Every fallible candidate builder has succeeded. Commit the sampled
    // presentation and any completed final targets immediately before the
    // corresponding Layout/Hit/Paint/Semantics snapshots are published.
    if (previousDragState)
    {
        const auto pointer = textEditDragScroll->pointer;
        pointerInteractionStates[pointer].textEditDrag.lastScroll = frameNow;
        if (pointer == activePointerState)
        {
            textEditDrag.lastScroll = frameNow;
        }
    }
    dragRollback.release();
    if (hasTransactionalDirectMotionSample)
    {
        motionTrackStorage.commitCandidateSample();
        for (const Detail::UIMotionTrackStorage::Completed& completed :
             motionTrackStorage.lastCompleted())
        {
            applyCompletedMotion(completed);
        }
    }
    if (hasTransactionalTimelineSample)
    {
        timelineStorage.commitCandidateSample();
        const auto timelineTargets = timelineStorage.lastTargets();
        for (const Detail::UIKeyframeTimelineStorage::Target& target : timelineTargets)
        {
            applyTimelineTarget(target);
        }
    }
    timelineSampleRollback.release();

    if (imageCandidateTransactionActive)
    {
        imageContentStorage.commitCandidateTransaction();
        imageCandidateTransactionActive = false;
    }

    if (previousTextInputFocus != textInputFocus)
    {
        resetTextEditPreferredX(previousTextInputFocus);
        resetTextEditPreferredX(textInputFocus);
    }

    if (structureNeedsCommit)
    {
        publishedBufferIndex = writeStructureBufferIndex;
        ++committedRevision;
    }
    if (layoutNeedsCommit)
    {
        textEditVisualLinesByNodeIndex.swap(candidateTextEditVisualLinesByNodeIndex);
        textEditVisualLayoutsByNodeIndex.swap(candidateTextEditVisualLayoutsByNodeIndex);
        textEditScrollYByNodeIndex.swap(candidateTextEditScrollYByNodeIndex);

        // Unused slots can retain old offsets because lookup verifies the full
        // node ID against the entry in the newly published buffer.
        for (u32 index = 0; index < candidateLayoutEntries.size(); ++index)
        {
            committedLayoutEntryIndexByNodeIndex[candidateLayoutEntries[index].node.index()] = index;
        }
        publishedLayoutBufferIndex = writeLayoutBufferIndex;
        ++committedLayoutRevision;
        committedLayoutStructureRevision = candidateStructureRevision;
        committedViewportSize = viewportSize;
        committedSafeInsets_ = safeInsets;
        hasCommittedViewport = true;
        if (capacityConfig.layoutDebuggerSnapshotCapacity != 0)
        {
            publishedLayoutDebugBufferIndex = writeLayoutDebugBufferIndex;
            committedLayoutDebugStructureRevision = candidateStructureRevision;
            committedLayoutDebugLayoutRevision = candidateLayoutRevision;
        }
    }
    if (hitNeedsCommit)
    {
        publishedHitBufferIndex = writeHitBufferIndex;
        ++committedHitRevision;
        committedHitStructureRevision = candidateStructureRevision;
        committedHitLayoutRevision = candidateLayoutRevision;
        committedHitPaintOrderRevision = candidatePaintOrderRevision;
        committedHitTargetCount = candidateHitTargetCount;
        committedActiveModalEntryIndex = candidateActiveModalEntryIndex;
        activeModalNode = candidateActiveModalNode;
    }
    if (paintNeedsCommit)
    {
        publishedPaintBufferIndex = writePaintBufferIndex;
        ++committedPaintRevision;
        committedPaintStructureRevision = candidateStructureRevision;
        committedPaintLayoutRevision = candidateLayoutRevision;
        committedPaintOrderRevision = candidatePaintOrderRevision;
        committedPaintViewportSize = viewportSize;
        committedTextInputCaretRect = candidateTextInputCaretRect;
        committedTextInputScrollX = candidateTextInputScrollX;
        if (candidateTextInputScrollY.node.hasValue())
        {
            textEditScrollYByNodeIndex[candidateTextInputScrollY.node.index()] = candidateTextInputScrollY.offset;
        }
        if (manuallyScrolledTextEdit != textInputFocus)
        {
            manuallyScrolledTextEdit = {};
        }
        committedStyleInteractionNodes = currentStyleInteractionNodes();
    }
    if (semanticsNeedsCommit)
    {
        publishedSemanticsBufferIndex = writeSemanticsBufferIndex;
        ++committedSemanticsRevision;
        committedSemanticsStructureRevision = candidateStructureRevision;
        committedSemanticsLayoutRevision = candidateLayoutRevision;
        committedSemanticsViewportSize = viewportSize;
    }
    lastLayoutPass = layoutNeedsCommit ? pass : LayoutPassStatistics{};
    lastHitRebuildCount = hitNeedsCommit ? 1 : 0;
    lastPaintCacheRebuildCount = candidatePaintCacheStatistics.paintCacheRebuildCount;
    lastPaintSnapshotRebuildCount = paintNeedsCommit ? 1 : 0;
    lastStyleInspectedNodeCount = candidatePaintCacheStatistics.styleInspectedNodeCount;
    lastStyleResolvedNodeCount = candidatePaintCacheStatistics.styleResolvedNodeCount;
    lastStyleCandidateRuleCount = candidatePaintCacheStatistics.styleCandidateRuleCount;
    if (layoutNeedsCommit)
    {
        publishControlLayoutState(layoutOrderScratch);
        layoutReuseCacheValid = true;
    }
    clearDirtyState();
    tooltipAdvanceRollback.release();
    reconcileTooltipAfterPublication(frameNow);
    reconcileMenuAfterPublication();
    pendingDestroyedModalRestoreFocus = {};
    hasPendingDestroyedModalRestoreFocus = false;
    focusRollback.release();
    if (clearPointerCapture)
    {
        const auto& previousHitEntries = committedHitBuffers[previousPublishedHitBufferIndex];
        dispatchPointerCancelToCapture(previousHitEntries);
    }
    const Platform::PointerId restorePointer = activePointerState;
    for (Platform::PointerId pointer = 0; pointer < Platform::PointerCapacity; ++pointer)
    {
        if (!clearPointerCaptureByPointer[pointer] || pointer == Platform::PrimaryPointerId)
        {
            continue;
        }
        loadPointerInteractionState(pointer);
        const auto& previousHitEntries = committedHitBuffers[previousPublishedHitBufferIndex];
        dispatchPointerCancelToCapture(previousHitEntries);
        savePointerInteractionState(pointer);
    }
    restorePointerInteractionState(pointerInteractionStates[restorePointer]);
    activePointerState = restorePointer;
    return Core::success();
}

[[nodiscard]] UICommittedStructureView UIContext::Impl::committedStructure() const noexcept
{
    const std::pmr::vector<UICommittedNodeEntry>& entries = committedBuffers[publishedBufferIndex];
    return UICommittedStructureView{
        std::span<const UICommittedNodeEntry>(entries.data(), entries.size()),
        committedRevision,
    };
}

[[nodiscard]] UICommittedLayoutView UIContext::Impl::committedLayout() const noexcept
{
    const std::pmr::vector<UICommittedLayoutEntry>& entries = committedLayoutBuffers[publishedLayoutBufferIndex];
    return UICommittedLayoutView{
        std::span<const UICommittedLayoutEntry>(entries.data(), entries.size()),
        committedLayoutStructureRevision,
        committedLayoutRevision,
    };
}

[[nodiscard]] UILayoutDebugSnapshotView
UIContext::Impl::committedLayoutDebugSnapshot() const noexcept
{
    const std::pmr::vector<UILayoutDebugEntry>& entries =
        committedLayoutDebugBuffers[publishedLayoutDebugBufferIndex];
    return UILayoutDebugSnapshotView{
        std::span<const UILayoutDebugEntry>(entries.data(), entries.size()),
        committedLayoutDebugStructureRevision,
        committedLayoutDebugLayoutRevision,
        committedViewportSize,
    };
}

[[nodiscard]] UICommittedHitView UIContext::Impl::committedHit() const noexcept
{
    const std::pmr::vector<UICommittedHitEntry>& entries = committedHitBuffers[publishedHitBufferIndex];
    return UICommittedHitView{
        std::span<const UICommittedHitEntry>(entries.data(), entries.size()),
        committedHitStructureRevision,
        committedHitLayoutRevision,
        committedHitPaintOrderRevision,
        committedHitRevision,
        committedActiveModalEntryIndex,
    };
}

[[nodiscard]] UICommittedPaintView UIContext::Impl::committedPaint() const noexcept
{
    const std::pmr::vector<UICommittedPaintEntry>& entries = committedPaintBuffers[publishedPaintBufferIndex];
    return UICommittedPaintView{
        std::span<const UICommittedPaintEntry>(entries.data(), entries.size()),
        committedPaintViewportSize,
        committedPaintStructureRevision,
        committedPaintLayoutRevision,
        committedPaintOrderRevision,
        committedPaintRevision,
    };
}

[[nodiscard]] std::optional<UILogicalRect> UIContext::Impl::committedTextInputCaretRectValue() const noexcept
{
    return committedTextInputCaretRect;
}

[[nodiscard]] UICommittedSemanticsView UIContext::Impl::committedSemantics() const noexcept
{
    const std::pmr::vector<UISemanticsEntry>& entries = committedSemanticsBuffers[publishedSemanticsBufferIndex];
    return UICommittedSemanticsView{
        std::span<const UISemanticsEntry>(entries.data(), entries.size()),
        committedSemanticsViewportSize,
        committedSemanticsStructureRevision,
        committedSemanticsLayoutRevision,
        committedSemanticsRevision,
    };
}

[[nodiscard]] std::span<const u8> UIContext::Impl::glyphAtlasPixels() const noexcept
{
    if (!glyphAtlas)
    {
        return {};
    }
    return glyphAtlas->pagePixels();
}

[[nodiscard]] u32 UIContext::Impl::glyphAtlasWidth() const noexcept
{
    return glyphAtlas ? glyphAtlas->capacity().width : 0U;
}

[[nodiscard]] u32 UIContext::Impl::glyphAtlasHeight() const noexcept
{
    return glyphAtlas ? glyphAtlas->capacity().height : 0U;
}

[[nodiscard]] u64 UIContext::Impl::glyphAtlasPageRevision() const noexcept
{
    return glyphAtlas ? glyphAtlas->pageRevision() : 0U;
}

} // namespace Tina::UI
