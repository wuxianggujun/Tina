#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include <array>
#include <limits>
#include <memory>
#include <memory_resource>
#include <string>
#include <string_view>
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

struct FlatTreeDataSource final {
    u64 count = 0;
    u64 disabledIndex = (std::numeric_limits<u64>::max)();
    u64 failingIndex = (std::numeric_limits<u64>::max)();
    UI::UITreeViewItemKey keyBase = 0;
    std::string label = "Virtual tree row";
    mutable u64 resolvedCount = 0;
    mutable u64 lookupCount = 0;
    bool wrongLookup = false;

    [[nodiscard]] UI::UITreeViewDataSource view() noexcept
    {
        return UI::UITreeViewDataSource{
            .state = this,
            .itemCount =
                [](const void* state) noexcept { return static_cast<const FlatTreeDataSource*>(state)->count; },
            .resolveItem =
                [](const void* state, u64 logicalIndex, UI::UITreeViewItemDescriptor& output) noexcept {
                    const auto& source = *static_cast<const FlatTreeDataSource*>(state);
                    ++source.resolvedCount;
                    if (logicalIndex >= source.count || logicalIndex == source.failingIndex)
                    {
                        return false;
                    }
                    output = UI::UITreeViewItemDescriptor{
                        .key = source.keyBase + logicalIndex + 1,
                        .label = source.label,
                        .enabled = logicalIndex != source.disabledIndex,
                    };
                    return true;
                },
        };
    }
};

struct MutableTreeDataSource final {
    struct Node final {
        UI::UITreeViewItemKey key = UI::InvalidUITreeViewItemKey;
        std::string_view label{};
        i32 parent = -1;
        u32 level = 0;
        bool enabled = true;
        bool expandable = false;
        bool expanded = false;
        std::optional<UI::UIImageSource> icon{};
    };

    std::array<Node, 7> nodes{
        Node{.key = 1, .label = "Workspace", .parent = -1, .level = 0, .expandable = true, .expanded = true},
        Node{.key = 2, .label = "Source", .parent = 0, .level = 1, .expandable = true, .expanded = true},
        Node{.key = 3, .label = "main.cpp", .parent = 1, .level = 2},
        Node{.key = 4, .label = "disabled.hpp", .parent = 1, .level = 2, .enabled = false},
        Node{.key = 5, .label = "Tests", .parent = 0, .level = 1, .expandable = true},
        Node{.key = 6, .label = "tree_tests.cpp", .parent = 4, .level = 2},
        Node{.key = 7, .label = "README.md", .parent = -1, .level = 0},
    };
    std::array<u32, 7> visibleIndices{};
    u64 visibleCount = 0;
    u32 expansionCallCount = 0;
    UI::UITreeViewItemKey lastExpansionKey = UI::InvalidUITreeViewItemKey;
    bool rejectExpansion = false;

    MutableTreeDataSource()
    {
        rebuildVisibleProjection();
    }

    void rebuildVisibleProjection() noexcept
    {
        visibleCount = 0;
        for (u32 nodeIndex = 0; nodeIndex < nodes.size(); ++nodeIndex)
        {
            bool visible = true;
            i32 ancestor = nodes[nodeIndex].parent;
            while (ancestor >= 0)
            {
                if (!nodes[static_cast<usize>(ancestor)].expanded)
                {
                    visible = false;
                    break;
                }
                ancestor = nodes[static_cast<usize>(ancestor)].parent;
            }
            if (visible)
            {
                visibleIndices[visibleCount++] = nodeIndex;
            }
        }
    }

