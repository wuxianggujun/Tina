#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include "detail/UIInputPrimitives.hpp"
#include "detail/UIMenuStateStorage.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <utility>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

[[nodiscard]] constexpr UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}

[[nodiscard]] constexpr UI::UILayoutStyle overlay(float x, float y, float width,
                                                   float height) noexcept
{
    UI::UILayoutStyle style = fixedSize(width, height);
    style.placement = UI::UILayoutPlacement::Overlay;
    style.overlay.offset.x = UI::UILayoutLength::Px(x);
    style.overlay.offset.y = UI::UILayoutLength::Px(y);
    return style;
}

[[nodiscard]] UI::UIPointerInputEvent pointerInput(
    Platform::WindowId window, UI::UIRoutedPointerEventKind kind, u64 sequence,
    UI::UILogicalPoint position) noexcept
{
    return UI::UIPointerInputEvent{
        .platformFrame = Platform::PlatformFrameId{sequence},
        .transitionOrdinal = static_cast<usize>(sequence - 1U),
        .sourceSequence = sequence,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = kind,
        .position = position,
        .button = Platform::PointerButton::Primary,
    };
}

void assertOk(Core::Status status)
{
    ASSERT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

[[nodiscard]] const UI::UICommittedLayoutEntry*
findLayout(UI::UICommittedLayoutView view, UI::UINodeId node) noexcept
{
    const auto found = std::ranges::find_if(
        view, [node](const UI::UICommittedLayoutEntry& entry) {
            return entry.node == node;
        });
    return found != view.end() ? &*found : nullptr;
}

[[nodiscard]] const UI::UISemanticsEntry*
findSemantics(UI::UICommittedSemanticsView view, UI::UINodeId node) noexcept
{
    const auto found = std::ranges::find_if(
        view, [node](const UI::UISemanticsEntry& entry) {
            return entry.node == node;
        });
    return found != view.end() ? &*found : nullptr;
}

[[nodiscard]] UI::UILogicalPoint centerOf(
    const UI::UICommittedLayoutEntry& entry) noexcept
{
    return {
        .x = entry.worldRect.x + entry.worldRect.width * 0.5F,
        .y = entry.worldRect.y + entry.worldRect.height * 0.5F,
    };
}

struct MenuPair final {
    UI::UINodeId anchor{};
    UI::UINodeId menu{};
};

[[nodiscard]] MenuPair createPair(
    UI::UITreeUpdater& updater, UI::UINodeId parent,
    UI::UIMenuConfig config = {},
    UI::UILayoutStyle anchorLayout = overlay(20.0F, 20.0F, 60.0F, 24.0F),
    UI::UILayoutStyle menuLayout = fixedSize(100.0F, 60.0F))
{
    auto anchor = updater.createElement(
        parent, UI::makeButtonElement("Anchor", anchorLayout));
    auto menu = updater.createElement(
        parent, UI::makeMenuElement(config, menuLayout));
    EXPECT_TRUE(anchor.has_value()) << (anchor ? "" : anchor.error().message);
    EXPECT_TRUE(menu.has_value()) << (menu ? "" : menu.error().message);
    if (!anchor || !menu)
    {
        return {};
    }
    EXPECT_TRUE(updater.setMenuAnchor(*menu, *anchor).has_value());
    return {.anchor = *anchor, .menu = *menu};
}

class UIMenuTest : public testing::Test {
  protected:
    void SetUp() override
    {
        auto windowsResult = WindowPool::Create(4);
        ASSERT_TRUE(windowsResult.has_value());
        windows = std::make_unique<WindowPool>(std::move(*windowsResult));
        auto windowResult = windows->tryEmplace(1);
        ASSERT_TRUE(windowResult.has_value());
        window = *windowResult;
    }

    [[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
        UI::UIContextCapacityConfig capacities = {})
    {
        capacities.nodeCapacity =
            capacities.nodeCapacity == UI::UIContextCapacityConfig::DefaultNodeCapacity
                ? 64
                : capacities.nodeCapacity;
        capacities.rootCapacity =
            capacities.rootCapacity == UI::UIContextCapacityConfig::DefaultRootCapacity
                ? 2
                : capacities.rootCapacity;
        if (capacities.routePathCapacity == 0)
        {
            capacities.routePathCapacity = capacities.nodeCapacity;
        }
        if (capacities.paintSnapshotCapacity == 0)
        {
            capacities.paintSnapshotCapacity = capacities.nodeCapacity * 16U;
        }
        capacities.applyDefaultProductChrome = false;
        auto result = UI::UIContext::Create(window, capacities);
        EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
        return result ? std::move(*result) : nullptr;
    }

    [[nodiscard]] static UI::UIRootOwner createRoot(UI::UIContext& context)
    {
        auto result = context.authoring().rootBuilder().createRoot();
        EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
        return result ? std::move(*result) : UI::UIRootOwner{};
    }

    [[nodiscard]] static UI::UITreeUpdater createUpdater(
        UI::UIContext& context, UI::UIRootOwner& root)
    {
        auto result = context.authoring().treeUpdater(root);
        EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
        return result ? std::move(*result) : UI::UITreeUpdater{};
    }

    std::unique_ptr<WindowPool> windows;
    Platform::WindowId window{};
};

TEST_F(UIMenuTest, RecipesPublishDedicatedContractsAndRejectMalformedAuthoring)
{
    constexpr UI::UIMenuConfig config{
        .placement = UI::UIMenuPlacement::Left,
        .anchorGap = 7.0F,
        .viewportMargin = 11.0F,
        .matchAnchorWidth = true,
        .wrapKeyboardNavigation = false,
        .closeOnActivate = false,
    };
    constexpr UI::UIElementDescriptor menuRecipe =
        UI::makeMenuElement(config, fixedSize(120.0F, 80.0F));
    constexpr UI::UIElementDescriptor commandRecipe =
        UI::makeMenuItemElement("Command");
    constexpr UI::UIElementDescriptor checkRecipe = UI::makeMenuItemElement(
        "Check", {.kind = UI::UIMenuItemKind::Check, .checked = true});
    constexpr UI::UIElementDescriptor radioRecipe = UI::makeMenuItemElement(
        "Radio", {.kind = UI::UIMenuItemKind::Radio, .radioGroup = 3, .checked = true});
    constexpr UI::UIElementDescriptor separatorRecipe = UI::makeMenuItemElement(
        "ignored", {.kind = UI::UIMenuItemKind::Separator});

    static_assert(menuRecipe.menu == config);
    static_assert(menuRecipe.layout.placement == UI::UILayoutPlacement::Overlay);
    static_assert(menuRecipe.pointerHitPolicy == UI::UIPointerHitPolicy::Ignore);
    static_assert(menuRecipe.focusScopeMode == UI::UIFocusScopeMode::Contain);
    static_assert(menuRecipe.semantics.role == UI::UISemanticsRole::Menu);
    static_assert(menuRecipe.behaviors == UI::UIElementBehavior::None);
    static_assert(commandRecipe.behaviors ==
                  (UI::UIElementBehavior::Focusable | UI::UIElementBehavior::Activate));
    static_assert(commandRecipe.pointerHitPolicy == UI::UIPointerHitPolicy::Targetable);
    static_assert(commandRecipe.semantics.actions ==
                  (UI::UISemanticsAction::Focus | UI::UISemanticsAction::Activate));
    static_assert(UI::hasSemanticsAction(checkRecipe.semantics.actions,
                                        UI::UISemanticsAction::Toggle));
    static_assert(UI::hasSemanticsAction(radioRecipe.semantics.actions,
                                        UI::UISemanticsAction::Toggle));
    static_assert(separatorRecipe.semantics.mode == UI::UISemanticsMode::Exclude);
    static_assert(separatorRecipe.pointerHitPolicy == UI::UIPointerHitPolicy::Ignore);
    static_assert(!separatorRecipe.text.has_value());

    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);

    auto orphan = updater.createElement(root.rootNodeId(), commandRecipe);
    ASSERT_FALSE(orphan.has_value());
    EXPECT_EQ(orphan.error().code, UI::UIErrorCode::InvalidParent);
    auto menu = updater.createElement(root.rootNodeId(), menuRecipe);
    ASSERT_TRUE(menu.has_value()) << menu.error().message;
    auto command = updater.createElement(*menu, commandRecipe);
    ASSERT_TRUE(command.has_value()) << command.error().message;
    auto invalidMenuChild = updater.createElement(*menu, UI::makePanelElement());
    ASSERT_FALSE(invalidMenuChild.has_value());
    EXPECT_EQ(invalidMenuChild.error().code, UI::UIErrorCode::InvalidParent);
    auto invalidItemChild = updater.createElement(*command, UI::makeLabelElement("child"));
    ASSERT_FALSE(invalidItemChild.has_value());
    EXPECT_EQ(invalidItemChild.error().code, UI::UIErrorCode::InvalidParent);

    Core::Status invalidPolicy = updater.setPointerHitPolicy(
        *menu, UI::UIPointerHitPolicy::Targetable);
    ASSERT_FALSE(invalidPolicy.has_value());
    EXPECT_EQ(invalidPolicy.error().code, UI::UIErrorCode::InvalidPointerPolicy);

    UI::UIElementDescriptor malformed = menuRecipe;
    malformed.menu->anchorGap = -1.0F;
    auto rejected = updater.createElement(root.rootNodeId(), malformed);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidElementDescriptor);

    malformed = commandRecipe;
    malformed.menuItem->checked = true;
    rejected = updater.createElement(*menu, malformed);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidElementDescriptor);

    malformed = checkRecipe;
    malformed.menuItem->radioGroup = 1;
    rejected = updater.createElement(*menu, malformed);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidElementDescriptor);

    auto firstCheckedRadio = updater.createElement(*menu, radioRecipe);
    ASSERT_TRUE(firstCheckedRadio.has_value()) << firstCheckedRadio.error().message;
    rejected = updater.createElement(*menu, radioRecipe);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidElementDescriptor);
    auto uncheckedPeer = updater.createElement(
        *menu, UI::makeMenuItemElement(
                   "Unchecked", {.kind = UI::UIMenuItemKind::Radio, .radioGroup = 3}));
    ASSERT_TRUE(uncheckedPeer.has_value()) << uncheckedPeer.error().message;
}

TEST_F(UIMenuTest, AnchorRelationsRejectCyclesCrossRootStaleAndIncompatibleNodes)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto firstRoot = createRoot(*context);
    auto secondRoot = createRoot(*context);
    auto first = createUpdater(*context, firstRoot);
    auto second = createUpdater(*context, secondRoot);

    auto container = first.createElement(firstRoot.rootNodeId(), UI::makePanelElement());
    auto anchor = first.createElement(firstRoot.rootNodeId(), UI::makeButtonElement("Anchor"));
    auto menu = first.createElement(*container, UI::makeMenuElement());
    auto item = first.createElement(*menu, UI::makeMenuItemElement("Item"));
    auto secondMenu = first.createElement(firstRoot.rootNodeId(), UI::makeMenuElement());
    auto foreignAnchor = second.createElement(
        secondRoot.rootNodeId(), UI::makeButtonElement("Foreign"));
    ASSERT_TRUE(container && anchor && menu && item && secondMenu && foreignAnchor);

    assertOk(first.setMenuAnchor(*menu, *anchor));
    EXPECT_EQ(first.menuAnchor(*menu).value(), *anchor);
    assertOk(first.setMenuAnchor(*menu, *anchor));

    Core::Status rejected = first.setMenuAnchor(*menu, *menu);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);
    rejected = first.setMenuAnchor(*menu, *container);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);
    rejected = first.setMenuAnchor(*menu, *item);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);
    rejected = first.setMenuAnchor(*menu, *foreignAnchor);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidNode);
    rejected = first.setMenuAnchor(*secondMenu, *anchor);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);

    const UI::UINodeId staleAnchor = *anchor;
    assertOk(first.destroy(*anchor));
    EXPECT_FALSE(first.menuAnchor(*menu).value().hasValue());
    rejected = first.setMenuAnchor(*menu, staleAnchor);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidNode);
    rejected = first.setMenuOpen(*menu, true);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);
}

