#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <memory_resource>
#include <string>
#include <utility>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;
inline constexpr usize ContextNodeCapacity = 256;

class ObservingMemoryResource final : public std::pmr::memory_resource {
  public:
    [[nodiscard]] usize allocationCount() const noexcept
    {
        return m_allocationCount;
    }

  private:
    void* do_allocate(usize bytes, usize alignment) override
    {
        void* storage = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        ++m_allocationCount;
        return storage;
    }

    void do_deallocate(void* pointer, usize bytes, usize alignment) override
    {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

    usize m_allocationCount = 0;
};

struct ListDataSource final {
    u64 count = 0;
    u64 disabledIndex = (std::numeric_limits<u64>::max)();
    u64 failingIndex = (std::numeric_limits<u64>::max)();
    UI::UIListViewItemKey keyBase = 0;
    std::string label = "Virtual row";
    mutable u64 countQueries = 0;
    std::optional<UI::UIImageSource> icon{};
    u64 iconIndex = 0;

    [[nodiscard]] UI::UIListViewDataSource view() const noexcept
    {
        return UI::UIListViewDataSource{
            .state = this,
            .itemCount = [](const void* state) noexcept {
                const auto* source = static_cast<const ListDataSource*>(state);
                ++source->countQueries;
                return source->count;
            },
            .resolveItem = [](const void* state, u64 logicalIndex,
                              UI::UIListViewItemDescriptor& output) noexcept {
                const auto& source = *static_cast<const ListDataSource*>(state);
                if (logicalIndex >= source.count || logicalIndex == source.failingIndex)
                {
                    return false;
                }
                output = UI::UIListViewItemDescriptor{
                    .key = source.keyBase + logicalIndex + 1,
                    .label = source.label,
                    .enabled = logicalIndex != source.disabledIndex,
                    .icon = logicalIndex == source.iconIndex ? source.icon : std::nullopt,
                };
                return true;
            },
        };
    }
};

[[nodiscard]] std::unique_ptr<UI::UIContext>
createContext(Platform::WindowId window, usize nodeCapacity, std::pmr::memory_resource& resource,
              bool applyDefaultProductChrome = false)
{
    auto result = UI::UIContext::Create(window,
                                        {
                                            .nodeCapacity = nodeCapacity,
                                            .rootCapacity = 1,
                                            .routePathCapacity = nodeCapacity,
                                            .textByteCapacity = 4096,
                                            .applyDefaultProductChrome = applyDefaultProductChrome,
                                        },
                                        resource);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : nullptr;
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(Platform::WindowId window, usize nodeCapacity)
{
    return createContext(window, nodeCapacity, *std::pmr::get_default_resource());
}

[[nodiscard]] std::unique_ptr<UI::UIContext> createProductContext(Platform::WindowId window,
                                                                  usize nodeCapacity)
{
    return createContext(window, nodeCapacity, *std::pmr::get_default_resource(), true);
}

[[nodiscard]] UI::UIRootOwner createRoot(UI::UIContext& context)
{
    auto result = context.authoring().rootBuilder().createRoot();
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UIRootOwner{};
}

[[nodiscard]] UI::UITreeUpdater createUpdater(UI::UIContext& context, UI::UIRootOwner& root)
{
    auto result = context.authoring().treeUpdater(root);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UITreeUpdater{};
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
    ASSERT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

[[nodiscard]] UI::UIPointerInputEvent pointerInput(Platform::WindowId window, UI::UIRoutedPointerEventKind kind,
                                                   u64 sequence, UI::UILogicalPoint position,
                                                   UI::UILogicalPoint delta = {}) noexcept
{
    return UI::UIPointerInputEvent{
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

[[nodiscard]] const UI::UISemanticsEntry* findVirtualItem(UI::UICommittedSemanticsView view,
                                                          u64 logicalIndex) noexcept
{
    for (const UI::UISemanticsEntry& entry : view.entries())
    {
        if (entry.role == UI::UISemanticsRole::ListItem && entry.virtualItemIndex == logicalIndex)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UICommittedLayoutEntry* findLayoutEntry(UI::UICommittedLayoutView view,
                                                                 UI::UINodeId node) noexcept
{
    for (const UI::UICommittedLayoutEntry& entry : view.entries())
    {
        if (entry.node == node)
        {
            return &entry;
        }
    }
    return nullptr;
}

void expectContains(UI::UILogicalRect outer, UI::UILogicalRect inner)
{
    EXPECT_LE(outer.x, inner.x);
    EXPECT_LE(outer.y, inner.y);
    EXPECT_GE(outer.right(), inner.right());
    EXPECT_GE(outer.bottom(), inner.bottom());
}

class UIListViewTest : public testing::Test {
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

TEST_F(UIListViewTest, MultiSelectionUsesStableKeysAtomicRangesAndSinglePrimaryFocus)
{
    ObservingMemoryResource resource;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    ListDataSource data{.count = 100'000, .disabledIndex = 2, .keyBase = 1ULL << 34};
    UI::UIMultiSelection keys;
    auto source = data.view();
    source.multiSelection = &keys;
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    auto element = updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = 10},
                                                                                   fixedSize(240, 160)));
    ASSERT_TRUE(element);
    const auto list = *element;
    assertOk(updater.setListViewDataSource(list, source));
    assertOk(context->publication().commitLayout({240, 160}));
    assertOk(updater.requestFocus(list));
    const auto allocations = resource.allocationCount();
    assertOk(updater.setListViewSelectedIndex(list, 1));
    assertOk(updater.setListViewSelectedIndex(list, 4, UI::UISelectionMode::Range));
    ASSERT_EQ(keys.keys().size(), 3u);
    EXPECT_FALSE(keys.contains(data.keyBase + 3));
    EXPECT_EQ(keys.anchorKey(), data.keyBase + 2);
    assertOk(context->publication().commitLayout({240, 160}));
    const auto view = context->publication().committedSemantics();
    const auto* first = findVirtualItem(view, 1);
    const auto* last = findVirtualItem(view, 4);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(last, nullptr);
    EXPECT_TRUE(first->selected);
    EXPECT_FALSE(first->focused);
    EXPECT_TRUE(last->selected);
    EXPECT_TRUE(last->focused);
    EXPECT_EQ(resource.allocationCount(), allocations);
    EXPECT_FALSE(updater.setListViewSelectedIndex(list, 99'999, UI::UISelectionMode::Range));
    auto overflow = context->input().routeListViewCommand(UI::UIListViewCommand::LastItem, true,
                                                           UI::UISelectionMode::Range);
    ASSERT_TRUE(overflow) << overflow.error().message;
    EXPECT_TRUE(overflow->consumed);
    EXPECT_FALSE(overflow->changed);
    EXPECT_TRUE(context->input().routeListViewCommand(UI::UIListViewCommand::LastItem, false)->consumed);
    EXPECT_EQ(keys.keys().size(), 3u);
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, 4u);
    data.failingIndex = 7;
    EXPECT_FALSE(updater.setListViewSelectedIndex(list, 9, UI::UISelectionMode::AddRange));
    EXPECT_EQ(keys.keys().size(), 3u);
    EXPECT_FALSE(updater.setListViewSelectedIndex(list, 2));
    data.failingIndex = 200'000;
    auto press = pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 1, {62, 10});
    press.modifiers.control = true;
    ASSERT_TRUE(context->input().routePointerInput(press));
    press.kind = UI::UIRoutedPointerEventKind::ButtonUp;
    ++press.sourceSequence;
    ASSERT_TRUE(context->input().routePointerInput(press));
    EXPECT_EQ(keys.keys().size(), 4u);
    EXPECT_TRUE(keys.contains(data.keyBase + 1));
    assertOk(updater.setListViewSelectedIndex(list, 0, UI::UISelectionMode::Toggle));
    EXPECT_FALSE(keys.contains(data.keyBase + 1));
    --data.keyBase;
    assertOk(updater.invalidateListViewItems(list));
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, 5u);
    assertOk(updater.clearListViewSelection(list));
    EXPECT_TRUE(keys.keys().empty());
    assertOk(updater.setListViewSelectedIndex(list, 99'999));
    assertOk(context->publication().commitLayout({240, 160}));
    press.modifiers = {.shift = true};
    press.kind = UI::UIRoutedPointerEventKind::ButtonDown;
    ++press.sourceSequence;
    ASSERT_TRUE(context->input().routePointerInput(press));
    press.kind = UI::UIRoutedPointerEventKind::ButtonUp;
    ++press.sourceSequence;
    auto released = context->input().routePointerInput(press);
    ASSERT_TRUE(released) << released.error().message;
    EXPECT_TRUE(released->consumed);
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId));
    EXPECT_EQ(keys.keys().size(), 1u);
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, 99'999u);
}

TEST_F(UIListViewTest, AddRangeMergesInterleavedKeysAndRejectsDuplicateAdditionsAtomically)
{
    using Rows = std::array<u64, 9>;
    constexpr Rows rows{60, 20, 40, 10, 50, 30, 70, 80, 80};
    UI::UIMultiSelection keys;
    UI::UIListViewDataSource source{
        .state = &rows,
        .itemCount = [](const void* state) noexcept -> u64 { return static_cast<const Rows*>(state)->size(); },
        .resolveItem = [](const void* state, u64 index, UI::UIListViewItemDescriptor& item) noexcept {
            const auto& values = *static_cast<const Rows*>(state);
            if (index >= values.size()) return false;
            item = {.key = values[index], .label = "Row"};
            return true;
        },
        .multiSelection = &keys,
    };
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 10}, fixedSize(240, 160))).value();
    assertOk(updater.setListViewDataSource(list, source));
    for (u64 index : {2u, 0u, 1u})
        assertOk(updater.setListViewSelectedIndex(list, index, UI::UISelectionMode::Toggle));
    assertOk(updater.setListViewSelectedIndex(list, 6, UI::UISelectionMode::AddRange));
    constexpr std::array<u64, 7> expected{10, 20, 30, 40, 50, 60, 70};
    EXPECT_TRUE(std::ranges::equal(keys.keys(), expected));
    EXPECT_EQ(keys.anchorKey(), 20u);
    EXPECT_EQ(updater.listViewSelection(list)->key, 70u);

    // A fully overlapping range can still move the primary item.
    assertOk(updater.setListViewSelectedIndex(list, 3, UI::UISelectionMode::AddRange));
    EXPECT_EQ(updater.listViewSelection(list)->key, 10u);
    const auto duplicate = updater.setListViewSelectedIndex(list, 8, UI::UISelectionMode::AddRange);
    ASSERT_FALSE(duplicate);
    EXPECT_EQ(duplicate.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_TRUE(std::ranges::equal(keys.keys(), expected));
    EXPECT_EQ(keys.anchorKey(), 20u);
    EXPECT_EQ(updater.listViewSelection(list)->key, 10u);
}

TEST_F(UIListViewTest, AddRangeCountsOnlyNewKeysAgainstRemainingCapacity)
{
    ObservingMemoryResource resource;
    constexpr usize capacity = UI::UIMultiSelection::Capacity;
    ListDataSource data{.count = capacity + 1, .keyBase = 1ULL << 34};
    UI::UIMultiSelection keys;
    auto source = data.view();
    source.multiSelection = &keys;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 10}, fixedSize(240, 160))).value();
    assertOk(updater.setListViewDataSource(list, source));
    assertOk(context->publication().commitLayout({240, 160}));
    const auto allocations = resource.allocationCount();
    assertOk(updater.setListViewSelectedIndex(list, capacity - 2));
    assertOk(updater.setListViewSelectedIndex(list, 0, UI::UISelectionMode::Range));
    const auto append = [&](u64 index) {
        return updater.setListViewSelectedIndex(list, index, UI::UISelectionMode::AddRange);
    };
    const auto overflow = append(capacity);
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(keys.keys().size(), capacity - 1);
    EXPECT_FALSE(keys.contains(data.keyBase + capacity));
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, 0u);
    EXPECT_EQ(keys.anchorKey(), data.keyBase + capacity - 1);
    assertOk(append(capacity - 1));
    assertOk(append(0));
    ASSERT_EQ(keys.keys().size(), capacity);
    for (usize i = 0; i < capacity; ++i) EXPECT_EQ(keys.keys()[i], data.keyBase + i + 1);
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, 0u);
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UIListViewTest, ToggleMaintainsSortedKeysAndPreservesFullSelectionOnOverflow)
{
    ObservingMemoryResource resource;
    constexpr usize capacity = UI::UIMultiSelection::Capacity;
    ListDataSource data{.count = capacity + 1, .keyBase = 1ULL << 34};
    UI::UIMultiSelection keys;
    auto source = data.view();
    source.multiSelection = &keys;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 10}, fixedSize(240, 160))).value();
    assertOk(updater.setListViewDataSource(list, source));
    assertOk(context->publication().commitLayout({240, 160}));
    const auto allocations = resource.allocationCount();
    const auto toggle = [&](u64 index) {
        return updater.setListViewSelectedIndex(list, index, UI::UISelectionMode::Toggle);
    };
    // Insert at both ends and in the middle of the live prefix.
    for (usize i = 0; i < capacity; ++i)
        ASSERT_TRUE(toggle(i % 2 == 0 ? capacity - 1 - i / 2 : i / 2));
    const auto primary = updater.listViewSelection(list).value();
    const auto overflow = toggle(capacity);
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(updater.listViewSelection(list).value(), primary);
    EXPECT_EQ(keys.anchorKey(), primary.key);
    ASSERT_EQ(keys.keys().size(), capacity);
    for (usize i = 0; i < capacity; ++i) EXPECT_EQ(keys.keys()[i], data.keyBase + i + 1);

    assertOk(toggle(0));
    EXPECT_EQ(updater.listViewSelection(list).value(), primary);
    EXPECT_FALSE(keys.contains(data.keyBase + 1));
    assertOk(toggle(capacity));
    ASSERT_EQ(keys.keys().size(), capacity);
    EXPECT_EQ(keys.keys().back(), data.keyBase + capacity + 1);
    assertOk(toggle(capacity));
    EXPECT_EQ(updater.listViewSelection(list)->logicalIndex, capacity - 1);
    EXPECT_EQ(keys.anchorKey(), data.keyBase + capacity + 1);
    EXPECT_EQ(resource.allocationCount(), allocations);
}