    [[nodiscard]] UI::UITreeViewDataSource view() noexcept
    {
        return UI::UITreeViewDataSource{
            .state = this,
            .itemCount =
                [](const void* state) noexcept {
                    return static_cast<const MutableTreeDataSource*>(state)->visibleCount;
                },
            .resolveItem =
                [](const void* state, u64 logicalIndex, UI::UITreeViewItemDescriptor& output) noexcept {
                    const auto& source = *static_cast<const MutableTreeDataSource*>(state);
                    if (logicalIndex >= source.visibleCount)
                    {
                        return false;
                    }
                    const Node& node = source.nodes[source.visibleIndices[logicalIndex]];
                    output = UI::UITreeViewItemDescriptor{
                        .key = node.key,
                        .label = node.label,
                        .level = node.level,
                        .enabled = node.enabled,
                        .expandable = node.expandable,
                        .expanded = node.expanded,
                        .icon = node.icon,
                    };
                    return true;
                },
            .setItemExpanded =
                [](void* state, UI::UITreeViewItemKey key, bool expanded) noexcept {
                    auto& source = *static_cast<MutableTreeDataSource*>(state);
                    ++source.expansionCallCount;
                    source.lastExpansionKey = key;
                    if (source.rejectExpansion)
                    {
                        return false;
                    }
                    for (Node& node : source.nodes)
                    {
                        if (node.key == key && node.expandable)
                        {
                            node.expanded = expanded;
                            source.rebuildVisibleProjection();
                            return true;
                        }
                    }
                    return false;
                },
        };
    }
};

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(Platform::WindowId window, usize nodeCapacity,
                                                           std::pmr::memory_resource& resource,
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

[[nodiscard]] const UI::UISemanticsEntry* findVirtualItem(UI::UICommittedSemanticsView view, u64 logicalIndex) noexcept
{
    for (const UI::UISemanticsEntry& entry : view.entries())
    {
        if (entry.role == UI::UISemanticsRole::TreeItem && entry.virtualItemIndex == logicalIndex)
        {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] const UI::UISemanticsEntry* findSemanticsNode(UI::UICommittedSemanticsView view,
                                                            UI::UINodeId node) noexcept
{
    for (const UI::UISemanticsEntry& entry : view.entries())
    {
        if (entry.node == node)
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

class UITreeViewTest : public testing::Test {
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

TEST_F(UITreeViewTest, MultiSelectionPreservesHiddenKeysAndUsesVisibleKeyboardRanges)
{
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    MutableTreeDataSource data;
    UI::UIMultiSelection keys;
    auto source = data.view();
    source.multiSelection = &keys;
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    auto element = updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = 12},
                                                                                   fixedSize(280, 200)));
    ASSERT_TRUE(element);
    const auto tree = *element;
    assertOk(updater.setTreeViewDataSource(tree, source));
    assertOk(context->publication().commitLayout({280, 200}));
    assertOk(updater.requestFocus(tree));
    assertOk(updater.setTreeViewSelectedIndex(tree, 1));
    assertOk(updater.setTreeViewSelectedIndex(tree, 4, UI::UISelectionMode::Range));
    ASSERT_EQ(keys.keys().size(), 3u);
    EXPECT_TRUE(keys.contains(3));
    EXPECT_FALSE(keys.contains(4));
    assertOk(updater.setTreeViewItemExpanded(tree, 1, false));
    assertOk(context->publication().commitLayout({280, 200}));
    EXPECT_TRUE(keys.contains(3));
    auto next = context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, true,
                                                       UI::UISelectionMode::AddRange);
    ASSERT_TRUE(next) << next.error().message;
    EXPECT_EQ(next->selection.key, 7u);
    EXPECT_EQ(keys.keys().size(), 4u);
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, false));
    assertOk(updater.setTreeViewItemExpanded(tree, 1, true));
    assertOk(updater.setTreeViewSelectedIndex(tree, 2, UI::UISelectionMode::Toggle));
    EXPECT_FALSE(keys.contains(3));
    assertOk(updater.setTreeViewSelectedIndex(tree, 0));
    assertOk(updater.setTreeViewSelectedIndex(tree, 2, UI::UISelectionMode::Toggle));
    assertOk(updater.setTreeViewSelectedIndex(tree, 5, UI::UISelectionMode::Toggle));
    assertOk(updater.setTreeViewItemExpanded(tree, 1, false));
    assertOk(updater.setTreeViewSelectedIndex(tree, 3, UI::UISelectionMode::Toggle));
    EXPECT_TRUE(keys.contains(3));
    EXPECT_FALSE(keys.contains(7));
    EXPECT_EQ(updater.treeViewSelection(tree)->key, 1u);
    assertOk(updater.clearTreeViewDataSource(tree));
    EXPECT_TRUE(keys.keys().empty());
}

TEST_F(UITreeViewTest, VirtualizesOneHundredThousandItemsWithFixedNodePool)
{
    constexpr u32 RowCapacity = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 100'000, .keyBase = 1'000};

    auto treeResult = updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    ASSERT_TRUE(treeResult.has_value()) << treeResult.error().message;
    const UI::UINodeId treeView = *treeResult;
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 20.0F,
                                                    .overscanRows = 2,
                                                    .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                    .wheelStep = 20.0F,
                                                }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    EXPECT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    UI::UITreeViewMetrics metrics = updater.treeViewMetrics(treeView).value();
    EXPECT_EQ(metrics.logicalItemCount, 100'000U);
    EXPECT_EQ(metrics.visibleItemCount, 5U);
    EXPECT_EQ(metrics.materializedItemCount, 7U);
    EXPECT_EQ(metrics.materializedItemCapacity, RowCapacity);
    EXPECT_FLOAT_EQ(metrics.contentSize.height, 2'000'000.0F);
    EXPECT_TRUE(metrics.verticalScrollBarVisible);

    assertOk(updater.scrollTreeViewToIndex(treeView, 50'000, UI::UITreeViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    metrics = updater.treeViewMetrics(treeView).value();
    EXPECT_EQ(metrics.firstVisibleIndex, 50'000U);
    EXPECT_EQ(metrics.firstMaterializedIndex, 49'998U);
    EXPECT_EQ(metrics.materializedItemCount, 9U);
    EXPECT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    const UI::UISemanticsEntry* row = findVirtualItem(context->publication().committedSemantics(), 50'000);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->virtualItemKey, 51'001U);
    EXPECT_EQ(row->role, UI::UISemanticsRole::TreeItem);
    EXPECT_EQ(row->level, 0U);
    EXPECT_FALSE(row->expandable);

    UI::UIAccessibilityTree accessibility;
    assertOk(accessibility.rebuildFrom(context->publication().committedSemantics()));
    const UI::UIAccessibilityNode* accessibleRow = accessibility.findNode(row->node);
    ASSERT_NE(accessibleRow, nullptr);
    EXPECT_EQ(accessibleRow->virtualItemKey, row->virtualItemKey);
    EXPECT_EQ(accessibleRow->virtualItemIndex, row->virtualItemIndex);
    EXPECT_EQ(accessibleRow->level, row->level);
}

TEST_F(UITreeViewTest, ProgrammaticSelectionPublishesSelectedAccessibleVirtualItem)
{
    constexpr u32 RowCapacity = 12;
    constexpr u64 SelectedIndex = 12;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 13, .keyBase = 400};

    const UI::UINodeId treeView =
        *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 20.0F,
                                                    .overscanRows = 2,
                                                    .scrollBarVisibility = UI::UIScrollBarVisibility::Auto,
                                                }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    assertOk(updater.setTreeViewSelectedIndex(treeView, SelectedIndex));
    assertOk(updater.scrollTreeViewToIndex(treeView, SelectedIndex, UI::UITreeViewScrollAlignment::End));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));

    const UI::UISemanticsEntry* selected = findVirtualItem(context->publication().committedSemantics(), SelectedIndex);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->virtualItemKey, 413U);
    EXPECT_TRUE(selected->selected);

    UI::UIAccessibilityTree accessibility;
    assertOk(accessibility.rebuildFrom(context->publication().committedSemantics()));
    const UI::UIAccessibilityNode* accessible = accessibility.findNode(selected->node);
    ASSERT_NE(accessible, nullptr);
    EXPECT_EQ(accessible->virtualItemKey, selected->virtualItemKey);
    EXPECT_TRUE(UI::hasState(accessible->states, UI::UIAccessibilityState::Selected));
}