TEST_F(UIMenuTest, SwappingAnchorsKeepsQueriesAndSecondaryInvocationInSync)
{
    constexpr UI::UILogicalSize viewport{320, 180};
    auto context = createContext({.componentStates = {.menuCapacity = 2}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto allocations = context->statistics().pmrAllocationCount;
    const MenuPair left = createPair(updater, root.rootNodeId(), {}, overlay(10, 10, 50, 20));
    const MenuPair right = createPair(updater, root.rootNodeId(), {}, overlay(220, 10, 50, 20));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_TRUE(updater.setMenuOpen(right.menu, true));

    const auto conflict = updater.setMenuAnchor(right.menu, left.anchor);
    ASSERT_FALSE(conflict);
    EXPECT_EQ(conflict.error().code, UI::UIErrorCode::InvalidParent);
    EXPECT_EQ(context->input().activeMenu(), right.menu);
    EXPECT_EQ(updater.menuAnchor(left.menu).value(), left.anchor);
    EXPECT_EQ(updater.menuAnchor(right.menu).value(), right.anchor);

    ASSERT_TRUE(updater.clearMenuAnchor(left.menu));
    ASSERT_TRUE(updater.setMenuAnchor(right.menu, left.anchor));
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    ASSERT_TRUE(updater.setMenuAnchor(left.menu, right.anchor));
    EXPECT_EQ(updater.menuAnchor(left.menu).value(), right.anchor);
    EXPECT_EQ(updater.menuAnchor(right.menu).value(), left.anchor);
    ASSERT_TRUE(context->publication().commitLayout(viewport));

    using Kind = UI::UIRoutedPointerEventKind;
    u64 sequence = 0;
    const auto invoke = [&](UI::UILogicalPoint point, UI::UINodeId expectedMenu) {
        for (Kind kind : {Kind::ButtonDown, Kind::ButtonUp})
        {
            auto event = pointerInput(window, kind, ++sequence, point);
            event.button = Platform::PointerButton::Secondary;
            auto routed = context->input().routePointerInput(event);
            ASSERT_TRUE(routed);
            EXPECT_TRUE(routed->consumed);
            EXPECT_EQ(context->input().activeMenu(), expectedMenu);
        }
        ASSERT_TRUE(context->publication().commitLayout(viewport));
    };
    invoke({25, 20}, right.menu);
    invoke({240, 20}, left.menu);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, ContextMenuUsesPublishedButtonAncestryAfterRejectedHitIndexShift)
{
    auto context = createContext({.nodeCapacity = 8, .rootCapacity = 1, .paintSnapshotCapacity = 2,
                                  .componentStates = {.menuCapacity = 2}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({400, 240}); };
    auto precedingStyle = overlay(2, 2, 10, 10);
    precedingStyle.visibility = UI::UIVisibility::Hidden;
    const auto preceding = updater.createElement(root.rootNodeId(), UI::makePanelElement(precedingStyle));
    const auto anchor = updater.createElement(root.rootNodeId(), UI::makePanelElement(overlay(20, 20, 80, 40)));
    const auto other = updater.createElement(root.rootNodeId(), UI::makePanelElement(overlay(200, 20, 80, 40)));
    const auto menu = updater.createElement(root.rootNodeId(), UI::makeMenuElement({}, fixedSize(100, 60)));
    const auto otherMenu = updater.createElement(root.rootNodeId(), UI::makeMenuElement({}, fixedSize(100, 60)));
    ASSERT_TRUE(preceding && anchor && other && menu && otherMenu);
    const auto button = updater.createElement(*anchor, UI::makeButtonElement("", fixedSize(60, 24)));
    ASSERT_TRUE(button);
    ASSERT_TRUE(updater.setMenuAnchor(*menu, *anchor));
    ASSERT_TRUE(updater.setMenuAnchor(*otherMenu, *other));
    ASSERT_TRUE(commit());
    ASSERT_TRUE(context->input().requestFocus(*button));
    const auto hits = context->publication().committedHit().entries();
    ASSERT_EQ(hits.size(), 4U);
    ASSERT_EQ(hits[2].node, *button);
    ASSERT_EQ(hits[3].node, *other);

    // The candidate puts the focused button at slot 3, still occupied by a
    // different menu anchor in the published snapshot when paint overflows.
    precedingStyle.visibility = UI::UIVisibility::Visible;
    ASSERT_TRUE(updater.setLayoutStyle(*preceding, precedingStyle));
    const UI::UIBoxPaint fill{.solidFill = UI::UISolidFill{.color = UI::rgb(0x123456)}};
    for (auto panel : {*preceding, *anchor, *other})
    {
        ASSERT_TRUE(updater.setBoxPaint(panel, fill));
    }
    const auto rejected = commit();
    ASSERT_FALSE(rejected);
    ASSERT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    const auto allocations = context->statistics().pmrAllocationCount;
    const auto invoke = [&](UI::UIMenuInvocationCommand command) {
        const auto down = context->input().routeMenuInvocation(command, true);
        ASSERT_TRUE(down);
        EXPECT_TRUE(down->consumed && down->opened);
        EXPECT_EQ(down->anchor, *anchor);
        EXPECT_EQ(down->menu, *menu);
        const auto up = context->input().routeMenuInvocation(command, false);
        ASSERT_TRUE(up);
        EXPECT_TRUE(up->consumed);
        ASSERT_TRUE(updater.setMenuOpen(*menu, false));
    };
    invoke(UI::UIMenuInvocationCommand::ShiftF10);
    using Kind = UI::UIRoutedPointerEventKind;
    u64 sequence = 0;
    for (Kind kind : {Kind::ButtonDown, Kind::ButtonUp})
    {
        auto event = pointerInput(window, kind, ++sequence, {30, 30});
        event.button = Platform::PointerButton::Secondary;
        const auto routed = context->input().routePointerInput(event);
        ASSERT_TRUE(routed);
        EXPECT_TRUE(routed->consumed);
        EXPECT_EQ(routed->pointQuery.target.node, *button);
        EXPECT_EQ(context->input().activeMenu(), *menu);
    }
    ASSERT_TRUE(updater.setMenuOpen(*menu, false));
    for (auto panel : {*preceding, *anchor, *other})
    {
        ASSERT_TRUE(updater.setBoxPaint(panel, {}));
    }
    ASSERT_TRUE(commit());
    const auto moved = context->publication().committedHit().entries();
    ASSERT_EQ(moved.size(), 5U);
    ASSERT_EQ(moved[3].node, *button);
    ASSERT_TRUE(context->input().requestFocus(*button));
    invoke(UI::UIMenuInvocationCommand::ContextMenuKey);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, AnchorIndexSurvivesFullCapacityRelinkAndStaleRelease)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto parent = root.rootNodeId();
    const MenuPair first = createPair(updater, parent);
    const MenuPair second = createPair(updater, parent);
    auto spare = updater.createElement(parent, UI::makeButtonElement("Spare"));
    ASSERT_TRUE(spare);

    // Use real node IDs to exercise delayed releases below the updater's
    // generation checks. Insert in reverse order to move the first link.
    UI::Detail::UIMenuStateStorage storage(2, 0, *std::pmr::get_default_resource());
    ASSERT_TRUE(storage.initializeMenu(second.menu, {}));
    storage.linkAnchorValidated(second.menu, second.anchor);
    ASSERT_TRUE(storage.initializeMenu(first.menu, {}));
    storage.linkAnchorValidated(first.menu, first.anchor);
    storage.linkAnchorValidated(first.menu, *spare);
    EXPECT_FALSE(storage.menuForAnchor(first.anchor));
    EXPECT_FALSE(storage.releaseNode(first.anchor));
    EXPECT_EQ(storage.menuForAnchor(*spare), first.menu);
    EXPECT_EQ(storage.menuForAnchor(second.anchor), second.menu);

    ASSERT_TRUE(storage.releaseNode(*spare));
    ASSERT_TRUE(updater.destroy(*spare));
    const auto reused = updater.createElement(parent, UI::makeButtonElement("Reused"));
    ASSERT_TRUE(reused);
    ASSERT_EQ(reused->index(), spare->index());
    ASSERT_NE(*reused, *spare);
    storage.linkAnchorValidated(first.menu, *reused);
    storage.openValidated(first.menu, nullptr);
    EXPECT_FALSE(storage.menuForAnchor(*spare));
    EXPECT_FALSE(storage.releaseNode(*spare));
    EXPECT_EQ(storage.activeMenu(), first.menu);
    EXPECT_EQ(storage.menuForAnchor(*reused), first.menu);
    EXPECT_EQ(storage.anchorForMenu(first.menu), *reused);

    storage.resetNode(reused->index());
    EXPECT_FALSE(storage.activeMenu());
    EXPECT_FALSE(storage.anchorForMenu(first.menu));
    EXPECT_FALSE(storage.menuForAnchor(*reused));
    ASSERT_TRUE(storage.releaseNode(second.menu));
    EXPECT_FALSE(storage.menuForAnchor(second.anchor));
}

TEST_F(UIMenuTest, ReanchoringAndDetachingRestoreFocusBeforeDroppingTheOldAnchor)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({320, 180}); };
    const auto pair = createPair(updater, root.rootNodeId());
    const auto other = updater.createElement(root.rootNodeId(),
        UI::makeButtonElement("Other", overlay(210, 10, 60, 24)));
    const auto item = updater.createElement(pair.menu, UI::makeMenuItemElement("Item", {}, fixedSize(90, 24)));
    ASSERT_TRUE(other && item);
    ASSERT_TRUE(commit());
    const auto focusItem = [&] {
        ASSERT_TRUE(updater.setMenuOpen(pair.menu, true));
        ASSERT_TRUE(commit());
        ASSERT_TRUE(context->input().requestFocus(*item));
        ASSERT_TRUE(commit());
    };
    ASSERT_NO_FATAL_FAILURE(focusItem());
    ASSERT_TRUE(updater.setMenuAnchor(pair.menu, *other));
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);
    EXPECT_EQ(updater.menuAnchor(pair.menu).value(), *other);
    ASSERT_TRUE(commit());

    // Reopening saves the previous external focus, distinct from the new anchor.
    ASSERT_NO_FATAL_FAILURE(focusItem());
    ASSERT_TRUE(updater.clearMenuAnchor(pair.menu));
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);
    ASSERT_TRUE(commit());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);
}

