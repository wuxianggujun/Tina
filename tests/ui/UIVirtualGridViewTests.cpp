#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <limits>
#include <memory>
#include <memory_resource>
#include <optional>
#include <string>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;
inline constexpr usize ContextNodeCapacity = 256;

class ObservingMemoryResource final : public std::pmr::memory_resource {
  public:
    [[nodiscard]] usize allocationCount() const noexcept
    {
        return allocationCount_;
    }

  private:
    void* do_allocate(usize bytes, usize alignment) override
    {
        void* storage = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        ++allocationCount_;
        return storage;
    }

    void do_deallocate(void* pointer, usize bytes, usize alignment) override
    {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(
        const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

    usize allocationCount_ = 0;
};

struct VirtualGridDataSource final {
    u64 count = 0;
    u64 failingIndex = (std::numeric_limits<u64>::max)();
    UI::UIVirtualGridViewItemKey keyBase = 0;
    std::string label = "Grid item";
    std::string secondary = "Texture2D";
    std::string status = "Ready";
    std::optional<UI::UIImageSource> preview{};
    std::optional<UI::UIImageSource> icon{};
    std::array<u64, 4> disabledIndices{
        (std::numeric_limits<u64>::max)(),
        (std::numeric_limits<u64>::max)(),
        (std::numeric_limits<u64>::max)(),
        (std::numeric_limits<u64>::max)(),
    };

    [[nodiscard]] bool isDisabled(u64 logicalIndex) const noexcept
    {
        return std::ranges::find(disabledIndices, logicalIndex) !=
               disabledIndices.end();
    }

    [[nodiscard]] UI::UIVirtualGridViewDataSource view() const noexcept
    {
        return {
            .state = this,
            .itemCount = [](const void* state) noexcept {
                return static_cast<const VirtualGridDataSource*>(state)->count;
            },
            .resolveItem = [](const void* state, u64 logicalIndex,
                              UI::UIVirtualGridViewItemDescriptor& output) noexcept {
                const auto& source =
                    *static_cast<const VirtualGridDataSource*>(state);
                if (logicalIndex >= source.count ||
                    logicalIndex == source.failingIndex)
                {
                    return false;
                }
                output = UI::UIVirtualGridViewItemDescriptor{
                    .key = source.keyBase + logicalIndex + 1,
                    .label = source.label,
                    .enabled = !source.isDisabled(logicalIndex),
                    .presentation = {
                        .secondaryLabel = source.secondary,
                        .statusLabel = source.status,
                        .status = UI::UIVirtualGridViewItemStatus::Ready,
                        .preview = source.preview,
                        .icon = source.icon,
                    },
                };
                return true;
            },
        };
    }
};

[[nodiscard]] Core::AssetId imageAssetId(u8 discriminator) noexcept
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(discriminator);
    return *Core::AssetId::fromBytes(bytes);
}

[[nodiscard]] UI::UIImageSource imageSource(u8 discriminator) noexcept
{
    return {
        .texture = imageAssetId(discriminator),
        .sourcePixels = {.width = 16, .height = 16},
        .texturePixelExtent = {.width = 16, .height = 16},
        .intrinsicLogicalSize = {.width = 16.0F, .height = 16.0F},
    };
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window, usize nodeCapacity,
    std::pmr::memory_resource& resource)
{
    auto result = UI::UIContext::Create(
        window,
        {
            .nodeCapacity = nodeCapacity,
            .rootCapacity = 1,
            .paintSnapshotCapacity = nodeCapacity * 3,
            .routePathCapacity = nodeCapacity,
            .textByteCapacity = 16'384,
        },
        resource);
    EXPECT_TRUE(result.has_value())
        << (result ? "" : result.error().message);
    return result ? std::move(*result) : nullptr;
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window, usize nodeCapacity)
{
    return createContext(
        window, nodeCapacity, *std::pmr::get_default_resource());
}

[[nodiscard]] UI::UILayoutStyle fixedSize(float width, float height) noexcept
{
    UI::UILayoutStyle style{};
    style.size.width = UI::UILayoutLength::Px(width);
    style.size.height = UI::UILayoutLength::Px(height);
    return style;
}

void assertOk(Core::Status status)
{
    ASSERT_TRUE(status.has_value())
        << (status ? "" : status.error().message);
}

[[nodiscard]] UI::UIPointerInputEvent pointerInput(
    Platform::WindowId window, UI::UIRoutedPointerEventKind kind, u64 sequence,
    UI::UILogicalPoint position, UI::UILogicalPoint delta = {}) noexcept
{
    return {
        .platformFrame = Platform::PlatformFrameId{sequence},
        .transitionOrdinal = 0,
        .sourceSequence = sequence,
        .window = window,
        .pointer = Platform::PrimaryPointerId,
        .kind = kind,
        .position = position,
        .delta = delta,
        .button = Platform::PointerButton::Primary,
    };
}

[[nodiscard]] const UI::UISemanticsEntry* findVirtualItem(
    UI::UICommittedSemanticsView view, u64 logicalIndex) noexcept
{
    for (const UI::UISemanticsEntry& entry : view.entries())
    {
        if (entry.role == UI::UISemanticsRole::ListItem &&
            entry.virtualItemIndex == logicalIndex)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UICommittedPaintEntry* findImagePaint(
    UI::UICommittedPaintView view, UI::UINodeId node) noexcept
{
    for (const UI::UICommittedPaintEntry& entry : view.entries())
    {
        if (entry.node == node &&
            entry.kind == UI::UICommittedPaintKind::Image)
        {
            return &entry;
        }
    }
    return nullptr;
}

class UIVirtualGridViewTest : public testing::Test {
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

TEST_F(UIVirtualGridViewTest,
       VirtualizesLargeDataSetWithFixedPoolAndOwnedInternalItems)
{
    constexpr u32 ItemCapacity = 10;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value()) << root.error().message;
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value()) << updater.error().message;
    VirtualGridDataSource source{.count = 100'000, .keyBase = 1'000};

    auto gridResult = updater->createElement(
        root->rootNodeId(), UI::makeVirtualGridViewElement(
                                {.materializedItemCapacity = ItemCapacity}));
    ASSERT_TRUE(gridResult.has_value()) << gridResult.error().message;
    const UI::UINodeId grid = *gridResult;
    assertOk(updater->setLayoutStyle(root->rootNodeId(), fixedSize(250.0F, 130.0F)));
    assertOk(updater->setLayoutStyle(grid, fixedSize(250.0F, 130.0F)));
    assertOk(updater->setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 40.0F,
            .columnGap = 10.0F,
            .rowGap = 10.0F,
            .overscanRows = 1,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater->setVirtualGridViewDataSource(grid, source.view()));
    EXPECT_EQ(context->liveNodeCount(), ItemCapacity + 2U);

    assertOk(context->publication().commitLayout({.width = 250.0F, .height = 130.0F}));
    UI::UIVirtualGridViewMetrics metrics =
        updater->virtualGridViewMetrics(grid).value();
    EXPECT_EQ(metrics.logicalItemCount, 100'000U);
    EXPECT_EQ(metrics.logicalRowCount, 50'000U);
    EXPECT_EQ(metrics.logicalColumnCount, 2U);
    EXPECT_EQ(metrics.visibleRowCount, 3U);
    EXPECT_EQ(metrics.materializedRowCount, 4U);
    EXPECT_EQ(metrics.materializedItemCount, 8U);
    EXPECT_EQ(metrics.materializedItemCapacity, ItemCapacity);
    EXPECT_FLOAT_EQ(metrics.itemWidth, 120.0F);
    EXPECT_FLOAT_EQ(metrics.contentSize.height, 2'499'990.0F);

    assertOk(updater->scrollVirtualGridViewToIndex(
        grid, 50'000, UI::UIVirtualGridViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 250.0F, .height = 130.0F}));
    metrics = updater->virtualGridViewMetrics(grid).value();
    EXPECT_EQ(metrics.firstVisibleRow, 25'000U);
    EXPECT_EQ(metrics.firstMaterializedRow, 24'999U);
    EXPECT_EQ(metrics.firstMaterializedIndex, 49'998U);
    EXPECT_EQ(metrics.materializedItemCount, ItemCapacity);
    EXPECT_EQ(context->liveNodeCount(), ItemCapacity + 2U);
    for (u32 ordinal = 0; ordinal < ItemCapacity; ++ordinal)
    {
        const auto node = updater->virtualGridViewMaterializedItemNode(grid, metrics.firstMaterializedIndex + ordinal);
        ASSERT_TRUE(node.has_value());
        EXPECT_TRUE(node->hasValue());
        const auto* visible = findVirtualItem(context->publication().committedSemantics(),
                                              metrics.firstMaterializedIndex + ordinal);
        if (visible != nullptr) { EXPECT_EQ(*node, visible->node); }
    }
    EXPECT_FALSE(updater->virtualGridViewMaterializedItemNode(grid, 49'997)->hasValue());
    EXPECT_FALSE(updater->virtualGridViewMaterializedItemNode(grid, 50'008)->hasValue());

    const UI::UISemanticsEntry* item =
        findVirtualItem(context->publication().committedSemantics(), 50'000);
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(item->virtualItemKey, 51'001U);
    EXPECT_EQ(item->name, "Grid item");
    EXPECT_EQ(item->valueText, "Texture2D");
    EXPECT_EQ(item->description, "Ready");

    const Core::Status rejected = updater->destroy(item->node);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->liveNodeCount(), ItemCapacity + 2U);
    assertOk(updater->destroy(grid));
    EXPECT_EQ(context->liveNodeCount(), 1U);
}

TEST_F(UIVirtualGridViewTest,
       SparseLastRowCanKeepResponsiveColumnWidthWithoutStretching)
{
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    VirtualGridDataSource source{.count = 1};
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = 4}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(),
                                    fixedSize(500.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(500.0F, 60.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 40.0F,
            .columnGap = 10.0F,
            .stretchLastRow = false,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));

    assertOk(context->publication().commitLayout({.width = 500.0F, .height = 60.0F}));
    const UI::UIVirtualGridViewMetrics metrics =
        updater.virtualGridViewMetrics(grid).value();
    EXPECT_EQ(metrics.logicalItemCount, 1U);
    EXPECT_EQ(metrics.logicalColumnCount, 4U);
    EXPECT_EQ(metrics.logicalRowCount, 1U);
    EXPECT_EQ(metrics.materializedItemCount, 1U);
    EXPECT_FLOAT_EQ(metrics.itemWidth, 117.5F);

    const UI::UISemanticsEntry* item =
        findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(item, nullptr);
    EXPECT_FLOAT_EQ(item->worldRect.width, 117.5F);
}

TEST_F(UIVirtualGridViewTest, RebindingByScrollCancelsPressEvenIfOriginalKeyReturns)
{
    constexpr UI::UILogicalSize viewport{220.0F, 120.0F};
    VirtualGridDataSource source{.count = 100'000};
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    const auto grid = updater.createElement(root.rootNodeId(),
        UI::makeVirtualGridViewElement({.materializedItemCapacity = 12})).value();
    assertOk(updater.setLayoutStyle(grid, fixedSize(viewport.width, viewport.height)));
    assertOk(updater.setVirtualGridViewStyle(grid, {.minimumItemWidth = 100.0F, .itemHeight = 40.0F,
                                                  .columnGap = 10.0F, .rowGap = 0.0F, .overscanRows = 0}));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout(viewport));
    const auto* first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    const auto slot = first->node;
    using Kind = UI::UIRoutedPointerEventKind;
    const auto route = [&](Kind kind, u64 sequence) {
        auto event = pointerInput(window, kind, sequence, {40.0F, 20.0F});
        event.pointer = 1;
        return context->input().routePointerInput(event);
    };
    ASSERT_TRUE(route(Kind::ButtonDown, 1));
    ASSERT_EQ(context->input().pointerCapture(1), slot);
    const auto allocations = context->statistics().pmrAllocationCount;
    for (const u64 index : {50'000U, 0U})
    {
        assertOk(updater.scrollVirtualGridViewToIndex(grid, index, UI::UIVirtualGridViewScrollAlignment::Start));
        assertOk(context->publication().commitLayout(viewport));
        const auto* current = findVirtualItem(context->publication().committedSemantics(), index);
        ASSERT_NE(current, nullptr);
        EXPECT_EQ(current->node, slot);
        EXPECT_FALSE(context->input().pointerCapture(1).hasValue());
    }
    ASSERT_TRUE(route(Kind::ButtonUp, 2));
    EXPECT_FALSE(updater.virtualGridViewSelection(grid)->hasValue());
    EXPECT_EQ(context->statistics().pmrAllocationCount, allocations);
}

TEST_F(UIVirtualGridViewTest,
       PointerWheelThumbAndTrackUseCommittedGridGeometry)
{
    constexpr u32 ItemCapacity = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    VirtualGridDataSource source{.count = 100};
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = ItemCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(220.0F, 120.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(220.0F, 120.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 40.0F,
            .columnGap = 10.0F,
            .rowGap = 0.0F,
            .overscanRows = 1,
            .wheelStep = 40.0F,
        }));
    const UI::UIStraightSrgba8Color selectionColor{
        .red = 30, .green = 90, .blue = 150, .alpha = 255};
    assertOk(updater.setVirtualGridViewPaint(
        grid,
        {
            .scrollBar =
                {
                    .trackColor = UI::rgb(0x202830),
                    .thumbColor = UI::rgb(0x8090A0),
                    .draggingThumbColor = UI::rgb(0xE0A030),
                    .thickness = 10.0F,
                    .minThumbExtent = 24.0F,
                },
            .selectedItemBackgroundColor = selectionColor,
            .hoveredSelectedItemBackgroundColor = selectionColor,
            .focusedSelectedItemBackgroundColor = selectionColor,
            .pressedSelectedItemBackgroundColor = selectionColor,
        }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));

    const UI::UISemanticsEntry* fourth =
        findVirtualItem(context->publication().committedSemantics(), 3);
    ASSERT_NE(fourth, nullptr);
    const UI::UILogicalPoint center{
        .x = fourth->worldRect.x + fourth->worldRect.width * 0.5F,
        .y = fourth->worldRect.y + fourth->worldRect.height * 0.5F,
    };
    auto down = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 1, center));
    ASSERT_TRUE(down.has_value()) << down.error().message;
    EXPECT_TRUE(down->consumed);
    auto up = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 2, center));
    ASSERT_TRUE(up.has_value()) << up.error().message;
    EXPECT_TRUE(up->consumed);
    EXPECT_EQ(context->input().defaultActionFocus(), grid);
    EXPECT_EQ(updater.virtualGridViewSelection(grid).value(),
              (UI::UIVirtualGridViewSelection{
                  .key = 4,
                  .logicalIndex = 3,
                  .logicalRow = 1,
                  .logicalColumn = 1,
              }));

    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    const UI::UISemanticsEntry* selected =
        findVirtualItem(context->publication().committedSemantics(), 3);
    ASSERT_NE(selected, nullptr);
    EXPECT_TRUE(selected->selected);
    EXPECT_TRUE(selected->focused);
    bool foundSelectionPaint = false;
    for (const UI::UICommittedPaintEntry& entry :
         context->publication().committedPaint().entries())
    {
        foundSelectionPaint = foundSelectionPaint ||
                              (entry.node == selected->node &&
                               entry.solidFill == UI::premultiply(selectionColor));
    }
    EXPECT_TRUE(foundSelectionPaint);

    auto wheel = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::Wheel, 3,
        {.x = 100.0F, .y = 60.0F}, {.x = 0.0F, .y = -1.0F}));
    ASSERT_TRUE(wheel.has_value()) << wheel.error().message;
    EXPECT_TRUE(wheel->consumed);
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    EXPECT_FLOAT_EQ(
        updater.virtualGridViewMetrics(grid).value().scrollOffset, 40.0F);

    assertOk(updater.scrollVirtualGridViewToIndex(
        grid, 0, UI::UIVirtualGridViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    auto trackDown = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 4,
        {.x = 215.0F, .y = 80.0F}));
    ASSERT_TRUE(trackDown.has_value()) << trackDown.error().message;
    EXPECT_TRUE(trackDown->consumed);
    static_cast<void>(context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 5,
        {.x = 215.0F, .y = 80.0F})));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    EXPECT_GT(updater.virtualGridViewMetrics(grid).value().scrollOffset, 0.0F);

    assertOk(updater.scrollVirtualGridViewToIndex(
        grid, 0, UI::UIVirtualGridViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    auto thumbDown = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 6,
        {.x = 215.0F, .y = 12.0F}));
    ASSERT_TRUE(thumbDown.has_value()) << thumbDown.error().message;
    EXPECT_TRUE(thumbDown->consumed);
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), grid);
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(
                    window, UI::UIRoutedPointerEventKind::Move, 7,
                    {.x = 215.0F, .y = 90.0F}))
                    .has_value());
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(
                    window, UI::UIRoutedPointerEventKind::ButtonUp, 8,
                    {.x = 215.0F, .y = 90.0F}))
                    .has_value());
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 120.0F}));
    EXPECT_GT(updater.virtualGridViewMetrics(grid).value().scrollOffset, 0.0F);
}