TEST_F(UITreeViewTest, ToggleSkipsRemovedAndDisabledKeysWhenRestoringIndexedPrimary)
{
    FlatTreeDataSource rows{.count = 100'000};
    UI::UIMultiSelection keys;
    auto source = rows.view();
    source.multiSelection = &keys;
    source.findVisibleIndex = [](const void* state, UI::UITreeViewItemKey key) noexcept -> std::optional<u64> {
        ++static_cast<const FlatTreeDataSource*>(state)->lookupCount;
        return key - 1;
    };
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = updater.createElement(root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = 10})).value();
    assertOk(updater.setTreeViewDataSource(tree, source));
    const auto toggle = [&](u64 index) {
        assertOk(updater.setTreeViewSelectedIndex(tree, index, UI::UISelectionMode::Toggle));
    };
    toggle(1);
    toggle(99'999);
    toggle(50'000);
    EXPECT_EQ(rows.resolvedCount, 6u); // One updater lookup and one writer validation per insert.
    EXPECT_EQ(rows.lookupCount, 0u);
    rows.disabledIndex = 99'999;
    toggle(50'000);
    EXPECT_EQ(rows.lookupCount, 2u);
    EXPECT_EQ(updater.treeViewSelection(tree)->logicalIndex, 1u);
    EXPECT_EQ(keys.anchorKey(), 50'001u);
    EXPECT_TRUE(keys.contains(100'000));
    EXPECT_FALSE(keys.contains(50'001));
    toggle(1);
    EXPECT_FALSE(updater.treeViewSelection(tree)->hasValue());
    rows.disabledIndex = 0;
    toggle(99'999);
    EXPECT_TRUE(keys.keys().empty());
    EXPECT_FALSE(updater.treeViewSelection(tree)->hasValue());
}

TEST_F(UITreeViewTest, ReverseLookupValidatesShiftedSelectionWithoutScanningTheTree)
{
    FlatTreeDataSource source{.count = 100'000, .keyBase = 40};
    auto data = source.view();
    data.findVisibleIndex = [](const void* state, UI::UITreeViewItemKey key) noexcept -> std::optional<u64> {
        const auto& rows = *static_cast<const FlatTreeDataSource*>(state);
        ++rows.lookupCount;
        if (rows.wrongLookup) { return 0; }
        if (key <= rows.keyBase || key - rows.keyBase > rows.count) { return std::nullopt; }
        return key - rows.keyBase - 1;
    };
    auto context = createContext(window, ContextNodeCapacity);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = updater.createElement(root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = 10})).value();
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(140.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(tree, fixedSize(140.0F, 100.0F)));
    assertOk(updater.setTreeViewDataSource(tree, data));
    assertOk(context->publication().commitLayout({140.0F, 100.0F}));
    assertOk(updater.setTreeViewSelectedIndex(tree, 90'000));
    assertOk(context->input().requestFocus(tree));
    const auto activate = [&] { return context->input().routeTreeViewCommand(UI::UITreeViewCommand::Activate, true); };
    const auto release = [&] { return context->input().routeTreeViewCommand(UI::UITreeViewCommand::Activate, false); };
    source.keyBase = 30;
    assertOk(updater.invalidateTreeViewItems(tree));
    assertOk(context->publication().commitLayout({140.0F, 100.0F}));
    source.resolvedCount = 0;
    ASSERT_TRUE(activate()->activated);
    EXPECT_TRUE(release()->consumed);
    EXPECT_EQ(source.lookupCount, 1U);
    EXPECT_EQ(source.resolvedCount, 2U);
    EXPECT_EQ(updater.takeTreeViewActivation(tree)->logicalIndex, 90'010U);
    EXPECT_EQ(updater.treeViewSelection(tree)->logicalIndex, 90'010U);
    ASSERT_TRUE(activate()->activated);
    EXPECT_TRUE(release()->consumed);
    EXPECT_EQ(source.lookupCount, 1U);
    EXPECT_EQ(updater.takeTreeViewActivation(tree)->key, 90'041U);
    source.keyBase = 100'000;
    source.resolvedCount = 0;
    EXPECT_FALSE(activate()->activated);
    EXPECT_TRUE(release()->consumed);
    EXPECT_EQ(source.resolvedCount, 1U);
    source.wrongLookup = true;
    EXPECT_FALSE(activate());
    EXPECT_FALSE(updater.takeTreeViewActivation(tree)->hasValue());
}

TEST_F(UITreeViewTest, RowIconLeavesDisclosureAndAccessibleTitleIntact)
{
    MutableTreeDataSource source;
    Core::AssetId::Bytes bytes{};
    bytes[0] = std::byte{3};
    source.nodes[1].label = "Long hierarchy item title";
    source.nodes[1].icon = UI::UIImageSource{
        .texture = *Core::AssetId::fromBytes(bytes), .sourcePixels = {0, 0, 16, 16},
        .texturePixelExtent = {16, 16}, .intrinsicLogicalSize = {16.0F, 16.0F}};
    auto context = createContext(window, ContextNodeCapacity);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = updater.createElement(root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = 10})).value();
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(108.0F, 144.0F)));
    assertOk(updater.setLayoutStyle(tree, fixedSize(108.0F, 144.0F)));
    EXPECT_FALSE(updater.setTreeViewStyle(tree, {.iconExtent = 0.0F}));
    EXPECT_FALSE(updater.setTreeViewStyle(tree, {.iconGap = (std::numeric_limits<float>::infinity)()}));
    assertOk(updater.setTreeViewStyle(tree, {.rowHeight = 24.0F, .rowTextOverflow = UI::UITextOverflow::Ellipsis}));
    assertOk(updater.setTreeViewDataSource(tree, source.view()));
    assertOk(context->publication().commitLayout({108.0F, 144.0F}));
    const auto* row = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->name, source.nodes[1].label);
    EXPECT_EQ(updater.textOverflow(row->node).value(), UI::UITextOverflow::Ellipsis);
    usize iconCount = 0;
    usize glyphCount = 0;
    for (const auto& entry : context->publication().committedPaint().entries())
    {
        if (entry.node != row->node) { continue; }
        if (entry.kind == UI::UICommittedPaintKind::Image)
        {
            ++iconCount;
            EXPECT_FLOAT_EQ(entry.worldRect.x, row->worldRect.x + 44.0F);
            EXPECT_FLOAT_EQ(entry.worldRect.y, row->worldRect.y + 4.0F);
            EXPECT_FLOAT_EQ(entry.worldRect.width, 16.0F);
        }
        else if (entry.worldRect.x >= row->worldRect.x + 66.0F)
        {
            ++glyphCount;
        }
    }
    EXPECT_EQ(iconCount, 1U);
    EXPECT_EQ(glyphCount, 3U);
    const UI::UILogicalPoint icon{row->worldRect.x + 52.0F, row->worldRect.y + 12.0F};
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 1, icon))->consumed);
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 2, icon))->consumed);
    EXPECT_EQ(updater.treeViewSelection(tree)->key, 2U);
    EXPECT_EQ(source.expansionCallCount, 0U);
    assertOk(updater.setTreeViewItemExpanded(tree, 0, false));
    assertOk(context->publication().commitLayout({108.0F, 144.0F}));
    EXPECT_EQ(context->statistics().activeImageContentCount, 0U);
}

TEST_F(UITreeViewTest, SiblingResizeKeepsTreeIndentationAndSpareRowsCollapsed)
{
    MutableTreeDataSource source;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = updater.createElement(root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = 10})).value();
    const auto sibling = updater.createElement(root.rootNodeId(),
        UI::makePanelElement(fixedSize(20.0F, 20.0F))).value();
    constexpr UI::UILogicalSize viewport{360.0F, 200.0F};
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(360.0F, 200.0F)));
    assertOk(updater.setLayoutStyle(tree, fixedSize(240.0F, 144.0F)));
    assertOk(updater.setTreeViewStyle(tree, {.rowHeight = 24.0F}));
    assertOk(updater.setTreeViewDataSource(tree, source.view()));
    assertOk(context->publication().commitLayout(viewport));
    const auto* row = findVirtualItem(context->publication().committedSemantics(), 2);
    ASSERT_NE(row, nullptr);
    const auto node = row->node;
    const auto* before = findLayoutEntry(context->publication().committedLayout(), node);
    ASSERT_NE(before, nullptr);
    const auto box = before->contentPlacement.contentBox;
    EXPECT_GT(box.x, before->worldRect.x + 44.0F);

    assertOk(updater.setLayoutStyle(sibling, fixedSize(40.0F, 20.0F)));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_EQ(context->statistics().lastLayoutCollectionTextReuseCount, 0U);
    const auto layout = context->publication().committedLayout();
    const auto* after = findLayoutEntry(layout, node);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->contentPlacement.contentBox, box);
    usize collapsed = 0;
    for (const auto& entry : layout.entries())
    {
        if (entry.effectiveVisibility == UI::UIVisibility::Collapsed) { ++collapsed; }
    }
    EXPECT_EQ(collapsed, 10U - source.visibleCount);
}