TEST_F(UIMenuTest, ReturningFromPointerToAnchorClosesOnlyDescendantsAndPreservesRestoreFocus)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({480, 240}); };
    const auto pair = createPair(updater, root.rootNodeId());
    const auto outside = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Outside", overlay(350, 10, 80, 24)));
    const auto entry = updater.createElement(pair.menu, UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24)));
    const auto child = updater.createElement(root.rootNodeId(), UI::makeMenuElement(
        {.placement = UI::UIMenuPlacement::Right}, fixedSize(100, 60)));
    ASSERT_TRUE(outside && entry && child);
    const auto leaf = updater.createElement(*child, UI::makeMenuItemElement("Leaf", {}, fixedSize(90, 24)));
    ASSERT_TRUE(leaf && updater.setMenuItemSubmenu(*entry, *child));
    ASSERT_TRUE(commit());
    ASSERT_TRUE(context->input().requestFocus(*outside));
    using Kind = UI::UIRoutedPointerEventKind;
    u64 sequence = 0;
    for (Kind kind : {Kind::ButtonDown, Kind::ButtonUp})
    {
        auto event = pointerInput(window, kind, ++sequence, {35, 30});
        event.button = Platform::PointerButton::Secondary;
        ASSERT_TRUE(context->input().routePointerInput(event));
    }
    ASSERT_TRUE(commit());
    const UI::UILogicalRect invocation{35, 30, 0, 0};
    ASSERT_EQ(updater.menuMetrics(pair.menu).value().anchorRect, invocation);
    ASSERT_TRUE(updater.setMenuOpen(*child, true));
    ASSERT_TRUE(commit());
    ASSERT_TRUE(context->input().requestFocus(*leaf));

    ASSERT_TRUE(updater.setMenuOpen(pair.menu, true));
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());
    EXPECT_FALSE(updater.isMenuOpen(*child).value());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);
    EXPECT_TRUE(updater.menuMetrics(*child).value().open);
    ASSERT_TRUE(commit());
    const UI::UILogicalRect anchor{20, 20, 60, 24};
    EXPECT_EQ(updater.menuMetrics(pair.menu).value().anchorRect, anchor);
    EXPECT_FALSE(updater.menuMetrics(*child).value().open);
    ASSERT_TRUE(context->input().requestFocus(*entry));
    ASSERT_TRUE(updater.setMenuOpen(pair.menu, false));
    EXPECT_EQ(context->input().defaultActionFocus(), *outside);
}

TEST_F(UIMenuTest, PlacementSupportsFourDirectionsAutoFlipClampAndAnchorWidth)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto configFor = [](UI::UIMenuPlacement placement, float margin = 8.0F,
                              bool matchWidth = false) {
        return UI::UIMenuConfig{
            .placement = placement,
            .anchorGap = 5.0F,
            .viewportMargin = margin,
            .matchAnchorWidth = matchWidth,
        };
    };

    const MenuPair above = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Above),
        overlay(80, 60, 20, 20), fixedSize(40, 20));
    const MenuPair below = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Below),
        overlay(80, 60, 20, 20), fixedSize(40, 20));
    const MenuPair left = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Left),
        overlay(80, 60, 20, 20), fixedSize(40, 20));
    const MenuPair right = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Right),
        overlay(80, 60, 20, 20), fixedSize(40, 20));
    const MenuPair automatic = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Auto),
        overlay(80, 130, 20, 20), fixedSize(40, 20));
    const MenuPair explicitFlip = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Below),
        overlay(130, 130, 20, 20), fixedSize(40, 20));
    const MenuPair clamped = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Below, 10.0F),
        overlay(0, 50, 20, 20), fixedSize(80, 20));
    const MenuPair matched = createPair(
        updater, root.rootNodeId(), configFor(UI::UIMenuPlacement::Below, 8.0F, true),
        overlay(120, 30, 30, 20), fixedSize(80, 20));
    ASSERT_TRUE(above.menu.hasValue() && below.menu.hasValue() && left.menu.hasValue() &&
                right.menu.hasValue() && automatic.menu.hasValue() &&
                explicitFlip.menu.hasValue() && clamped.menu.hasValue() &&
                matched.menu.hasValue());
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 160.0F}));

    const auto expectPlacement = [&](MenuPair pair, UI::UIMenuPlacement placement,
                                     float x, float y, float width) {
        assertOk(updater.setMenuOpen(pair.menu, true));
        assertOk(context->publication().commitLayout({.width = 200.0F, .height = 160.0F}));
        const UI::UIMenuMetrics metrics = updater.menuMetrics(pair.menu).value();
        EXPECT_TRUE(metrics.open);
        EXPECT_EQ(metrics.resolvedPlacement, placement);
        EXPECT_FLOAT_EQ(metrics.menuRect.x, x);
        EXPECT_FLOAT_EQ(metrics.menuRect.y, y);
        EXPECT_FLOAT_EQ(metrics.menuRect.width, width);
    };
    expectPlacement(above, UI::UIMenuPlacement::Above, 80.0F, 35.0F, 40.0F);
    expectPlacement(below, UI::UIMenuPlacement::Below, 80.0F, 85.0F, 40.0F);
    expectPlacement(left, UI::UIMenuPlacement::Left, 35.0F, 60.0F, 40.0F);
    expectPlacement(right, UI::UIMenuPlacement::Right, 105.0F, 60.0F, 40.0F);
    expectPlacement(automatic, UI::UIMenuPlacement::Above, 80.0F, 105.0F, 40.0F);
    expectPlacement(explicitFlip, UI::UIMenuPlacement::Above, 130.0F, 105.0F, 40.0F);
    expectPlacement(clamped, UI::UIMenuPlacement::Below, 10.0F, 75.0F, 80.0F);
    expectPlacement(matched, UI::UIMenuPlacement::Below, 120.0F, 55.0F, 30.0F);

    assertOk(updater.setMenuOpen(matched.menu, false));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 160.0F}));
    EXPECT_FALSE(updater.menuMetrics(matched.menu).value().open);
    const auto* collapsed = findLayout(context->publication().committedLayout(), matched.menu);
    ASSERT_NE(collapsed, nullptr);
    EXPECT_EQ(collapsed->effectiveVisibility, UI::UIVisibility::Collapsed);
}

TEST_F(UIMenuTest, CommandsSkipUnavailableItemsWrapAndShareActivationState)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair pair = createPair(
        updater, root.rootNodeId(),
        UI::UIMenuConfig{.closeOnActivate = false},
        overlay(20, 10, 80, 24), fixedSize(140, 128));
    ASSERT_TRUE(pair.menu.hasValue());

    auto command = updater.createElement(
        pair.menu, UI::makeMenuItemElement("Command", {}, fixedSize(132, 20)));
    auto separator = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       {}, {.kind = UI::UIMenuItemKind::Separator}, fixedSize(132, 8)));
    auto disabled = updater.createElement(
        pair.menu, UI::makeMenuItemElement("Disabled", {}, fixedSize(132, 20)));
    auto check = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       "Check", {.kind = UI::UIMenuItemKind::Check}, fixedSize(132, 20)));
    auto firstRadio = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       "Radio A",
                       {.kind = UI::UIMenuItemKind::Radio, .radioGroup = 7, .checked = true},
                       fixedSize(132, 20)));
    auto secondRadio = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       "Radio B",
                       {.kind = UI::UIMenuItemKind::Radio, .radioGroup = 7},
                       fixedSize(132, 20)));
    ASSERT_TRUE(command.has_value()) << command.error().message;
    ASSERT_TRUE(separator.has_value()) << separator.error().message;
    ASSERT_TRUE(disabled.has_value()) << disabled.error().message;
    ASSERT_TRUE(check.has_value()) << check.error().message;
    ASSERT_TRUE(firstRadio.has_value()) << firstRadio.error().message;
    ASSERT_TRUE(secondRadio.has_value()) << secondRadio.error().message;
    assertOk(updater.setEnabled(*disabled, false));
    usize commandActivations = 0;
    assertOk(updater.setButtonAction(
        *command, UI::UIButtonActionCallback(
                      [&](const UI::UIButtonActionEvent&) noexcept { ++commandActivations; })));

    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 180.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 180.0F}));

    auto first = updater.routeMenuCommand(pair.menu, UI::UIMenuCommand::First);
    ASSERT_TRUE(first.has_value()) << first.error().message;
    EXPECT_TRUE(first->consumed);
    EXPECT_EQ(first->focus, *command);
    auto activated = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{1}, 1, UI::UIButtonActivationSource::Keyboard);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_TRUE(activated->activated);
    EXPECT_EQ(commandActivations, 1U);
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());

    auto next = updater.routeMenuCommand(pair.menu, UI::UIMenuCommand::Next);
    ASSERT_TRUE(next.has_value()) << next.error().message;
    EXPECT_EQ(next->focus, *check);
    activated = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{2}, 2, UI::UIButtonActivationSource::Gamepad);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_TRUE(updater.isMenuItemChecked(*check).value());

    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 180.0F}));
    const UI::UISemanticsEntry* commandSemantics =
        findSemantics(context->publication().committedSemantics(), *command);
    const UI::UISemanticsEntry* checkSemantics =
        findSemantics(context->publication().committedSemantics(), *check);
    ASSERT_NE(commandSemantics, nullptr);
    ASSERT_NE(checkSemantics, nullptr);
    EXPECT_EQ(commandSemantics->role, UI::UISemanticsRole::MenuItem);
    EXPECT_FALSE(UI::hasSemanticsAction(commandSemantics->actions,
                                        UI::UISemanticsAction::Toggle));
    EXPECT_TRUE(UI::hasSemanticsAction(checkSemantics->actions,
                                       UI::UISemanticsAction::Toggle));
    EXPECT_TRUE(checkSemantics->checked);
    EXPECT_EQ(findSemantics(context->publication().committedSemantics(), *separator), nullptr);

    assertOk(context->input().performAccessibilityAction({
        .kind = UI::UIAccessibilityActionKind::Toggle,
        .node = *check,
    }));
    EXPECT_FALSE(updater.isMenuItemChecked(*check).value());

    assertOk(context->input().requestFocus(*secondRadio));
    activated = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{3}, 3, UI::UIButtonActivationSource::Keyboard);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_FALSE(updater.isMenuItemChecked(*firstRadio).value());
    EXPECT_TRUE(updater.isMenuItemChecked(*secondRadio).value());
    Core::Status rejected = updater.setMenuItemChecked(*secondRadio, false);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);

    auto last = updater.routeMenuCommand(pair.menu, UI::UIMenuCommand::Last);
    ASSERT_TRUE(last.has_value());
    EXPECT_EQ(last->focus, *secondRadio);
    next = updater.routeMenuCommand(pair.menu, UI::UIMenuCommand::Next);
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(next->focus, *command);
    auto dismissed = updater.routeMenuCommand(pair.menu, UI::UIMenuCommand::Dismiss);
    ASSERT_TRUE(dismissed.has_value());
    EXPECT_TRUE(dismissed->dismissed);
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);

    const MenuPair closingPair = createPair(
        updater, root.rootNodeId(), {}, overlay(140, 10, 60, 24), fixedSize(80, 32));
    auto closingCommand = updater.createElement(
        closingPair.menu, UI::makeMenuItemElement("Close", {}, fixedSize(72, 24)));
    ASSERT_TRUE(closingCommand.has_value());
    assertOk(context->publication().commitLayout({.width = 240.0F, .height = 180.0F}));
    assertOk(context->input().requestFocus(closingPair.anchor));
    assertOk(updater.setMenuOpen(closingPair.menu, true));
    assertOk(context->publication().commitLayout({.width = 240.0F, .height = 180.0F}));
    assertOk(context->input().requestFocus(*closingCommand));
    activated = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{4}, 4, UI::UIButtonActivationSource::Keyboard);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_TRUE(activated->activated);
    EXPECT_FALSE(updater.isMenuOpen(closingPair.menu).value());
    EXPECT_EQ(context->input().defaultActionFocus(), closingPair.anchor);
}

