#include "UILayoutTestSupport.hpp"

#include "detail/UILayoutOrderScratch.hpp"
#include "detail/UILayoutPrimitives.hpp"

#include <array>
#include <vector>

namespace Tina::Tests {
namespace {

using namespace UILayoutTestSupport;

TEST_F(UILayoutTest, SettingTheSameNormalizedStyleIsANoOp)
{
    auto context = makeContext({.nodeCapacity = 3, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId panel = createPanel(*context, root.rootNodeId());

    auto updater = createUpdater(*context, root);
    const UI::UILayoutStyle style = fixedSize(40.0F, 20.0F);
    assertOk(updater.setLayoutStyle(panel, style));
    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const UI::UIContextStatistics before = context->statistics();

    assertOk(updater.setLayoutStyle(panel, style));
    const UI::UIContextStatistics afterSet = context->statistics();
    EXPECT_EQ(afterSet.dirtyQueuePendingCount, before.dirtyQueuePendingCount);
    EXPECT_FALSE(afterSet.layoutDirty);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_EQ(context->statistics().lastLayoutPassCount, 0U);
}

TEST_F(UILayoutTest, MultipleMutationsAreCommittedByASingleLayoutPass)
{
    auto context = makeContext({.nodeCapacity = 5, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId first = createPanel(*context, root.rootNodeId());
    const UI::UINodeId second = createPanel(*context, root.rootNodeId());
    const UI::UINodeId third = createPanel(*context, root.rootNodeId());

    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(first, fixedSize(10.0F, 10.0F)));
    assertOk(updater.setLayoutStyle(second, fixedSize(20.0F, 20.0F)));
    assertOk(updater.setLayoutStyle(third, fixedSize(30.0F, 30.0F)));
    const UI::UIContextStatistics beforeLayout = context->statistics();
    EXPECT_TRUE(beforeLayout.layoutDirty);
    EXPECT_EQ(beforeLayout.dirtyQueuePendingCount, 4U);

    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const UI::UIContextStatistics afterLayout = context->statistics();
    EXPECT_FALSE(afterLayout.layoutDirty);
    EXPECT_EQ(afterLayout.dirtyQueuePendingCount, 0U);
    EXPECT_EQ(afterLayout.lastLayoutPassCount, 1U);
    EXPECT_EQ(afterLayout.lastLayoutMeasuredNodeCount, 4U);
    EXPECT_EQ(afterLayout.lastLayoutArrangedNodeCount, 4U);
}

TEST_F(UILayoutTest, SparseChildBeforeParentUpdatesKeepInheritedTextAndInvalidateDirectEdits)
{
    constexpr usize NodeCount = 64;
    constexpr UI::UILogicalSize viewport{200.0F, 160.0F};
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = NodeCount, .rootCapacity = 1}, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(200.0F, 160.0F)));
    auto groupStyle = fixedSize(100.0F, 80.0F);
    auto group = updater.createElement(root.rootNodeId(), UI::makePanelElement(groupStyle));
    ASSERT_TRUE(group);
    auto child = updater.createElement(*group, UI::makePanelElement(fixedSize(10.0F, 8.0F)));
    auto label = updater.createElement(*group, UI::makeLabelElement("AA AA AA", fixedSize(50.0F, 40.0F)));
    ASSERT_TRUE(child);
    ASSERT_TRUE(label);
    UI::UINodeId last{};
    for (usize i = 4; i < NodeCount; ++i)
    {
        auto panel = updater.createElement(root.rootNodeId(), UI::makePanelElement(fixedSize(1.0F, 1.0F)));
        ASSERT_TRUE(panel);
        last = *panel;
    }
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const usize allocations = resource.allocationCount();

    // The child queues its ancestors before the group becomes a direct edit.
    // The label moves but keeps its width, so its cached metrics stay valid.
    assertOk(updater.setLayoutStyle(*child, fixedSize(14.0F, 12.0F)));
    groupStyle.padding.top = 4.0F;
    assertOk(updater.setLayoutStyle(*group, groupStyle));
    UI::UIBoxPaint paint;
    paint.solidFill = UI::UISolidFill{.color = {20, 40, 60, 255}};
    assertOk(updater.setBoxPaint(last, paint));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 4U);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto stats = context->statistics();
    EXPECT_EQ(stats.lastLayoutPassCount, 1U);
    EXPECT_EQ(stats.lastLayoutMeasuredNodeCount, 4U);
    EXPECT_EQ(stats.lastLayoutArrangedNodeCount, 4U);
    const auto incremental = context->publication().committedLayout();
    const auto& moved = requireLayoutEntry(incremental, *label);
    EXPECT_FLOAT_EQ(moved.worldRect.y, 16.0F);
    EXPECT_FLOAT_EQ(moved.contentPlacement.intrinsicSize.height, 38.4F);
    const std::vector<UI::UICommittedLayoutEntry> saved(incremental.begin(), incremental.end());