TEST_F(UITreeViewTest, PointerSelectsRowsAndDisclosureTogglesCommittedStableKey)
{
    constexpr u32 RowCapacity = 10;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    MutableTreeDataSource source;

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(160.0F, 120.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(160.0F, 120.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 24.0F,
                                                    .overscanRows = 1,
                                                    .wheelStep = 24.0F,
                                                    .indentation = 18.0F,
                                                    .disclosureExtent = 12.0F,
                                                    .disclosureGap = 6.0F,
                                                }));
    const UI::UIStraightSrgba8Color selectionColor{.red = 40, .green = 120, .blue = 220, .alpha = 192};
    const UI::UIStraightSrgba8Color hoveredSelectionColor{.red = 70, .green = 150, .blue = 240, .alpha = 224};
    assertOk(updater.setTreeViewPaint(treeView, {
                                                    .selectedItemBackgroundColor = selectionColor,
                                                    .hoveredSelectedItemBackgroundColor = hoveredSelectionColor,
                                                    .disclosureColor = UI::rgb(0xE0A030),
                                                }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));

    const UI::UISemanticsEntry* workspace = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(workspace, nullptr);
    EXPECT_TRUE(workspace->expandable);
    EXPECT_TRUE(workspace->expanded);
    const UI::UILogicalPoint rowBody{
        .x = workspace->worldRect.x + 80.0F,
        .y = workspace->worldRect.y + workspace->worldRect.height * 0.5F,
    };
    auto rowDown =
        context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 1, rowBody));
    ASSERT_TRUE(rowDown.has_value()) << rowDown.error().message;
    EXPECT_TRUE(rowDown->consumed);
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    const UI::UISemanticsEntry* focusedTree = findSemanticsNode(context->publication().committedSemantics(), treeView);
    ASSERT_NE(focusedTree, nullptr);
    EXPECT_TRUE(focusedTree->focused);
    ASSERT_TRUE(
        context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 2, rowBody))->consumed);
    EXPECT_EQ(context->input().defaultActionFocus(), treeView);
    EXPECT_EQ(updater.treeViewSelection(treeView).value(),
              (UI::UITreeViewSelection{.key = 1, .logicalIndex = 0, .level = 0}));

    workspace = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(workspace, nullptr);
    const UI::UILogicalPoint disclosure{
        .x = workspace->worldRect.x + 14.0F,
        .y = workspace->worldRect.y + workspace->worldRect.height * 0.5F,
    };
    ASSERT_TRUE(
        context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 3, disclosure))
            ->consumed);
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 4, disclosure))
                    ->consumed);
    EXPECT_EQ(source.expansionCallCount, 1U);
    EXPECT_EQ(source.lastExpansionKey, 1U);
    EXPECT_FALSE(source.nodes[0].expanded);
    EXPECT_EQ(updater.treeViewSelection(treeView).value().key, 1U);
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    EXPECT_EQ(updater.treeViewMetrics(treeView).value().logicalItemCount, 2U);

    workspace = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(workspace, nullptr);
    ASSERT_TRUE(
        context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonDown, 5, disclosure))
            ->consumed);
    ASSERT_TRUE(context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::ButtonUp, 6, disclosure))
                    ->consumed);
    EXPECT_TRUE(source.nodes[0].expanded);
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    EXPECT_EQ(updater.treeViewMetrics(treeView).value().logicalItemCount, 6U);

    const UI::UISemanticsEntry* selected = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(selected, nullptr);
    EXPECT_TRUE(selected->selected);
    EXPECT_TRUE(selected->focused);
    bool foundSelectionPaint = false;
    const UI::UICommittedPaintView paint = context->publication().committedPaint();
    for (const UI::UICommittedPaintEntry& entry : paint.entries())
    {
        foundSelectionPaint = foundSelectionPaint ||
                              (entry.node == selected->node &&
                               entry.solidFill == UI::premultiply(hoveredSelectionColor));
    }
    EXPECT_TRUE(foundSelectionPaint);

    auto wheel = context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::Wheel, 7,
                                                         {.x = 80.0F, .y = 60.0F}, {.x = 0.0F, .y = -1.0F}));
    ASSERT_TRUE(wheel.has_value()) << wheel.error().message;
    EXPECT_TRUE(wheel->consumed);
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    EXPECT_FLOAT_EQ(updater.treeViewMetrics(treeView).value().scrollOffset, 24.0F);
}