TEST_F(UIMenuTest, PointerBarrierBlocksChromeAndOutsideClickThroughButItemsActivate)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair pair = createPair(
        updater, root.rootNodeId(),
        UI::UIMenuConfig{.placement = UI::UIMenuPlacement::Below},
        overlay(10, 10, 40, 20), fixedSize(100, 60));
    auto item = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       "Check", {.kind = UI::UIMenuItemKind::Check}, fixedSize(92, 20)));
    auto underlay = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Underlay", overlay(10, 34, 100, 60)));
    auto outside = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Outside", overlay(140, 10, 60, 24)));
    ASSERT_TRUE(item.has_value()) << item.error().message;
    ASSERT_TRUE(underlay.has_value()) << underlay.error().message;
    ASSERT_TRUE(outside.has_value()) << outside.error().message;
    usize underlayActivations = 0;
    usize outsideActivations = 0;
    assertOk(updater.setButtonAction(
        *underlay, UI::UIButtonActionCallback(
                       [&](const UI::UIButtonActionEvent&) noexcept { ++underlayActivations; })));
    assertOk(updater.setButtonAction(
        *outside, UI::UIButtonActionCallback(
                      [&](const UI::UIButtonActionEvent&) noexcept { ++outsideActivations; })));

    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 140.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 140.0F}));
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    const UI::UIPointerHitQueryResult blankHit =
        context->input().queryPointerHit({.x = 11.0F, .y = 35.0F});
    ASSERT_TRUE(blankHit.hasTarget());
    EXPECT_EQ(blankHit.target.node, *underlay);
    EXPECT_FALSE(blankHit.modalBarrierActive);

    auto down = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 1, {.x = 11, .y = 35}));
    ASSERT_TRUE(down.has_value()) << down.error().message;
    EXPECT_TRUE(down->consumed);
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    EXPECT_FALSE(updater.isButtonPressed(*underlay).value());
    auto up = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 2, {.x = 11, .y = 35}));
    ASSERT_TRUE(up.has_value()) << up.error().message;
    EXPECT_TRUE(up->consumed);
    EXPECT_EQ(underlayActivations, 0U);

    down = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 3, {.x = 30, .y = 20}));
    ASSERT_TRUE(down.has_value()) << down.error().message;
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());
    up = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 4, {.x = 30, .y = 20}));
    ASSERT_TRUE(up.has_value()) << up.error().message;
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());

    down = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 5, {.x = 170, .y = 20}));
    ASSERT_TRUE(down.has_value()) << down.error().message;
    EXPECT_TRUE(down->consumed);
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    up = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 6, {.x = 170, .y = 20}));
    ASSERT_TRUE(up.has_value()) << up.error().message;
    EXPECT_TRUE(up->consumed);
    EXPECT_EQ(outsideActivations, 0U);

    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 140.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 140.0F}));
    const auto* itemLayout = findLayout(context->publication().committedLayout(), *item);
    ASSERT_NE(itemLayout, nullptr);
    const UI::UILogicalPoint itemCenter = centerOf(*itemLayout);
    down = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 7, itemCenter));
    ASSERT_TRUE(down.has_value()) << down.error().message;
    up = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 8, itemCenter));
    ASSERT_TRUE(up.has_value()) << up.error().message;
    EXPECT_TRUE(up->consumed);
    EXPECT_TRUE(updater.isMenuItemChecked(*item).value());
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
}

TEST_F(UIMenuTest, SubmenuChromeShieldsParentItemWithoutMaskingExposedItems)
{
    constexpr UI::UILogicalSize viewport{300, 220};
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair pair = createPair(updater, root.rootNodeId(),
        {.placement = UI::UIMenuPlacement::Below}, overlay(20, 10, 60, 24), fixedSize(140, 80));
    const auto trigger = updater.createElement(pair.menu, UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(132, 24)));
    const auto parentItem = updater.createElement(pair.menu, UI::makeMenuItemElement(
        "Parent", {.kind = UI::UIMenuItemKind::Check}, fixedSize(132, 24)));
    // Deliberately cover only the left part of the second row, including
    // part of it under the non-targetable padding of the child menu.
    const auto child = updater.createElement(root.rootNodeId(), UI::makeMenuElement(
        {.placement = UI::UIMenuPlacement::Below, .anchorGap = 0, .closeOnActivate = false}, fixedSize(84, 60)));
    ASSERT_TRUE(trigger && parentItem && child);
    const auto childItem = updater.createElement(*child, UI::makeMenuItemElement(
        "Child", {.kind = UI::UIMenuItemKind::Check}, fixedSize(76, 24)));
    ASSERT_TRUE(childItem);
    ASSERT_TRUE(updater.setMenuItemSubmenu(*trigger, *child));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_TRUE(updater.setMenuOpen(pair.menu, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));

    u64 sequence = 0;
    const auto route = [&](UI::UIRoutedPointerEventKind kind, UI::UILogicalPoint point) {
        return context->input().routePointerInput(pointerInput(window, kind, ++sequence, point));
    };
    using Kind = UI::UIRoutedPointerEventKind;
    const auto* triggerLayout = findLayout(context->publication().committedLayout(), *trigger);
    ASSERT_NE(triggerLayout, nullptr);
    ASSERT_TRUE(route(Kind::Move, centerOf(*triggerLayout)));
    ASSERT_EQ(context->input().activeMenu(), *child);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto* row = findLayout(context->publication().committedLayout(), *parentItem);
    const auto* childRow = findLayout(context->publication().committedLayout(), *childItem);
    ASSERT_NE(row, nullptr);
    ASSERT_NE(childRow, nullptr);
    const auto childRect = updater.menuMetrics(*child).value().menuRect;
    const UI::UILogicalPoint covered{childRect.x + 1, centerOf(*row).y};
    const UI::UILogicalPoint exposed{row->worldRect.right() - 1, covered.y};
    ASSERT_EQ(context->input().queryPointerHit(covered).target.node, *parentItem);
    ASSERT_EQ(context->input().queryPointerHit(exposed).target.node, *parentItem);
    for (const auto kind : {Kind::Move, Kind::ButtonDown, Kind::ButtonUp})
    {
        const auto event = route(kind, covered);
        ASSERT_TRUE(event.has_value()) << event.error().message;
        EXPECT_EQ(event->pointQuery.target.node, *parentItem);
        EXPECT_EQ(event->routedTarget.node, *child);
        EXPECT_EQ(context->input().activeMenu(), *child);
        if (kind != Kind::Move)
        {
            EXPECT_TRUE(event->consumed);
            EXPECT_TRUE(event->claimedPointerButtons.test(static_cast<usize>(Platform::PointerButton::Primary)));
        }
    }
    EXPECT_FALSE(updater.isMenuItemChecked(*parentItem).value());
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    ASSERT_TRUE(route(Kind::ButtonDown, centerOf(*childRow)));
    ASSERT_TRUE(route(Kind::ButtonUp, centerOf(*childRow)));
    EXPECT_TRUE(updater.isMenuItemChecked(*childItem).value());
    EXPECT_EQ(context->input().activeMenu(), *child);
    ASSERT_TRUE(route(Kind::Move, exposed));
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_TRUE(route(Kind::ButtonDown, covered));
    ASSERT_TRUE(route(Kind::ButtonUp, covered));
    EXPECT_TRUE(updater.isMenuItemChecked(*parentItem).value());
}