    // Widening the viewport forces a full rebuild of the same fixed-size root.
    ASSERT_TRUE(context->publication().commitLayout({201.0F, 160.0F}));
    const auto full = context->publication().committedLayout().entries();
    ASSERT_EQ(full.size(), NodeCount);
    ASSERT_EQ(saved.size(), full.size());
    for (usize i = 0; i < full.size(); ++i)
    {
        EXPECT_EQ(saved[i].node, full[i].node);
        EXPECT_EQ(saved[i].localRect, full[i].localRect);
        EXPECT_EQ(saved[i].worldRect, full[i].worldRect);
        EXPECT_EQ(saved[i].effectiveClip, full[i].effectiveClip);
        EXPECT_EQ(saved[i].contentPlacement, full[i].contentPlacement);
        EXPECT_EQ(saved[i].effectiveVisibility, full[i].effectiveVisibility);
        EXPECT_EQ(saved[i].layoutOrdinal, full[i].layoutOrdinal);
        EXPECT_EQ(saved[i].paintOrdinal, full[i].paintOrdinal);
    }

    // A direct text change at the same width must discard the old line count.
    assertOk(updater.setText(*label, "AA"));
    ASSERT_TRUE(context->publication().commitLayout({201.0F, 160.0F}));
    const auto& edited = requireLayoutEntry(context->publication().committedLayout(), *label);
    EXPECT_FLOAT_EQ(edited.contentPlacement.intrinsicSize.height, 19.2F);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 0U);
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UILayoutTest, CommittedRectsFollowPublishedOrderAcrossSlotReuseAndFailedPaint)
{
    constexpr UI::UILogicalSize viewport{128.0F, 128.0F};
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = 4, .rootCapacity = 1, .paintSnapshotCapacity = 1}, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    const auto first = createPanel(*context, root.rootNodeId());
    const auto hidden = createPanel(*context, root.rootNodeId());
    const auto collapsed = createPanel(*context, root.rootNodeId());
    auto style = fixedSize(32.0F, 12.0F);
    ASSERT_TRUE(updater.setLayoutStyle(first, style));
    style.visibility = UI::UIVisibility::Hidden;
    ASSERT_TRUE(updater.setLayoutStyle(hidden, style));
    style.visibility = UI::UIVisibility::Collapsed;
    ASSERT_TRUE(updater.setLayoutStyle(collapsed, style));
    EXPECT_EQ(updater.hasCommittedLayout(hidden), false);
    ASSERT_FALSE(updater.committedLayoutRect(hidden));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto allocations = resource.allocationCount();
    const auto oldLayout = context->publication().committedLayout();
    const auto oldHidden = requireLayoutEntry(oldLayout, hidden).worldRect;
    const auto oldCollapsed = requireLayoutEntry(oldLayout, collapsed).worldRect;
    ASSERT_EQ(context->publication().committedHit().size(), 2U);
    EXPECT_EQ(updater.committedLayoutRect(hidden).value(), oldHidden);
    EXPECT_EQ(updater.committedLayoutRect(collapsed).value(), oldCollapsed);

    // Removing the first sibling shifts both non-hit entries in the candidate.
    ASSERT_TRUE(updater.destroy(first));
    const auto last = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(last.index(), first.index());
    ASSERT_NE(last.generation(), first.generation());
    const auto stale = updater.hasCommittedLayout(first);
    ASSERT_FALSE(stale);
    EXPECT_EQ(stale.error().code, UI::UIErrorCode::InvalidNode);
    EXPECT_EQ(updater.hasCommittedLayout(last), false);
    ASSERT_TRUE(updater.setLayoutStyle(last, fixedSize(20.0F, 10.0F)));
    const auto paint = UI::makeSolidBox(UI::rgba8(20, 40, 60, 255));
    ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), paint));
    ASSERT_TRUE(updater.setBoxPaint(last, paint));
    const auto rejected = context->publication().commitLayout(viewport);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(updater.hasCommittedLayout(hidden), true);
    EXPECT_EQ(updater.hasCommittedLayout(collapsed), true);
    EXPECT_EQ(updater.hasCommittedLayout(last), false);
    EXPECT_EQ(updater.committedLayoutRect(hidden).value(), oldHidden);
    EXPECT_EQ(updater.committedLayoutRect(collapsed).value(), oldCollapsed);
    const auto unpublished = updater.committedLayoutRect(last);
    ASSERT_FALSE(unpublished);
    EXPECT_EQ(unpublished.error().code, UI::UIErrorCode::InvalidNode);

    ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), {}));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto layout = context->publication().committedLayout();
    EXPECT_NE(requireLayoutEntry(layout, hidden).worldRect, oldHidden);
    for (const auto& entry : layout.entries())
    {
        EXPECT_EQ(updater.hasCommittedLayout(entry.node), true);
        EXPECT_EQ(updater.committedLayoutRect(entry.node).value(), entry.worldRect);
    }
    EXPECT_FALSE(updater.committedLayoutRect(first));
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UILayoutTest, IncrementalArrangeRetiresWorkAcrossFailedPaintOnlyCommitsAndPoolHoles)
{
    constexpr UI::UILogicalSize viewport{128.0F, 128.0F};
    constexpr usize panelCount = 65;
    const auto paint = UI::makeSolidBox(UI::rgba8(20, 40, 60, 255));
    for (const usize capacity : {66U, 512U})
    {
        SCOPED_TRACE(capacity);
        ObservingMemoryResource resource;
        auto context = makeContext({.nodeCapacity = capacity, .rootCapacity = 1,
                                    .paintSnapshotCapacity = panelCount}, resource);
        ASSERT_NE(context, nullptr);
        auto root = createRoot(*context);
        ASSERT_TRUE(root);
        auto updater = createUpdater(*context, root);
        ASSERT_TRUE(updater.setLayoutStyle(root.rootNodeId(), fixedSize(128.0F, 128.0F)));
        std::array<UI::UINodeId, panelCount> panels{};
        UI::UINodeId gap{};
        for (usize i = 0; i < panels.size(); ++i)
        {
            if (i == 12 && capacity > panelCount + 1)
            {
                gap = createPanel(*context, root.rootNodeId());
            }
            auto panel = updater.createElement(root.rootNodeId(), UI::makePanelElement(fixedSize(1.0F, 1.0F)));
            ASSERT_TRUE(panel);
            panels[i] = *panel;
            ASSERT_TRUE(updater.setBoxPaint(*panel, paint));
        }
        if (gap.hasValue())
        {
            ASSERT_TRUE(updater.destroy(gap));
        }
        ASSERT_TRUE(context->publication().commitLayout(viewport));
        ASSERT_EQ(context->publication().committedPaint().size(), panelCount);
        const auto allocations = resource.allocationCount();
        const auto revision = context->publication().committedPaint().paintRevision();

        // The failed paint-only pass leaves layout reuse valid even when
        // the capacity limit is reached in a later block.
        ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), paint));
        ASSERT_FALSE(context->statistics().layoutDirty);
        const auto rejected = context->publication().commitLayout(viewport);
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
        EXPECT_EQ(context->publication().committedPaint().paintRevision(), revision);
        ASSERT_TRUE(updater.setBoxPaint(root.rootNodeId(), {}));

        // Successive edits must not retain work on either side of the mask.
        for (const auto node : {panels.back(), panels[7], panels[32]})
        {
            ASSERT_TRUE(updater.setLayoutStyle(node, fixedSize(2.0F, 1.0F)));
            ASSERT_TRUE(context->publication().commitLayout(viewport));
            const auto stats = context->statistics();
            EXPECT_EQ(stats.lastLayoutPassCount, 1U);
            EXPECT_EQ(stats.lastLayoutMeasuredNodeCount, 2U);
            EXPECT_EQ(stats.lastLayoutArrangedNodeCount, 2U);
            EXPECT_FLOAT_EQ(requireLayoutEntry(context->publication().committedLayout(), node).worldRect.width, 2.0F);
        }
        const auto layout = context->publication().committedLayout();
        const std::vector<UI::UICommittedLayoutEntry> saved(layout.begin(), layout.end());
        ASSERT_TRUE(context->publication().commitLayout({129.0F, 128.0F}));
        const auto full = context->publication().committedLayout().entries();
        ASSERT_EQ(full.size(), panelCount + 1);
        ASSERT_EQ(saved.size(), full.size());
        EXPECT_EQ(context->statistics().lastLayoutArrangedNodeCount, full.size());
        for (usize i = 0; i < full.size(); ++i)
        {
            EXPECT_EQ(saved[i].node, full[i].node);
            EXPECT_EQ(saved[i].worldRect, full[i].worldRect);
            EXPECT_EQ(saved[i].effectiveClip, full[i].effectiveClip);
        }
        EXPECT_EQ(resource.allocationCount(), allocations);
    }
}

