#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <array>
#include <memory>
#include <optional>
#include <utility>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

void assertOk(Core::Status status)
{
    ASSERT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

[[nodiscard]] UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window, UI::UIContextCapacityConfig capacities = {})
{
    capacities.nodeCapacity =
        capacities.nodeCapacity == UI::UIContextCapacityConfig::DefaultNodeCapacity
            ? 48
            : capacities.nodeCapacity;
    capacities.rootCapacity =
        capacities.rootCapacity == UI::UIContextCapacityConfig::DefaultRootCapacity
            ? 2
            : capacities.rootCapacity;
    capacities.layoutSnapshotCapacity =
        capacities.layoutSnapshotCapacity == 0 ? capacities.nodeCapacity
                                               : capacities.layoutSnapshotCapacity;
    capacities.hitSnapshotCapacity =
        capacities.hitSnapshotCapacity == 0 ? capacities.nodeCapacity
                                            : capacities.hitSnapshotCapacity;
    capacities.paintSnapshotCapacity =
        capacities.paintSnapshotCapacity == 0 ? capacities.nodeCapacity * 8U
                                              : capacities.paintSnapshotCapacity;
    capacities.textByteCapacity =
        capacities.textByteCapacity == 0 ? 2048 : capacities.textByteCapacity;
    capacities.applyDefaultProductChrome = false;
    auto result = UI::UIContext::Create(window, capacities);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : nullptr;
}

[[nodiscard]] UI::UIRootOwner createRoot(UI::UIContext& context)
{
    auto result = context.authoring().rootBuilder().createRoot();
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UIRootOwner{};
}

[[nodiscard]] UI::UITreeUpdater createUpdater(
    UI::UIContext& context, UI::UIRootOwner& root)
{
    auto result = context.authoring().treeUpdater(root);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UITreeUpdater{};
}

[[nodiscard]] UI::UIDialogParts buildDialog(
    UI::UITreeUpdater& updater, UI::UINodeId parent,
    std::string_view title = "Dialog")
{
    const std::array actions{
        UI::UIDialogActionConfig{
            .text = "Close",
            .variant = UI::UIButtonVariant::Primary,
        },
    };
    auto result = updater.buildDialog(
        parent,
        UI::UIDialogConfig{
            .title = title,
            .actions = actions,
        });
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? *result : UI::UIDialogParts{};
}

class UIDialogTest : public testing::Test {
  protected:
    void SetUp() override
    {
        auto windowsResult = WindowPool::Create(1);
        ASSERT_TRUE(windowsResult.has_value());
        windows = std::make_unique<WindowPool>(std::move(*windowsResult));
        auto windowResult = windows->tryEmplace(1);
        ASSERT_TRUE(windowResult.has_value());
        window = *windowResult;
    }

    std::unique_ptr<WindowPool> windows;
    Platform::WindowId window{};
};

TEST_F(UIDialogTest, PresentationIntentIsIdempotentAndPublishesAtCommit)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    auto background = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Background"));
    ASSERT_TRUE(background.has_value()) << background.error().message;
    const UI::UIDialogParts dialog = buildDialog(updater, root.rootNodeId());

    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    assertOk(context->input().requestFocus(*background));
    EXPECT_FALSE(updater.isDialogOpen(dialog.modal).value());
    EXPECT_FALSE(context->input().activeModal().hasValue());

    assertOk(updater.openDialog(dialog.modal));
    assertOk(updater.openDialog(dialog.modal));
    EXPECT_TRUE(updater.isDialogOpen(dialog.modal).value());
    EXPECT_FALSE(context->input().activeModal().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), *background);

    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_EQ(context->input().activeModal(), dialog.modal);
    EXPECT_EQ(context->input().activeFocusScope(), dialog.modal);
    EXPECT_EQ(context->input().defaultActionFocus(), dialog.actions[0]);

    assertOk(updater.dismissDialog(dialog.modal));
    assertOk(updater.dismissDialog(dialog.modal));
    EXPECT_FALSE(updater.isDialogOpen(dialog.modal).value());
    EXPECT_EQ(context->input().activeModal(), dialog.modal);
    EXPECT_EQ(context->input().defaultActionFocus(), dialog.actions[0]);

    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_FALSE(context->input().activeModal().hasValue());
    EXPECT_EQ(context->input().defaultActionFocus(), *background);

    UI::UILayoutStyle hidden = fixedSize(100.0F, 80.0F);
    hidden.visibility = UI::UIVisibility::Collapsed;
    Core::Status rejected = updater.setLayoutStyle(dialog.modal, hidden);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
}