TEST_F(UIMenuTest, MenuChromePreventsCapturedReleaseAndSecondaryInvocationOnCoveredButton)
{
    constexpr UI::UILogicalSize viewport{280, 180};
    constexpr UI::UILogicalPoint covered{30, 50};
    constexpr UI::UILogicalPoint exposed{140, 50};
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair front = createPair(updater, root.rootNodeId(),
        {.placement = UI::UIMenuPlacement::Below}, overlay(10, 10, 40, 20), fixedSize(100, 60));
    const MenuPair back = createPair(updater, root.rootNodeId(), {}, overlay(10, 34, 150, 60));
    usize actions = 0;
    ASSERT_TRUE(updater.setButtonAction(back.anchor, UI::UIButtonActionCallback(
        [&](const UI::UIButtonActionEvent&) noexcept { ++actions; })));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    using Kind = UI::UIRoutedPointerEventKind;
    auto down = context->input().routePointerInput(pointerInput(window, Kind::ButtonDown, 1, covered));
    ASSERT_TRUE(down);
    ASSERT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), back.anchor);
    ASSERT_TRUE(updater.setMenuOpen(front.menu, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    auto move = context->input().routePointerInput(pointerInput(window, Kind::Move, 2, covered));
    ASSERT_TRUE(move);
    EXPECT_TRUE(move->routedThroughPointerCapture);
    EXPECT_EQ(move->routedTarget.node, back.anchor);
    EXPECT_FALSE(updater.isButtonPressed(back.anchor).value());
    auto up = context->input().routePointerInput(pointerInput(window, Kind::ButtonUp, 3, covered));
    ASSERT_TRUE(up);
    EXPECT_TRUE(up->consumed);
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    EXPECT_EQ(actions, 0U);

    u64 sequence = 3;
    const auto secondary = [&](Kind kind, UI::UILogicalPoint point) {
        auto event = pointerInput(window, kind, ++sequence, point);
        event.button = Platform::PointerButton::Secondary;
        return context->input().routePointerInput(event);
    };
    auto blocked = secondary(Kind::ButtonDown, covered);
    ASSERT_TRUE(blocked);
    EXPECT_EQ(blocked->pointQuery.target.node, back.anchor);
    EXPECT_EQ(blocked->routedTarget.node, front.menu);
    EXPECT_EQ(context->input().activeMenu(), front.menu);
    ASSERT_TRUE(secondary(Kind::ButtonUp, covered));
    auto visible = secondary(Kind::ButtonDown, exposed);
    ASSERT_TRUE(visible);
    EXPECT_TRUE(visible->consumed);
    EXPECT_EQ(context->input().activeMenu(), back.menu);
    auto release = secondary(Kind::ButtonUp, exposed);
    ASSERT_TRUE(release);
    EXPECT_TRUE(release->consumed);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const UI::UILogicalRect invocation{exposed.x, exposed.y, 0, 0};
    EXPECT_EQ(updater.menuMetrics(back.menu).value().anchorRect, invocation);
    EXPECT_FALSE(context->statistics().layoutDirty);
}

template <usize Depth>
struct CountingMenuChain {
    UI::UINodeId leaf{};
    std::array<bool, Depth + 1> open{};
    bool isOpen(UI::UINodeId menu) const { return open[menu.index()]; }
    std::array<UI::UINodeId, Depth + 1> parents{};
    mutable std::array<usize, Depth + 1> reads{};
    UI::UINodeId activeMenu() const { return leaf; }
    usize capacity() const { return Depth; }
    UI::UINodeId menuForItem(UI::UINodeId) const { return {}; }
    UI::UINodeId parentMenu(UI::UINodeId menu) const
    {
        ++reads[menu.index()];
        return parents[menu.index()];
    }
};

TEST_F(UIMenuTest, MutationBranchStopsAtRequestedRootAndDiscardsUnrelatedPaths)
{
    constexpr usize depth = 32;
    auto context = createContext({.nodeCapacity = depth + 1, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    CountingMenuChain<depth> chain;
    std::array<UI::UINodeId, depth> menus{}, scratch{};
    for (auto& menu : menus)
    {
        const auto created = updater.createElement(root.rootNodeId(), UI::makeMenuElement());
        ASSERT_TRUE(created);
        menu = *created;
        chain.open[menu.index()] = true;
        chain.parents[menu.index()] = chain.leaf;
        chain.leaf = menu;
    }
    // Publication and node invalidation both need the whole path, including the root.
    EXPECT_TRUE(std::ranges::equal(UI::Detail::activeMenuPath(chain, scratch), menus));
    for (const auto menu : menus)
    {
        EXPECT_EQ(chain.reads[menu.index()], 1U);
    }
    const auto check = [&](usize first) {
        chain.reads.fill(0);
        const auto branch = UI::Detail::menuMutationBranch(chain, menus[first], scratch);
        EXPECT_TRUE(std::ranges::equal(branch, std::span{menus}.subspan(first)));
        for (usize i = 0; i < depth; ++i)
        {
            EXPECT_EQ(chain.reads[menus[i].index()], i > first ? 1U : 0U);
        }
    };
    check(0);
    check(depth / 2);
    check(depth - 1);
    for (const usize retained : {usize{0}, depth / 2, depth - 1})
    {
        chain.reads.fill(0);
        const auto closing = UI::Detail::activeMenuDescendants(chain, menus[retained], scratch);
        EXPECT_TRUE(std::ranges::equal(closing, std::span{menus}.subspan(retained + 1)));
        for (usize i = 0; i < depth; ++i)
        {
            EXPECT_EQ(chain.reads[menus[i].index()], i > retained ? 1U : 0U);
        }
    }
    EXPECT_TRUE(std::ranges::equal(UI::Detail::activeMenuDescendants(chain, {}, scratch), menus));
    chain.leaf = menus[depth / 2];
    EXPECT_TRUE(std::ranges::equal(UI::Detail::activeMenuPath(chain, scratch),
                                   std::span{menus}.first(depth / 2 + 1)));
    EXPECT_TRUE(UI::Detail::activeMenuPath(chain, scratch, menus.back()).empty());
    chain.open[menus.back().index()] = false;
    chain.reads.fill(0);
    const auto inactive = UI::Detail::menuMutationBranch(chain, menus.back(), scratch);
    ASSERT_EQ(inactive.size(), 1U);
    EXPECT_EQ(inactive.front(), menus.back());
    for (const auto reads : chain.reads)
    {
        EXPECT_EQ(reads, 0U);
    }
    EXPECT_TRUE(UI::Detail::menuMutationBranch(chain, {}, scratch).empty());
    chain.leaf = {};
    EXPECT_TRUE(UI::Detail::activeMenuPath(chain, scratch).empty());
}

TEST_F(UIMenuTest, ActiveMenuPointerReadsEachParentOnceAndValidatesCommittedHitIndices)
{
    constexpr usize depth = 32;
    auto context = createContext({.nodeCapacity = depth + 1, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    CountingMenuChain<depth> chain;
    std::array<UI::UICommittedHitEntry, depth> entries{};
    std::array<u32, depth + 1> hints{};
    constexpr UI::UILogicalRect bounds{0, 0, 100, 100};
    for (u32 i = 0; i < depth; ++i)
    {
        const auto menu = updater.createElement(root.rootNodeId(), UI::makeMenuElement());
        ASSERT_TRUE(menu);
        entries[i] = {.node = *menu, .worldRect = bounds, .effectiveClip = bounds};
        hints[menu->index()] = i;
        chain.parents[menu->index()] = chain.leaf;
        chain.leaf = *menu;
    }
    // Simulate a failed publication that reordered one candidate and hid
    // another. The leaf's right clip edge is exclusive in the old snapshot.
    entries.back().effectiveClip.width = 30;
    hints[chain.leaf.index()] = 0;
    hints[entries[depth - 2].node.index()] = UI::InvalidUIHitEntryIndex;
    const auto check = [&](float x, u32 expected) {
        chain.reads.fill(0);
        const auto hit = UI::Detail::inspectActiveMenuPointer(chain, entries, hints, {x, 20}, {});
        EXPECT_EQ(hit.root, entries.front().node);
        EXPECT_EQ(hit.surfaceEntryIndex, expected);
        EXPECT_EQ(hit.occludesTarget, expected != UI::InvalidUIHitEntryIndex);
        for (const auto& entry : entries)
        {
            EXPECT_EQ(chain.reads[entry.node.index()], 1U);
        }
    };
    check(29, depth - 1);
    check(30, depth - 2);
    check(100, UI::InvalidUIHitEntryIndex);
}

TEST_F(UIMenuTest, MenuAndPopupShareOneTransientOverlaySlot)
{
    // Two overlays, their anchors and their common root.
    constexpr usize budget = 5;
    auto context = createContext({.dirtyQueueCapacity = budget});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair first = createPair(
        updater, root.rootNodeId(), {}, overlay(10, 10, 40, 20), fixedSize(80, 40));
    const MenuPair second = createPair(
        updater, root.rootNodeId(), {}, overlay(70, 10, 40, 20), fixedSize(80, 40));
    auto dropdown = updater.createElement(
        root.rootNodeId(), UI::makeDropdownElement("Dropdown", overlay(130, 10, 70, 24)));
    ASSERT_TRUE(first.menu.hasValue() && second.menu.hasValue() && dropdown);
    const auto item = UI::makeMenuItemElement("Open", {}, fixedSize(70, 24));
    const auto firstItem = updater.createElement(first.menu, item);
    const auto secondItem = updater.createElement(second.menu, item);
    ASSERT_TRUE(firstItem && secondItem);
    auto popup = updater.createElement(*dropdown, UI::makePopupElement(fixedSize(70, 40)));
    ASSERT_TRUE(popup.has_value()) << popup.error().message;
    auto popupItem = updater.createElement(*popup, UI::makeDropdownItemElement("Popup item", fixedSize(70, 24)));
    ASSERT_TRUE(popupItem.has_value()) << popupItem.error().message;
    Core::Status rejected = updater.setMenuAnchor(first.menu, *popupItem);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidParent);
    assertOk(context->publication().commitLayout({.width = 240.0F, .height = 140.0F}));

    assertOk(updater.setMenuOpen(first.menu, true));
    EXPECT_EQ(context->input().activeMenu(), first.menu);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    ASSERT_TRUE(context->input().requestFocus(*firstItem));
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    assertOk(updater.setMenuOpen(second.menu, true));
    EXPECT_FALSE(updater.isMenuOpen(first.menu).value());
    EXPECT_TRUE(updater.isMenuOpen(second.menu).value());
    EXPECT_EQ(context->input().activeMenu(), second.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), second.anchor);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    ASSERT_TRUE(context->input().requestFocus(*secondItem));
    ASSERT_TRUE(updater.setMenuOpen(second.menu, false));
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    EXPECT_EQ(context->input().defaultActionFocus(), second.anchor);

    ASSERT_TRUE(updater.setMenuOpen(second.menu, true));
    assertOk(updater.setPopupOpen(*popup, true));
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().activePopup(), *popup);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    ASSERT_TRUE(context->input().requestFocus(*popupItem));

    // Pending focus paint leaves too few slots for the replacement.
    const auto pending = context->statistics().dirtyQueuePendingCount;
    const auto blocked = updater.setMenuOpen(first.menu, true);
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, pending);
    EXPECT_EQ(context->input().activePopup(), *popup);
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), *popupItem);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));

    ASSERT_TRUE(updater.setMenuOpen(first.menu, true));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_FALSE(context->input().activePopup().hasValue());
    EXPECT_EQ(context->input().activeMenu(), first.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), first.anchor);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    EXPECT_EQ(context->input().defaultActionFocus(), first.anchor);
    ASSERT_TRUE(context->input().requestFocus(*firstItem));
    const auto dismissed = updater.routeMenuCommand(first.menu, UI::UIMenuCommand::Dismiss);
    ASSERT_TRUE(dismissed && dismissed->dismissed);
    EXPECT_EQ(dismissed->focus, first.anchor);
    ASSERT_TRUE(context->publication().commitLayout({240, 140}));
    EXPECT_EQ(context->input().defaultActionFocus(), first.anchor);
}