TEST_F(UIListViewTest, VirtualizesOneHundredThousandItemsWithFixedNodePool)
{
    constexpr u32 RowCapacity = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 100'000, .keyBase = 1'000};

    auto listResult = updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    ASSERT_TRUE(listResult.has_value()) << listResult.error().message;
    const UI::UINodeId listView = *listResult;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setListViewStyle(listView, {
                                                        .rowHeight = 20.0F,
                                                        .overscanRows = 2,
                                                        .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                        .wheelStep = 20.0F,
                                                    }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    ASSERT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    UI::UIListViewMetrics metrics = updater.listViewMetrics(listView).value();
    EXPECT_EQ(metrics.logicalItemCount, 100'000U);
    EXPECT_EQ(metrics.firstVisibleIndex, 0U);
    EXPECT_EQ(metrics.visibleItemCount, 5U);
    EXPECT_EQ(metrics.firstMaterializedIndex, 0U);
    EXPECT_EQ(metrics.materializedItemCount, 7U);
    EXPECT_EQ(metrics.materializedItemCapacity, RowCapacity);
    EXPECT_EQ(metrics.viewportSize, (UI::UILogicalSize{.width = 90.0F, .height = 100.0F}));
    EXPECT_FLOAT_EQ(metrics.contentSize.height, 2'000'000.0F);
    EXPECT_FLOAT_EQ(metrics.maxScrollOffset, 1'999'900.0F);
    EXPECT_TRUE(metrics.verticalScrollBarVisible);

    assertOk(updater.scrollListViewToIndex(listView, 50'000, UI::UIListViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    metrics = updater.listViewMetrics(listView).value();
    EXPECT_EQ(metrics.firstVisibleIndex, 50'000U);
    EXPECT_EQ(metrics.firstMaterializedIndex, 49'998U);
    EXPECT_EQ(metrics.materializedItemCount, 9U);
    EXPECT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    const UI::UISemanticsEntry* row = findVirtualItem(context->publication().committedSemantics(), 50'000);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->virtualItemKey, 51'001U);
    EXPECT_EQ(row->role, UI::UISemanticsRole::ListItem);

    UI::UIAccessibilityTree accessibility;
    assertOk(accessibility.rebuildFrom(context->publication().committedSemantics()));
    const UI::UIAccessibilityNode* accessibleRow = accessibility.findNode(row->node);
    ASSERT_NE(accessibleRow, nullptr);
    EXPECT_EQ(accessibleRow->virtualItemKey, row->virtualItemKey);
    EXPECT_EQ(accessibleRow->virtualItemIndex, row->virtualItemIndex);
}

TEST_F(UIListViewTest, UnchangedLabelsReuseMetricsWithoutSuppressingKeyOrLabelChanges)
{
    ListDataSource source{.count = 100'000, .keyBase = 100};
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 12})).value();
    constexpr UI::UILogicalSize viewport{140.0F, 100.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(140.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(list, fixedSize(140.0F, 100.0F)));
    assertOk(updater.setListViewStyle(list, {.rowHeight = 20.0F, .overscanRows = 0}));
    assertOk(updater.setListViewDataSource(list, source.view()));
    assertOk(context->publication().commitLayout(viewport));
    const auto warm = context->statistics();
    EXPECT_EQ(warm.lastLayoutCollectionTextMeasureCount, 5U);
    source.countQueries = 0;
    source.keyBase = 200;
    source.disabledIndex = 0;
    assertOk(updater.invalidateListViewItems(list));
    assertOk(context->publication().commitLayout(viewport));
    const auto refreshed = context->statistics();
    EXPECT_EQ(source.countQueries, refreshed.lastLayoutPassCount);
    EXPECT_EQ(refreshed.lastLayoutCollectionTextMeasureCount, 0U);
    EXPECT_EQ(refreshed.lastLayoutCollectionTextReuseCount, 5U * refreshed.lastLayoutPassCount);
    EXPECT_EQ(refreshed.pmrAllocationCount, warm.pmrAllocationCount);
    const auto* row = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->virtualItemKey, 201U);
    EXPECT_FALSE(row->enabled);
    source.label = "Updated row";
    assertOk(updater.invalidateListViewItems(list));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(context->statistics().lastLayoutCollectionTextMeasureCount, 5U);
    const auto* updated = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(updated, nullptr);
    EXPECT_EQ(updated->name, "Updated row");
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(context->statistics().lastLayoutCollectionTextReuseCount, 0U);
}

TEST_F(UIListViewTest, FullPoolMovesTheOnlyIconAndRollsBackFailedRebinding)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = std::byte{1};
    ListDataSource source{.count = 2, .icon = UI::UIImageSource{
        .texture = *Core::AssetId::fromBytes(bytes), .sourcePixels = {0, 0, 16, 16},
        .texturePixelExtent = {16, 16}, .intrinsicLogicalSize = {16.0F, 16.0F}}, .iconIndex = 1};
    auto result = UI::UIContext::Create(window, {.nodeCapacity = 64, .rootCapacity = 1,
        .imageContentCapacity = 1, .applyDefaultProductChrome = false}, *std::pmr::get_default_resource());
    ASSERT_TRUE(result) << result.error().message;
    auto context = std::move(*result);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 2})).value();
    constexpr UI::UILogicalSize viewport{140.0F, 56.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(140.0F, 56.0F)));
    assertOk(updater.setLayoutStyle(list, fixedSize(140.0F, 56.0F)));
    EXPECT_FALSE(updater.setListViewStyle(list, {.iconGap = -1.0F}));
    assertOk(updater.setListViewDataSource(list, source.view()));
    assertOk(context->publication().commitLayout(viewport));
    const auto* firstEntry = findVirtualItem(context->publication().committedSemantics(), 0);
    const auto* secondEntry = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(firstEntry, nullptr);
    ASSERT_NE(secondEntry, nullptr);
    const auto first = firstEntry->node;
    const auto second = secondEntry->node;
    ASSERT_TRUE(updater.image(second));
    EXPECT_FALSE(updater.clearImage(second));
    EXPECT_FALSE(updater.setImageTint(second, UI::rgba8(255, 0, 0)));
    source.iconIndex = 0;
    source.failingIndex = 1;
    assertOk(updater.invalidateListViewItems(list));
    EXPECT_FALSE(context->publication().commitLayout(viewport));
    EXPECT_TRUE(updater.image(second));
    EXPECT_FALSE(updater.image(first));
    source.failingIndex = 99;
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_TRUE(updater.image(first));
    EXPECT_FALSE(updater.image(second));
    EXPECT_EQ(context->statistics().activeImageContentCount, 1U);
    source.count = 0;
    assertOk(updater.invalidateListViewItems(list));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(context->statistics().activeImageContentCount, 0U);
}