TEST_F(UIVirtualGridViewTest,
       CommandsPreserveNavigationAxisSkipDisabledItemsAndValidateActivation)
{
    constexpr u32 ItemCapacity = 15;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    VirtualGridDataSource source{.count = 30, .keyBase = 100};
    source.disabledIndices[0] = 1;
    source.disabledIndices[1] = 5;
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = ItemCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(320.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(320.0F, 100.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 20.0F,
            .columnGap = 10.0F,
            .rowGap = 0.0F,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 320.0F, .height = 100.0F}));
    assertOk(context->input().requestFocus(grid));

    auto first = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::NextItem, true);
    ASSERT_TRUE(first.has_value()) << first.error().message;
    EXPECT_TRUE(first->changed);
    EXPECT_EQ(first->selection.logicalIndex, 0U);
    auto repeated = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::NextItem, true);
    ASSERT_TRUE(repeated.has_value());
    EXPECT_TRUE(repeated->consumed);
    EXPECT_FALSE(repeated->changed);
    EXPECT_TRUE(context->input().routeVirtualGridViewCommand(
                    UI::UIVirtualGridViewCommand::NextItem, false)
                    ->consumed);

    auto next = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::NextItem, true);
    ASSERT_TRUE(next.has_value()) << next.error().message;
    EXPECT_EQ(next->selection.logicalIndex, 2U);
    EXPECT_TRUE(context->input().routeVirtualGridViewCommand(
                    UI::UIVirtualGridViewCommand::NextItem, false)
                    ->consumed);

    auto nextRow = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::NextRow, true);
    ASSERT_TRUE(nextRow.has_value()) << nextRow.error().message;
    EXPECT_EQ(nextRow->selection.logicalIndex, 8U);
    EXPECT_EQ(nextRow->selection.logicalRow, 2U);
    EXPECT_EQ(nextRow->selection.logicalColumn, 2U);
    EXPECT_TRUE(context->input().routeVirtualGridViewCommand(
                    UI::UIVirtualGridViewCommand::NextRow, false)
                    ->consumed);

    auto activate = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::Activate, true);
    ASSERT_TRUE(activate.has_value()) << activate.error().message;
    EXPECT_TRUE(activate->activated);
    EXPECT_TRUE(context->input().routeVirtualGridViewCommand(
                    UI::UIVirtualGridViewCommand::Activate, false)
                    ->consumed);

    source.disabledIndices[2] = 8;
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    activate = context->input().routeVirtualGridViewCommand(
        UI::UIVirtualGridViewCommand::Activate, true);
    ASSERT_TRUE(activate.has_value()) << activate.error().message;
    EXPECT_FALSE(activate->activated);
    EXPECT_TRUE(context->input().routeVirtualGridViewCommand(
                    UI::UIVirtualGridViewCommand::Activate, false)
                    ->consumed);
}