TEST_F(UILayoutTest, LayeredSnapshotsKeepMenuChainOrderAcrossRootsAndFailedHitPublication)
{
    constexpr UI::UILogicalSize viewport{320.0F, 240.0F};
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = 12, .rootCapacity = 2,
                                .hitSnapshotCapacity = 8, .paintSnapshotCapacity = 128}, resource);
    ASSERT_NE(context, nullptr);
    auto firstRoot = createRoot(*context);
    auto secondRoot = createRoot(*context);
    ASSERT_TRUE(firstRoot && secondRoot);
    auto first = createUpdater(*context, firstRoot);
    auto second = createUpdater(*context, secondRoot);
    const auto modal = first.createElement(firstRoot.rootNodeId(), UI::makeModalElement(fixedSize(300, 200)));
    ASSERT_TRUE(modal);
    // Author the tooltip and submenu before their anchors. The active submenu
    // must follow its parent even though the ordinary popup is in a later root.
    const auto tip = first.createElement(*modal, UI::makeTooltipElement("Help"));
    const auto sub = first.createElement(*modal, UI::makeMenuElement({}, fixedSize(90, 40)));
    ASSERT_TRUE(tip && sub);
    const auto leaf = first.createElement(*sub, UI::makeMenuItemElement("Leaf", {}, fixedSize(80, 24)));
    const auto anchor = first.createElement(*modal, UI::makeButtonElement("Open", fixedSize(80, 24)));
    const auto menu = first.createElement(*modal, UI::makeMenuElement({}, fixedSize(90, 40)));
    ASSERT_TRUE(leaf && anchor && menu);
    const auto item = first.createElement(*menu, UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(80, 24)));
    ASSERT_TRUE(item);
    ASSERT_TRUE(first.setTooltipAnchor(*tip, *anchor));
    ASSERT_TRUE(first.setMenuAnchor(*menu, *anchor));
    ASSERT_TRUE(first.setMenuItemSubmenu(*item, *sub));
    const auto dropdown = second.createElement(secondRoot.rootNodeId(), UI::makeDropdownElement("Other"));
    ASSERT_TRUE(dropdown);
    const auto popup = second.createElement(*dropdown, UI::makePopupElement(fixedSize(80, 40)));
    ASSERT_TRUE(popup);
    const auto option = second.createElement(*popup, UI::makeDropdownItemElement("Option"));
    ASSERT_TRUE(option);

    const auto checkOrder = [&](std::array<UI::UINodeId, 6> popups) {
        const std::array expected{firstRoot.rootNodeId(), secondRoot.rootNodeId(), *dropdown, *modal, *anchor,
                                  popups[0], popups[1], popups[2], popups[3], popups[4], popups[5], *tip};
        const auto structure = context->publication().committedStructure().entries();
        const auto layout = context->publication().committedLayout().entries();
        const auto hit = context->publication().committedHit();
        ASSERT_EQ(layout.size(), expected.size());
        ASSERT_EQ(structure.size(), expected.size());
        EXPECT_EQ(hit.activeModalNode(), *modal);
        usize visible = 0;
        for (usize i = 0; i < expected.size(); ++i)
        {
            EXPECT_EQ(layout[i].node, expected[i]) << i;
            EXPECT_EQ(layout[i].paintOrdinal, i);
            ASSERT_LT(layout[i].layoutOrdinal, structure.size());
            EXPECT_EQ(structure[layout[i].layoutOrdinal].node, expected[i]) << i;
            if (layout[i].effectiveVisibility == UI::UIVisibility::Visible)
            {
                ASSERT_LT(visible, hit.size());
                EXPECT_EQ(hit.entries()[visible].node, expected[i]);
                EXPECT_EQ(hit.entries()[visible].paintOrdinal, i);
                ++visible;
            }
        }
        EXPECT_EQ(visible, hit.size());
    };
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto allocations = resource.allocationCount();
    checkOrder({*sub, *leaf, *menu, *item, *popup, *option});
    ASSERT_TRUE(first.setMenuOpen(*menu, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    checkOrder({*sub, *leaf, *popup, *option, *menu, *item});
    const auto revision = context->publication().committedLayout().layoutRevision();

    // Opening the second menu raises the visible count from seven to nine.
    ASSERT_TRUE(first.setMenuOpen(*sub, true));
    const auto rejected = context->publication().commitLayout(viewport);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), revision);
    checkOrder({*sub, *leaf, *popup, *option, *menu, *item});
    UI::UILayoutStyle hidden{};
    hidden.visibility = UI::UIVisibility::Hidden;
    ASSERT_TRUE(second.setLayoutStyle(*dropdown, hidden));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_EQ(context->publication().committedHit().size(), 8U);
    checkOrder({*popup, *option, *menu, *item, *sub, *leaf});
    ASSERT_TRUE(first.setMenuOpen(*menu, false));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    checkOrder({*sub, *leaf, *menu, *item, *popup, *option});
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UILayoutTest, ActiveMenuPaintLinksReadEachParentOnceAndReplaceStaleTails)
{
    constexpr usize depth = 64;
    auto context = makeContext({.nodeCapacity = depth + 1, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    std::array<UI::UINodeId, depth> menus{};
    std::array<UI::UINodeId, depth + 1> parents{};
    std::array<u8, depth + 1> marks{};
    std::vector<UI::Detail::LayoutScratchState> scratch(depth + 1);
    for (usize i = 0; i < depth; ++i)
    {
        auto menu = updater.createElement(root.rootNodeId(), UI::makeMenuElement());
        ASSERT_TRUE(menu);
        menus[i] = *menu;
        if (i != 0)
        {
            parents[menu->index()] = menus[i - 1];
        }
        scratch[menu->index()].paintLayer = UI::Detail::UIPaintLayer::Popup;
        scratch[menu->index()].nextInPaintLayer = menu->index();
    }

    const auto check = [&](usize openCount) {
        std::array<usize, depth + 1> reads{};
        const auto parent = [&](UI::UINodeId node) {
            ++reads[node.index()];
            return parents[node.index()];
        };
        const auto leaf = openCount != 0 ? menus[openCount - 1] : UI::UINodeId{};
        u32 current = UI::Detail::linkActiveMenusForPaint(leaf, depth, parent, scratch, marks);
        for (usize i = 0; i < depth; ++i)
        {
            const u32 index = menus[i].index();
            EXPECT_EQ(reads[index], i < openCount ? 1U : 0U);
            EXPECT_EQ(marks[index], i < openCount ? 1U : 0U);
            if (i < openCount)
            {
                ASSERT_EQ(current, index);
                marks[index] = 0;
                current = scratch[index].nextInPaintLayer;
            }
        }
        EXPECT_EQ(current, UI::UINodeId{}.index());
    };
    check(depth);
    check(5);
    check(1);
    check(0);
}

TEST_F(UILayoutTest, ActiveMenuPaintOrderFollowsBranchChangesAndReusedSlots)
{
    constexpr usize depth = 12;
    constexpr usize capacity = 2 * depth + 4;
    constexpr UI::UILogicalSize viewport{1600, 240};
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = capacity, .rootCapacity = 1,
                                .paintSnapshotCapacity = capacity * 16}, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto anchor = updater.createElement(root.rootNodeId(), UI::makeButtonElement("Open", fixedSize(80, 24)));
    ASSERT_TRUE(anchor);
    const auto menuElement = UI::makeMenuElement({}, fixedSize(90, 64));
    const auto branchItem = UI::makeMenuItemElement("More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(80, 24));
    std::array<UI::UINodeId, depth> menus{}, items{};
    // Author the deepest menu first so ordinary popup order is the reverse
    // of the live chain. The root menu has a second, independent branch.
    for (usize remaining = depth; remaining > 0; --remaining)
    {
        const usize i = remaining - 1;
        const auto menu = updater.createElement(root.rootNodeId(), menuElement);
        ASSERT_TRUE(menu);
        const auto item = updater.createElement(*menu, i + 1 == depth
            ? UI::makeMenuItemElement("Leaf", {}, fixedSize(80, 24)) : branchItem);
        ASSERT_TRUE(item);
        menus[i] = *menu;
        items[i] = *item;
        if (i + 1 < depth)
        {
            ASSERT_TRUE(updater.setMenuItemSubmenu(items[i], menus[i + 1]));
        }
    }
    const auto otherItem = updater.createElement(menus.front(), branchItem);
    const auto other = updater.createElement(root.rootNodeId(), menuElement);
    ASSERT_TRUE(otherItem && other);
    UI::UINodeId alternate = *other;
    ASSERT_TRUE(updater.setMenuAnchor(menus.front(), *anchor));
    ASSERT_TRUE(updater.setMenuItemSubmenu(*otherItem, alternate));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto allocations = resource.allocationCount();

    const auto check = [&](usize openCount, bool alternateOpen) {
        const auto layout = context->publication().committedLayout().entries();
        const auto hit = context->publication().committedHit().entries();
        ASSERT_EQ(layout.size(), capacity);
        usize ordinal = 0;
        usize visible = 0;
        const auto expectNode = [&](UI::UINodeId node, bool shown) {
            ASSERT_LT(ordinal, layout.size());
            EXPECT_EQ(layout[ordinal].node, node) << ordinal;
            EXPECT_EQ(layout[ordinal].paintOrdinal, ordinal);
            EXPECT_EQ(layout[ordinal].effectiveVisibility == UI::UIVisibility::Visible, shown);
            if (shown)
            {
                ASSERT_LT(visible, hit.size());
                EXPECT_EQ(hit[visible].node, node);
                EXPECT_EQ(hit[visible].paintOrdinal, ordinal);
                ++visible;
            }
            ++ordinal;
        };
        const auto expectMenu = [&](usize i, bool shown) {
            expectNode(menus[i], shown);
            expectNode(items[i], shown);
            if (i == 0)
            {
                expectNode(*otherItem, shown);
            }
        };
        expectNode(root.rootNodeId(), true);
        expectNode(*anchor, true);
        for (usize i = depth; i > openCount; --i)
        {
            expectMenu(i - 1, false);
        }
        if (!alternateOpen)
        {
            expectNode(alternate, false);
        }
        for (usize i = 0; i < openCount; ++i)
        {
            expectMenu(i, true);
        }
        if (alternateOpen)
        {
            expectNode(alternate, true);
        }
        EXPECT_EQ(ordinal, capacity);
        EXPECT_EQ(visible, hit.size());
        EXPECT_EQ(resource.allocationCount(), allocations);
    };
    check(0, false);
    for (usize i = 0; i < depth; ++i)
    {
        ASSERT_TRUE(updater.setMenuOpen(menus[i], true));
        ASSERT_TRUE(context->publication().commitLayout(viewport));
        check(i + 1, false);
    }
    ASSERT_TRUE(updater.setMenuOpen(alternate, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    check(1, true);

    // With all slots occupied, replacing the active leaf must reuse its index.
    ASSERT_TRUE(updater.destroy(alternate));
    const auto replacement = updater.createElement(root.rootNodeId(), menuElement);
    ASSERT_TRUE(replacement);
    ASSERT_EQ(replacement->index(), alternate.index());
    ASSERT_NE(*replacement, alternate);
    alternate = *replacement;
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    check(1, false);
    ASSERT_TRUE(updater.setMenuItemSubmenu(*otherItem, alternate));
    ASSERT_TRUE(updater.setMenuOpen(alternate, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    check(1, true);
    ASSERT_TRUE(updater.setMenuOpen(menus.front(), false));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    check(0, false);
}

TEST_F(UILayoutTest, LayoutOrderRestoresOnlyTheLongestBorrowedPrefix)
{
    constexpr usize count = 64;
    auto context = makeContext({.nodeCapacity = count, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const auto group = createPanel(*context, root.rootNodeId());
    for (usize i = 2; i < count; ++i)
    {
        ASSERT_TRUE(createPanel(*context, i % 2 == 0 ? root.rootNodeId() : group));
    }
    ASSERT_TRUE(context->publication().commitStructure());
    const auto structure = context->publication().committedStructure().entries();
    ASSERT_EQ(structure.size(), count);

    ObservingMemoryResource resource;
    UI::Detail::UILayoutOrderScratch scratch(&resource);
    scratch.reserve(count);
    const auto allocations = resource.allocationCount();
    EXPECT_EQ(scratch.restore(structure, false), count);
    EXPECT_EQ(scratch.restore(structure, true), 0U);
    const auto* storage = scratch.order().data();
    for (const usize length : {4U, 2U, 0U})
    {
        scratch.beginDirtyBatch();
        for (usize i = 0; i < length; ++i)
        {
            scratch.appendDirtyIndex(structure[count - i - 1].node.index());
        }
        ASSERT_EQ(scratch.dirtyBatch().size(), length);
    }
    EXPECT_EQ(scratch.restore(structure, true), 4U);
    EXPECT_EQ(scratch.restore(structure, true), 0U);
    ASSERT_EQ(scratch.order().size(), count);
    for (usize i = 0; i < count; ++i)
    {
        EXPECT_EQ(scratch.order()[i], structure[i].node.index()) << i;
    }

    scratch.beginDirtyBatch();
    for (const auto& entry : structure)
    {
        scratch.appendDirtyIndex(entry.node.index());
    }
    EXPECT_EQ(scratch.restore(structure, true), count);
    EXPECT_EQ(scratch.restore({}, false), 0U);
    EXPECT_TRUE(scratch.order().empty());
    EXPECT_EQ(scratch.restore(structure, false), count);
    EXPECT_EQ(scratch.order().data(), storage);
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UILayoutTest, RejectedDeepBatchAndSeparateStructureCommitPreserveCurrentPreorder)
{
    constexpr UI::UILogicalSize viewport{160.0F, 120.0F};
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = 5, .rootCapacity = 1, .dirtyQueueCapacity = 2}, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = createUpdater(*context, root);
    const auto group = createPanel(*context, root.rootNodeId());
    const auto sibling = createPanel(*context, root.rootNodeId());
    const auto nested = createPanel(*context, group);
    const auto leaf = createPanel(*context, nested);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto allocations = resource.allocationCount();

    // The rejected path borrowed four slots. The next successful path only
    // borrows two, so tracking just the most recent batch would lose the leaf.
    const auto rejected = updater.setLayoutStyle(leaf, fixedSize(9.0F, 7.0F));
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 0U);
    ASSERT_TRUE(updater.setLayoutStyle(sibling, fixedSize(30.0F, 10.0F)));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto before = context->publication().committedLayout();
    ASSERT_EQ(before.size(), 5U);
    EXPECT_EQ(before.entries()[2].node, nested);
    EXPECT_EQ(before.entries()[3].node, leaf);
    EXPECT_EQ(before.entries()[4].node, sibling);
    EXPECT_FLOAT_EQ(before.entries()[4].worldRect.width, 30.0F);

    // Same slot count and a new generation, but a different parent and
    // preorder. Standalone structure publication leaves the old layout live.
    ASSERT_TRUE(updater.destroy(leaf));
    const auto replacement = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(replacement.index(), leaf.index());
    ASSERT_NE(replacement.generation(), leaf.generation());
    ASSERT_TRUE(context->publication().commitStructure());
    const auto structure = context->publication().committedStructure();
    ASSERT_EQ(structure.size(), before.size());
    EXPECT_GT(structure.revision(), before.structureRevision());
    EXPECT_EQ(before.entries()[3].node, leaf);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto after = context->publication().committedLayout();
    EXPECT_EQ(after.structureRevision(), structure.revision());
    ASSERT_EQ(after.size(), structure.size());
    for (usize i = 0; i < after.size(); ++i)
    {
        EXPECT_EQ(after.entries()[i].node, structure.entries()[i].node);
        EXPECT_EQ(after.entries()[i].layoutOrdinal, i);
    }
    EXPECT_EQ(after.entries()[3].node, sibling);
    EXPECT_EQ(after.entries()[4].node, replacement);
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UILayoutTest, UnchangedLayoutCommitForThreeHundredFramesDoesNoWorkAndAllocatesNoUiMemory)
{
    ObservingMemoryResource resource;
    auto context = makeContext({.nodeCapacity = 4, .rootCapacity = 1}, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId panel = createPanel(*context, root.rootNodeId());
    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(panel, fixedSize(40.0F, 20.0F)));
    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 50.0F}));

    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const usize allocationCount = resource.allocationCount();
    for (usize frame = 0; frame < 300; ++frame)
    {
        assertOk(context->publication().commitLayout({.width = 100.0F, .height = 50.0F}));
        EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
        EXPECT_EQ(context->statistics().lastLayoutPassCount, 0U);
    }
    EXPECT_EQ(resource.allocationCount(), allocationCount);
}

TEST_F(UILayoutTest, PercentInAutoAxisFallsBackDeterministicallyAndReportsDiagnosticCount)
{
    auto context = makeContext({.nodeCapacity = 4, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId autoPanel = createPanel(*context, root.rootNodeId());
    const UI::UINodeId fixedChild = createPanel(*context, autoPanel);
    const UI::UINodeId percentChild = createPanel(*context, autoPanel);

    auto updater = createUpdater(*context, root);
    UI::UILayoutStyle rootStyle;
    rootStyle.flexContainer.alignItems = UI::UIAxisAlignment::Start;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), rootStyle));
    UI::UILayoutStyle autoPanelStyle;
    autoPanelStyle.size.width = UI::UILayoutLength::Auto();
    autoPanelStyle.size.height = UI::UILayoutLength::Auto();
    autoPanelStyle.flexContainer.direction = UI::UIFlexDirection::Row;
    assertOk(updater.setLayoutStyle(autoPanel, autoPanelStyle));
    UI::UILayoutStyle fixedChildStyle = fixedSize(100.0F, 10.0F);
    fixedChildStyle.flexItem.shrink = 0.0F;
    assertOk(updater.setLayoutStyle(fixedChild, fixedChildStyle));
    UI::UILayoutStyle childStyle;
    childStyle.size.width = UI::UILayoutLength::Percent(50.0F);
    childStyle.size.height = UI::UILayoutLength::Px(10.0F);
    childStyle.flexItem.shrink = 0.0F;
    assertOk(updater.setLayoutStyle(percentChild, childStyle));

    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 50.0F}));
    const UI::UIContextStatistics stats = context->statistics();
    EXPECT_GT(stats.lastLayoutPercentMeasureFallbackCount, 0U);
    expectRectNear(requireLayoutEntry(context->publication().committedLayout(), autoPanel).worldRect,
                   {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 10.0F});
    expectRectNear(requireLayoutEntry(context->publication().committedLayout(), percentChild).worldRect,
                   {.x = 100.0F, .y = 0.0F, .width = 50.0F, .height = 10.0F});
}