TEST_F(UIListViewTest, OnlyRebindingCollectionsCanGiveUpAnImageSlotAndFailureRestoresIt)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = std::byte{1};
    const UI::UIImageSource icon{
        .texture = *Core::AssetId::fromBytes(bytes), .sourcePixels = {0, 0, 16, 16},
        .texturePixelExtent = {16, 16}, .intrinsicLogicalSize = {16.0F, 16.0F}};
    const auto palette = UI::UITilePalette::Create({.atlas = icon, .tilePixels = {16, 16}});
    ASSERT_TRUE(palette);
    ListDataSource source{.count = 2};
    auto result = UI::UIContext::Create(window, {.nodeCapacity = 64, .rootCapacity = 1,
        .imageContentCapacity = 1, .applyDefaultProductChrome = false}, *std::pmr::get_default_resource());
    ASSERT_TRUE(result) << result.error().message;
    auto context = std::move(*result);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 2})).value();
    const auto grid = updater.createElement(root.rootNodeId(),
        UI::makeVirtualGridViewElement({.materializedItemCapacity = 1})).value();
    constexpr UI::UILogicalSize viewport{140.0F, 100.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(140.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(list, fixedSize(140.0F, 56.0F)));
    assertOk(updater.setLayoutStyle(grid, fixedSize(100.0F, 40.0F)));
    assertOk(updater.setListViewDataSource(list, source.view()));
    assertOk(updater.setVirtualGridViewStyle(grid, UI::UITilePalette::gridStyle(32.0F)));
    assertOk(updater.setVirtualGridViewDataSource(grid, palette->dataSource()));
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    const auto* entry = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->parent, list);
    const auto row = entry->node;
    const auto tile = updater.virtualGridViewMaterializedItemNode(grid, 0).value();
    ASSERT_TRUE(updater.image(tile));

    // Only the list has changed. Reusing the grid must keep its live tile.
    source.icon = icon;
    assertOk(updater.invalidateListViewItems(list));
    EXPECT_FALSE(context->publication().commitLayout(viewport));
    EXPECT_TRUE(updater.image(tile));
    EXPECT_FALSE(updater.image(row));

    // Both owners will rebind. An error after assigning the icon must still
    // preserve the previously published grid and roll back the borrowed slot.
    assertOk(updater.clearVirtualGridViewDataSource(grid));
    source.failingIndex = 1;
    EXPECT_FALSE(context->publication().commitLayout(viewport));
    EXPECT_EQ(updater.virtualGridViewMaterializedItemNode(grid, 0).value(), tile);
    EXPECT_TRUE(updater.image(tile));
    EXPECT_FALSE(updater.image(row));

    source.failingIndex = 99;
    ASSERT_TRUE(context->publication().commitLayout(viewport));
    EXPECT_TRUE(updater.image(row));
    EXPECT_FALSE(updater.image(tile));
    EXPECT_FALSE(updater.virtualGridViewMaterializedItemNode(grid, 0).value().hasValue());
    EXPECT_EQ(context->statistics().activeImageContentCount, 1U);
}