TEST_F(UIMenuTest, OnlyFocusInsideTheClosingBranchMovesOnSubmenuAndPopupChanges)
{
    // Three menu/anchor pairs, the Dropdown and its Popup, and the tree root.
    constexpr usize budget = 9;
    auto context = createContext({.nodeCapacity = 20, .rootCapacity = 1, .dirtyQueueCapacity = budget,
                                  .componentStates = {.menuCapacity = 4}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({640, 240}); };
    const auto pair = createPair(updater, root.rootNodeId());
    const auto dropdown = updater.createElement(
        root.rootNodeId(), UI::makeDropdownElement("Options", overlay(480, 10, 100, 24)));
    ASSERT_TRUE(dropdown);
    const auto popup = updater.createElement(*dropdown, UI::makePopupElement(fixedSize(100, 60)));
    ASSERT_TRUE(popup);
    const auto option = updater.createElement(*popup, UI::makeDropdownItemElement("Option", fixedSize(90, 24)));
    ASSERT_TRUE(option);
    ASSERT_TRUE(commit());

    // All the menus are siblings in the retained tree.
    const auto submenu = UI::makeMenuElement({.placement = UI::UIMenuPlacement::Right}, fixedSize(100, 60));
    const auto entry = UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24));
    const auto first = updater.createElement(pair.menu, entry);
    const auto other = updater.createElement(pair.menu, entry);
    const auto middle = updater.createElement(root.rootNodeId(), submenu);
    const auto last = updater.createElement(root.rootNodeId(), submenu);
    const auto sibling = updater.createElement(root.rootNodeId(), submenu);
    ASSERT_TRUE(first && other && middle && last && sibling);
    const auto second = updater.createElement(*middle, entry);
    const auto leaf = updater.createElement(*last, UI::makeMenuItemElement("Leaf", {}, fixedSize(90, 24)));
    ASSERT_TRUE(second && leaf);
    ASSERT_TRUE(updater.setMenuItemSubmenu(*first, *middle));
    ASSERT_TRUE(updater.setMenuItemSubmenu(*second, *last));
    ASSERT_TRUE(updater.setMenuItemSubmenu(*other, *sibling));
    ASSERT_TRUE(commit());
    const auto allocations = context->statistics().pmrAllocationCount;
    const auto focusLeaf = [&] {
        for (const auto menu : {*middle, *last})
        {
            ASSERT_TRUE(updater.setMenuOpen(menu, true));
            ASSERT_TRUE(commit());
        }
        ASSERT_TRUE(context->input().requestFocus(*leaf));
        ASSERT_TRUE(commit());
    };
    ASSERT_TRUE(updater.setMenuOpen(pair.menu, true));
    ASSERT_TRUE(commit());
    ASSERT_NO_FATAL_FAILURE(focusLeaf());
    ASSERT_TRUE(updater.setMenuOpen(*middle, false));
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), *first);
    ASSERT_TRUE(commit());

    ASSERT_NO_FATAL_FAILURE(focusLeaf());
    ASSERT_TRUE(updater.setMenuOpen(*sibling, true));
    EXPECT_EQ(context->input().activeMenu(), *sibling);
    EXPECT_EQ(context->input().defaultActionFocus(), *other);
    ASSERT_TRUE(commit());
    ASSERT_TRUE(context->input().requestFocus(*first));
    ASSERT_TRUE(updater.setMenuOpen(*sibling, false));
    EXPECT_EQ(context->input().defaultActionFocus(), *first);
    ASSERT_TRUE(commit());

    ASSERT_NO_FATAL_FAILURE(focusLeaf());
    ASSERT_TRUE(updater.setBoxPaint(*sibling, UI::makeSolidBox(UI::rgb(0x123456))));
    const auto rejected = updater.setPopupOpen(*popup, true);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 1U);
    EXPECT_EQ(context->input().activeMenu(), *last);
    EXPECT_FALSE(context->input().activePopup().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), *leaf);
    ASSERT_TRUE(commit());

    ASSERT_TRUE(updater.setPopupOpen(*popup, true));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), *dropdown);
    ASSERT_TRUE(commit());
    EXPECT_EQ(context->input().defaultActionFocus(), *dropdown);
    ASSERT_TRUE(context->input().requestFocus(*option));
    ASSERT_TRUE(updater.setPopupOpen(*popup, false));
    ASSERT_TRUE(commit());
    EXPECT_EQ(context->input().defaultActionFocus(), *dropdown);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, InputVisibilityDisableDestroyAndModalChangesDismiss)
{
    auto context = createContext();
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const UI::UILayoutStyle anchorLayout = overlay(20, 20, 60, 24);
    UI::UILayoutStyle menuLayout = fixedSize(90, 48);
    menuLayout.placement = UI::UILayoutPlacement::Overlay;
    const MenuPair pair = createPair(
        updater, root.rootNodeId(), {}, anchorLayout, menuLayout);
    ASSERT_TRUE(pair.menu.hasValue());
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
    const auto open = [&] {
        assertOk(updater.setMenuOpen(pair.menu, true));
        assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
        EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());
    };

    open();
    auto wheel = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::Wheel, 1, {.x = 180, .y = 100}));
    ASSERT_TRUE(wheel.has_value()) << wheel.error().message;
    EXPECT_TRUE(wheel->consumed);
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());

    open();
    auto text = context->text().routeTextInput(
        window, Platform::PlatformFrameId{2}, 2, "x");
    ASSERT_TRUE(text.has_value()) << text.error().message;
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());

    open();
    assertOk(updater.setEnabled(pair.anchor, false));
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    assertOk(updater.setEnabled(pair.anchor, true));

    open();
    UI::UILayoutStyle hiddenMenu = menuLayout;
    hiddenMenu.placement = UI::UILayoutPlacement::Overlay;
    hiddenMenu.visibility = UI::UIVisibility::Hidden;
    assertOk(updater.setLayoutStyle(pair.menu, hiddenMenu));
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    assertOk(updater.setLayoutStyle(pair.menu, menuLayout));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));

    open();
    UI::UILayoutStyle collapsedAnchor = anchorLayout;
    collapsedAnchor.visibility = UI::UIVisibility::Collapsed;
    assertOk(updater.setLayoutStyle(pair.anchor, collapsedAnchor));
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    assertOk(updater.setLayoutStyle(pair.anchor, anchorLayout));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));

    open();
    auto modal = updater.createElement(
        root.rootNodeId(), UI::makeModalElement(overlay(100, 40, 80, 60)));
    ASSERT_TRUE(modal.has_value());
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
    EXPECT_EQ(context->input().activeModal(), *modal);
    assertOk(updater.destroy(*modal));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));

    open();
    assertOk(updater.destroy(pair.anchor));
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
    EXPECT_FALSE(updater.menuAnchor(pair.menu).value().hasValue());
}

TEST_F(UIMenuTest, NodeInvalidationClosesHighestAffectedSubmenuOnlyAfterDirtyReservation)
{
    // Closing the middle branch dirties three menus, two submenu items,
    // their common panel and the tree root. The ordinary anchor stays clean.
    constexpr usize budget = 7;
    auto context = createContext({.nodeCapacity = 16, .rootCapacity = 1, .dirtyQueueCapacity = budget,
                                  .componentStates = {.menuCapacity = 3}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({640, 240}); };
    const auto pair = createPair(updater, root.rootNodeId());
    const auto panelStyle = overlay(0, 0, 640, 240);
    const auto panel = updater.createElement(root.rootNodeId(), UI::makePanelElement(panelStyle));
    const auto other = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Other", overlay(560, 0, 60, 24)));
    ASSERT_TRUE(panel && other);
    ASSERT_TRUE(commit());

    // The two submenus are siblings in the UI tree, but parent and child in the active path.
    const auto submenu = UI::makeMenuElement({.placement = UI::UIMenuPlacement::Right}, fixedSize(100, 60));
    const auto entry = UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24));
    const auto first = updater.createElement(pair.menu, entry);
    const auto middle = updater.createElement(*panel, submenu);
    const auto last = updater.createElement(*panel, submenu);
    ASSERT_TRUE(first && middle && last);
    const auto second = updater.createElement(*middle, entry);
    const auto leaf = updater.createElement(*last, UI::makeMenuItemElement("Leaf", {}, fixedSize(90, 24)));
    ASSERT_TRUE(second && leaf);
    ASSERT_TRUE(updater.setMenuItemSubmenu(*first, *middle));
    ASSERT_TRUE(updater.setMenuItemSubmenu(*second, *last));
    ASSERT_TRUE(commit());
    const auto allocations = context->statistics().pmrAllocationCount;
    const auto openBranch = [&] {
        for (const auto menu : {*middle, *last})
        {
            ASSERT_TRUE(updater.setMenuOpen(menu, true));
            ASSERT_TRUE(commit());
        }
        ASSERT_TRUE(context->input().requestFocus(*leaf));
        ASSERT_TRUE(commit());
    };
    ASSERT_TRUE(updater.setMenuOpen(pair.menu, true));
    ASSERT_TRUE(commit());
    ASSERT_NO_FATAL_FAILURE(openBranch());

    // An unrelated disable leaves the whole path open but occupies one slot.
    ASSERT_TRUE(updater.setEnabled(*other, false));
    ASSERT_EQ(context->input().activeMenu(), *last);
    auto collapsed = panelStyle;
    collapsed.visibility = UI::UIVisibility::Collapsed;
    const auto hide = updater.setLayoutStyle(*panel, collapsed);
    ASSERT_FALSE(hide);
    EXPECT_EQ(hide.error().code, UI::UIErrorCode::CapacityExceeded);
    const auto disable = updater.setEnabled(*first, false);
    ASSERT_FALSE(disable);
    EXPECT_EQ(disable.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_TRUE(updater.isEnabled(*first).value());
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 1U);
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_EQ(context->input().activeMenu(), *last);
    EXPECT_EQ(context->input().defaultActionFocus(), *leaf);
    ASSERT_TRUE(commit());
    ASSERT_EQ(context->input().activeMenu(), *last);

    ASSERT_TRUE(updater.setLayoutStyle(*panel, collapsed));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), *first);
    EXPECT_TRUE(updater.menuMetrics(*last).value().open);
    ASSERT_TRUE(commit());
    EXPECT_TRUE(updater.menuMetrics(pair.menu).value().open);
    EXPECT_FALSE(updater.menuMetrics(*middle).value().open);
    EXPECT_FALSE(updater.menuMetrics(*last).value().open);

    ASSERT_TRUE(updater.setLayoutStyle(*panel, panelStyle));
    ASSERT_TRUE(commit());
    ASSERT_NO_FATAL_FAILURE(openBranch());

    // A one-menu suffix dirties only that menu, its entry, the middle menu,
    // the common panel and the tree root. Both ancestor menus stay open.
    ASSERT_TRUE(updater.setEnabled(*last, false));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 5U);
    EXPECT_EQ(context->input().activeMenu(), *middle);
    EXPECT_EQ(context->input().defaultActionFocus(), *second);
    EXPECT_FALSE(updater.isMenuOpen(*last).value());
    EXPECT_TRUE(updater.menuMetrics(*last).value().open);
    ASSERT_TRUE(commit());
    EXPECT_TRUE(updater.menuMetrics(pair.menu).value().open);
    EXPECT_TRUE(updater.menuMetrics(*middle).value().open);
    EXPECT_FALSE(updater.menuMetrics(*last).value().open);
    EXPECT_EQ(context->input().defaultActionFocus(), *second);

    ASSERT_TRUE(updater.setEnabled(*last, true));
    ASSERT_TRUE(commit());
    ASSERT_NO_FATAL_FAILURE(openBranch());
    ASSERT_TRUE(updater.setEnabled(*first, false));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_FALSE(context->input().defaultActionFocus().hasValue());
    ASSERT_TRUE(commit());
    EXPECT_FALSE(updater.isEnabled(*first).value());
    EXPECT_TRUE(updater.menuMetrics(pair.menu).value().open);
    EXPECT_FALSE(updater.menuMetrics(*middle).value().open);
    EXPECT_FALSE(updater.menuMetrics(*last).value().open);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, FailedCommitPreservesCommittedMetricsAndSnapshots)
{
    auto context = createContext({
        .nodeCapacity = 8,
        .rootCapacity = 1,
        .layoutSnapshotCapacity = 3,
    });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair pair = createPair(updater, root.rootNodeId());
    ASSERT_TRUE(pair.menu.hasValue());
    assertOk(context->publication().commitLayout({.width = 180.0F, .height = 100.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 180.0F, .height = 100.0F}));
    const UI::UIMenuMetrics published = updater.menuMetrics(pair.menu).value();
    ASSERT_TRUE(published.open);
    const u64 layoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 paintRevision = context->publication().committedPaint().paintRevision();
    const u64 semanticsRevision = context->publication().committedSemantics().semanticsRevision();

    assertOk(updater.setMenuOpen(pair.menu, false));
    auto overflow = updater.createElement(
        root.rootNodeId(), UI::makePanelElement(fixedSize(10, 10)));
    ASSERT_TRUE(overflow.has_value());
    Core::Status failed =
        context->publication().commitLayout({.width = 180.0F, .height = 100.0F});
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(updater.menuMetrics(pair.menu).value(), published);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), layoutRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), paintRevision);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(), semanticsRevision);

    assertOk(updater.destroy(*overflow));
    assertOk(context->publication().commitLayout({.width = 180.0F, .height = 100.0F}));
    EXPECT_FALSE(updater.menuMetrics(pair.menu).value().open);
}