TEST_F(UITreeViewTest, RebindingDisclosureDoesNotToggleReplacementFolder)
{
    constexpr UI::UILogicalSize viewport{240.0F, 72.0F};
    MutableTreeDataSource source;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = updater.createElement(root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = 4})).value();
    assertOk(updater.setLayoutStyle(tree, fixedSize(viewport.width, viewport.height)));
    assertOk(updater.setTreeViewStyle(tree, {.rowHeight = 24.0F, .overscanRows = 0,
                                            .indentation = 18.0F, .disclosureExtent = 12.0F}));
    assertOk(updater.setTreeViewDataSource(tree, source.view()));
    assertOk(context->publication().commitLayout(viewport));
    const auto* folder = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(folder, nullptr);
    const auto slot = folder->node;
    const UI::UILogicalPoint arrow{folder->worldRect.x + 32.0F, folder->worldRect.y + 12.0F};
    using Kind = UI::UIRoutedPointerEventKind;
    const auto route = [&](Kind kind, u64 sequence) {
        return context->input().routePointerInput(pointerInput(window, kind, sequence, arrow));
    };
    ASSERT_TRUE(route(Kind::ButtonDown, 1));
    ASSERT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), slot);
    source.nodes[1].key = 42;
    assertOk(updater.invalidateTreeViewItems(tree));
    assertOk(context->publication().commitLayout(viewport));
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    ASSERT_TRUE(route(Kind::ButtonUp, 2));
    EXPECT_EQ(source.expansionCallCount, 0U);
    EXPECT_FALSE(updater.treeViewSelection(tree)->hasValue());
    ASSERT_TRUE(route(Kind::ButtonDown, 3));
    ASSERT_TRUE(route(Kind::ButtonUp, 4));
    EXPECT_EQ(source.expansionCallCount, 1U);
    EXPECT_EQ(source.lastExpansionKey, 42U);
}