TEST_F(UIListViewTest, RebindingCancelsOnlyAfterPublicationAndSameKeyRefreshKeepsPress)
{
    constexpr UI::UILogicalSize viewport{140.0F, 20.0F};
    ListDataSource source{.count = 1, .label = "A"};
    auto context = UI::UIContext::Create(window, {.nodeCapacity = 8,
                                                  .rootCapacity = 1,
                                                  .paintSnapshotCapacity = 1,
                                                  .routePathCapacity = 8,
                                                  .routedPointerListenerCapacity = 1,
                                                  .textByteCapacity = 4096,
                                                  .applyDefaultProductChrome = false},
                                         *std::pmr::get_default_resource()).value();
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto list = updater.createElement(root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = 1})).value();
    assertOk(updater.setLayoutStyle(list, fixedSize(viewport.width, viewport.height)));
    assertOk(updater.setListViewStyle(list, {.rowHeight = 20.0F, .overscanRows = 0}));
    assertOk(updater.setListViewDataSource(list, source.view()));
    const auto commit = [&] { return context->publication().commitLayout(viewport); };
    const auto initial = commit();
    ASSERT_TRUE(initial.has_value()) << initial.error().message;
    ASSERT_EQ(context->publication().committedPaint().entries().size(), 1U);
    const auto* first = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(first, nullptr);
    const auto slot = first->node;
    using Kind = UI::UIRoutedPointerEventKind;
    int cancels = 0;
    auto listener = context->input().addRoutedPointerListener(
        {.node = list, .kind = Kind::PointerCancel, .phases = UI::UIEventPhaseMask::Bubble},
        UI::UIRoutedPointerCallback{[&](UI::UIRoutedPointerEvent& event) noexcept {
            if (event.isPointerCaptureRoute() && event.targetNode() == slot) ++cancels;
        }});
    ASSERT_TRUE(listener.has_value());
    const auto route = [&](Kind kind, u64 sequence) {
        return context->input().routePointerInput(pointerInput(window, kind, sequence, {50.0F, 10.0F}));
    };
    const auto capture = [&] { return context->input().pointerCapture(Platform::PrimaryPointerId); };
    ASSERT_TRUE(route(Kind::ButtonDown, 1));
    ASSERT_EQ(capture(), slot);
    source.keyBase = 1ULL << 34;
    assertOk(updater.invalidateListViewItems(list));
    // The single glyph fills the paint buffer. Reject after candidate hit testing.
    assertOk(updater.setBoxPaint(root.rootNodeId(), {.solidFill = UI::UISolidFill{.color = UI::rgb(0x102030)}}));
    const auto rejected = commit();
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(capture(), slot);
    EXPECT_EQ(cancels, 0);
    assertOk(updater.setBoxPaint(root.rootNodeId(), {}));
    assertOk(commit());
    EXPECT_FALSE(capture().hasValue());
    EXPECT_EQ(cancels, 1);
    ASSERT_TRUE(route(Kind::ButtonUp, 2));
    EXPECT_FALSE(updater.listViewSelection(list)->hasValue());

    ASSERT_TRUE(route(Kind::ButtonDown, 3));
    source.label = "B";
    assertOk(updater.invalidateListViewItems(list));
    assertOk(commit());
    EXPECT_EQ(capture(), slot);
    ASSERT_TRUE(route(Kind::ButtonUp, 4));
    EXPECT_EQ(updater.listViewSelection(list)->key, source.keyBase + 1);
    EXPECT_EQ(cancels, 1);
}