TEST_F(UIDialogTest, TallContentScrollsInsideMarginsAcrossViewportChanges)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const std::array actions{UI::UIDialogActionConfig{.text = "Return"}};
    UI::UIDialogConfig config{.title = "Map", .actions = actions};
    config.style.viewportMargin = 16.0F;
    config.style.contentOverflow = UI::UIDialogContentOverflow::Scroll;
    config.surfaceLayout.size.width = UI::UILayoutLength::Px(540.0F);
    config.surfaceLayout.padding = UI::UIEdgeSpacing::All(16.0F);
    config.surfaceLayout.flexContainer.gap = UI::UILayoutGap::All(10.0F);
    const auto dialog = updater.buildDialog(root.rootNodeId(), config);
    ASSERT_TRUE(dialog) << dialog.error().message;
    auto mapLayout = fixedSize(400.0F, 480.0F);
    mapLayout.flexItem.shrink = 0.0F;
    const auto map = updater.createElement(dialog->content, UI::makePanelElement(mapLayout));
    ASSERT_TRUE(map) << map.error().message;
    assertOk(updater.openDialog(dialog->modal));

    const auto rect = [&](UI::UINodeId node) { return updater.committedLayoutRect(node).value(); };
    const UI::UILogicalSize large{1366.0F, 768.0F};
    assertOk(context->publication().commitLayout(large));
    const auto natural = rect(dialog->surface);
    EXPECT_GT(natural.y, 16.0F);
    EXPECT_FLOAT_EQ(natural.y, large.height - natural.bottom());
    EXPECT_FLOAT_EQ(updater.scrollViewMetrics(dialog->content)->maxOffsetY(), 0.0F);

    // 1537x865 and 1366x768 framebuffers at 200% scale, in logical units.
    for (const auto size : {UI::UILogicalSize{768.5F, 432.5F}, UI::UILogicalSize{683.0F, 384.0F}})
    {
        SCOPED_TRACE(size.height);
        assertOk(context->publication().commitLayout(size));
        EXPECT_EQ(rect(dialog->modal), (UI::UILogicalRect{0, 0, size.width, size.height}));
        EXPECT_EQ(rect(dialog->surface), (UI::UILogicalRect{
            (size.width - 540.0F) * 0.5F, 16.0F, 540.0F, size.height - 32.0F}));
        const auto header = rect(dialog->header);
        const auto action = rect(dialog->actions[0]);
        EXPECT_LE(header.bottom(), rect(dialog->content).y);
        EXPECT_LE(rect(dialog->content).bottom(), action.y);
        EXPECT_LE(action.bottom(), size.height - 32.0F);
        const auto hit = context->input().queryPointerHit({size.width * 0.5F, 8.0F});
        EXPECT_TRUE(hit.modalBarrierActive);
        EXPECT_FALSE(hit.hasTarget());
        const auto scroll = updater.scrollViewMetrics(dialog->content);
        ASSERT_TRUE(scroll) << scroll.error().message;
        ASSERT_GT(scroll->maxOffsetY(), 0.0F);
        assertOk(updater.setScrollViewOffset(dialog->content, {.y = scroll->maxOffsetY()}));
        assertOk(context->publication().commitLayout(size));
        EXPECT_FLOAT_EQ(rect(*map).bottom(), rect(dialog->content).bottom());
        EXPECT_EQ(rect(dialog->header), header);
        EXPECT_EQ(rect(dialog->actions[0]), action);
        EXPECT_EQ(context->input().defaultActionFocus(), dialog->actions[0]);
    }
    assertOk(context->publication().commitLayout(large));
    EXPECT_EQ(rect(dialog->surface), natural);
    EXPECT_FLOAT_EQ(updater.scrollViewMetrics(dialog->content)->offset.y, 0.0F);
}