TEST_F(UITreeViewTest, DisclosureFollowsPublishedIndentationAndExtentAcrossRejectedLayout)
{
    constexpr UI::UILogicalSize viewport{.width = 240.0F, .height = 72.0F};
    MutableTreeDataSource source;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    const auto tree = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = 4}));
    assertOk(updater.setLayoutStyle(tree, fixedSize(viewport.width, viewport.height)));
    UI::UITreeViewStyle style{.rowHeight = 24.0F, .overscanRows = 0, .indentation = 18.0F, .disclosureExtent = 12.0F};
    assertOk(updater.setTreeViewStyle(tree, style));
    assertOk(updater.setTreeViewDataSource(tree, source.view()));
    assertOk(updater.setTreeViewSelectedIndex(tree, 0));
    assertOk(context->publication().commitLayout(viewport));

    const auto* folder = findVirtualItem(context->publication().committedSemantics(), 1);
    ASSERT_NE(folder, nullptr);
    const auto row = folder->worldRect;
    const UI::UILogicalPoint oldArrow{.x = row.x + 32.0F, .y = row.y + 12.0F};
    const UI::UILogicalPoint newArrow{.x = row.x + 72.0F, .y = row.y + 12.0F};
    using Kind = UI::UIRoutedPointerEventKind;
    const auto route = [&](Kind kind, u64 sequence, UI::UILogicalPoint point) {
        auto result = context->input().routePointerInput(pointerInput(window, kind, sequence, point));
        ASSERT_TRUE(result.has_value()) << result.error().message;
        EXPECT_TRUE(result->consumed);
    };

    // Three visible rows plus two overscan rows exceed the four-slot pool.
    style.overscanRows = 2;
    style.indentation = 48.0F;
    style.disclosureExtent = 20.0F;
    assertOk(updater.setTreeViewStyle(tree, style));
    route(Kind::ButtonDown, 1, oldArrow);
    const auto failed = context->publication().commitLayout(viewport);
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    route(Kind::ButtonUp, 2, oldArrow);
    EXPECT_EQ(source.expansionCallCount, 1U);
    EXPECT_EQ(source.lastExpansionKey, 2U);
    EXPECT_FALSE(source.nodes[1].expanded);
    EXPECT_EQ(updater.treeViewSelection(tree).value().key, 1U);

    style.overscanRows = 0;
    assertOk(updater.setTreeViewStyle(tree, style));
    assertOk(context->publication().commitLayout(viewport));
    route(Kind::ButtonDown, 3, oldArrow);
    route(Kind::ButtonUp, 4, oldArrow);
    EXPECT_EQ(source.expansionCallCount, 1U);
    EXPECT_EQ(updater.treeViewSelection(tree).value().key, 2U);
    // The outer part of the enlarged arrow lies beyond its former 12 px extent.
    route(Kind::ButtonDown, 5, newArrow);
    route(Kind::ButtonUp, 6, newArrow);
    EXPECT_EQ(source.expansionCallCount, 2U);
    EXPECT_EQ(source.lastExpansionKey, 2U);
    EXPECT_TRUE(source.nodes[1].expanded);
}