TEST_F(UIListViewTest, PointerSelectionWheelAndScrollbarUseCommittedVirtualRows)
{
    constexpr u32 RowCapacity = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 100};

    auto listResult = updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    ASSERT_TRUE(listResult.has_value()) << listResult.error().message;
    const UI::UINodeId listView = *listResult;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setListViewStyle(listView, {
                                                        .rowHeight = 20.0F,
                                                        .overscanRows = 2,
                                                        .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                        .wheelStep = 20.0F,
                                                    }));
    const UI::UIStraightSrgba8Color selectionColor{.red = 10, .green = 20, .blue = 30, .alpha = 255};
    const UI::UIStraightSrgba8Color hoveredSelectionColor{.red = 40, .green = 50, .blue = 60, .alpha = 255};
    const UI::UIStraightSrgba8Color focusedSelectionColor{.red = 70, .green = 80, .blue = 90, .alpha = 255};
    const UI::UIStraightSrgba8Color pressedSelectionColor{.red = 100, .green = 110, .blue = 120, .alpha = 255};
    assertOk(updater.setListViewPaint(listView, {
                                                        .scrollBar =
                                                            {
                                                                .trackColor = UI::rgb(0x202830),
                                                                .thumbColor = UI::rgb(0x8090A0),
                                                                .draggingThumbColor = UI::rgb(0xE0A030),
                                                                .thickness = 10.0F,
                                                                .minThumbExtent = 24.0F,
                                                        },
                                                        .selectedItemBackgroundColor = selectionColor,
                                                        .hoveredSelectedItemBackgroundColor = hoveredSelectionColor,
                                                        .focusedSelectedItemBackgroundColor = focusedSelectionColor,
                                                        .pressedSelectedItemBackgroundColor = pressedSelectionColor,
                                                    }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    const UI::UISemanticsEntry* thirdRow = findVirtualItem(context->publication().committedSemantics(), 2);
    ASSERT_NE(thirdRow, nullptr);
    const UI::UILogicalPoint rowCenter{
        .x = thirdRow->worldRect.x + thirdRow->worldRect.width * 0.5F,
        .y = thirdRow->worldRect.y + thirdRow->worldRect.height * 0.5F,
    };
    auto down = context->input().routePointerInput(
        pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 1, rowCenter));
    ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
    EXPECT_TRUE(down->consumed);
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), thirdRow->node);
    auto up = context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 2, rowCenter));
    ASSERT_TRUE(up.has_value()) << (up ? "" : up.error().message);
    EXPECT_TRUE(up->consumed);
    EXPECT_EQ(context->input().defaultActionFocus(), listView);
    EXPECT_EQ(updater.listViewSelection(listView).value(),
              (UI::UIListViewSelection{.key = 3, .logicalIndex = 2}));

    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const UI::UISemanticsEntry* selectedRow = findVirtualItem(context->publication().committedSemantics(), 2);
    ASSERT_NE(selectedRow, nullptr);
    EXPECT_TRUE(selectedRow->selected);
    EXPECT_TRUE(selectedRow->focused);
    const UI::UINodeId selectedRowNode = selectedRow->node;
    const auto expectSelectedRowColor = [&](UI::UIStraightSrgba8Color expected) {
        bool found = false;
        const UI::UICommittedPaintView paint = context->publication().committedPaint();
        for (const UI::UICommittedPaintEntry& entry : paint.entries())
        {
            found = found || (entry.node == selectedRowNode && entry.solidFill == UI::premultiply(expected));
        }
        EXPECT_TRUE(found);
    };
    expectSelectedRowColor(hoveredSelectionColor);

    auto movedOutside = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 3, {.x = 120.0F, .y = 50.0F}));
    ASSERT_TRUE(movedOutside.has_value()) << (movedOutside ? "" : movedOutside.error().message);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectSelectedRowColor(selectionColor);

    assertOk(context->input().clearFocus());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectSelectedRowColor(selectionColor);

    auto movedInside = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::Move, 4, rowCenter));
    ASSERT_TRUE(movedInside.has_value()) << (movedInside ? "" : movedInside.error().message);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectSelectedRowColor(hoveredSelectionColor);

    auto selectedDown = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonDown, 5, rowCenter));
    ASSERT_TRUE(selectedDown.has_value()) << (selectedDown ? "" : selectedDown.error().message);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    expectSelectedRowColor(pressedSelectionColor);
    auto selectedUp = context->input().routePointerInput(pointerInput(
        window, UI::UIRoutedPointerEventKind::ButtonUp, 6, rowCenter));
    ASSERT_TRUE(selectedUp.has_value()) << (selectedUp ? "" : selectedUp.error().message);

    assertOk(updater.setEnabled(listView, false));
    EXPECT_FALSE(context->input().defaultActionFocus().hasValue());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    bool foundDisabledSelection = false;
    const UI::UICommittedPaintView disabledPaint = context->publication().committedPaint();
    for (const UI::UICommittedPaintEntry& entry : disabledPaint.entries())
    {
        foundDisabledSelection =
            foundDisabledSelection ||
            (entry.node == selectedRowNode &&
             entry.solidFill == (UI::UIPremultipliedRgba8Color{5, 11, 16, 140}));
    }
    EXPECT_TRUE(foundDisabledSelection);
    assertOk(updater.setEnabled(listView, true));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    auto wheel = context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 7,
                                                         {.x = 50.0F, .y = 50.0F}, {.x = 0.0F, .y = -1.0F}));
    ASSERT_TRUE(wheel.has_value()) << (wheel ? "" : wheel.error().message);
    EXPECT_TRUE(wheel->consumed);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    EXPECT_FLOAT_EQ(updater.listViewMetrics(listView).value().scrollOffset, 20.0F);

    assertOk(updater.scrollListViewToIndex(listView, 0, UI::UIListViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    auto thumbDown = context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 8,
                                                             {.x = 95.0F, .y = 12.0F}));
    ASSERT_TRUE(thumbDown.has_value()) << (thumbDown ? "" : thumbDown.error().message);
    EXPECT_TRUE(thumbDown->consumed);
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), listView);
    auto thumbMove = context->input().routePointerInput(
        pointerInput(window, UI::UIRoutedPointerEventKind::Move, 9, {.x = 95.0F, .y = 80.0F}));
    ASSERT_TRUE(thumbMove.has_value()) << (thumbMove ? "" : thumbMove.error().message);
    auto thumbUp = context->input().routePointerInput(
        pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 10, {.x = 95.0F, .y = 80.0F}));
    ASSERT_TRUE(thumbUp.has_value()) << (thumbUp ? "" : thumbUp.error().message);
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    EXPECT_GT(updater.listViewMetrics(listView).value().scrollOffset, 0.0F);
}