TEST_F(UIVirtualGridViewTest,
       FailedBindingAndPoolOverflowPreserveCommittedSnapshots)
{
    constexpr u32 ItemCapacity = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    VirtualGridDataSource source{.count = 40, .label = "Old"};
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = ItemCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(220.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(220.0F, 60.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 20.0F,
            .columnGap = 10.0F,
            .rowGap = 0.0F,
            .overscanRows = 1,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));

    const UI::UIVirtualGridViewMetrics committedMetrics =
        updater.virtualGridViewMetrics(grid).value();
    const u64 committedLayoutRevision =
        context->publication().committedLayout().layoutRevision();
    const u64 committedSemanticsRevision =
        context->publication().committedSemantics().semanticsRevision();
    ASSERT_NE(findVirtualItem(context->publication().committedSemantics(), 0), nullptr);
    EXPECT_EQ(findVirtualItem(context->publication().committedSemantics(), 0)->name, "Old");

    source.label = "New";
    source.failingIndex = 2;
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    const Core::Status sourceFailure =
        context->publication().commitLayout({.width = 220.0F, .height = 60.0F});
    ASSERT_FALSE(sourceFailure.has_value());
    EXPECT_EQ(sourceFailure.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(),
              committedLayoutRevision);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(),
              committedSemanticsRevision);
    EXPECT_EQ(updater.virtualGridViewMetrics(grid).value(), committedMetrics);
    EXPECT_EQ(findVirtualItem(context->publication().committedSemantics(), 0)->name, "Old");

    source.failingIndex = (std::numeric_limits<u64>::max)();
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));
    EXPECT_EQ(findVirtualItem(context->publication().committedSemantics(), 0)->name, "New");
    const UI::UIVirtualGridViewMetrics recoveredMetrics =
        updater.virtualGridViewMetrics(grid).value();
    const u64 recoveredRevision = context->publication().committedLayout().layoutRevision();

    UI::UIVirtualGridViewStyle overflowStyle =
        updater.virtualGridViewStyle(grid).value();
    overflowStyle.overscanRows = 4;
    assertOk(updater.setVirtualGridViewStyle(grid, overflowStyle));
    const Core::Status poolOverflow =
        context->publication().commitLayout({.width = 220.0F, .height = 60.0F});
    ASSERT_FALSE(poolOverflow.has_value());
    EXPECT_EQ(poolOverflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), recoveredRevision);
    EXPECT_EQ(updater.virtualGridViewMetrics(grid).value(), recoveredMetrics);
}