TEST_F(UILayoutTest, LayoutSnapshotCapacityFailurePreservesOldCommittedLayoutAndDirtyState)
{
    auto context = makeContext({
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 4,
        .layoutSnapshotCapacity = 2,
    });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId first = createPanel(*context, root.rootNodeId());

    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(first, fixedSize(10.0F, 10.0F)));
    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const UI::UICommittedLayoutView oldLayout = context->publication().committedLayout();
    const UI::UICommittedStructureView oldStructure = context->publication().committedStructure();
    ASSERT_EQ(oldLayout.size(), 2U);
    ASSERT_EQ(oldStructure.size(), 2U);
    const u64 oldLayoutRevision = oldLayout.layoutRevision();
    const u64 oldStructureRevisionInLayout = oldLayout.structureRevision();
    const u64 oldStructureRevision = oldStructure.revision();

    const UI::UINodeId second = createPanel(*context, root.rootNodeId());
    assertOk(updater.setLayoutStyle(second, fixedSize(20.0F, 20.0F)));

    const Core::Status status = context->publication().commitLayout({.width = 100.0F, .height = 100.0F});
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, UI::UIErrorCode::CapacityExceeded);
    const UI::UICommittedLayoutView afterFailure = context->publication().committedLayout();
    EXPECT_EQ(afterFailure.layoutRevision(), oldLayoutRevision);
    EXPECT_EQ(afterFailure.structureRevision(), oldStructureRevisionInLayout);
    EXPECT_EQ(afterFailure.size(), oldLayout.size());
    const UI::UICommittedStructureView structureAfterFailure = context->publication().committedStructure();
    EXPECT_EQ(structureAfterFailure.revision(), oldStructureRevision);
    EXPECT_EQ(structureAfterFailure.size(), oldStructure.size());
    EXPECT_TRUE(std::none_of(structureAfterFailure.begin(), structureAfterFailure.end(),
                             [&](const UI::UICommittedNodeEntry& entry) { return entry.node == second; }));
    EXPECT_TRUE(context->statistics().structureDirty);
    EXPECT_TRUE(context->statistics().layoutDirty);
}