TEST_F(UIListViewTest, KeyboardCommandsSkipDisabledRowsDebounceAndActivate)
{
    constexpr u32 RowCapacity = 10;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 30, .disabledIndex = 1, .keyBase = 100};

    const UI::UINodeId listView = *updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(120.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(120.0F, 100.0F)));
    assertOk(updater.setListViewStyle(listView, {.rowHeight = 20.0F, .overscanRows = 1}));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 120.0F, .height = 100.0F}));
    assertOk(context->input().requestFocus(listView));

    auto first = context->input().routeListViewCommand(UI::UIListViewCommand::NextItem, true);
    ASSERT_TRUE(first.has_value()) << first.error().message;
    EXPECT_TRUE(first->consumed);
    EXPECT_TRUE(first->changed);
    EXPECT_EQ(first->selection, (UI::UIListViewSelection{.key = 101, .logicalIndex = 0}));
    auto repeated = context->input().routeListViewCommand(UI::UIListViewCommand::NextItem, true);
    ASSERT_TRUE(repeated.has_value());
    EXPECT_TRUE(repeated->consumed);
    EXPECT_FALSE(repeated->changed);
    EXPECT_TRUE(context->input().routeListViewCommand(UI::UIListViewCommand::NextItem, false)->consumed);

    auto next = context->input().routeListViewCommand(UI::UIListViewCommand::NextItem, true);
    ASSERT_TRUE(next.has_value()) << next.error().message;
    EXPECT_EQ(next->selection, (UI::UIListViewSelection{.key = 103, .logicalIndex = 2}));
    EXPECT_TRUE(context->input().routeListViewCommand(UI::UIListViewCommand::NextItem, false)->consumed);

    auto page = context->input().routeListViewCommand(UI::UIListViewCommand::NextPage, true);
    ASSERT_TRUE(page.has_value()) << page.error().message;
    EXPECT_EQ(page->selection.logicalIndex, 7U);
    EXPECT_TRUE(context->input().routeListViewCommand(UI::UIListViewCommand::NextPage, false)->consumed);
    assertOk(context->publication().commitLayout({.width = 120.0F, .height = 100.0F}));
    EXPECT_GE(updater.listViewMetrics(listView).value().firstVisibleIndex, 3U);

    auto activate = context->input().routeListViewCommand(UI::UIListViewCommand::Activate, true);
    ASSERT_TRUE(activate.has_value()) << activate.error().message;
    EXPECT_TRUE(activate->consumed);
    EXPECT_TRUE(activate->activated);
    EXPECT_EQ(activate->selection.logicalIndex, 7U);
    EXPECT_TRUE(context->input().routeListViewCommand(UI::UIListViewCommand::Activate, false)->consumed);
}