TEST_F(UIDialogTest, ExplicitSurfaceMarginsPreservePercentageBasisAndSiblingOverlay)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UIDialogConfig config{.title = "Options"};
    config.layout.padding = UI::UIEdgeSpacing::All(8.0F);
    config.surfaceLayout = fixedSize(900.0F, 900.0F);
    config.surfaceLayout.margin = {10.0F, 12.0F, 30.0F, 24.0F};
    config.surfaceLayout.overlay.offset.y = UI::UILayoutLength::Px(400.0F);
    config.style.maxHeight = UI::UILayoutLength::Percent(50.0F);
    const auto dialog = updater.buildDialog(root.rootNodeId(), config);
    ASSERT_TRUE(dialog) << dialog.error().message;
    auto overlay = fixedSize(900.0F, 100.0F);
    overlay.placement = UI::UILayoutPlacement::Overlay;
    overlay.overlay.horizontal = UI::UIAxisAlignment::Center;
    overlay.margin = UI::UIEdgeSpacing::All(16.0F);
    const auto sibling = updater.createElement(dialog->modal, UI::makePanelElement(overlay));
    ASSERT_TRUE(sibling) << sibling.error().message;
    assertOk(updater.openDialog(dialog->modal));
    assertOk(context->publication().commitLayout({600, 400}));

    // 50% of the padded height is 192. The offset stops at the bottom margin.
    EXPECT_EQ(updater.committedLayoutRect(dialog->surface).value(),
              (UI::UILogicalRect{18, 176, 544, 192}));
    EXPECT_EQ(updater.committedLayoutRect(*sibling).value(),
              (UI::UILogicalRect{-150, 24, 900, 100}));
}

TEST_F(UIDialogTest, BorderBoxSurfaceFitsEvenWhenMinimumOrInsetsExceedViewport)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UIDialogConfig config{.title = "Details"};
    config.layout.padding = UI::UIEdgeSpacing::All(8.0F);
    config.style.viewportMargin = 16.0F;
    config.style.minWidth = UI::UILayoutLength::Px(500.0F);
    config.surfaceLayout.overlay.anchorToBorderBox = true;
    config.surfaceLayout.size.height = UI::UILayoutLength::Px(600.0F);
    const auto dialog = updater.buildDialog(root.rootNodeId(), config);
    ASSERT_TRUE(dialog) << dialog.error().message;
    assertOk(updater.openDialog(dialog->modal));
    assertOk(context->publication().commitLayout({192, 240}, UI::UIEdgeSpacing::All(4.0F)));
    EXPECT_EQ(updater.committedLayoutRect(dialog->surface).value(),
              (UI::UILogicalRect{16, 16, 160, 208}));
    assertOk(context->publication().commitLayout({20, 28}));
    EXPECT_EQ(updater.committedLayoutRect(dialog->surface).value(),
              (UI::UILogicalRect{10, 14, 0, 0}));
    EXPECT_FALSE(context->input().queryPointerHit({10, 14}).hasTarget());
}

TEST_F(UIDialogTest, ZeroMarginRetainsModalPaddingAndBoundsOversizedRoots)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    UI::UIDialogConfig config{.title = "Map"};
    config.layout.padding = UI::UIEdgeSpacing::All(16.0F);
    config.style.viewportMargin = 0.0F;
    config.surfaceLayout = fixedSize(540.0F, 600.0F);
    const auto dialog = updater.buildDialog(root.rootNodeId(), config);
    ASSERT_TRUE(dialog) << dialog.error().message;
    assertOk(updater.openDialog(dialog->modal));
    assertOk(context->publication().commitLayout({683, 384}));
    EXPECT_EQ(updater.committedLayoutRect(dialog->surface).value(),
              (UI::UILogicalRect{71.5F, 16, 540, 352}));

    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(900, 900)));
    assertOk(context->publication().commitLayout({683, 384}));
    EXPECT_EQ(updater.committedLayoutRect(dialog->surface).value(),
              (UI::UILogicalRect{79.5F, 16, 540, 368}));
}