TEST_F(UIVirtualGridViewTest,
       PreviewWinsIconAndFailedCandidatePreservesCommittedPresentation)
{
    VirtualGridDataSource source{
        .count = 4,
        .label = "Old item",
        .secondary = "Old type",
        .status = "Old status",
        .preview = imageSource(0x11),
        .icon = imageSource(0x22),
    };
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = 4}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(),
                                    fixedSize(220.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(220.0F, 60.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 20.0F,
            .columnGap = 10.0F,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    const UI::UIStraightSrgba8Color selectionColor{
        .red = 17, .green = 91, .blue = 63, .alpha = 255};
    assertOk(updater.setVirtualGridViewPaint(
        grid,
        {
            .selectedItemBackgroundColor = selectionColor,
            .hoveredSelectedItemBackgroundColor = selectionColor,
            .focusedSelectedItemBackgroundColor = selectionColor,
            .pressedSelectedItemBackgroundColor = selectionColor,
        }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));

    const UI::UISemanticsEntry* first =
        findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    const UI::UILogicalPoint firstCenter{
        .x = first->worldRect.x + first->worldRect.width * 0.5F,
        .y = first->worldRect.y + first->worldRect.height * 0.5F,
    };
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(
                    window, UI::UIRoutedPointerEventKind::ButtonDown, 1,
                    firstCenter))
                    .has_value());
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(
                    window, UI::UIRoutedPointerEventKind::ButtonUp, 2,
                    firstCenter))
                    .has_value());
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));
    first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    const UI::UINodeId firstNode = first->node;
    const UI::UICommittedPaintEntry* firstImage =
        findImagePaint(context->publication().committedPaint(), firstNode);
    ASSERT_NE(firstImage, nullptr);
    EXPECT_EQ(firstImage->imageSource.texture, imageAssetId(0x11));
    const UI::UICommittedPaintEntry* selectionPaint = nullptr;
    for (const UI::UICommittedPaintEntry& entry :
         context->publication().committedPaint().entries())
    {
        if (entry.node == firstNode &&
            entry.solidFill == UI::premultiply(selectionColor))
        {
            selectionPaint = &entry;
            break;
        }
    }
    ASSERT_NE(selectionPaint, nullptr);
    EXPECT_LT(selectionPaint->paintOrdinal, firstImage->paintOrdinal);
    EXPECT_EQ(first->name, "Old item");
    EXPECT_EQ(first->valueText, "Old type");
    EXPECT_EQ(first->description, "Old status");
    const u64 committedLayoutRevision =
        context->publication().committedLayout().layoutRevision();
    const u64 committedPaintRevision =
        context->publication().committedPaint().paintRevision();
    const u64 committedSemanticsRevision =
        context->publication().committedSemantics().semanticsRevision();

    source.label = "Candidate item";
    source.secondary = "Candidate type";
    source.status = "Candidate status";
    source.preview = imageSource(0x33);
    source.failingIndex = 1;
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    const Core::Status rejected =
        context->publication().commitLayout({.width = 220.0F, .height = 60.0F});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(),
              committedLayoutRevision);
    EXPECT_EQ(context->publication().committedPaint().paintRevision(),
              committedPaintRevision);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(),
              committedSemanticsRevision);
    first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->node, firstNode);
    EXPECT_EQ(first->name, "Old item");
    EXPECT_EQ(first->valueText, "Old type");
    EXPECT_EQ(first->description, "Old status");
    firstImage = findImagePaint(context->publication().committedPaint(), firstNode);
    ASSERT_NE(firstImage, nullptr);
    EXPECT_EQ(firstImage->imageSource.texture, imageAssetId(0x11));

    source.failingIndex = (std::numeric_limits<u64>::max)();
    source.preview.reset();
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));
    first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->name, "Candidate item");
    EXPECT_EQ(first->valueText, "Candidate type");
    EXPECT_EQ(first->description, "Candidate status");
    firstImage = findImagePaint(context->publication().committedPaint(), first->node);
    ASSERT_NE(firstImage, nullptr);
    EXPECT_EQ(firstImage->imageSource.texture, imageAssetId(0x22));

    source.preview = imageSource(0x44);
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));
    first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    firstImage = findImagePaint(context->publication().committedPaint(), first->node);
    ASSERT_NE(firstImage, nullptr);
    EXPECT_EQ(firstImage->imageSource.texture, imageAssetId(0x44));
}