TEST_F(UIListViewTest, FailedSourceAndRowPoolOverflowPreserveCommittedSnapshots)
{
    constexpr u32 RowCapacity = 4;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 20, .label = "Old"};

    const UI::UINodeId listView = *updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 60.0F)));
    assertOk(updater.setListViewStyle(listView, {
                                                        .rowHeight = 20.0F,
                                                        .overscanRows = 1,
                                                        .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                        .wheelStep = 20.0F,
                                                    }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));

    const UI::UIListViewMetrics committedMetrics = updater.listViewMetrics(listView).value();
    const u64 committedLayoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 committedSemanticsRevision = context->publication().committedSemantics().semanticsRevision();
    const UI::UISemanticsEntry* committedFirst = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(committedFirst, nullptr);
    EXPECT_EQ(committedFirst->name, "Old");

    source.label = "New";
    source.failingIndex = 2;
    assertOk(updater.invalidateListViewItems(listView));
    const Core::Status sourceFailure = context->publication().commitLayout({.width = 100.0F, .height = 60.0F});
    ASSERT_FALSE(sourceFailure.has_value());
    EXPECT_EQ(sourceFailure.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), committedLayoutRevision);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(), committedSemanticsRevision);
    EXPECT_EQ(updater.listViewMetrics(listView).value(), committedMetrics);
    committedFirst = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(committedFirst, nullptr);
    EXPECT_EQ(committedFirst->name, "Old");

    source.failingIndex = (std::numeric_limits<u64>::max)();
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    EXPECT_EQ(findVirtualItem(context->publication().committedSemantics(), 0)->name, "New");
    const UI::UIListViewMetrics recoveredMetrics = updater.listViewMetrics(listView).value();
    const u64 recoveredRevision = context->publication().committedLayout().layoutRevision();

    assertOk(updater.setListViewStyle(listView, {
                                                        .rowHeight = 20.0F,
                                                        .overscanRows = 2,
                                                        .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                        .wheelStep = 20.0F,
                                                    }));
    const Core::Status poolOverflow = context->publication().commitLayout({.width = 100.0F, .height = 100.0F});
    ASSERT_FALSE(poolOverflow.has_value());
    EXPECT_EQ(poolOverflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), recoveredRevision);
    EXPECT_EQ(updater.listViewMetrics(listView).value(), recoveredMetrics);
}

TEST_F(UIListViewTest, InternalRowsCannotBeDestroyedIndependently)
{
    constexpr u32 RowCapacity = 6;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 10};

    const UI::UINodeId listView = *updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 60.0F)));
    assertOk(updater.setListViewStyle(listView, {.rowHeight = 20.0F, .overscanRows = 1}));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    const UI::UISemanticsEntry* row = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(row, nullptr);

    const Core::Status rejected = updater.destroy(row->node);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    assertOk(updater.destroy(listView));
    EXPECT_EQ(context->liveNodeCount(), 1U);
}