TEST_F(UIMenuTest, AnchorPlacementSurvivesHitIndexShiftAndFailedPaintPublication)
{
    auto context = createContext({.nodeCapacity = 8, .rootCapacity = 1, .paintSnapshotCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({400, 240}); };
    auto precedingStyle = overlay(2, 2, 10, 10);
    precedingStyle.visibility = UI::UIVisibility::Hidden;
    const auto preceding = updater.createElement(root.rootNodeId(), UI::makePanelElement(precedingStyle));
    const auto anchor = updater.createElement(root.rootNodeId(), UI::makePanelElement(overlay(20, 20, 60, 24)));
    const auto menu = updater.createElement(root.rootNodeId(), UI::makeMenuElement({}, fixedSize(100, 60)));
    ASSERT_TRUE(preceding && anchor && menu);
    const UI::UIBoxPaint fill{.solidFill = UI::UISolidFill{.color = UI::rgb(0x123456)}};
    ASSERT_TRUE(updater.setBoxPaint(*anchor, fill));
    ASSERT_TRUE(updater.setBoxPaint(*preceding, fill));
    ASSERT_TRUE(updater.setMenuAnchor(*menu, *anchor));
    ASSERT_TRUE(commit());
    ASSERT_TRUE(updater.setMenuOpen(*menu, true));
    ASSERT_TRUE(commit());

    // Hidden siblings occupy layout slots but have no corresponding hit entry.
    const auto hits = context->publication().committedHit().entries();
    ASSERT_EQ(hits.size(), 3U);
    ASSERT_EQ(hits[1].node, *anchor);
    ASSERT_EQ(hits[1].paintOrdinal, 2U);
    ASSERT_EQ(hits[2].node, *menu);
    const auto oldAnchor = hits[1].worldRect;
    ASSERT_EQ(updater.menuMetrics(*menu).value().anchorRect, oldAnchor);
    const auto revision = context->statistics().layoutRevision;

    // Candidate hit slot 2 now names the anchor, but published slot 2 still
    // names the menu because the second painted panel exceeds the budget.
    precedingStyle.visibility = UI::UIVisibility::Visible;
    ASSERT_TRUE(updater.setLayoutStyle(*preceding, precedingStyle));
    ASSERT_TRUE(updater.setLayoutStyle(*anchor, overlay(120, 20, 60, 24)));
    const auto failed = commit();
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().layoutRevision, revision);
    ASSERT_TRUE(updater.setBoxPaint(*preceding, {}));
    ASSERT_TRUE(commit());
    EXPECT_EQ(updater.menuMetrics(*menu).value().anchorRect, oldAnchor);
    EXPECT_TRUE(context->statistics().layoutDirty);
    const auto* moved = findLayout(context->publication().committedLayout(), *anchor);
    ASSERT_NE(moved, nullptr);
    const auto newAnchor = moved->worldRect;
    ASSERT_NE(newAnchor, oldAnchor);
    ASSERT_TRUE(commit());
    EXPECT_EQ(updater.menuMetrics(*menu).value().anchorRect, newAnchor);
    EXPECT_FALSE(context->statistics().layoutDirty);
}

TEST_F(UIMenuTest, PublicationRepositionsLeafAndClosesHighestInvalidBranchOnlyOnSuccess)
{
    constexpr usize depth = 4;
    constexpr UI::UILogicalSize viewport{800, 240};
    auto context = createContext({.nodeCapacity = 16, .rootCapacity = 1,
                                  .hitSnapshotCapacity = 2 * depth + 1,
                                  .componentStates = {.menuCapacity = depth}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout(viewport); };
    auto anchorStyle = overlay(20, 20, 60, 24);
    anchorStyle.responsiveRules = UI::UIResponsiveLayoutRuleList::Of({
        {.maxParentWidth = 400, .overrides = {.visibility = UI::UIVisibility::Collapsed}},
    });
    const auto pair = createPair(updater, root.rootNodeId(), {}, anchorStyle);
    std::array<UI::UINodeId, depth> menus{pair.menu};
    std::array<UI::UINodeId, depth - 1> items{};
    for (usize i = 0; i < items.size(); ++i)
    {
        const auto item = updater.createElement(menus[i], UI::makeMenuItemElement(
            "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24)));
        const auto child = updater.createElement(root.rootNodeId(), UI::makeMenuElement({}, fixedSize(100, 60)));
        ASSERT_TRUE(item && child);
        ASSERT_TRUE(updater.setMenuItemSubmenu(*item, *child));
        items[i] = *item;
        menus[i + 1] = *child;
    }
    ASSERT_TRUE(commit());
    const auto allocations = context->statistics().pmrAllocationCount;
    for (const auto menu : menus)
    {
        ASSERT_TRUE(updater.setMenuOpen(menu, true));
        ASSERT_TRUE(commit());
    }
    ASSERT_FALSE(context->statistics().layoutDirty);

    // Placement uses the previous snapshot. Even the last anchor must trigger
    // a follow-up layout, and the second publication should settle.
    const auto oldLeaf = updater.menuMetrics(menus.back()).value();
    ASSERT_TRUE(oldLeaf.open);
    ASSERT_TRUE(updater.setLayoutStyle(items.back(), fixedSize(70, 18)));
    ASSERT_TRUE(commit());
    const auto* entry = findLayout(context->publication().committedLayout(), items.back());
    ASSERT_NE(entry, nullptr);
    const auto moved = entry->worldRect;
    ASSERT_NE(moved, oldLeaf.anchorRect);
    EXPECT_EQ(updater.menuMetrics(menus.back()).value().anchorRect, oldLeaf.anchorRect);
    EXPECT_TRUE(context->statistics().layoutDirty);
    ASSERT_TRUE(commit());
    const auto leaf = updater.menuMetrics(menus.back()).value();
    EXPECT_EQ(leaf.anchorRect, moved);
    EXPECT_FALSE(context->statistics().layoutDirty);

    // Two anchors disappear only in the candidate layout. Three extra hit
    // entries exceed capacity by one, so neither branch may close yet.
    const auto revision = context->statistics().layoutRevision;
    auto hidden = fixedSize(90, 24);
    hidden.responsiveRules = UI::UIResponsiveLayoutRuleList::Of({
        {.maxParentWidth = 120, .overrides = {.visibility = UI::UIVisibility::Hidden}},
    });
    ASSERT_TRUE(updater.setLayoutStyle(items[1], hidden));
    ASSERT_TRUE(updater.setLayoutStyle(items[2], hidden));
    const auto extra = updater.createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(extra);
    ASSERT_TRUE(updater.createElement(*extra, UI::makePanelElement()));
    ASSERT_TRUE(updater.createElement(*extra, UI::makePanelElement()));
    const auto failed = commit();
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().layoutRevision, revision);
    EXPECT_EQ(context->input().activeMenu(), menus.back());
    EXPECT_EQ(updater.menuMetrics(menus.back()).value(), leaf);
    for (const auto menu : menus)
    {
        EXPECT_TRUE(updater.isMenuOpen(menu).value());
    }

    ASSERT_TRUE(updater.destroy(*extra));
    ASSERT_TRUE(commit());
    EXPECT_EQ(context->input().activeMenu(), menus[1]);
    // Live state changes immediately. The published metrics catch up next layout.
    for (usize i = 0; i < depth; ++i)
    {
        EXPECT_EQ(updater.isMenuOpen(menus[i]).value(), i < 2);
        EXPECT_TRUE(updater.menuMetrics(menus[i]).value().open);
    }
    EXPECT_TRUE(context->statistics().layoutDirty);
    ASSERT_TRUE(commit());
    for (usize i = 0; i < depth; ++i)
    {
        EXPECT_EQ(updater.menuMetrics(menus[i]).value().open, i < 2);
    }
    EXPECT_FALSE(context->statistics().layoutDirty);

    ASSERT_TRUE(context->publication().commitLayout({320, 240}));
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_FALSE(updater.isMenuOpen(menus[0]).value());
    EXPECT_FALSE(updater.isMenuOpen(menus[1]).value());
    EXPECT_TRUE(context->statistics().layoutDirty);
    ASSERT_TRUE(context->publication().commitLayout({320, 240}));
    EXPECT_FALSE(updater.menuMetrics(pair.menu).value().open);
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, OpenStateTracksTheDeepActivePathAcrossSiblingSwitchAndSlotReuse)
{
    constexpr usize depth = 32;
    constexpr usize split = depth / 2;
    auto context = createContext({.nodeCapacity = 2 * depth + 3, .rootCapacity = 1,
                                  .componentStates = {.menuCapacity = depth + 1,
                                                      .menuItemCapacity = depth}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout({4000, 240}); };
    const auto submenu = UI::makeMenuElement({}, fixedSize(100, 60));
    const auto entry = UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24));
    std::array<UI::UINodeId, depth> menus{};
    menus.front() = createPair(updater, root.rootNodeId()).menu;
    for (usize i = 1; i < depth; ++i)
    {
        const auto item = updater.createElement(menus[i - 1], entry);
        const auto child = updater.createElement(root.rootNodeId(), submenu);
        ASSERT_TRUE(item && child);
        ASSERT_TRUE(updater.setMenuItemSubmenu(*item, *child));
        menus[i] = *child;
    }
    const auto otherItem = updater.createElement(menus[split - 1], entry);
    const auto sibling = updater.createElement(root.rootNodeId(), submenu);
    ASSERT_TRUE(otherItem && sibling);
    ASSERT_TRUE(updater.setMenuItemSubmenu(*otherItem, *sibling));
    ASSERT_TRUE(commit());
    const auto allocations = context->statistics().pmrAllocationCount;
    const auto checkPrefix = [&](usize count) {
        for (usize i = 0; i < depth; ++i)
        {
            EXPECT_EQ(updater.isMenuOpen(menus[i]).value(), i < count) << i;
        }
    };
    for (const auto menu : menus)
    {
        ASSERT_TRUE(updater.setMenuOpen(menu, true));
        ASSERT_TRUE(commit());
    }
    checkPrefix(depth);
    EXPECT_FALSE(updater.isMenuOpen(*sibling).value());

    // Live membership switches immediately, geometry still describes the previous publication.
    ASSERT_TRUE(updater.setMenuOpen(*sibling, true));
    ASSERT_TRUE(updater.setMenuOpen(menus.back(), false));
    checkPrefix(split);
    EXPECT_EQ(context->input().activeMenu(), *sibling);
    EXPECT_TRUE(updater.isMenuOpen(*sibling).value());
    EXPECT_TRUE(updater.menuMetrics(menus.back()).value().open);
    ASSERT_TRUE(commit());
    EXPECT_FALSE(updater.menuMetrics(menus.back()).value().open);
    EXPECT_TRUE(updater.menuMetrics(*sibling).value().open);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);

    ASSERT_TRUE(updater.destroy(*sibling));
    EXPECT_EQ(context->input().activeMenu(), menus[split - 1]);
    const auto replacement = updater.createElement(root.rootNodeId(), submenu);
    ASSERT_TRUE(replacement);
    ASSERT_EQ(replacement->index(), sibling->index());
    ASSERT_NE(*replacement, *sibling);
    EXPECT_FALSE(updater.isMenuOpen(*replacement).value());
    ASSERT_TRUE(updater.setMenuItemSubmenu(*otherItem, *replacement));
    ASSERT_TRUE(updater.setMenuOpen(*replacement, true));
    EXPECT_FALSE(updater.isMenuOpen(*sibling).has_value());
    EXPECT_TRUE(updater.isMenuOpen(*replacement).value());
    ASSERT_TRUE(updater.clearMenuItemSubmenu(*otherItem));
    EXPECT_FALSE(updater.isMenuOpen(*replacement).value());
    checkPrefix(split);
    ASSERT_TRUE(updater.setMenuOpen(menus.front(), false));
    checkPrefix(0);
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    ASSERT_TRUE(commit());
}