TEST_F(UIVirtualGridViewTest, PresentationRejectsInvalidUtf8WithoutPublishing)
{
    VirtualGridDataSource source{.count = 4};
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement({.materializedItemCapacity = 4}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(220.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(220.0F, 60.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid, {.minimumItemWidth = 100.0F, .itemHeight = 20.0F,
               .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden}));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 60.0F}));
    const u64 revision = context->publication().committedSemantics().semanticsRevision();

    source.secondary.assign("\xFF", 1);
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    const Core::Status rejected = context->publication().commitLayout({.width = 220.0F, .height = 60.0F});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidText);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(), revision);
}

TEST_F(UIVirtualGridViewTest,
       WheelAndCommitDoNotGrowContextStorageAfterWarmup)
{
    constexpr u32 ItemCapacity = 10;
    ObservingMemoryResource resource;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    VirtualGridDataSource source{.count = 1'000};
    const UI::UINodeId grid = *updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement(
                               {.materializedItemCapacity = ItemCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(220.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(220.0F, 100.0F)));
    assertOk(updater.setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 100.0F,
            .itemHeight = 40.0F,
            .columnGap = 10.0F,
            .rowGap = 0.0F,
            .overscanRows = 1,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
            .wheelStep = 40.0F,
    }));
    assertOk(updater.setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 100.0F}));
    assertOk(updater.scrollVirtualGridViewToIndex(
        grid, 20, UI::UIVirtualGridViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 220.0F, .height = 100.0F}));
    const usize allocationCount = resource.allocationCount();

    for (u64 routeIndex = 0; routeIndex < 100; ++routeIndex)
    {
        const float wheelDelta = routeIndex % 2 == 0 ? -1.0F : 1.0F;
        auto routed = context->input().routePointerInput(pointerInput(
            window, UI::UIRoutedPointerEventKind::Wheel, routeIndex + 1,
            {.x = 100.0F, .y = 50.0F}, {.x = 0.0F, .y = wheelDelta}));
        ASSERT_TRUE(routed.has_value()) << routed.error().message;
        EXPECT_TRUE(routed->consumed);
        assertOk(context->publication().commitLayout({.width = 220.0F, .height = 100.0F}));
    }
    EXPECT_EQ(resource.allocationCount(), allocationCount);
}