TEST_F(UIListViewTest, WheelAndCommitRemainAllocationFreeAfterWarmup)
{
    constexpr u32 RowCapacity = 12;
    ObservingMemoryResource resource;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 1'000};

    const UI::UINodeId listView = *updater.createElement(root.rootNodeId(), UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setListViewStyle(listView, {
                                                        .rowHeight = 20.0F,
                                                        .overscanRows = 2,
                                                        .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
                                                        .wheelStep = 20.0F,
                                                    }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(updater.scrollListViewToIndex(listView, 10, UI::UIListViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const usize allocationCount = resource.allocationCount();

    for (u64 routeIndex = 0; routeIndex < 200; ++routeIndex)
    {
        const float wheelDelta = routeIndex % 2 == 0 ? -1.0F : 1.0F;
        auto routed = context->input().routePointerInput(
            pointerInput(window, UI::UIRoutedPointerEventKind::Wheel, routeIndex + 1, {.x = 50.0F, .y = 50.0F},
                         {.x = 0.0F, .y = wheelDelta}));
        ASSERT_TRUE(routed.has_value()) << (routed ? "" : routed.error().message);
        EXPECT_TRUE(routed->consumed);
        assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    }
    EXPECT_EQ(resource.allocationCount(), allocationCount);
}

TEST_F(UIListViewTest, StylesheetSelectionCacheClearsWhenMaterializedRowIsRebound)
{
    constexpr u32 RowCapacity = 8;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    const std::array rules{
        UI::UIStyleBoxFillRule{
            .role = UI::UIStyleRoleId::CollectionItem,
            .requiredStates = UI::UIStyleState::Selected,
            .color = UI::rgb(0x26C281),
        },
    };
    assertOk(context->style().installStyleSheet(rules));

    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 100};
    const UI::UINodeId listView = *updater.createElement(
        root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(100.0F, 60.0F)));
    assertOk(updater.setListViewStyle(
        listView,
        {
            .rowHeight = 20.0F,
            .overscanRows = 1,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
        }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));

    // Queue a row before its owner. Refreshing the pool must skip that row
    // while still resolving the selected style of its sibling.
    const auto* sibling = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(sibling, nullptr);
    assertOk(updater.setBoxPaint(sibling->node, {
        .solidFill = UI::UISolidFill{.color = UI::rgb(0x234567)},
    }));
    assertOk(updater.setListViewSelectedIndex(listView, 0));
    EXPECT_EQ(context->statistics().dirtyQueuePendingCount, 2U);
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    EXPECT_EQ(context->statistics().lastLayoutPassCount, 0U);
    EXPECT_EQ(context->statistics().lastPaintCacheRebuildCount, RowCapacity + 1U);
    const auto selectedColor = UI::premultiply(UI::rgb(0x26C281));
    EXPECT_EQ(std::ranges::count_if(
                  context->publication().committedPaint().entries(),
                  [&](const UI::UICommittedPaintEntry& entry) noexcept {
                      return entry.solidFill == selectedColor;
                  }),
              1U);

    assertOk(updater.scrollListViewToIndex(
        listView, 20, UI::UIListViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    EXPECT_EQ(std::ranges::count_if(
                  context->publication().committedPaint().entries(),
                  [&](const UI::UICommittedPaintEntry& entry) noexcept {
                      return entry.solidFill == selectedColor;
                  }),
              0U);
}

TEST_F(UIListViewTest, ProductChromeKeepsConsecutiveRowTextInsideRequestedBounds)
{
    constexpr u32 RowCapacity = 4;
    auto context = createProductContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 2, .label = "Row"};

    const UI::UINodeId listView = *updater.createElement(
        root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(180.0F, 80.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(180.0F, 80.0F)));
    assertOk(updater.setListViewStyle(
        listView,
        {
            .rowHeight = 27.0F,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
            .wheelStep = 27.0F,
        }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 180.0F, .height = 80.0F}));

    const UI::UISemanticsEntry* firstRow = findVirtualItem(context->publication().committedSemantics(), 0);
    const UI::UISemanticsEntry* secondRow = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(firstRow, nullptr);
    ASSERT_NE(secondRow, nullptr);
    EXPECT_LE(firstRow->worldRect.bottom(), secondRow->worldRect.y);

    const UI::UICommittedLayoutEntry* firstLayout = findLayoutEntry(context->publication().committedLayout(), firstRow->node);
    const UI::UICommittedLayoutEntry* secondLayout = findLayoutEntry(context->publication().committedLayout(), secondRow->node);
    ASSERT_NE(firstLayout, nullptr);
    ASSERT_NE(secondLayout, nullptr);
    for (const UI::UICommittedLayoutEntry* rowLayout : {firstLayout, secondLayout})
    {
        const UI::UICommittedContentPlacement& placement = rowLayout->contentPlacement;
        ASSERT_TRUE(placement.hasIntrinsicContent);
        expectContains(
            placement.contentBox,
            {
                .x = placement.origin.x,
                .y = placement.origin.y,
                .width = placement.intrinsicSize.width,
                .height = placement.intrinsicSize.height,
            });
    }

    const UI::UIPremultipliedRgba8Color textColor =
        UI::premultiply(UI::makeModernDesktopTheme().colors.onSurface);
    usize firstRowTextPaintCount = 0;
    usize secondRowTextPaintCount = 0;
    for (const UI::UICommittedPaintEntry& paint : context->publication().committedPaint().entries())
    {
        if (paint.solidFill != textColor || (paint.node != firstRow->node && paint.node != secondRow->node))
        {
            continue;
        }
        const UI::UICommittedLayoutEntry& rowLayout = paint.node == firstRow->node ? *firstLayout : *secondLayout;
        expectContains(rowLayout.worldRect, paint.worldRect);
        expectContains(paint.effectiveClip, paint.worldRect);
        if (paint.node == firstRow->node)
        {
            ++firstRowTextPaintCount;
            EXPECT_LE(paint.worldRect.bottom(), secondLayout->worldRect.y);
        } else
        {
            ++secondRowTextPaintCount;
        }
    }
    EXPECT_GT(firstRowTextPaintCount, 0U);
    EXPECT_GT(secondRowTextPaintCount, 0U);
}

TEST_F(UIListViewTest, RowEllipsisTruncatesPaintButKeepsTheFullAccessibleLabel)
{
    constexpr u32 RowCapacity = 4;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    ListDataSource source{.count = 1, .label = "ABCDEFGH"};

    const UI::UINodeId listView = *updater.createElement(
        root.rootNodeId(),
        UI::makeListViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(50.0F, 40.0F)));
    assertOk(updater.setLayoutStyle(listView, fixedSize(50.0F, 40.0F)));
    assertOk(updater.setListViewStyle(
        listView,
        {
            .rowHeight = 24.0F,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
            .wheelStep = 24.0F,
            .rowTextOverflow = UI::UITextOverflow::Ellipsis,
        }));
    assertOk(updater.setListViewDataSource(listView, source.view()));
    assertOk(context->publication().commitLayout({.width = 50.0F, .height = 40.0F}));

    const UI::UISemanticsEntry* row = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->name, source.label);
    const auto rowOverflow = updater.textOverflow(row->node);
    ASSERT_TRUE(rowOverflow.has_value())
        << (rowOverflow ? "" : rowOverflow.error().message);
    EXPECT_EQ(*rowOverflow, UI::UITextOverflow::Ellipsis);
    const auto listStyle = updater.listViewStyle(listView);
    ASSERT_TRUE(listStyle.has_value()) << (listStyle ? "" : listStyle.error().message);
    EXPECT_EQ(listStyle->rowTextOverflow, UI::UITextOverflow::Ellipsis);

    // The 50px row leaves a 34px content box after the built-in 8px horizontal
    // padding. At 9.6px per placeholder glyph, two leading glyphs plus U+2026 fit.
    const UI::UIPremultipliedRgba8Color textColor =
        UI::premultiply(UI::UITextStyle{}.color);
    const usize textPaintCount = static_cast<usize>(std::ranges::count_if(
        context->publication().committedPaint().entries(),
        [&](const UI::UICommittedPaintEntry& entry) noexcept {
            return entry.node == row->node && entry.solidFill == textColor;
        }));
    EXPECT_EQ(textPaintCount, 3U);
}

} // namespace
} // namespace Tina::Tests