TEST_F(UILayoutTest, DirtyQueueCapacityFailureIsAtomicForTheRejectedMutation)
{
    auto context = makeContext({
        .nodeCapacity = 4,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 2,
        .layoutSnapshotCapacity = 4,
    });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId first = createPanel(*context, root.rootNodeId());
    const UI::UINodeId second = createPanel(*context, root.rootNodeId());
    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(first, fixedSize(10.0F, 10.0F)));
    const Core::Status rejected = updater.setLayoutStyle(second, fixedSize(20.0F, 20.0F));
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 2U);

    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const UI::UICommittedLayoutView layout = context->publication().committedLayout();
    expectRectNear(requireLayoutEntry(layout, first).worldRect,
                   {.x = 0.0F, .y = 0.0F, .width = 10.0F, .height = 10.0F});
    expectRectNear(requireLayoutEntry(layout, second).worldRect,
                   {.x = 0.0F, .y = 10.0F, .width = 100.0F, .height = 0.0F});
}

TEST_F(UILayoutTest, StaleDirtyEntryCannotClearReusedGenerationDirtyState)
{
    auto context = makeContext({
        .nodeCapacity = 3,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 3,
        .layoutSnapshotCapacity = 3,
    });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const UI::UINodeId staleNode = createPanel(*context, root.rootNodeId());
    const UI::UINodeId sibling = createPanel(*context, root.rootNodeId());
    assertOk(context->publication().commitStructure());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    auto updater = createUpdater(*context, root);
    assertOk(updater.setLayoutStyle(staleNode, fixedSize(5.0F, 5.0F)));
    ASSERT_EQ(context->statistics().dirtyQueuePendingCount, 2U);
    assertOk(updater.destroy(staleNode));

    const UI::UINodeId reused = createPanel(*context, root.rootNodeId());
    ASSERT_EQ(reused.index(), staleNode.index());
    ASSERT_NE(reused.generation(), staleNode.generation());
    assertOk(updater.setLayoutStyle(reused, fixedSize(30.0F, 10.0F)));
    assertOk(updater.setLayoutStyle(sibling, fixedSize(40.0F, 10.0F)));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 3U);

    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const UI::UICommittedLayoutView layout = context->publication().committedLayout();
    expectRectNear(requireLayoutEntry(layout, sibling).worldRect,
                   {.x = 0.0F, .y = 0.0F, .width = 40.0F, .height = 10.0F});
    expectRectNear(requireLayoutEntry(layout, reused).worldRect,
                   {.x = 0.0F, .y = 10.0F, .width = 30.0F, .height = 10.0F});
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 0U);
    EXPECT_FALSE(context->statistics().layoutDirty);
}

TEST_F(UILayoutTest, LayoutStorageMemoryReturnsToZeroAfterContextRelease)
{
    ObservingMemoryResource resource;
    {
        auto context = makeContext({
            .nodeCapacity = 16,
            .rootCapacity = 2,
            .dirtyQueueCapacity = 16,
            .layoutSnapshotCapacity = 16,
        }, resource);
        ASSERT_NE(context, nullptr);
        auto root = createRoot(*context);
        ASSERT_TRUE(root);
        const UI::UINodeId panel = createPanel(*context, root.rootNodeId());
        auto updater = createUpdater(*context, root);
        assertOk(updater.setLayoutStyle(panel, fixedSize(25.0F, 25.0F)));
        assertOk(context->publication().commitStructure());
        assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
        EXPECT_GT(resource.currentBytes(), 0U);
        EXPECT_GT(resource.peakBytes(), 0U);
    }

    EXPECT_EQ(resource.currentBytes(), 0U);
    EXPECT_EQ(resource.allocationCount(), resource.deallocationCount());
}

} // namespace
} // namespace Tina::Tests