TEST(UITilePaletteTest, ResolvesInsetSubAtlasAndRejectsPartialTilesAndInvalidMetadata)
{
    auto atlas = imageSource(3);
    atlas.texturePixelExtent = {128, 128};
    atlas.sourcePixels = {9, 19, 56, 39};
    const std::array<UI::UITilePaletteItem, 6> items{{{.accessibleName = "Ground"}}};
    UI::UITilePaletteConfig config{
        .atlas = atlas, .tilePixels = {16, 16},
        .margins = {.left = 1, .top = 2, .right = 3, .bottom = 2},
        .spacing = {2, 3}, .items = items,
    };
    const auto palette = UI::UITilePalette::Create(config);
    ASSERT_TRUE(palette.has_value()) << palette.error().message;
    EXPECT_EQ(palette->columns(), 3U);
    EXPECT_EQ(palette->rows(), 2U);
    EXPECT_EQ(palette->tileCount(), 6U);
    EXPECT_EQ(palette->tileForKey(1)->item.accessibleName, "Ground");
    const auto tile = palette->tileAt(2, 1);
    ASSERT_TRUE(tile.has_value());
    EXPECT_EQ(tile->key, 6U);
    EXPECT_EQ(tile->image.sourcePixels, (UI::UIImagePixelRect{46, 40, 16, 16}));
    EXPECT_EQ(tile->image.texture, atlas.texture);
    EXPECT_EQ(tile->image.texturePixelExtent, atlas.texturePixelExtent);
    EXPECT_FALSE(palette->tileAt(3, 0));
    EXPECT_FALSE(palette->tileAt(0, 2));
    EXPECT_FALSE(palette->tileForKey(0));
    EXPECT_FALSE(palette->tileForKey(7));
    const auto source = palette->dataSource();
    UI::UIVirtualGridViewItemDescriptor output{};
    EXPECT_FALSE(source.resolveItem(source.state, 6, output));
    config.items = config.items.first(5);
    EXPECT_FALSE(UI::UITilePalette::Create(config));
    config.items = {};
    config.tilePixels.width = 0;
    EXPECT_FALSE(UI::UITilePalette::Create(config));
    config.tilePixels.width = 16;
    --config.atlas.sourcePixels.width;
    EXPECT_FALSE(UI::UITilePalette::Create(config));
    ++config.atlas.sourcePixels.width;
    config.margins.right = (std::numeric_limits<u32>::max)();
    EXPECT_FALSE(UI::UITilePalette::Create(config));
    config.margins.right = 3;
    config.atlas.sourcePixels.x = 100;
    EXPECT_FALSE(UI::UITilePalette::Create(config));
}