TEST_F(UITreeViewTest, KeyboardCommandsNavigateHierarchySkipDisabledRowsAndDebounce)
{
    constexpr u32 RowCapacity = 10;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    MutableTreeDataSource source;

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(160.0F, 120.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(160.0F, 120.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {.rowHeight = 24.0F, .overscanRows = 1}));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    assertOk(context->input().requestFocus(treeView));

    auto first = context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, true);
    ASSERT_TRUE(first.has_value()) << first.error().message;
    EXPECT_TRUE(first->consumed);
    EXPECT_TRUE(first->changed);
    EXPECT_EQ(first->selection, (UI::UITreeViewSelection{.key = 1, .logicalIndex = 0, .level = 0}));
    auto repeated = context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, true);
    ASSERT_TRUE(repeated.has_value());
    EXPECT_TRUE(repeated->consumed);
    EXPECT_FALSE(repeated->changed);
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, false)->consumed);

    auto sourceFolder = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, true);
    ASSERT_TRUE(sourceFolder.has_value()) << sourceFolder.error().message;
    EXPECT_EQ(sourceFolder->selection, (UI::UITreeViewSelection{.key = 2, .logicalIndex = 1, .level = 1}));
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, false)->consumed);

    auto mainFile = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, true);
    ASSERT_TRUE(mainFile.has_value()) << mainFile.error().message;
    EXPECT_EQ(mainFile->selection, (UI::UITreeViewSelection{.key = 3, .logicalIndex = 2, .level = 2}));
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, false)->consumed);

    auto testsFolder = context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, true);
    ASSERT_TRUE(testsFolder.has_value()) << testsFolder.error().message;
    EXPECT_EQ(testsFolder->selection, (UI::UITreeViewSelection{.key = 5, .logicalIndex = 4, .level = 1}));
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::NextItem, false)->consumed);

    auto expanded = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, true);
    ASSERT_TRUE(expanded.has_value()) << expanded.error().message;
    EXPECT_TRUE(expanded->consumed);
    EXPECT_TRUE(expanded->changed);
    EXPECT_TRUE(expanded->expansionChanged);
    EXPECT_TRUE(source.nodes[4].expanded);
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, false)->consumed);

    auto firstChild = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, true);
    ASSERT_TRUE(firstChild.has_value()) << firstChild.error().message;
    EXPECT_EQ(firstChild->selection, (UI::UITreeViewSelection{.key = 6, .logicalIndex = 5, .level = 2}));
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::ExpandOrFirstChild, false)->consumed);

    auto parent = context->input().routeTreeViewCommand(UI::UITreeViewCommand::CollapseOrParent, true);
    ASSERT_TRUE(parent.has_value()) << parent.error().message;
    EXPECT_EQ(parent->selection, (UI::UITreeViewSelection{.key = 5, .logicalIndex = 4, .level = 1}));
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::CollapseOrParent, false)->consumed);

    auto collapsed = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ToggleExpanded, true);
    ASSERT_TRUE(collapsed.has_value()) << collapsed.error().message;
    EXPECT_TRUE(collapsed->expansionChanged);
    EXPECT_FALSE(source.nodes[4].expanded);
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::ToggleExpanded, false)->consumed);

    auto activated = context->input().routeTreeViewCommand(UI::UITreeViewCommand::Activate, true);
    ASSERT_TRUE(activated.has_value()) << activated.error().message;
    EXPECT_TRUE(activated->consumed);
    EXPECT_TRUE(activated->activated);
    EXPECT_EQ(activated->selection.key, 5U);
    EXPECT_TRUE(context->input().routeTreeViewCommand(UI::UITreeViewCommand::Activate, false)->consumed);
}

TEST_F(UITreeViewTest, RejectedExpansionAndFailedCommitPreservePublishedState)
{
    constexpr u32 RowCapacity = 4;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 20, .label = "Old"};

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(100.0F, 60.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 20.0F,
                                                    .overscanRows = 1,
                                                    .wheelStep = 20.0F,
                                                }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));

    const UI::UITreeViewMetrics committedMetrics = updater.treeViewMetrics(treeView).value();
    const u64 committedLayoutRevision = context->publication().committedLayout().layoutRevision();
    const u64 committedSemanticsRevision = context->publication().committedSemantics().semanticsRevision();
    const UI::UISemanticsEntry* committedFirst = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(committedFirst, nullptr);
    EXPECT_EQ(committedFirst->name, "Old");

    source.label = "New";
    source.failingIndex = 2;
    assertOk(updater.invalidateTreeViewItems(treeView));
    const Core::Status sourceFailure = context->publication().commitLayout({.width = 100.0F, .height = 60.0F});
    ASSERT_FALSE(sourceFailure.has_value());
    EXPECT_EQ(sourceFailure.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), committedLayoutRevision);
    EXPECT_EQ(context->publication().committedSemantics().semanticsRevision(), committedSemanticsRevision);
    EXPECT_EQ(updater.treeViewMetrics(treeView).value(), committedMetrics);
    committedFirst = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(committedFirst, nullptr);
    EXPECT_EQ(committedFirst->name, "Old");

    source.failingIndex = (std::numeric_limits<u64>::max)();
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    EXPECT_EQ(findVirtualItem(context->publication().committedSemantics(), 0)->name, "New");
    const UI::UITreeViewMetrics recoveredMetrics = updater.treeViewMetrics(treeView).value();
    const u64 recoveredRevision = context->publication().committedLayout().layoutRevision();

    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 20.0F,
                                                    .overscanRows = 2,
                                                    .wheelStep = 20.0F,
                                                }));
    const Core::Status poolOverflow = context->publication().commitLayout({.width = 100.0F, .height = 100.0F});
    ASSERT_FALSE(poolOverflow.has_value());
    EXPECT_EQ(poolOverflow.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(context->publication().committedLayout().layoutRevision(), recoveredRevision);
    EXPECT_EQ(updater.treeViewMetrics(treeView).value(), recoveredMetrics);
}