TEST_F(UIDialogTest, ValidationAndSingleDialogConflictPreserveIntent)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto firstRoot = createRoot(*context);
    auto secondRoot = createRoot(*context);
    auto firstUpdater = createUpdater(*context, firstRoot);
    auto secondUpdater = createUpdater(*context, secondRoot);
    const UI::UIDialogParts first =
        buildDialog(firstUpdater, firstRoot.rootNodeId(), "First");
    const UI::UIDialogParts second =
        buildDialog(firstUpdater, firstRoot.rootNodeId(), "Second");
    auto panel = firstUpdater.createElement(
        firstRoot.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panel.has_value()) << panel.error().message;

    Core::Status nonDialog = firstUpdater.openDialog(*panel);
    ASSERT_FALSE(nonDialog.has_value());
    EXPECT_EQ(nonDialog.error().code, UI::UIErrorCode::InvalidControlValue);

    auto wrongRoot = secondUpdater.isDialogOpen(first.modal);
    ASSERT_FALSE(wrongRoot.has_value());
    EXPECT_EQ(wrongRoot.error().code, UI::UIErrorCode::InvalidNode);

    assertOk(firstUpdater.openDialog(first.modal));
    Core::Status conflict = firstUpdater.openDialog(second.modal);
    ASSERT_FALSE(conflict.has_value());
    EXPECT_EQ(conflict.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_TRUE(firstUpdater.isDialogOpen(first.modal).value());
    EXPECT_FALSE(firstUpdater.isDialogOpen(second.modal).value());
}

TEST_F(UIDialogTest, DestroyAndGenerationReuseClearRegisteredState)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const UI::UIDialogParts original =
        buildDialog(updater, root.rootNodeId(), "Original");
    assertOk(updater.openDialog(original.modal));
    assertOk(updater.destroy(original.modal));

    auto stale = updater.isDialogOpen(original.modal);
    ASSERT_FALSE(stale.has_value());
    EXPECT_EQ(stale.error().code, UI::UIErrorCode::InvalidNode);

    const UI::UIDialogParts replacement =
        buildDialog(updater, root.rootNodeId(), "Replacement");
    EXPECT_EQ(replacement.modal.index(), original.modal.index());
    EXPECT_NE(replacement.modal.generation(), original.modal.generation());
    EXPECT_FALSE(updater.isDialogOpen(replacement.modal).value());
    assertOk(updater.openDialog(replacement.modal));
    EXPECT_TRUE(updater.isDialogOpen(replacement.modal).value());
}

TEST_F(UIDialogTest, RootReleaseClearsRegisteredState)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const UI::UIDialogParts dialog = buildDialog(updater, root.rootNodeId());
    assertOk(updater.openDialog(dialog.modal));

    root.reset();
    EXPECT_FALSE(context->contains(dialog.modal));
    auto released = updater.isDialogOpen(dialog.modal);
    ASSERT_FALSE(released.has_value());
    EXPECT_EQ(released.error().code, UI::UIErrorCode::RootRequired);
}