TEST(UITilePaletteTest, LargeAtlasUsesWideRowMajorKeysWithoutPerTileStorage)
{
    auto atlas = imageSource(9);
    atlas.texturePixelExtent = {131'072, 131'072};
    atlas.sourcePixels = {0, 0, 131'072, 131'072};
    auto palette = UI::UITilePalette::Create({.atlas = atlas, .tilePixels = {1, 1}});
    ASSERT_TRUE(palette.has_value());
    EXPECT_EQ(palette->tileCount(), u64{1} << 34);
    const auto tile = palette->tileForKey(palette->tileCount());
    ASSERT_TRUE(tile.has_value());
    EXPECT_EQ(tile->image.sourcePixels, (UI::UIImagePixelRect{131'071, 131'071, 1, 1}));
    ASSERT_TRUE(palette->setStampAnchor(palette->tileCount()));
    const auto stamp = palette->stampForKey(1);
    ASSERT_TRUE(stamp);
    EXPECT_EQ(stamp->columns(), 131'072U);
    EXPECT_EQ(stamp->rows(), 131'072U);
    EXPECT_EQ(stamp->keyAt(131'071, 131'071), palette->tileCount());
    EXPECT_TRUE(stamp->contains(palette->tileCount()));
    EXPECT_FALSE(stamp->contains(0));
    EXPECT_FALSE(stamp->contains((std::numeric_limits<u64>::max)()));
    EXPECT_FALSE(stamp->keyAt(131'072, 0));
    EXPECT_FALSE(stamp->keyAt(0, 131'072));
}

TEST_F(UIVirtualGridViewTest, TilePaletteSkipsDisabledCellsAndKeepsAtlasKeyAcrossReflow)
{
    auto atlas = imageSource(7);
    atlas.sourcePixels = {0, 0, 48, 32};
    atlas.texturePixelExtent = {48, 32};
    const std::array<UI::UITilePaletteItem, 6> items{{
        {.accessibleName = "Ground"}, {.enabled = false}, {.accessibleName = "水面"},
    }};
    const auto palette = UI::UITilePalette::Create({.atlas = atlas, .tilePixels = {16, 16}, .items = items});
    ASSERT_TRUE(palette.has_value());
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    const auto grid = updater.createElement(
        root.rootNodeId(), UI::makeVirtualGridViewElement({.materializedItemCapacity = 6})).value();
    const auto sibling = updater.createElement(root.rootNodeId(),
        UI::makePanelElement(fixedSize(10.0F, 10.0F))).value();
    const UI::UILogicalSize viewport{100.0F, 100.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setVirtualGridViewStyle(grid, UI::UITilePalette::gridStyle(32.0F)));
    assertOk(updater.setVirtualGridViewDataSource(grid, palette->dataSource()));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(updater.virtualGridViewMetrics(grid)->logicalColumnCount, 3U);
    const auto* entry = findVirtualItem(context->publication().committedSemantics(), 2);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->name, "水面");
    const auto* image = findImagePaint(context->publication().committedPaint(), entry->node);
    ASSERT_NE(image, nullptr);
    EXPECT_EQ(image->imageSource.sourcePixels, (UI::UIImagePixelRect{32, 0, 16, 16}));
    EXPECT_EQ(image->imageSampling, UI::UIImageSampling::Nearest);
    EXPECT_FLOAT_EQ(image->worldRect.width, 28.0F);
    EXPECT_FLOAT_EQ(image->worldRect.height, 28.0F);
    const auto tileNode = entry->node;
    const auto tileRect = image->worldRect;
    assertOk(updater.setLayoutStyle(sibling, fixedSize(15.0F, 10.0F)));
    assertOk(context->publication().commitLayout(viewport));
    const auto* reused = findImagePaint(context->publication().committedPaint(), tileNode);
    ASSERT_NE(reused, nullptr);
    EXPECT_EQ(reused->worldRect, tileRect);
    assertOk(context->input().requestFocus(grid));
    using Command = UI::UIVirtualGridViewCommand;
    for (const auto action : {Command::NextItem, Command::NextItem, Command::Activate})
    {
        ASSERT_TRUE(context->input().routeVirtualGridViewCommand(action, true)->consumed);
        ASSERT_TRUE(context->input().routeVirtualGridViewCommand(action, false)->consumed);
    }
    assertOk(updater.setLayoutStyle(grid, fixedSize(66.0F, 100.0F)));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(updater.virtualGridViewMetrics(grid)->logicalColumnCount, 2U);
    const auto selection = updater.virtualGridViewSelection(grid).value();
    EXPECT_EQ(selection.key, 3U);
    EXPECT_EQ(selection.logicalRow, 1U);
    EXPECT_EQ(selection.logicalColumn, 0U);
    const auto activation = updater.takeVirtualGridViewActivation(grid).value();
    EXPECT_EQ(activation.logicalColumn, 2U);
    EXPECT_EQ(activation.key, selection.key);
    EXPECT_FALSE(updater.takeVirtualGridViewActivation(grid)->hasValue());
    const auto tile = palette->tileForKey(activation.key);
    ASSERT_TRUE(tile.has_value());
    EXPECT_EQ(tile->column, 2U);
    EXPECT_EQ(tile->row, 0U);
    assertOk(updater.clearVirtualGridViewDataSource(grid));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(context->statistics().activeImageContentCount, 0U);
    EXPECT_FALSE(updater.virtualGridViewSelection(grid)->hasValue());
}

TEST_F(UIVirtualGridViewTest, TileStampUsesAtlasCoordinatesAndKeepsOnlyThePrimaryItemFocused)
{
    auto atlas = imageSource(8);
    atlas.sourcePixels = {0, 0, 64, 48};
    atlas.texturePixelExtent = {64, 48};
    std::array<UI::UITilePaletteItem, 12> items{};
    items[5].enabled = false;
    auto palette = UI::UITilePalette::Create({.atlas = atlas, .tilePixels = {16, 16}, .items = items});
    ASSERT_TRUE(palette);
    ASSERT_TRUE(palette->setStampAnchor(11));
    EXPECT_FALSE(palette->setStampAnchor(0));
    EXPECT_FALSE(palette->setStampAnchor(6));
    EXPECT_FALSE(palette->setStampAnchor(13));
    EXPECT_FALSE(palette->stampForKey(6));
    EXPECT_FALSE(palette->stampForKey(13));
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot().value();
    auto updater = context->authoring().treeUpdater(root).value();
    const auto grid = updater.createElement(root.rootNodeId(),
        UI::makeVirtualGridViewElement({.materializedItemCapacity = 12})).value();
    constexpr UI::UILogicalSize viewport{134.0F, 134.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(134.0F, 134.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(134.0F, 134.0F)));
    assertOk(updater.setVirtualGridViewStyle(grid, UI::UITilePalette::gridStyle(32.0F)));
    const auto selected = UI::rgb(0x376FAC);
    assertOk(updater.setVirtualGridViewPaint(grid, {.selectedItemBackgroundColor = selected}));
    assertOk(updater.setVirtualGridViewDataSource(grid, palette->dataSource()));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto initialAllocations = context->statistics().pmrAllocationCount;
    EXPECT_FALSE(updater.setVirtualGridViewSelectedIndex(grid, 5));
    ASSERT_EQ(updater.virtualGridViewMetrics(grid).value().logicalColumnCount, 4U);
    const auto* target = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(target, nullptr);
    EXPECT_EQ(target->name, "Item 2");
    const UI::UILogicalPoint point{target->worldRect.x + 10.0F, target->worldRect.y + 10.0F};
    for (const auto kind : {UI::UIRoutedPointerEventKind::ButtonDown, UI::UIRoutedPointerEventKind::ButtonUp})
    {
        const auto routed = context->input().routePointerInput(pointerInput(
            window, kind, kind == UI::UIRoutedPointerEventKind::ButtonDown ? 1 : 2, point));
        ASSERT_TRUE(routed);
        ASSERT_TRUE(routed->consumed);
    }
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto stamp = palette->stampForKey(updater.virtualGridViewSelection(grid).value().key);
    ASSERT_TRUE(stamp);
    EXPECT_EQ(stamp->firstColumn(), 1U);
    EXPECT_EQ(stamp->firstRow(), 0U);
    EXPECT_EQ(stamp->columns(), 2U);
    EXPECT_EQ(stamp->rows(), 3U);
    EXPECT_EQ(stamp->keyAt(0, 0), 2U);
    EXPECT_FALSE(stamp->keyAt(0, 1));
    EXPECT_EQ(stamp->keyAt(1, 1), 7U);
    EXPECT_EQ(stamp->keyAt(0, 2), 10U);
    EXPECT_EQ(stamp->keyAt(1, 2), 11U);
    EXPECT_FALSE(stamp->keyAt(2, 0));
    EXPECT_FALSE(stamp->contains(6));
    EXPECT_FALSE(stamp->contains((std::numeric_limits<u64>::max)()));
    const auto expectSelection = [&](u64 primary, std::initializer_list<u64> keys) {
        const auto semantics = context->publication().committedSemantics();
        const auto paint = context->publication().committedPaint();
        for (u64 key = 1; key <= 12; ++key)
        {
            const auto* entry = findVirtualItem(semantics, key - 1);
            ASSERT_NE(entry, nullptr);
            const bool member = std::ranges::find(keys, key) != keys.end();
            EXPECT_EQ(entry->selected, member) << key;
            EXPECT_EQ(entry->focused, key == primary) << key;
            const bool highlighted = std::ranges::any_of(paint.entries(), [&](const auto& part) {
                return part.node == entry->node && part.solidFill == UI::premultiply(selected);
            });
            EXPECT_EQ(highlighted, member) << key;
        }
    };
    expectSelection(2, {2, 3, 7, 10, 11});
    assertOk(updater.setLayoutStyle(grid, fixedSize(100.0F, 134.0F)));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    EXPECT_EQ(updater.virtualGridViewMetrics(grid).value().logicalColumnCount, 3U);
    expectSelection(2, {2, 3, 7, 10, 11});
    using Command = UI::UIVirtualGridViewCommand;
    for (const auto command : {Command::NextItem, Command::Activate})
    {
        ASSERT_TRUE(context->input().routeVirtualGridViewCommand(command, true).value().consumed);
        ASSERT_TRUE(context->input().routeVirtualGridViewCommand(command, false).value().consumed);
    }
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    EXPECT_EQ(updater.takeVirtualGridViewActivation(grid).value().key, 3U);
    expectSelection(3, {3, 7, 11});
    palette->clearStampAnchor();
    assertOk(updater.invalidateVirtualGridViewItems(grid));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    expectSelection(3, {3});
    EXPECT_EQ(palette->stampForKey(3).value().rows(), 1U);
    EXPECT_EQ(stamp->keyAt(1, 2), 11U);
    EXPECT_EQ(context->statistics().pmrAllocationCount, initialAllocations);
}

TEST_F(UIVirtualGridViewTest, CardItemCaptionsCenterUnderTheThumbnail)
{
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = context->authoring().rootBuilder().createRoot();
    ASSERT_TRUE(root.has_value()) << root.error().message;
    auto updater = context->authoring().treeUpdater(*root);
    ASSERT_TRUE(updater.has_value()) << updater.error().message;
    VirtualGridDataSource source{
        .count = 1,
        .label = "Sprite",
        .preview = imageSource(1),
    };
    const UI::UINodeId grid = *updater->createElement(
        root->rootNodeId(),
        UI::makeVirtualGridViewElement({.materializedItemCapacity = 4}));
    assertOk(updater->setLayoutStyle(root->rootNodeId(), fixedSize(160.0F, 100.0F)));
    assertOk(updater->setLayoutStyle(grid, fixedSize(160.0F, 100.0F)));
    assertOk(updater->setVirtualGridViewStyle(
        grid,
        {
            .minimumItemWidth = 140.0F,
            .itemHeight = 84.0F,
            .columnGap = 8.0F,
            .rowGap = 8.0F,
            .stretchLastRow = false,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater->setVirtualGridViewDataSource(grid, source.view()));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 100.0F}));

    const UI::UISemanticsEntry* item =
        findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(item, nullptr);
    float minGlyphX = 1.0e9F;
    float maxGlyphX = -1.0e9F;
    usize glyphCount = 0;
    for (const UI::UICommittedPaintEntry& paint :
         context->publication().committedPaint().entries())
    {
        if (paint.node != item->node ||
            paint.kind != UI::UICommittedPaintKind::Glyph)
        {
            continue;
        }
        minGlyphX = (std::min)(minGlyphX, paint.worldRect.x);
        maxGlyphX = (std::max)(maxGlyphX, paint.worldRect.x + paint.worldRect.width);
        ++glyphCount;
    }
    ASSERT_GT(glyphCount, 0U);
    const float textCenter = (minGlyphX + maxGlyphX) * 0.5F;
    const float itemCenter = item->worldRect.x + item->worldRect.width * 0.5F;
    EXPECT_NEAR(textCenter, itemCenter, 1.0F);
}

} // namespace
} // namespace Tina::Tests