TEST_F(UIMenuTest, BranchDismissalAndRelinkingRetryAtExactDirtyCapacity)
{
    constexpr usize depth = 6;
    // A full dismissal needs the tree root plus one menu/anchor pair per level.
    // Relinking the first item replaces the ordinary anchor with the new menu.
    constexpr usize budget = 2 * depth + 1;
    constexpr UI::UILogicalSize viewport{1200, 240};
    auto context = createContext({.nodeCapacity = 32, .rootCapacity = 1, .dirtyQueueCapacity = budget,
                                  .componentStates = {.menuCapacity = depth + 1}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto commit = [&] { return context->publication().commitLayout(viewport); };
    const MenuPair pair = createPair(updater, root.rootNodeId());
    const auto submenu = UI::makeMenuElement({.placement = UI::UIMenuPlacement::Right}, fixedSize(100, 60));
    std::array<UI::UINodeId, depth> menus{};
    menus[0] = pair.menu;
    UI::UINodeId firstItem{};
    for (usize i = 1; i < depth; ++i)
    {
        const auto item = updater.createElement(menus[i - 1], UI::makeMenuItemElement(
            "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(90, 24)));
        const auto child = updater.createElement(root.rootNodeId(), submenu);
        ASSERT_TRUE(item && child);
        ASSERT_TRUE(updater.setMenuItemSubmenu(*item, *child));
        menus[i] = *child;
        if (i == 1)
        {
            firstItem = *item;
        }
    }
    const auto leaf = updater.createElement(menus.back(), UI::makeMenuItemElement("Leaf", {}, fixedSize(90, 24)));
    const auto replacement = updater.createElement(root.rootNodeId(), submenu);
    const auto blocker = updater.createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(leaf && replacement && blocker);
    ASSERT_TRUE(commit());
    const auto allocations = context->statistics().pmrAllocationCount;
    const auto openChain = [&] {
        for (const auto menu : menus)
        {
            ASSERT_TRUE(updater.setMenuOpen(menu, true));
            ASSERT_TRUE(commit());
        }
        ASSERT_TRUE(context->input().requestFocus(*leaf));
        ASSERT_TRUE(commit());
    };
    const auto wheel = [&](u64 sequence) {
        return context->input().routePointerInput(pointerInput(
            window, UI::UIRoutedPointerEventKind::Wheel, sequence, {1150, 220}));
    };
    ASSERT_NO_FATAL_FAILURE(openChain());
    const auto metrics = updater.menuMetrics(menus.back()).value();
    ASSERT_TRUE(metrics.open);
    const auto revision = context->statistics().layoutRevision;
    ASSERT_TRUE(updater.setBoxPaint(*blocker, UI::makeSolidBox(UI::rgb(0x123456))));
    const auto rejectedRoute = wheel(1);
    ASSERT_FALSE(rejectedRoute);
    EXPECT_EQ(rejectedRoute.error().code, UI::UIErrorCode::CapacityExceeded);
    const auto rejectedLink = updater.setMenuItemSubmenu(firstItem, *replacement);
    ASSERT_FALSE(rejectedLink);
    EXPECT_EQ(rejectedLink.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 1U);
    EXPECT_EQ(context->statistics().layoutRevision, revision);
    EXPECT_FALSE(context->statistics().layoutDirty);
    EXPECT_EQ(updater.menuItemSubmenu(firstItem).value(), menus[1]);
    EXPECT_EQ(updater.menuMetrics(menus.back()).value(), metrics);
    EXPECT_EQ(context->input().activeMenu(), menus.back());
    EXPECT_EQ(context->input().defaultActionFocus(), *leaf);

    ASSERT_TRUE(commit());
    const auto dismissed = wheel(2);
    ASSERT_TRUE(dismissed) << dismissed.error().message;
    EXPECT_TRUE(dismissed->consumed);
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_FALSE(context->input().activeMenu().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), pair.anchor);
    ASSERT_TRUE(commit());
    EXPECT_FALSE(updater.menuMetrics(menus.back()).value().open);

    ASSERT_NO_FATAL_FAILURE(openChain());
    ASSERT_TRUE(updater.setMenuItemSubmenu(firstItem, *replacement));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, budget);
    EXPECT_EQ(updater.menuItemSubmenu(firstItem).value(), *replacement);
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), firstItem);
    EXPECT_EQ(updater.menuMetrics(menus.back()).value(), metrics);
    ASSERT_TRUE(commit());
    EXPECT_EQ(context->input().defaultActionFocus(), firstItem);
    for (usize i = 1; i < depth; ++i)
    {
        EXPECT_FALSE(updater.menuMetrics(menus[i]).value().open);
    }
    ASSERT_TRUE(updater.setMenuItemSubmenu(firstItem, menus[1]));
    ASSERT_TRUE(commit());
    ASSERT_NO_FATAL_FAILURE(openChain());
    ASSERT_TRUE(updater.clearMenuItemSubmenu(firstItem));
    EXPECT_EQ(context->input().activeMenu(), pair.menu);
    EXPECT_EQ(context->input().defaultActionFocus(), firstItem);
    ASSERT_TRUE(commit());
    EXPECT_FALSE(updater.menuMetrics(menus.back()).value().open);
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIMenuTest, InactiveMenuReanchorDirtiesBothAnchorsWithoutTouchingActiveBranch)
{
    constexpr UI::UILogicalSize viewport{320, 160};
    auto context = createContext({.nodeCapacity = 12, .rootCapacity = 1, .dirtyQueueCapacity = 4,
                                  .componentStates = {.menuCapacity = 2}});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto active = createPair(updater, root.rootNodeId());
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto inactive = createPair(updater, root.rootNodeId());
    const auto anchor = updater.createElement(root.rootNodeId(), UI::makeButtonElement("New"));
    ASSERT_TRUE(anchor);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_TRUE(updater.setMenuOpen(active.menu, true));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    ASSERT_TRUE(updater.setMenuAnchor(inactive.menu, *anchor));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 4U);
    EXPECT_EQ(context->input().activeMenu(), active.menu);
    EXPECT_EQ(updater.menuAnchor(inactive.menu).value(), *anchor);
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    EXPECT_TRUE(updater.menuMetrics(active.menu).value().open);
}

TEST_F(UIMenuTest, ActivationCapacityFailureLeavesCheckedOpenAndFocusStateAtomic)
{
    auto context = createContext({
        .nodeCapacity = 64,
        .rootCapacity = 1,
        .dirtyQueueCapacity = 8,
        .routePathCapacity = 16,
    });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const MenuPair pair = createPair(
        updater, root.rootNodeId(), {}, overlay(20, 10, 80, 24), fixedSize(100, 40));
    auto check = updater.createElement(
        pair.menu, UI::makeMenuItemElement(
                       "Check", {.kind = UI::UIMenuItemKind::Check}, fixedSize(92, 24)));
    ASSERT_TRUE(check.has_value()) << check.error().message;
    std::array<UI::UINodeId, 8> blockers{};
    for (UI::UINodeId& blocker : blockers)
    {
        auto created = updater.createElement(root.rootNodeId(), UI::makePanelElement());
        ASSERT_TRUE(created.has_value()) << created.error().message;
        blocker = *created;
    }
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
    assertOk(context->input().requestFocus(*check));
    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));

    const UI::UIBoxPaint blockerPaint = UI::makeSolidBox(UI::rgb(0x123456));
    for (UI::UINodeId blocker : blockers)
    {
        assertOk(updater.setBoxPaint(blocker, blockerPaint));
    }
    auto rejected = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{1}, 1, UI::UIButtonActivationSource::Keyboard);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_FALSE(updater.isMenuItemChecked(*check).value());
    EXPECT_TRUE(updater.isMenuOpen(pair.menu).value());
    EXPECT_EQ(context->input().defaultActionFocus(), *check);

    assertOk(context->publication().commitLayout({.width = 200.0F, .height = 120.0F}));
    auto activated = context->input().routeDefaultActionActivate(
        Platform::PlatformFrameId{2}, 2, UI::UIButtonActivationSource::Keyboard);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_TRUE(activated->activated);
    EXPECT_TRUE(updater.isMenuItemChecked(*check).value());
    EXPECT_FALSE(updater.isMenuOpen(pair.menu).value());
}

TEST_F(UIMenuTest, DestroyGenerationReuseAndRootReleaseLeaveNoRelationships)
{
    auto context = createContext({.nodeCapacity = 8, .rootCapacity = 1});
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    MenuPair pair = createPair(updater, root.rootNodeId());
    ASSERT_TRUE(pair.menu.hasValue());
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 90.0F}));
    assertOk(updater.setMenuOpen(pair.menu, true));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 90.0F}));

    const UI::UINodeId destroyedAnchor = pair.anchor;
    assertOk(updater.destroy(pair.anchor));
    auto replacement = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Replacement"));
    ASSERT_TRUE(replacement.has_value());
    EXPECT_NE(*replacement, destroyedAnchor);
    EXPECT_FALSE(updater.menuAnchor(pair.menu).value().hasValue());
    assertOk(updater.setMenuAnchor(pair.menu, *replacement));

    const UI::UINodeId destroyedMenu = pair.menu;
    assertOk(updater.destroy(pair.menu));
    auto replacementMenu = updater.createElement(
        root.rootNodeId(), UI::makeMenuElement());
    ASSERT_TRUE(replacementMenu.has_value());
    EXPECT_NE(*replacementMenu, destroyedMenu);
    assertOk(updater.setMenuAnchor(*replacementMenu, *replacement));

    root.reset();
    EXPECT_EQ(context->liveNodeCount(), 0U);
    auto stale = updater.menuAnchor(*replacementMenu);
    ASSERT_FALSE(stale.has_value());
    EXPECT_EQ(stale.error().code, UI::UIErrorCode::RootRequired);

    auto newRoot = createRoot(*context);
    auto newUpdater = createUpdater(*context, newRoot);
    const MenuPair newPair = createPair(newUpdater, newRoot.rootNodeId());
    ASSERT_TRUE(newPair.menu.hasValue());
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 90.0F}));
    assertOk(newUpdater.setMenuOpen(newPair.menu, true));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 90.0F}));
    EXPECT_TRUE(newUpdater.isMenuOpen(newPair.menu).value());
}

} // namespace
} // namespace Tina::Tests