TEST_F(UIDialogTest, OpeningDialogDismissesWindowTransientOverlays)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const UI::UIDialogParts dialog = buildDialog(updater, root.rootNodeId());

    auto menuAnchor = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Menu", fixedSize(100, 24)));
    auto menu = updater.createElement(
        root.rootNodeId(),
        UI::makeMenuElement({}, fixedSize(120.0F, 80.0F)));
    auto tooltipAnchor = updater.createElement(
        root.rootNodeId(), UI::makeButtonElement("Tooltip"));
    auto tooltip = updater.createElement(
        root.rootNodeId(),
        UI::makeTooltipElement(
            "Help",
            UI::UITooltipConfig{.triggers = UI::UITooltipTrigger::Manual},
            fixedSize(80.0F, 24.0F)));
    ASSERT_TRUE(menuAnchor.has_value()) << menuAnchor.error().message;
    ASSERT_TRUE(menu.has_value()) << menu.error().message;
    ASSERT_TRUE(tooltipAnchor.has_value()) << tooltipAnchor.error().message;
    ASSERT_TRUE(tooltip.has_value()) << tooltip.error().message;
    const auto entry = updater.createElement(*menu, UI::makeMenuItemElement(
        "More", {.kind = UI::UIMenuItemKind::Submenu}, fixedSize(100, 24)));
    const auto submenu = updater.createElement(root.rootNodeId(), UI::makeMenuElement({}, fixedSize(120, 80)));
    ASSERT_TRUE(entry && submenu);
    const auto leaf = updater.createElement(*submenu, UI::makeMenuItemElement("Leaf", {}, fixedSize(100, 24)));
    ASSERT_TRUE(leaf);
    assertOk(updater.setMenuItemSubmenu(*entry, *submenu));
    assertOk(updater.setMenuAnchor(*menu, *menuAnchor));
    assertOk(updater.setTooltipAnchor(*tooltip, *tooltipAnchor));
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));

    assertOk(context->input().requestFocus(*menuAnchor));
    assertOk(updater.setMenuOpen(*menu, true));
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_TRUE(updater.isMenuOpen(*menu).value());
    assertOk(updater.setMenuOpen(*submenu, true));
    assertOk(context->publication().commitLayout({640, 360}));
    assertOk(context->input().requestFocus(*leaf));

    assertOk(updater.openDialog(dialog.modal));
    EXPECT_TRUE(updater.isDialogOpen(dialog.modal).value());
    EXPECT_FALSE(updater.isMenuOpen(*menu).value());
    EXPECT_FALSE(updater.isMenuOpen(*submenu).value());
    EXPECT_EQ(context->input().defaultActionFocus(), *menuAnchor);
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_EQ(context->input().activeModal(), dialog.modal);

    assertOk(updater.dismissDialog(dialog.modal));
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_EQ(context->input().defaultActionFocus(), *menuAnchor);
    assertOk(updater.showTooltip(*tooltip));
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_TRUE(updater.isTooltipOpen(*tooltip).value());

    assertOk(updater.openDialog(dialog.modal));
    EXPECT_TRUE(updater.isTooltipOpen(*tooltip).value());
    assertOk(context->publication().commitLayout({.width = 640.0F, .height = 360.0F}));
    EXPECT_FALSE(updater.isTooltipOpen(*tooltip).value());
}

TEST_F(UIDialogTest, DirtyCapacityFailurePreservesIntentAndCommittedModal)
{
    auto context = createContext(
        window,
        UI::UIContextCapacityConfig{
            .nodeCapacity = 24,
            .rootCapacity = 1,
            .dirtyQueueCapacity = 1,
            .layoutSnapshotCapacity = 24,
            .hitSnapshotCapacity = 24,
            .paintSnapshotCapacity = 128,
            .textByteCapacity = 512,
        });
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const UI::UIDialogParts dialog = buildDialog(updater, root.rootNodeId());
    assertOk(context->publication().commitLayout({.width = 320.0F, .height = 180.0F}));
    const u64 committedHitRevision = context->publication().committedHit().hitRevision();

    assertOk(updater.setLayoutStyle(
        root.rootNodeId(), fixedSize(300.0F, 160.0F)));
    ASSERT_EQ(context->statistics().dirtyQueuePendingCount, 1U);
    Core::Status rejected = updater.openDialog(dialog.modal);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_FALSE(updater.isDialogOpen(dialog.modal).value());
    EXPECT_FALSE(context->input().activeModal().hasValue());
    EXPECT_EQ(context->publication().committedHit().hitRevision(), committedHitRevision);

    assertOk(context->publication().commitLayout({.width = 320.0F, .height = 180.0F}));
    EXPECT_FALSE(context->input().activeModal().hasValue());
    EXPECT_FALSE(updater.isDialogOpen(dialog.modal).value());
}

} // namespace
} // namespace Tina::Tests