TEST_F(UITreeViewTest, ExpansionRejectionLeavesVisibleProjectionUnchanged)
{
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    MutableTreeDataSource source;

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = 10}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(160.0F, 120.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(160.0F, 120.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {.rowHeight = 24.0F, .overscanRows = 1}));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    assertOk(updater.setTreeViewSelectedIndex(treeView, 0));
    assertOk(context->input().requestFocus(treeView));
    source.rejectExpansion = true;

    auto rejected = context->input().routeTreeViewCommand(UI::UITreeViewCommand::ToggleExpanded, true);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_TRUE(source.nodes[0].expanded);
    EXPECT_EQ(source.visibleCount, 6U);
    assertOk(context->publication().commitLayout({.width = 160.0F, .height = 120.0F}));
    EXPECT_EQ(updater.treeViewMetrics(treeView).value().logicalItemCount, 6U);
    EXPECT_EQ(updater.treeViewSelection(treeView).value().key, 1U);
}

TEST_F(UITreeViewTest, InternalRowsCannotBeDestroyedIndependently)
{
    constexpr u32 RowCapacity = 6;
    auto context = createContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 10};

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 60.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(100.0F, 60.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {.rowHeight = 20.0F, .overscanRows = 1}));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 60.0F}));
    const UI::UISemanticsEntry* row = findVirtualItem(context->publication().committedSemantics(), 0);
    ASSERT_NE(row, nullptr);

    const Core::Status rejected = updater.destroy(row->node);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidControlValue);
    EXPECT_EQ(context->liveNodeCount(), RowCapacity + 2U);

    assertOk(updater.destroy(treeView));
    EXPECT_EQ(context->liveNodeCount(), 1U);
}

TEST_F(UITreeViewTest, WheelAndCommitRemainAllocationFreeAfterWarmup)
{
    constexpr u32 RowCapacity = 12;
    ObservingMemoryResource resource;
    auto context = createContext(window, ContextNodeCapacity, resource);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 1'000};

    const UI::UINodeId treeView = *updater.createElement(root.rootNodeId(), UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(100.0F, 100.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(100.0F, 100.0F)));
    assertOk(updater.setTreeViewStyle(treeView, {
                                                    .rowHeight = 20.0F,
                                                    .overscanRows = 2,
                                                    .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
                                                    .wheelStep = 20.0F,
                                                }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
    assertOk(updater.scrollTreeViewToIndex(treeView, 10, UI::UITreeViewScrollAlignment::Start));
    assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    const usize allocationCount = resource.allocationCount();

    for (u64 routeIndex = 0; routeIndex < 200; ++routeIndex)
    {
        const float wheelDelta = routeIndex % 2 == 0 ? -1.0F : 1.0F;
        auto routed =
            context->input().routePointerInput(pointerInput(window, UI::UIRoutedPointerEventKind::Wheel, routeIndex + 1,
                                                    {.x = 50.0F, .y = 50.0F}, {.x = 0.0F, .y = wheelDelta}));
        ASSERT_TRUE(routed.has_value()) << (routed ? "" : routed.error().message);
        EXPECT_TRUE(routed->consumed);
        assertOk(context->publication().commitLayout({.width = 100.0F, .height = 100.0F}));
    }
    EXPECT_EQ(resource.allocationCount(), allocationCount);
}

TEST_F(UITreeViewTest, ProductChromeKeepsConsecutiveRowTextInsideRequestedBounds)
{
    constexpr u32 RowCapacity = 4;
    auto context = createProductContext(window, ContextNodeCapacity);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    auto updater = createUpdater(*context, root);
    FlatTreeDataSource source{.count = 2, .label = "Row"};

    const UI::UINodeId treeView = *updater.createElement(
        root.rootNodeId(),
        UI::makeTreeViewElement({.materializedItemCapacity = RowCapacity}));
    assertOk(updater.setLayoutStyle(root.rootNodeId(), fixedSize(180.0F, 80.0F)));
    assertOk(updater.setLayoutStyle(treeView, fixedSize(180.0F, 80.0F)));
    assertOk(updater.setTreeViewStyle(
        treeView,
        {
            .rowHeight = 24.0F,
            .overscanRows = 0,
            .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden,
            .wheelStep = 24.0F,
        }));
    assertOk(updater.setTreeViewDataSource(treeView, source.view()));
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

} // namespace
} // namespace Tina::Tests
