#include <gtest/gtest.h>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/id/GenerationPool.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>
#include <tina/ui/UI.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <memory_resource>
#include <string>
#include <utility>
#include <vector>

namespace Tina::Tests {
namespace {
using namespace UI;
using Kind = UIRoutedPointerEventKind;
using Button = Platform::PointerButton;
using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

UILayoutStyle fixed(float w, float h)
{
    UILayoutStyle layout;
    layout.size = {UILayoutLength::Px(w), UILayoutLength::Px(h)};
    return layout;
}

class UIEditingControlTest : public testing::Test {
  protected:
    void SetUp() override
    {
        auto pool = WindowPool::Create(1);
        ASSERT_TRUE(pool);
        windows = std::make_unique<WindowPool>(std::move(*pool));
        window = windows->tryEmplace(1).value();
        auto created = UIContext::Create(window, {.nodeCapacity = 128, .rootCapacity = 1,
            .paintSnapshotCapacity = 4096, .canvasCommandCapacity = 2048,
            .routePathCapacity = 128, .routedPointerListenerCapacity = 96, .textByteCapacity = 8192});
        ASSERT_TRUE(created) << created.error().message;
        context = std::move(*created);
        root = context->authoring().rootBuilder().createRoot().value();
        tree = context->authoring().treeUpdater(root).value();
        ok(tree.setLayoutStyle(root.rootNodeId(), fixed(720, 640)));
    }

    void ok(Core::Status status) { ASSERT_TRUE(status) << status.error().message; }
    void commit() { ok(context->publication().commitLayout({720, 640})); }
    UILogicalPoint point(UINodeId node, float x = 5, float y = 5)
    {
        auto box = tree.committedLayoutRect(node);
        EXPECT_TRUE(box) << box.error().message;
        return box ? UILogicalPoint{box->x + x, box->y + y} : UILogicalPoint{};
    }
    void send(Kind kind, UILogicalPoint p, Button button = Button::Primary,
              UIKeyModifiers keys = {}, float wheel = 0, Platform::PointerId pointer = Platform::PrimaryPointerId)
    {
        ++sequence;
        auto result = context->input().routePointerInput({.platformFrame = {sequence},
            .sourceSequence = sequence, .window = window, .pointer = pointer, .kind = kind, .position = p,
            .delta = {0, wheel}, .button = button, .modifiers = keys});
        ASSERT_TRUE(result) << result.error().message;
        EXPECT_TRUE(result->consumed);
    }
    void drag(UILogicalPoint a, UILogicalPoint b, Button button = Button::Primary)
    {
        send(Kind::ButtonDown, a, button);
        send(Kind::Move, b, button);
        send(Kind::ButtonUp, b, button);
        EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId));
    }
    std::unique_ptr<WindowPool> windows;
    Platform::WindowId window{};
    std::unique_ptr<UIContext> context;
    UIRootOwner root;
    UITreeUpdater tree;
    u64 sequence = 0;
};

TEST_F(UIEditingControlTest, PropertyGridUsesTypedRowsAndDragCancellationRestoresText)
{
    UIPropertyGrid grid;
    const std::array rows{
        UIProperty{.key = 41, .label = "Position", .kind = UIPropertyKind::Vector3, .values = {1, 2, 3},
                   .spec = {-50, 50, 0.5F, 1}},
        UIProperty{.key = 42, .label = "Visible", .kind = UIPropertyKind::Toggle, .checked = true},
        UIProperty{.key = 43, .label = "Name", .kind = UIPropertyKind::Text, .text = "Node"},
        UIProperty{.key = 44, .label = "Scale", .values = {2}, .enabled = false},
    };
    auto built = grid.build(tree, root.rootNodeId(), rows, fixed(600, 160));
    ASSERT_TRUE(built) << built.error().message;
    commit();
    const auto* position = grid.find(41);
    ASSERT_NE(position, nullptr);
    EXPECT_TRUE(tree.isChecked(grid.find(42)->editors[0]).value());
    EXPECT_EQ(tree.text(grid.find(43)->editors[0]).value(), "Node");
    EXPECT_FALSE(tree.isEnabled(grid.find(44)->editors[0]).value());
    const auto start = point(position->handles[1]);
    send(Kind::ButtonDown, start);
    ASSERT_TRUE(grid.dragging());
    send(Kind::Move, {start.x + 16, start.y});
    ok(grid.sync(tree));
    EXPECT_FLOAT_EQ(grid.value(41, 1).value(), 4.0F);
    EXPECT_EQ(tree.text(position->editors[1]).value(), "4.0");
    ok(context->input().cancelPointerInteraction(window));
    EXPECT_FALSE(grid.dragging());
    ok(grid.sync(tree));
    EXPECT_FLOAT_EQ(grid.value(41, 1).value(), 2.0F);
    EXPECT_EQ(tree.text(position->editors[1]).value(), "2.0");
    ok(tree.setText(position->editors[2], "51.2"));
    ok(grid.commitText(tree, 41, 2));
    EXPECT_EQ(grid.value(41, 2).value(), 50.0F);
    EXPECT_EQ(tree.text(position->editors[2]).value(), "50.0");
    ok(tree.setText(position->editors[2], "NaN"));
    EXPECT_FALSE(grid.commitText(tree, 41, 2));
    EXPECT_EQ(grid.value(41, 2).value(), 50.0F);
    ok(tree.requestFocus(position->editors[2]));
    ok(grid.sync(tree));
    ok(tree.clearFocus());
    ok(grid.sync(tree));
    EXPECT_EQ(tree.text(position->editors[2]).value(), "50.0");
    EXPECT_FALSE(grid.value(42));
    EXPECT_FALSE(grid.setValue(tree, 41, 3, 1));
}

TEST_F(UIEditingControlTest, PropertyEditsSurviveSameBatchFocusChangesAndEnterBeforeSync)
{
    UIPropertyGrid grid;
    ASSERT_TRUE(grid.buildVectorField(tree, root.rootNodeId(),
        {.label = "Offset", .dimensions = 2, .spec = {-10, 10, 0.5F, 1}}, fixed(420, 32)));
    commit();
    const auto x = grid.find()->editors[0];
    const auto y = grid.find()->editors[1];
    auto text = context->text();
    ASSERT_TRUE(tree.requestFocus(x));
    ASSERT_TRUE(text.routeTextEditCommand(window, {1}, 1, UITextEditCommand::SelectAll));
    ASSERT_TRUE(text.routeTextInput(window, {1}, 2, "7.7"));
    ASSERT_TRUE(tree.requestFocus(y));
    ASSERT_TRUE(text.routeTextEditCommand(window, {1}, 3, UITextEditCommand::SelectAll));
    ASSERT_TRUE(text.routeTextInput(window, {1}, 4, "-15"));
    ASSERT_TRUE(text.routeTextEditCommand(window, {1}, 5, UITextEditCommand::Submit));
    ASSERT_TRUE(grid.sync(tree));
    EXPECT_EQ(tree.focusedNode().value(), y);
    EXPECT_FLOAT_EQ(grid.value(1, 0).value(), 7.5F);
    EXPECT_FLOAT_EQ(grid.value(1, 1).value(), -10.0F);
    EXPECT_EQ(tree.text(x).value(), "7.5");
    EXPECT_EQ(tree.text(y).value(), "-10.0");
    const auto revision = grid.revision();
    ASSERT_TRUE(tree.setText(y, "-"));
    ASSERT_TRUE(grid.sync(tree));
    EXPECT_EQ(tree.text(y).value(), "-");
    ASSERT_TRUE(text.routeTextEditCommand(window, {2}, 6, UITextEditCommand::Submit));
    ASSERT_TRUE(grid.sync(tree));
    EXPECT_EQ(tree.text(y).value(), "-10.0");
    for (int i = 0; i < 20; ++i) ASSERT_TRUE(grid.sync(tree));
    EXPECT_EQ(grid.revision(), revision);
}

TEST_F(UIEditingControlTest, ScopedAndWindowCancellationRestoreEachCapturedGestureOnlyOnce)
{
    UIPropertyGrid grid;
    UIZoomCanvas canvas;
    ASSERT_TRUE(grid.buildDragNumberField(tree, root.rootNodeId(), {.label = "Weight"}, fixed(320, 32)));
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {400, 160}}));
    commit();
    const auto a = point(grid.find()->handles[0]);
    const auto b = point(canvas.root(), 50, 50);
    const auto begin = [&] {
        send(Kind::ButtonDown, a, Button::Primary, {}, 0, 1);
        send(Kind::Move, {a.x + 16, a.y}, Button::Primary, {}, 0, 1);
        send(Kind::ButtonDown, b, Button::Primary, {}, 0, 2);
        send(Kind::Move, {b.x - 30, b.y}, Button::Primary, {}, 0, 2);
        EXPECT_TRUE(grid.dragging());
        EXPECT_TRUE(canvas.dragging());
        EXPECT_EQ(canvas.view().pan.x, -30);
        EXPECT_GT(grid.value().value(), 0);
    };
    begin();
    ASSERT_TRUE(context->input().cancelPointerInteraction(window, 1));
    EXPECT_EQ(grid.value().value(), 0);
    EXPECT_FALSE(grid.dragging());
    EXPECT_TRUE(canvas.dragging());
    EXPECT_EQ(context->input().pointerCapture(2), canvas.root());
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_EQ(canvas.view(), UICanvasView{});
    begin();
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_FALSE(grid.dragging());
    EXPECT_FALSE(canvas.dragging());
    EXPECT_EQ(grid.value().value(), 0);
    EXPECT_EQ(canvas.view(), UICanvasView{});
    const auto revision = canvas.revision();
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_EQ(canvas.revision(), revision);
    EXPECT_FALSE(canvas.takePick());
}

TEST_F(UIEditingControlTest, ScalarAndVectorProfilesValidateBeforeMountAndDragIndependently)
{
    UIPropertyGrid scalar;
    const auto parent = root.rootNodeId();
    EXPECT_FALSE(scalar.buildVectorField(tree, parent, {.label = "Invalid", .dimensions = 5}));
    EXPECT_EQ(context->liveNodeCount(), 1u);
    ok(scalar.buildDragNumberField(tree, parent, {.label = "Weight", .spec = {-100, 100, 1, 0}}, fixed(320, 32)));
    std::array<UIPropertyGrid, 3> vectors;
    for (u8 i = 0; i < 3; ++i)
    {
        const auto dimensions = static_cast<u8>(i + 2);
        auto result = vectors[i].buildVectorField(tree, parent, {.label = "Axis", .values = {1, 2, 3, 4},
            .dimensions = dimensions}, fixed(620, 32));
        ASSERT_TRUE(result) << result.error().message;
        EXPECT_EQ(vectors[i].find()->dimensions, dimensions);
        EXPECT_EQ(vectors[i].value(1, dimensions - 1).value(), dimensions);
    }
    commit();
    const auto p = point(scalar.find()->handles[0]);
    drag(p, {p.x + 20, p.y});
    ok(scalar.sync(tree));
    EXPECT_EQ(scalar.value().value(), 5);
    EXPECT_EQ(tree.text(scalar.find()->editors[0]).value(), "5");
    EXPECT_EQ(vectors[0].value().value(), 1);
    ok(tree.destroy(scalar.root()));
    EXPECT_FALSE(scalar.sync(tree));
}

TEST_F(UIEditingControlTest, DockDragSplitsMergesAndPreservesChildState)
{
    UIDockLayout dock;
    const std::array panels{UIDockPanel{1, "World"}, UIDockPanel{2, "Assets"}, UIDockPanel{3, "Inspector"}};
    auto built = dock.build(tree, root.rootNodeId(), panels, {600, 400});
    ASSERT_TRUE(built) << built.error().message;
    const auto content = dock.panel(2)->content;
    auto child = tree.createElement(content, makeTextEditElement("Unsaved"));
    ASSERT_TRUE(child);
    commit();
    ASSERT_TRUE(dock.active(1));
    const auto at = point(dock.panel(2)->tab);
    send(Kind::ButtonDown, at);
    send(Kind::Move, point(dock.root(), 590, 180));
    ok(dock.sync(tree));
    commit();
    send(Kind::ButtonUp, point(dock.root(), 590, 180));
    ok(dock.sync(tree));
    commit();
    EXPECT_TRUE(dock.active(1));
    EXPECT_TRUE(dock.active(2));
    EXPECT_GT(dock.panelRect(2).x, dock.panelRect(1).right());
    const float before = dock.panelRect(1).width;
    drag(point(dock.root(), before + 3, 60), point(dock.root(), before + 33, 60));
    EXPECT_NEAR(dock.panelRect(1).width, before + 30, 0.1F);
    ok(dock.dock(3, 2, UIDockPlacement::Bottom, 0.25F));
    EXPECT_GT(dock.panelRect(3).y, dock.panelRect(2).bottom());
    ok(dock.dock(2, 1, UIDockPlacement::Center));
    ok(dock.dock(3, 1, UIDockPlacement::Center));
    ok(dock.activate(2));
    ok(dock.sync(tree));
    commit();
    EXPECT_FALSE(dock.active(1));
    EXPECT_EQ(dock.panelRect(2).width, 600.0F);
    EXPECT_EQ(dock.panel(2)->content, content);
    EXPECT_EQ(tree.text(*child).value(), "Unsaved");
    EXPECT_FALSE(dock.dock(1, 1, UIDockPlacement::Left));
}

TEST_F(UIEditingControlTest, DockReusesAllSplitSlotsAcrossRepeatedCollapseAndResize)
{
    UIDockLayout dock;
    std::array<UIDockPanel, UIDockLayout::Capacity> panels{};
    for (usize i = 0; i < panels.size(); ++i) panels[i] = {i + 1, "Tab"};
    ASSERT_TRUE(dock.build(tree, root.rootNodeId(), panels, {640, 480}));
    const auto nodeCount = context->liveNodeCount();
    const auto child = dock.panel(16)->content;
    for (int pass = 0; pass < 3; ++pass)
    {
        for (u64 i = 2; i <= panels.size(); ++i)
            ASSERT_TRUE(dock.dock(i, i / 2, i % 2 ? UIDockPlacement::Right : UIDockPlacement::Bottom));
        for (const auto& panel : panels) EXPECT_TRUE(dock.active(panel.key));
        ASSERT_TRUE(dock.sync(tree));
        commit();
        for (u64 i = 1; i < panels.size(); ++i)
            ASSERT_TRUE(dock.dock(i, 16, UIDockPlacement::Center));
        ASSERT_TRUE(dock.sync(tree));
        commit();
        EXPECT_EQ(dock.panelRect(16).width, 640);
        EXPECT_EQ(dock.panel(16)->content, child);
        EXPECT_EQ(context->liveNodeCount(), nodeCount);
    }
    ASSERT_TRUE(tree.setLayoutStyle(dock.root(), fixed(80, 40)));
    commit();
    ASSERT_TRUE(dock.dock(1, 16, UIDockPlacement::Top));
    ASSERT_TRUE(dock.sync(tree));
    commit();
    EXPECT_LE(dock.panelRect(16).bottom(), 40);
}

using DockBytes = std::array<std::byte, UIDockLayout::MaxLayoutBytes>;

TEST_F(UIEditingControlTest, DockLayoutFileRoundTripUsesStableKeysAndCurrentSize)
{
    constexpr u64 world = 0xfedcba9876543210ULL;
    const std::array panels{UIDockPanel{world, "World"}, UIDockPanel{2, "Inspector"}, UIDockPanel{3, "Log"},
                            UIDockPanel{4, "Assets"}, UIDockPanel{5, "History"}};
    UIDockLayout source;
    ASSERT_TRUE(source.build(tree, root.rootNodeId(), panels, {460, 320}));
    ASSERT_TRUE(source.dock(2, world, UIDockPlacement::Right, 0.25F));
    ASSERT_TRUE(source.dock(3, 2, UIDockPlacement::Bottom, 0.4F));
    ASSERT_TRUE(source.activate(4));
    DockBytes saved{};
    const auto size = source.saveLayout(saved);
    ASSERT_TRUE(size);
    const auto path = std::filesystem::temp_directory_path() / ("tina-dock-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
    const auto utf8 = path.u8string();
    const std::string name(utf8.begin(), utf8.end());
    ASSERT_TRUE(Core::writeFile(name, std::span{saved}.first(*size)));
    const auto cleanup = Core::makeScopeExit([&]() noexcept {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    });
    ASSERT_TRUE(tree.destroy(source.root()));
    ASSERT_FALSE(source.resetLayout());

    UIDockLayout dock;
    const std::array reordered{panels[4], panels[3], panels[2], panels[1], UIDockPanel{world, "Scene"}};
    ASSERT_TRUE(dock.build(tree, root.rootNodeId(), reordered, {606, 406}));
    const auto* assets = dock.panel(4);
    const auto content = assets->content;
    auto child = tree.createElement(content, makeTextEditElement("Unsaved"));
    ASSERT_TRUE(child);
    const auto nodes = context->liveNodeCount();
    const auto file = Core::readFile(name, {.maxBytes = UIDockLayout::MaxLayoutBytes,
                                           .memoryResource = std::pmr::get_default_resource()});
    ASSERT_TRUE(file) << file.error().message;
    const auto before = dock.revision();
    ASSERT_TRUE(dock.restoreLayout(*file));
    EXPECT_EQ(dock.revision(), before + 1);
    ASSERT_TRUE(dock.restoreLayout(*file));
    EXPECT_EQ(dock.revision(), before + 1);
    ASSERT_TRUE(dock.sync(tree));
    commit();
    EXPECT_EQ(dock.panel(4), assets);
    EXPECT_EQ(assets->content, content);
    EXPECT_EQ(tree.text(dock.panel(world)->tab).value(), "Scene");
    EXPECT_TRUE(dock.active(4));
    EXPECT_TRUE(dock.active(2));
    EXPECT_TRUE(dock.active(3));
    EXPECT_FALSE(dock.active(world));
    EXPECT_FLOAT_EQ(dock.panelRect(world).width, 450);
    EXPECT_FLOAT_EQ(dock.panelRect(2).width, 150);
    EXPECT_FLOAT_EQ(dock.panelRect(2).height, 240);
    EXPECT_FLOAT_EQ(dock.panelRect(3).y, 246);
    EXPECT_LT(point(dock.panel(world)->tab).x, point(assets->tab).x);
    EXPECT_LT(point(assets->tab).x, point(dock.panel(5)->tab).x);
    DockBytes again{};
    ASSERT_EQ(dock.saveLayout(again).value(), *size);
    EXPECT_EQ(again, saved);

    // Moving the active tab chooses the first remaining tab in saved order.
    ASSERT_TRUE(dock.dock(4, 2, UIDockPlacement::Center));
    EXPECT_TRUE(dock.active(world));
    ASSERT_TRUE(dock.resetLayout());
    const auto reset = dock.revision();
    ASSERT_TRUE(dock.resetLayout());
    EXPECT_EQ(dock.revision(), reset);
    ASSERT_TRUE(dock.sync(tree));
    commit();
    EXPECT_TRUE(dock.active(5));
    EXPECT_FALSE(dock.active(4));
    EXPECT_FLOAT_EQ(dock.panelRect(4).width, 606);
    EXPECT_LT(point(dock.panel(5)->tab).x, point(assets->tab).x);
    EXPECT_LT(point(assets->tab).x, point(dock.panel(world)->tab).x);
    EXPECT_EQ(tree.text(*child).value(), "Unsaved");
    EXPECT_EQ(context->liveNodeCount(), nodes);
}

TEST_F(UIEditingControlTest, DockLayoutRejectsMalformedDataWithoutPartialChanges)
{
    // Schema 1: two groups split in half, tabs 1 and 3 on the left (3 active).
    constexpr u8 fixture[]{
        'T','D','C','K', 1, 3, 'H', 0,0,0,0x3f,
        'T',2,1, 0, 1,0,0,0,0,0,0,0, 2, 3,0,0,0,0,0,0,0,
        'T',1,0, 1, 2,0,0,0,0,0,0,0};
    const auto bytes = std::as_bytes(std::span{fixture});
    const std::array panels{UIDockPanel{1, "Scene"}, UIDockPanel{2, "Log"}, UIDockPanel{3, "Assets"}};
    UIDockLayout dock;
    ASSERT_TRUE(dock.build(tree, root.rootNodeId(), panels, {606, 406}));
    ASSERT_TRUE(dock.restoreLayout(bytes));
    EXPECT_TRUE(dock.active(3));
    EXPECT_FLOAT_EQ(dock.panelRect(1).width, 300);
    DockBytes saved{};
    ASSERT_EQ(dock.saveLayout(saved).value(), bytes.size());
    EXPECT_TRUE(std::ranges::equal(std::span{saved}.first(bytes.size()), bytes));
    ASSERT_TRUE(dock.dock(3, 2, UIDockPlacement::Top, 0.3F));
    const auto revision = dock.revision();
    const auto rect = dock.panelRect(3);
    DockBytes before{};
    const auto size = dock.saveLayout(before).value();
    for (usize end = 0; end < bytes.size(); ++end)
        EXPECT_FALSE(dock.restoreLayout(bytes.first(end))) << end;
    EXPECT_FALSE(dock.restoreLayout(std::span{saved}.first(bytes.size() + 1)));
    const auto reject = [&](usize offset, u8 value) {
        auto bad = saved;
        bad[offset] = std::byte{value};
        EXPECT_FALSE(dock.restoreLayout(std::span{bad}.first(bytes.size()))) << offset;
    };
    reject(0, 'X');  // magic
    reject(4, 2);    // unsupported version
    reject(5, 4);    // different panel count
    reject(6, '?');  // unknown node
    reject(10, 0);   // zero fraction
    reject(10, 0x40); // fraction above one
    reject(12, 0);   // empty group
    reject(13, 2);   // active tab out of range
    reject(23, 0);   // repeated rank
    reject(35, 3);   // rank beyond count
    reject(36, 3);   // duplicate key in last group
    reject(36, 9);   // unknown key in last group
    auto bad = saved;
    bad[9] = std::byte{0xc0};
    bad[10] = std::byte{0x7f}; // NaN
    EXPECT_FALSE(dock.restoreLayout(std::span{bad}.first(bytes.size())));
    for (usize offset : {11U, 16U}) std::copy_n(saved.begin() + 6, 5, bad.begin() + offset);
    bad[9] = saved[9];
    bad[10] = saved[10];
    EXPECT_FALSE(dock.restoreLayout(std::span{bad}.first(bytes.size()))); // too many splits
    EXPECT_EQ(dock.revision(), revision);
    EXPECT_EQ(dock.panelRect(3), rect);
    DockBytes after{};
    EXPECT_EQ(dock.saveLayout(after).value(), size);
    EXPECT_EQ(after, before);
}

TEST_F(UIEditingControlTest, DockLayoutAtMaximumDepthFitsExactBufferAndCanBeRedocked)
{
    UIDockLayout dock;
    DockBytes saved{};
    EXPECT_FALSE(dock.saveLayout(saved));
    EXPECT_FALSE(dock.restoreLayout(saved));
    EXPECT_FALSE(dock.resetLayout());
    std::array<UIDockPanel, UIDockLayout::Capacity> panels{};
    for (usize i = 0; i < panels.size(); ++i) panels[i] = {i + 1, "Panel"};
    ASSERT_TRUE(dock.build(tree, root.rootNodeId(), panels, {640, 480}));
    for (u64 key = 2; key <= panels.size(); ++key)
        ASSERT_TRUE(dock.dock(key, 1, UIDockPlacement::Right, 0.1F));
    const auto left = dock.panelRect(1);
    saved.fill(std::byte{0xa5});
    const auto unchanged = saved;
    auto tooSmall = dock.saveLayout(std::span{saved}.first(saved.size() - 1));
    ASSERT_FALSE(tooSmall);
    EXPECT_EQ(tooSmall.error().code, UIErrorCode::CapacityExceeded);
    EXPECT_EQ(saved, unchanged);
    ASSERT_EQ(dock.saveLayout(saved).value(), saved.size());
    ASSERT_TRUE(dock.resetLayout());
    ASSERT_TRUE(dock.restoreLayout(saved));
    EXPECT_EQ(dock.panelRect(1), left);
    for (const auto& panel : panels) EXPECT_TRUE(dock.active(panel.key));
    ASSERT_TRUE(dock.dock(2, 1, UIDockPlacement::Center));
    ASSERT_TRUE(dock.dock(2, 1, UIDockPlacement::Bottom, 0.9F));
    ASSERT_TRUE(dock.sync(tree));
    commit();
    EXPECT_GT(dock.panelRect(2).y, dock.panelRect(1).bottom());
}

TEST_F(UIEditingControlTest, DockLayoutPersistenceDoesNotInterruptTabOrDividerCapture)
{
    UIDockLayout dock;
    const std::array panels{UIDockPanel{1, "Scene"}, UIDockPanel{2, "Assets"}};
    ASSERT_TRUE(dock.build(tree, root.rootNodeId(), panels, {606, 406}));
    DockBytes saved{};
    const auto size = dock.saveLayout(saved).value();
    ASSERT_TRUE(dock.dock(2, 1, UIDockPlacement::Right));
    ASSERT_TRUE(dock.sync(tree));
    commit();
    for (const auto start : {point(dock.panel(2)->tab), point(dock.root(), 303, 60)})
    {
        send(Kind::ButtonDown, start);
        send(Kind::Move, point(dock.root(), 140, 100));
        ASSERT_TRUE(dock.dragging());
        const auto revision = dock.revision();
        DockBytes output{};
        EXPECT_FALSE(dock.saveLayout(output));
        EXPECT_FALSE(dock.restoreLayout(std::span{saved}.first(size)));
        EXPECT_FALSE(dock.resetLayout());
        EXPECT_EQ(dock.revision(), revision);
        EXPECT_TRUE(context->input().pointerCapture(Platform::PrimaryPointerId));
        ASSERT_TRUE(context->input().cancelPointerInteraction(window));
        EXPECT_FALSE(dock.dragging());
        EXPECT_FLOAT_EQ(dock.panelRect(1).width, 300);
    }
    ASSERT_TRUE(dock.restoreLayout(std::span{saved}.first(size)));
    EXPECT_FLOAT_EQ(dock.panelRect(1).width, 606);
}

TEST_F(UIEditingControlTest, GradientInterpolatesAlphaAndCurveReordersWithoutChangingKeys)
{
    UITrackEditor gradient;
    UITrackEditor curve;
    const std::array keys{UITrackKey{.key = 8, .time = 1, .value = 1, .color = rgb(0xff0000)},
                          UITrackKey{.key = 9, .time = 0, .color = rgb(0x0000ff, 0)}};
    auto built = gradient.build(tree, root.rootNodeId(), {.kind = UITrackKind::Gradient, .size = {216, 60}, .keys = keys});
    ASSERT_TRUE(built) << built.error().message;
    built = curve.build(tree, root.rootNodeId(), {.size = {216, 116}, .snap = 0.1F, .keys = keys});
    ASSERT_TRUE(built) << built.error().message;
    commit();
    EXPECT_EQ(gradient.sample(0.5F)->color, rgba8(128, 0, 128, 128));
    drag(point(gradient.root(), 108, 20), point(gradient.root(), 108, 20));
    ASSERT_EQ(gradient.keys().size(), 3u);
    auto stop = gradient.keys()[1];
    stop.color = rgb(0x00ff00);
    ok(gradient.update(stop));
    ok(gradient.sync(tree));
    EXPECT_EQ(gradient.sample(0.5F)->color, stop.color);
    drag(point(curve.root(), 108, 33), point(curve.root(), 151, 58));
    ASSERT_EQ(curve.keys().size(), 3u);
    const auto id = curve.selectedKey();
    EXPECT_EQ(curve.keys()[1].key, id);
    EXPECT_NEAR(curve.keys()[1].time, 0.7F, 0.001F);
    EXPECT_FLOAT_EQ(curve.keys()[1].value, 0.5F);
    EXPECT_FALSE(curve.insert({.key = 77, .time = 1}));
    EXPECT_FALSE(curve.update({.key = id, .time = -1}));
    ok(curve.insert({.key = 15, .time = 0.3F, .value = 0.7F, .interpolation = UITrackInterpolation::Hold}));
    EXPECT_FLOAT_EQ(curve.sample(0.6F)->value, 0.7F);
    ok(curve.update({.key = id, .time = 0.2F, .value = 0.5F, .interpolation = UITrackInterpolation::Smooth}));
    EXPECT_EQ(curve.keys()[1].key, id);
    EXPECT_NEAR(curve.sample(0.25F)->value, 0.6F, 0.0001F);
    ok(curve.sync(tree));
    commit();
    EXPECT_GT(context->publication().committedPaint().entries().size(), 100u);
}

TEST_F(UIEditingControlTest, TimelineScrubsSnapsAndCancelsAcrossLanes)
{
    UITrackEditor track;
    auto built = track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Timeline, .size = {216, 118},
                                                       .duration = 10, .snap = 1, .lanes = 2});
    ASSERT_TRUE(built) << built.error().message;
    commit();
    drag({28, 6}, {110, 6});
    EXPECT_EQ(track.playhead(), 5);
    drag({47, 43}, {90, 93});
    ASSERT_EQ(track.keys().size(), 1u);
    EXPECT_EQ(track.keys()[0].time, 4);
    EXPECT_EQ(track.keys()[0].lane, 1);
    ok(track.insert({.key = 42, .time = 4, .lane = 0}));
    send(Kind::ButtonDown, {88, 93});
    send(Kind::Move, {188, 43});
    ok(context->input().cancelPointerInteraction(window));
    ASSERT_EQ(track.keys().size(), 2u);
    EXPECT_EQ(track.keys()[1].time, 4);
    EXPECT_EQ(track.keys()[1].lane, 1);
    drag({88, 93}, {88, 93}, Button::Secondary);
    EXPECT_EQ(track.keys().size(), 1u);
    EXPECT_EQ(track.keys()[0].key, 42u);
    EXPECT_FALSE(track.sample(1, 1));
    ok(track.sync(tree));
    commit();
}

TEST_F(UIEditingControlTest, TimelineZoomAnchorsAtPointerAndPanCancelsWithoutEditing)
{
    UITrackEditor track;
    ASSERT_TRUE(track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Timeline, .size = {216, 118},
        .duration = 100, .snap = 1, .lanes = 2}));
    commit();
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{0, 100}));
    EXPECT_EQ(context->statistics().activeRoutedPointerListenerCount, 5u);
    send(Kind::Wheel, {58, 6}, Button::Primary, {}, 4);
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{12.5F, 62.5F}));
    drag({58, 6}, {58, 6});
    EXPECT_EQ(track.playhead(), 25);
    send(Kind::ButtonDown, {108, 43}, Button::Middle);
    send(Kind::Move, {68, 43}, Button::Middle);
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{22.5F, 72.5F}));
    EXPECT_FALSE(track.setVisibleTimeRange({0, 1}));
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_FALSE(track.dragging());
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{12.5F, 62.5F}));
    drag({108, 43}, {508, 43}, Button::Middle);
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{0, 50}));
    drag({108, 43}, {-292, 43}, Button::Middle);
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{50, 100}));
    send(Kind::Wheel, {58, 6}, Button::Primary, {}, -4);
    EXPECT_EQ(track.visibleTimeRange(), (UITrackTimeRange{0, 100}));
    EXPECT_EQ(track.playhead(), 25);
    EXPECT_TRUE(track.keys().empty());

    ASSERT_TRUE(track.setVisibleTimeRange({40, 60}));
    const auto revision = track.revision();
    EXPECT_TRUE(track.setVisibleTimeRange({40, 60}));
    EXPECT_FALSE(track.setVisibleTimeRange({0, 0}));
    EXPECT_FALSE(track.setVisibleTimeRange({60, 40}));
    EXPECT_FALSE(track.setVisibleTimeRange({-1, 40}));
    EXPECT_FALSE(track.setVisibleTimeRange({0, 101}));
    EXPECT_FALSE(track.setVisibleTimeRange({std::numeric_limits<float>::quiet_NaN(), 60}));
    EXPECT_FALSE(track.setVisibleTimeRange({0, std::numeric_limits<float>::infinity()}));
    EXPECT_EQ(track.revision(), revision);
    drag({58, 43}, {137, 93});
    ASSERT_EQ(track.keys().size(), 1u);
    EXPECT_EQ(track.keys().front().time, 53);
    EXPECT_EQ(track.keys().front().lane, 1);
    ASSERT_TRUE(track.sync(tree));
    commit();
}

TEST_F(UIEditingControlTest, TimelinePaintAndInputShareInclusiveWindowButSamplingUsesWholeTrack)
{
    UITrackEditor track;
    const std::array seed{UITrackKey{.key = 1, .time = 39.75F, .lane = 1},
                          UITrackKey{.key = 2, .time = 40}, UITrackKey{.key = 3, .time = 50},
                          UITrackKey{.key = 4, .time = 60}, UITrackKey{.key = 5, .time = 60.25F, .lane = 1}};
    ASSERT_TRUE(track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Timeline, .size = {216, 118},
        .duration = 100, .lanes = 2, .keys = seed}));
    ASSERT_TRUE(track.setVisibleTimeRange({40, 60}));
    ASSERT_TRUE(track.sync(tree));
    commit();
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 17u + 2u + 3u);
    std::vector<float> centers;
    for (const auto& item : context->publication().committedPaint().entries())
        if (item.kind == UICommittedPaintKind::SolidEllipse)
            centers.push_back(item.worldRect.x + item.worldRect.width / 2);
    EXPECT_EQ(centers, (std::vector<float>{8, 108, 208}));
    EXPECT_EQ(track.sample(39.75F, 1)->key, 1u);
    EXPECT_EQ(track.sample(60.25F, 1)->key, 5u);
    // The hidden key at 39.75 would be inside the nine-pixel hit radius.
    drag({8, 93}, {8, 93});
    EXPECT_EQ(track.keys().size(), 6u);
    EXPECT_EQ(track.sample(40, 1)->key, 6u);
    drag({108, 6}, {208, 6});
    EXPECT_EQ(track.playhead(), 60);
    ASSERT_TRUE(track.sync(tree));
    commit();
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 17u + 2u + 4u + 2u);
    ASSERT_TRUE(track.setVisibleTimeRange({70, 80}));
    ASSERT_TRUE(track.sync(tree));
    commit();
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 17u + 2u);
    EXPECT_EQ(track.selectedKey(), 6u);
    EXPECT_EQ(track.playhead(), 60);
}

TEST_F(UIEditingControlTest, TimelineIndexedKeysSurviveDragAcrossLanesCollisionCancellationAndErase)
{
    std::array<UITrackKey, 256> seed{};
    for (usize i = 0; i < seed.size(); ++i) seed[i] = {.key = i + 1, .time = static_cast<float>(i)};
    UITrackEditor track;
    ASSERT_TRUE(track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Timeline, .size = {272, 118},
        .duration = 256, .snap = 1, .lanes = 2, .keys = seed, .keyCapacity = 512}));
    ASSERT_TRUE(track.setVisibleTimeRange({90, 110}));
    ASSERT_TRUE(track.sync(tree));
    commit();
    send(Kind::ButtonDown, {136, 43});
    ASSERT_EQ(track.selectedKey(), 101u);
    send(Kind::Move, {200, 43}); // Other key at time 105.
    EXPECT_EQ(track.sample(100)->key, 101u);
    EXPECT_EQ(track.sample(105)->key, 106u);
    send(Kind::Move, {200, 93});
    ASSERT_EQ(track.sample(105, 1)->key, 101u);
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_EQ(track.selectedKey(), 0u);
    EXPECT_TRUE(std::ranges::equal(track.keys(), seed));
    EXPECT_FALSE(track.sample(105, 1));
    drag({136, 43}, {200, 93});
    ASSERT_EQ(track.sample(105, 1)->key, 101u);
    EXPECT_FALSE(track.update({.key = 101, .time = 105}));
    EXPECT_FALSE(track.insert({.key = 101, .time = 100}));
    ASSERT_TRUE(track.insert({.key = 500, .time = 100}));
    EXPECT_EQ(track.sample(100)->key, 500u);
    drag({200, 93}, {200, 93}, Button::Secondary);
    EXPECT_FALSE(track.sample(105, 1));
    EXPECT_FALSE(track.erase(101));
    ASSERT_TRUE(track.erase(500));
    ASSERT_TRUE(track.insert(seed[100]));
    EXPECT_TRUE(std::ranges::equal(track.keys(), seed));
    ASSERT_TRUE(track.sync(tree));
    commit();
}

TEST_F(UIEditingControlTest, Timeline100kKeysBoundOverviewPreserveExactPickingAndReuseStorage)
{
    constexpr usize Count = 100'000;
    constexpr usize PerLane = Count / 16;
    std::vector<UITrackKey> seed(Count);
    for (usize i = 0; i < Count; ++i)
        seed[Count - 1 - i] = {.key = i + 1, .time = static_cast<float>(i % PerLane), .lane = static_cast<u8>(i / PerLane)};
    UITrackEditor track;
    ASSERT_TRUE(track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Timeline, .size = {656, 338},
        .duration = 6250, .lanes = 16, .keys = seed}));
    commit();
    EXPECT_EQ(track.keyCapacity(), Count);
    ASSERT_EQ(track.keys().size(), Count);
    EXPECT_EQ(track.keys().front(), seed.back());
    EXPECT_EQ(track.keys().back(), seed.front());
    const auto* storage = track.keys().data();
    const auto overflow = track.insert({.key = Count + 1, .time = 6250});
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, UIErrorCode::CapacityExceeded);
    constexpr usize Budget = 17 + 16 + 2 + UITrackEditor::TimelineMarkerCapacity;
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, Budget);
    drag({328, 168}, {328, 168});
    EXPECT_EQ(track.selectedKey(), 7 * PerLane + 3126);
    ASSERT_TRUE(track.sync(tree));
    commit();
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, Budget);
    const auto entries = context->publication().committedPaint().entries();
    const auto selected = std::ranges::find(entries, UICommittedPaintKind::SolidEllipse, &UICommittedPaintEntry::kind);
    ASSERT_NE(selected, entries.end());
    EXPECT_EQ(selected->worldRect, (UILogicalRect{321, 161, 14, 14}));
    const auto before = context->statistics();
    for (usize i = 1; i <= 512; ++i)
    {
        const float t = static_cast<float>(i * 11);
        ASSERT_TRUE(track.setVisibleTimeRange({t, t + 2}));
        ASSERT_TRUE(track.sync(tree));
        ASSERT_TRUE(context->publication().commitLayout({720, 640}));
        ASSERT_EQ(context->statistics().activeCanvasCommandCount, 17u + 16u + 3u * 16u);
    }
    const auto after = context->statistics();
    EXPECT_EQ(track.keys().data(), storage);
    EXPECT_EQ(track.keys().size(), Count);
    EXPECT_EQ(after.pmrAllocationCount, before.pmrAllocationCount);
    EXPECT_EQ(after.pmrCurrentBytes, before.pmrCurrentBytes);
    EXPECT_EQ(after.canvasCommandHighWater, Budget);
    EXPECT_EQ(context->liveNodeCount(), 2u);
}

TEST_F(UIEditingControlTest, TimelineInvalidSeedsAndCapacityFailBeforeMountAndAllowRetry)
{
    UITrackEditor track;
    std::array seed{UITrackKey{.key = 3}, UITrackKey{.key = 3, .time = 1}};
    UITrackConfig config{.kind = UITrackKind::Timeline, .keys = seed, .keyCapacity = 256};
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), config));
    seed[1] = {.key = 4, .time = 0};
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), config));
    seed[1].time = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), config));
    seed[1].time = 1;
    config.keyCapacity = UITrackEditor::MaximumTimelineKeyCapacity + 1;
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), config));
    config.keyCapacity = 1;
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), config));
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), {.keyCapacity = 129}));
    EXPECT_FALSE(track.build(tree, root.rootNodeId(), {.kind = UITrackKind::Gradient, .keyCapacity = 129}));
    EXPECT_TRUE(track.keys().empty());
    EXPECT_EQ(context->liveNodeCount(), 1u);
    EXPECT_EQ(context->statistics().activeRoutedPointerListenerCount, 0u);
    config.keyCapacity = 2;
    ASSERT_TRUE(track.build(tree, root.rootNodeId(), config));
    EXPECT_EQ(track.keyCapacity(), 2u);
    EXPECT_FALSE(track.insert({.key = 10, .time = 0.5F}));
    EXPECT_TRUE(std::ranges::equal(track.keys(), seed));
    UITrackEditor curve;
    ASSERT_TRUE(curve.build(tree, root.rootNodeId(), {}));
    EXPECT_FALSE(curve.setVisibleTimeRange({0, 0.5F}));
    EXPECT_EQ(curve.keyCapacity(), 128u);
}

TEST_F(UIEditingControlTest, TimelineFailedPublishKeepsPreviousCommandsAndCanRetryWithSmallerWindow)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 32, .rootCapacity = 1,
        .paintSnapshotCapacity = 64, .canvasCommandCapacity = 21});
    ASSERT_TRUE(small);
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    UITrackEditor track;
    const std::array seed{UITrackKey{.key = 1, .time = 10}, UITrackKey{.key = 2, .time = 20},
                          UITrackKey{.key = 3, .time = 30}};
    UITrackConfig config{.kind = UITrackKind::Timeline, .size = {216, 118}, .duration = 100,
                         .keys = seed, .keyCapacity = 256};
    EXPECT_FALSE(track.build(updater, owner.rootNodeId(), config));
    EXPECT_TRUE(track.keys().empty());
    EXPECT_EQ((*small)->liveNodeCount(), 1u);
    EXPECT_EQ((*small)->statistics().activeRoutedPointerListenerCount, 0u);
    config.keys = {};
    ASSERT_TRUE(track.build(updater, owner.rootNodeId(), config));
    auto publication = (*small)->publication();
    ASSERT_TRUE(publication.commitLayout({216, 118}));
    const auto revision = publication.committedPaint().paintRevision();
    for (auto key : seed) ASSERT_TRUE(track.insert(key));
    const auto failed = track.sync(updater);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(publication.commitLayout({216, 118}));
    EXPECT_EQ(publication.committedPaint().paintRevision(), revision);
    EXPECT_EQ((*small)->statistics().activeCanvasCommandCount, 20u);
    ASSERT_TRUE(track.setVisibleTimeRange({10, 30}));
    ASSERT_TRUE(track.sync(updater));
    ASSERT_TRUE(publication.commitLayout({216, 118}));
    EXPECT_EQ((*small)->statistics().activeCanvasCommandCount, 21u);
    EXPECT_NE(publication.committedPaint().paintRevision(), revision);
}

TEST_F(UIEditingControlTest, CanvasZoomPickCullingAndGraphConnectionsShareWorldTransform)
{
    UIZoomCanvas canvas;
    struct Model { mutable usize calls = 0; bool overflow = false; } model;
    auto built = canvas.build(tree, root.rootNodeId(), {.size = {560, 320}, .state = &model,
        .draw = [](const void* state, UICanvasView view, UILogicalRect world, std::span<UICanvasCommand> output) noexcept {
            const auto& data = *static_cast<const Model*>(state);
            ++data.calls;
            const auto p = view.toLocal(world.origin());
            output[0] = {.bounds = {p.x, p.y, 12, 12}, .color = rgb(0x709067)};
            return data.overflow ? output.size() + 1 : usize{1};
        }});
    ASSERT_TRUE(built) << built.error().message;
    commit();
    ok(canvas.sync(tree));
    EXPECT_EQ(model.calls, 1u);
    const UILogicalPoint anchor{80, 80};
    const auto world = canvas.view().toWorld(anchor);
    send(Kind::Wheel, anchor, Button::Primary, {}, 4);
    EXPECT_EQ(canvas.view().zoom, 2);
    EXPECT_EQ(canvas.view().toWorld(anchor), world);
    drag({50, 60}, {80, 90}, Button::Middle);
    EXPECT_EQ(canvas.view().pan, (UILogicalPoint{-50, -50}));
    drag({150, 150}, {150, 150});
    EXPECT_EQ(canvas.takePick().value(), (UILogicalPoint{100, 100}));
    EXPECT_FALSE(canvas.takePick());
    ok(canvas.addNode(tree, {1, {40, 50, 80, 40}}, "Source"));
    ok(canvas.addNode(tree, {2, {190, 50, 80, 40}}, "Target"));
    ok(canvas.addNode(tree, {3, {650, 90, 50, 40}}, "Far"));
    ok(canvas.sync(tree));
    commit();
    const auto out = canvas.portPosition(1, true, 0).value();
    const auto in = canvas.portPosition(2, false, 0).value();
    send(Kind::ButtonDown, out);
    send(Kind::Move, in);
    ok(canvas.sync(tree));
    send(Kind::ButtonUp, in);
    ASSERT_EQ(canvas.links().size(), 1u);
    EXPECT_EQ(canvas.links()[0], (UIGraphLink{1, 2}));
    EXPECT_FALSE(canvas.connect({1, 1}));
    EXPECT_FALSE(canvas.connect({1, 2, 1, 0}));
    ok(canvas.connect({3, 2}));
    EXPECT_EQ(canvas.links().size(), 1u);
    EXPECT_EQ(canvas.links()[0].from, 3u);
    drag(in, in, Button::Secondary);
    EXPECT_TRUE(canvas.links().empty());
    drag({100, 80}, {120, 100});
    EXPECT_EQ(canvas.nodes()[0].bounds.origin(), (UILogicalPoint{50, 60}));
    ok(canvas.connect({1, 2}));
    ok(canvas.removeNode(tree, 2));
    EXPECT_TRUE(canvas.links().empty());
    EXPECT_FALSE(canvas.zoomAt({}, std::numeric_limits<float>::infinity()));
    model.overflow = true;
    EXPECT_FALSE(canvas.sync(tree));
    model.overflow = false;
    ok(canvas.sync(tree));
    commit();
}

std::vector<std::string> graphTitles(UIContext& context)
{
    std::vector<std::string> titles;
    for (const auto& entry : context.publication().committedSemantics().entries())
        if (entry.role == UISemanticsRole::Label) titles.emplace_back(entry.name);
    return titles;
}

TEST_F(UIEditingControlTest, GraphAtMaximumCapacityPansWithThreeReusedTitlesAndBoundedDrawing)
{
    constexpr usize Nodes = UIZoomCanvas::MaximumNodeCapacity;
    constexpr usize Links = UIZoomCanvas::MaximumLinkCapacity;
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {384, 96}, .view = {.pan = {-640, 0}}, .grid = 0,
        .graph = {.nodes = Nodes, .links = Links, .titleBytes = Nodes * 12, .commands = 149}}));
    EXPECT_EQ(canvas.graphCapacity().nodes, Nodes);
    const auto title = [](usize key) { return "Node" + std::to_string(key); };
    for (usize i = 0; i < Nodes; ++i)
    {
        const float x = static_cast<float>(128 * i + 16);
        ASSERT_TRUE(canvas.addNode(tree, {i + 1, {x, 20, 80, 40}, 4, 1}, title(i + 1)));
    }
    for (usize key = 1; key <= Nodes; ++key)
        for (u8 input = 0; input < 4; ++input)
            ASSERT_TRUE(canvas.connect({key == 1 ? 2 : key - 1, key, 0, input}));
    ASSERT_EQ(canvas.links().size(), Links);
    EXPECT_EQ(context->liveNodeCount(), 2u);
    const auto* nodes = canvas.nodes().data();
    const auto* links = canvas.links().data();
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"Node6", "Node7", "Node8"}));
    const auto before = context->statistics();
    const auto structure = context->publication().committedSemantics().structureRevision();
    constexpr usize Steps = 512;
    for (usize step = 1; step <= Steps; ++step)
    {
        const float x = static_cast<float>((5 + step * 31) * 128);
        ASSERT_TRUE(canvas.setView({.pan = {-x, 0}}));
        ASSERT_TRUE(canvas.sync(tree));
        ASSERT_TRUE(context->publication().commitLayout({720, 640}));
        const auto stats = canvas.graphViewStatistics();
        EXPECT_EQ(stats.nodeCandidates, 3u);
        EXPECT_LE(stats.linkCandidates, 24u);
        EXPECT_EQ(stats.visibleNodes, 3u);
        EXPECT_EQ(stats.visibleTitles, 3u);
        EXPECT_EQ(stats.visibleLinks, 16u);
        EXPECT_EQ(context->statistics().activeCanvasCommandCount, 149u);
    }
    const auto after = context->statistics();
    EXPECT_EQ(after.pmrAllocationCount, before.pmrAllocationCount);
    EXPECT_EQ(after.pmrCurrentBytes, before.pmrCurrentBytes);
    EXPECT_EQ(context->liveNodeCount(), 5u);
    EXPECT_EQ(context->publication().committedSemantics().structureRevision(), structure);
    EXPECT_EQ(canvas.nodes().data(), nodes);
    EXPECT_EQ(canvas.links().data(), links);
    const usize first = 6 + Steps * 31;
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{title(first), title(first + 1), title(first + 2)}));
}

TEST_F(UIEditingControlTest, GraphValidatesBudgetsAndOwnsTitlesBeforeCreatingAnyLabels)
{
    UIZoomCanvas canvas;
    UIZoomCanvasConfig config{.size = {200, 100}, .grid = 0};
    for (const auto invalid : {UIGraphCapacity{.nodes = 0}, UIGraphCapacity{.nodes = UIZoomCanvas::MaximumNodeCapacity + 1},
            UIGraphCapacity{.links = UIZoomCanvas::MaximumLinkCapacity + 1}, UIGraphCapacity{.titleBytes = 0},
            UIGraphCapacity{.titleBytes = UIZoomCanvas::MaximumTitleBytes + 1}, UIGraphCapacity{.commands = 1},
            UIGraphCapacity{.commands = UIZoomCanvas::MaximumGraphCommands + 1}})
    {
        config.graph = invalid;
        EXPECT_FALSE(canvas.build(tree, root.rootNodeId(), config));
        EXPECT_EQ(context->liveNodeCount(), 1u);
    }
    config.graph = {.nodes = 2, .links = 0, .titleBytes = 8, .commands = 8};
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), config));
    const UIGraphNode first{1, {10, 10, 80, 30}};
    const UIGraphNode second{2, {100, 10, 80, 30}};
    const auto initial = canvas.revision();
    for (auto text : {std::string_view{"A\0B", 3}, std::string_view{"\xc0\x80"}, std::string_view{"A\rB"}})
    {
        const auto failed = canvas.addNode(tree, first, text);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, UIErrorCode::InvalidText);
    }
    EXPECT_EQ(canvas.revision(), initial);
    std::string source = "Left";
    ASSERT_TRUE(canvas.addNode(tree, first, source));
    source.assign("Lost");
    EXPECT_FALSE(canvas.addNode(tree, first, "A"));
    EXPECT_FALSE(canvas.addNode(tree, second, "Right"));
    ASSERT_TRUE(canvas.addNode(tree, second, "East"));
    EXPECT_FALSE(canvas.addNode(tree, {3, {0, 0, 50, 40}}, "C"));
    EXPECT_FALSE(canvas.connect({1, 2}));
    EXPECT_EQ(context->liveNodeCount(), 2u);
    const auto empty = context->statistics().textByteUsed;
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"Left", "East"}));
    EXPECT_EQ(context->statistics().textByteUsed, empty + 8);
    ASSERT_TRUE(canvas.setView({.zoom = 0.25F}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleNodes, 2u);
    EXPECT_EQ(canvas.graphViewStatistics().visibleTitles, 0u);
    EXPECT_TRUE(graphTitles(*context).empty());
    EXPECT_EQ(context->statistics().textByteUsed, empty);
    ASSERT_TRUE(canvas.removeNode(tree, 1));
    ASSERT_TRUE(canvas.addNode(tree, first, "West"));
    ASSERT_TRUE(canvas.setView({}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"East", "West"}));
    EXPECT_EQ(context->liveNodeCount(), 4u);
}

TEST_F(UIEditingControlTest, GraphFullRewireSwapRemovalAndKeyReuseMaintainAdjacency)
{
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {500, 120}, .grid = 0,
        .graph = {.nodes = 5, .links = 4}}));
    constexpr u64 A = 1, B = (1ULL << 32) + 1, C = 3, D = 4, E = 5;
    ASSERT_TRUE(canvas.addNode(tree, {A, {10, 10, 70, 40}}, "A"));
    ASSERT_TRUE(canvas.addNode(tree, {B, {110, 10, 70, 40}}, "Beta"));
    ASSERT_TRUE(canvas.addNode(tree, {C, {210, 10, 70, 40}, 2, 1}, "C"));
    ASSERT_TRUE(canvas.addNode(tree, {D, {310, 10, 70, 40}}, "D"));
    ASSERT_TRUE(canvas.addNode(tree, {E, {410, 10, 70, 40}}, "E"));
    ASSERT_TRUE(canvas.connect({A, B}));
    ASSERT_TRUE(canvas.connect({A, C}));
    ASSERT_TRUE(canvas.connect({B, D}));
    ASSERT_TRUE(canvas.connect({A, E}));
    const auto revision = canvas.revision();
    EXPECT_FALSE(canvas.connect({D, C, 0, 1}));
    ASSERT_TRUE(canvas.connect({A, C}));
    EXPECT_EQ(canvas.revision(), revision);
    ASSERT_TRUE(canvas.connect({D, C}));
    ASSERT_TRUE(canvas.disconnect(C, 0));
    EXPECT_FALSE(canvas.disconnect(C, 0));
    ASSERT_EQ(canvas.links()[1], (UIGraphLink{A, E}));
    ASSERT_TRUE(canvas.connect({C, E}));
    ASSERT_TRUE(canvas.connect({D, C, 0, 1}));
    ASSERT_TRUE(canvas.removeNode(tree, B));
    ASSERT_EQ(canvas.links().size(), 2u);
    EXPECT_FALSE(canvas.portPosition(B, true, 0));
    EXPECT_EQ(canvas.portPosition(E, false, 0).value(), (UILogicalPoint{410, 30}));
    ASSERT_TRUE(canvas.addNode(tree, {B, {110, 10, 70, 40}}, "New"));
    EXPECT_FALSE(canvas.disconnect(B, 0));
    ASSERT_TRUE(canvas.disconnect(E, 0));
    ASSERT_TRUE(canvas.connect({B, C}));
    ASSERT_EQ(canvas.links().size(), 2u);
    EXPECT_EQ(canvas.links()[0], (UIGraphLink{D, C, 0, 1}));
    EXPECT_EQ(canvas.links()[1], (UIGraphLink{B, C}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleLinks, 2u);
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"A", "C", "D", "E", "New"}));
}

TEST_F(UIEditingControlTest, GraphPicksTopmostAndRestoresAllIncidentLinksOnCancel)
{
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {240, 140}, .grid = 0}));
    ASSERT_TRUE(canvas.addNode(tree, {1, {20, 20, 80, 40}}, "Back"));
    ASSERT_TRUE(canvas.addNode(tree, {2, {48, 20, 80, 40}}, "Front"));
    ASSERT_TRUE(canvas.addNode(tree, {3, {500, 10, 80, 40}}, "A"));
    ASSERT_TRUE(canvas.addNode(tree, {4, {510, 60, 80, 40}}, "B"));
    ASSERT_TRUE(canvas.connect({3, 2}));
    ASSERT_TRUE(canvas.connect({2, 3}));
    ASSERT_TRUE(canvas.connect({2, 4}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    drag({32, 38}, {32, 38});
    EXPECT_EQ(canvas.selectedNode(), 1u);
    send(Kind::ButtonDown, {70, 38});
    EXPECT_EQ(canvas.selectedNode(), 2u);
    send(Kind::Move, {470, 38});
    EXPECT_EQ(canvas.portPosition(2, false, 0).value(), (UILogicalPoint{448, 40}));
    EXPECT_FALSE(canvas.removeNode(tree, 2));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleNodes, 1u);
    EXPECT_EQ(canvas.graphViewStatistics().visibleLinks, 0u);
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"Back"}));
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    EXPECT_EQ(canvas.selectedNode(), 1u);
    EXPECT_EQ(canvas.portPosition(2, false, 0).value(), (UILogicalPoint{48, 40}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleLinks, 3u);
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"Back", "Front"}));
    drag({70, 38}, {90, 48});
    EXPECT_EQ(canvas.nodes()[1].bounds.origin(), (UILogicalPoint{68, 30}));
}

TEST_F(UIEditingControlTest, GraphKeepsReverseCrossingsAndScreenSizedHandlesAtMinimumZoom)
{
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {200, 96}, .grid = 0}));
    ASSERT_TRUE(canvas.addNode(tree, {1, {250, 20, 40, 40}}, "Right"));
    ASSERT_TRUE(canvas.addNode(tree, {2, {-100, 20, 40, 40}}, "Left"));
    ASSERT_TRUE(canvas.connect({1, 2}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleNodes, 0u);
    EXPECT_EQ(canvas.graphViewStatistics().visibleLinks, 1u);
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 8u);
    ASSERT_TRUE(canvas.removeNode(tree, 1));
    ASSERT_TRUE(canvas.removeNode(tree, 2));
    // Both endpoints end up at x = -6. The 32 px minimum handle bends the
    // first half of the curve into view even though its world x span is zero.
    ASSERT_TRUE(canvas.addNode(tree, {3, {-128, 160, 32, 160}}, "A"));
    ASSERT_TRUE(canvas.addNode(tree, {4, {-96, 800, 32, 160}}, "B"));
    ASSERT_TRUE(canvas.connect({3, 4}));
    ASSERT_TRUE(canvas.setView({.zoom = 0.0625F}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(canvas.graphViewStatistics().visibleNodes, 0u);
    EXPECT_EQ(canvas.graphViewStatistics().visibleLinks, 1u);
    const auto entries = context->publication().committedPaint().entries();
    EXPECT_TRUE(std::ranges::any_of(entries, [](const auto& e) {
        return e.kind == UICommittedPaintKind::SolidLine && (e.lineStart.x > 0 || e.lineEnd.x > 0);
    }));
}

TEST_F(UIEditingControlTest, GraphBudgetSeparatesPreviewAndRejectsOverflowBeforeChangingTitles)
{
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {200, 100}, .grid = 0, .graph = {.commands = 4}}));
    ASSERT_TRUE(canvas.addNode(tree, {1, {10, 10, 80, 40}}, "One"));
    ASSERT_TRUE(canvas.addNode(tree, {2, {230, 10, 80, 40}}, "Two"));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    send(Kind::ButtonDown, {90, 30});
    send(Kind::Move, {160, 50});
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 12u);
    ASSERT_TRUE(context->input().cancelPointerInteraction(window));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    const auto revision = context->publication().committedPaint().paintRevision();
    ASSERT_TRUE(canvas.connect({1, 2}));
    EXPECT_FALSE(canvas.sync(tree));
    ASSERT_TRUE(canvas.disconnect(2, 0));
    ASSERT_TRUE(canvas.setView({.pan = {-60, 0}}));
    auto failed = canvas.sync(tree);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UIErrorCode::CapacityExceeded);
    commit();
    EXPECT_EQ(context->publication().committedPaint().paintRevision(), revision);
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"One"}));
    EXPECT_EQ(canvas.graphViewStatistics().visibleTitles, 1u);
    EXPECT_EQ(context->statistics().activeCanvasCommandCount, 4u);
    ASSERT_TRUE(canvas.setView({.pan = {-220, 0}}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(graphTitles(*context), (std::vector<std::string>{"Two"}));
}

TEST_F(UIEditingControlTest, GraphRestoresCompactedTitlesAfterContextLimitsAndRetries)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 4, .rootCapacity = 1,
        .paintSnapshotCapacity = 64, .canvasCommandCapacity = 4,
        .routePathCapacity = 4, .routedPointerListenerCapacity = 8, .textByteCapacity = 16});
    ASSERT_TRUE(small) << small.error().message;
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    auto publication = (*small)->publication();
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(updater, owner.rootNodeId(), {.size = {220, 90}, .grid = 0}));
    ASSERT_TRUE(canvas.addNode(updater, {1, {10, 10, 80, 40}}, "Old"));
    ASSERT_TRUE(canvas.sync(updater));
    ASSERT_TRUE(publication.commitLayout({220, 90}));
    const auto originalBytes = (*small)->statistics().textByteUsed;
    const auto original = publication.committedSemantics().entries().back();
    ASSERT_EQ(original.name, "Old");
    const auto mustRollback = [&] {
        const auto failed = canvas.sync(updater);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, UIErrorCode::CapacityExceeded);
        ASSERT_TRUE(publication.commitLayout({220, 90}));
        EXPECT_EQ((*small)->liveNodeCount(), 3u);
        EXPECT_EQ((*small)->statistics().textByteUsed, originalBytes);
        EXPECT_EQ((*small)->statistics().activeCanvasCommandCount, 4u);
        EXPECT_EQ(canvas.graphViewStatistics().visibleNodes, 1u);
        EXPECT_EQ(graphTitles(**small), (std::vector<std::string>{"Old"}));
        EXPECT_EQ(updater.text(original.node).value(), "Old");
        EXPECT_EQ(updater.committedLayoutRect(original.node).value(), original.worldRect);
    };
    ASSERT_TRUE(canvas.removeNode(updater, 1));
    ASSERT_TRUE(canvas.addNode(updater, {2, {30, 20, 80, 40}}, "Next"));
    ASSERT_TRUE(canvas.addNode(updater, {3, {130, 20, 80, 40}}, "B"));
    mustRollback(); // Context command pool, after creating both title slots.
    ASSERT_TRUE(canvas.addNode(updater, {4, {40, 40, 80, 40}}, "C"));
    mustRollback(); // Retained node pool, partway through growing the title pool.
    ASSERT_TRUE(canvas.removeNode(updater, 4));
    ASSERT_TRUE(canvas.removeNode(updater, 3));
    ASSERT_TRUE(canvas.addNode(updater, {5, {310, 10, 80, 40}}, "Title exceeds text pool"));
    ASSERT_TRUE(canvas.setView({.pan = {-300, 0}}));
    mustRollback(); // Text pool, after the previous title was released.
    ASSERT_TRUE(canvas.setView({}));
    ASSERT_TRUE(canvas.sync(updater));
    ASSERT_TRUE(publication.commitLayout({220, 90}));
    EXPECT_EQ(graphTitles(**small), (std::vector<std::string>{"Next"}));
    EXPECT_EQ(updater.text(original.node).value(), "Next");
}

TEST_F(UIEditingControlTest, GraphRestoresFragmentedTitleRangesAndRetriesAfterDirtyQueuePressure)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 8, .rootCapacity = 1, .dirtyQueueCapacity = 4,
        .paintSnapshotCapacity = 64, .canvasCommandCapacity = 8,
        .routePathCapacity = 8, .routedPointerListenerCapacity = 8, .textByteCapacity = 32});
    ASSERT_TRUE(small) << small.error().message;
    auto& ui = **small;
    auto owner = ui.authoring().rootBuilder().createRoot().value();
    auto updater = ui.authoring().treeUpdater(owner).value();
    auto publication = ui.publication();
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(updater, owner.rootNodeId(), {.size = {240, 96}, .grid = 0}));
    ASSERT_TRUE(canvas.addNode(updater, {1, {10, 10, 80, 40}}, "Old"));
    ASSERT_TRUE(canvas.sync(updater));
    ASSERT_TRUE(publication.commitLayout({240, 96}));
    const auto first = publication.committedSemantics().entries().back().node;

    // Three bytes, a permanent separator, nine bytes, then a full tail.
    // The short replacement must never strand the nine-byte original.
    UILayoutStyle hidden;
    hidden.visibility = UIVisibility::Collapsed;
    const auto separator = updater.createElement(owner.rootNodeId(), makeLabelElement("!", hidden)).value();
    ASSERT_TRUE(canvas.addNode(updater, {2, {130, 10, 90, 40}}, "LongTitle"));
    ASSERT_TRUE(canvas.sync(updater));
    const auto available = ui.statistics().textByteCapacity - ui.statistics().textByteUsed;
    ASSERT_GT(available, 0u);
    const auto tail = updater.createElement(owner.rootNodeId(), makeLabelElement(std::string(available, 'x'), hidden)).value();
    ASSERT_TRUE(publication.commitLayout({240, 96}));
    const auto second = publication.committedSemantics().entries().back().node;
    ASSERT_NE(first, second);
    const auto a = updater.committedLayoutRect(first).value();
    const auto b = updater.committedLayoutRect(second).value();
    const auto revision = publication.committedPaint().paintRevision();
    const auto full = ui.statistics();
    ASSERT_EQ(full.textByteUsed, full.textByteCapacity);
    ASSERT_EQ(full.activeCanvasCommandCount, 8u);

    ASSERT_TRUE(canvas.addNode(updater, {3, {330, 20, 80, 40}, 0, 0}, "A"));
    ASSERT_TRUE(canvas.addNode(updater, {4, {440, 20, 90, 40}}, "LongerName"));
    ASSERT_TRUE(canvas.setView({.pan = {-300, 0}}));
    const auto reject = [&] {
        const auto before = ui.statistics();
        const auto failed = canvas.sync(updater);
        ASSERT_FALSE(failed);
        EXPECT_EQ(failed.error().code, UIErrorCode::CapacityExceeded);
        EXPECT_EQ(updater.text(first).value(), "Old");
        EXPECT_EQ(updater.text(second).value(), "LongTitle");
        EXPECT_EQ(ui.statistics().textByteUsed, before.textByteUsed);
        EXPECT_EQ(ui.statistics().activeCanvasCommandCount, 8u);
        ASSERT_TRUE(publication.commitLayout({240, 96}));
        EXPECT_EQ(graphTitles(ui), (std::vector<std::string>{"Old", "LongTitle"}));
        EXPECT_EQ(updater.committedLayoutRect(first).value(), a);
        EXPECT_EQ(updater.committedLayoutRect(second).value(), b);
    };
    reject();
    EXPECT_EQ(publication.committedPaint().paintRevision(), revision);
    EXPECT_EQ(updater.text(separator).value(), "!");
    EXPECT_EQ(updater.text(tail).value(), std::string(available, 'x'));

    ASSERT_TRUE(updater.destroy(tail));
    ASSERT_TRUE(updater.setText(separator, "?")); // One more dirty node than the batch permits.
    reject();
    EXPECT_EQ(updater.text(separator).value(), "?");
    ASSERT_TRUE(canvas.sync(updater));
    ASSERT_TRUE(publication.commitLayout({240, 96}));
    EXPECT_EQ(graphTitles(ui), (std::vector<std::string>{"A", "LongerName"}));
    EXPECT_EQ(updater.text(first).value(), "A");
    EXPECT_EQ(updater.text(second).value(), "LongerName");
    EXPECT_NE(updater.committedLayoutRect(first).value(), a);
    EXPECT_NE(updater.committedLayoutRect(second).value(), b);
    EXPECT_EQ(ui.statistics().activeCanvasCommandCount, 6u);
    EXPECT_EQ(ui.statistics().textByteUsed, full.textByteUsed - available - 1);
}

struct CanvasChunkModel final {
    mutable usize calls = 0;
    mutable UICanvasChunkKey last{};
    std::optional<UICanvasChunkKey> hole;
    u32 imageWidth = 16;
    Core::AssetId texture = *Core::AssetId::fromBytes(Core::AssetId::Bytes{std::byte{0x46}});

    UICanvasChunkSource source(float size) const
    {
        return {.chunkSize = size, .state = this,
            .image = [](const void* state, UICanvasChunkKey key) noexcept -> std::optional<UIImageSource> {
                const auto& model = *static_cast<const CanvasChunkModel*>(state);
                ++model.calls;
                model.last = key;
                if (key == model.hole) return std::nullopt;
                const u32 x = (static_cast<u32>(key.column) & 3u) * 16;
                const u32 y = (static_cast<u32>(key.row) & 3u) * 16;
                return UIImageSource{.texture = model.texture, .sourcePixels = {x, y, model.imageWidth, 16},
                    .texturePixelExtent = {64, 64}, .intrinsicLogicalSize = {16, 16}};
            }};
    }
};

std::vector<UICommittedPaintEntry> chunkImages(UIContext& context)
{
    std::vector<UICommittedPaintEntry> images;
    for (const auto& entry : context.publication().committedPaint().entries())
        if (entry.kind == UICommittedPaintKind::Image) images.push_back(entry);
    return images;
}

TEST_F(UIEditingControlTest, CanvasChunksCacheHolesAndReprojectOnlyTheVisibleWindow)
{
    CanvasChunkModel model;
    model.hole = UICanvasChunkKey{};
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {128, 64}, .grid = 0, .chunks = model.source(64)}));
    commit();
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 2u);
    ASSERT_EQ(chunkImages(*context).size(), 1u);
    ASSERT_TRUE(canvas.setView({.pan = {32.5F, 0}}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(model.calls, 3u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{-1, 0, 0}));
    auto images = chunkImages(*context);
    ASSERT_EQ(images.size(), 2u);
    EXPECT_EQ(images[0].worldRect, (UILogicalRect{-31.5F, 0, 64, 64}));
    EXPECT_EQ(images[0].imageSource.sourcePixels.x, 48u);
    EXPECT_EQ(images[1].imageSource.sourcePixels.x, 16u);
    EXPECT_EQ(images[1].effectiveClip, (UILogicalRect{0, 0, 128, 64}));

    const auto revision = canvas.revision();
    canvas.invalidateChunk(2, 0);
    EXPECT_EQ(canvas.revision(), revision);
    model.hole.reset();
    canvas.invalidateChunk(0, 0);
    canvas.invalidateChunk(0, 0);
    EXPECT_EQ(canvas.revision(), revision + 1);
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(model.calls, 4u);
    EXPECT_EQ(model.last, UICanvasChunkKey{});
    images = chunkImages(*context);
    ASSERT_EQ(images.size(), 3u);
    EXPECT_EQ(images[1].imageSampling, UIImageSampling::Nearest);
    EXPECT_EQ(images[1].imageBoundsProjection, UICommittedImageBoundsProjection::SharedBoundary);
    EXPECT_EQ(images[0].imageProjectionEnd.x, images[1].worldRect.x);
    EXPECT_EQ(images[1].imageProjectionEnd.x, images[2].worldRect.x);

    ASSERT_TRUE(canvas.setView({.pan = {-17.5F, 0}, .zoom = 1.5F}));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(model.calls, 4u);
    images = chunkImages(*context);
    ASSERT_EQ(images.size(), 2u);
    EXPECT_EQ(images[1].worldRect, (UILogicalRect{78.5F, 0, 96, 96}));
    canvas.invalidate();
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 6u);
}

TEST_F(UIEditingControlTest, CanvasChunksSelectStableOverviewLevelsAndInvalidateNegativeParents)
{
    CanvasChunkModel model;
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {512, 512}, .view = {.pan = {64, 64}},
        .grid = 0, .chunks = model.source(16)}));
    commit();
    ASSERT_EQ(model.calls, 64u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{6, 6, 2}));
    canvas.invalidateChunk(-1, -1);
    canvas.invalidateChunk(-4, -4);
    canvas.invalidateChunk(-5, -1);
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 65u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{-1, -1, 2}));
    ASSERT_TRUE(canvas.setView({.pan = {63.5F, 64}}));
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 73u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{7, 6, 2}));

    ASSERT_TRUE(canvas.setView({.pan = {64, 64}, .zoom = 2}));
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 137u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{6, 6, 1}));
    ASSERT_TRUE(tree.setLayoutStyle(canvas.root(), fixed(128, 128)));
    commit();
    ASSERT_TRUE(canvas.sync(tree));
    EXPECT_EQ(model.calls, 153u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{1, 1, 0}));
}

TEST_F(UIEditingControlTest, CanvasChunksLeaveTheGridCustomAndGraphBudgetsIndependent)
{
    CanvasChunkModel model;
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {480, 480}, .view = {.pan = {0.5F, 0.5F}},
        .draw = [](const void*, UICanvasView, UILogicalRect, std::span<UICanvasCommand> out) noexcept {
            for (auto& command : out) command = {.bounds = {0, 0, 4, 4}, .color = rgb(0x247adf)};
            return UIZoomCanvas::CustomCommandCapacity;
        }, .chunks = model.source(32)}));
    EXPECT_EQ(model.calls, UIZoomCanvas::ChunkCapacity);
    ASSERT_TRUE(canvas.addNode(tree, {1, {12, 12, 80, 40}}, "Map"));
    ASSERT_TRUE(canvas.sync(tree));
    commit();
    EXPECT_EQ(model.calls, UIZoomCanvas::ChunkCapacity);
    const auto images = chunkImages(*context);
    ASSERT_EQ(images.size(), UIZoomCanvas::ChunkCapacity);
    const auto entries = context->publication().committedPaint().entries();
    const auto grid = std::ranges::find(entries, UICommittedPaintKind::SolidLine, &UICommittedPaintEntry::kind);
    ASSERT_NE(grid, entries.end());
    EXPECT_LT(images.back().paintOrdinal, grid->paintOrdinal);
    EXPECT_EQ(std::ranges::count(entries, premultiply(rgb(0x247adf)), &UICommittedPaintEntry::solidFill),
              static_cast<isize>(UIZoomCanvas::CustomCommandCapacity));
}

TEST_F(UIEditingControlTest, CanvasChunksRollbackInvalidSourcesAndRetryFailedPublications)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 8, .rootCapacity = 1,
        .paintSnapshotCapacity = 16, .canvasCommandCapacity = 2,
        .routePathCapacity = 8, .routedPointerListenerCapacity = 8});
    ASSERT_TRUE(small);
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    CanvasChunkModel model;
    UIZoomCanvas canvas;
    UIZoomCanvasConfig config{.size = {128, 64}, .grid = 0, .chunks = model.source(0)};
    const auto build = [&] { return canvas.build(updater, owner.rootNodeId(), config); };
    EXPECT_FALSE(build());
    config.chunks.chunkSize = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(build());
    config.chunks = model.source(64);
    config.chunks.sampling = static_cast<UIImageSampling>(42);
    EXPECT_FALSE(build());
    EXPECT_EQ(model.calls, 0u);
    config.chunks.sampling = UIImageSampling::Linear;
    model.imageWidth = 0;
    EXPECT_FALSE(build());
    EXPECT_FALSE(canvas.root().hasValue());
    EXPECT_EQ((*small)->liveNodeCount(), 1u);
    EXPECT_EQ((*small)->statistics().activeRoutedPointerListenerCount, 0u);

    model.imageWidth = 16;
    ASSERT_TRUE(build());
    auto publication = (*small)->publication();
    ASSERT_TRUE(publication.commitLayout({128, 64}));
    const auto revision = publication.committedPaint().paintRevision();
    const auto baseline = model.calls;
    ASSERT_TRUE(canvas.setView({.pan = {-1, 0}}));
    auto full = canvas.sync(updater);
    ASSERT_FALSE(full);
    EXPECT_EQ(full.error().code, UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(publication.commitLayout({128, 64}));
    EXPECT_EQ(publication.committedPaint().paintRevision(), revision);
    ASSERT_TRUE(canvas.setView({}));
    ASSERT_TRUE(canvas.sync(updater));
    EXPECT_EQ(model.calls, baseline + 1);

    model.imageWidth = 0;
    canvas.invalidateChunk(1, 0);
    auto invalid = canvas.sync(updater);
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, UIErrorCode::InvalidElementDescriptor);
    model.imageWidth = 8;
    ASSERT_TRUE(canvas.sync(updater));
    ASSERT_TRUE(publication.commitLayout({128, 64}));
    EXPECT_EQ(model.calls, baseline + 3);
    const auto images = chunkImages(**small);
    ASSERT_EQ(images.size(), 2u);
    EXPECT_EQ(images[0].imageSource.sourcePixels.width, 16u);
    EXPECT_EQ(images[1].imageSource.sourcePixels.width, 8u);
    EXPECT_EQ(images[1].imageSampling, UIImageSampling::Linear);
}

TEST_F(UIEditingControlTest, CanvasChunksPanAcrossLargeCoordinatesWithoutGrowingContextStorage)
{
    CanvasChunkModel model;
    UIZoomCanvas canvas;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {256, 128}, .view = {.pan = {1.0e9F, -1.0e9F}},
        .grid = 0, .chunks = model.source(64)}));
    commit();
    ASSERT_EQ(model.calls, 8u);
    EXPECT_EQ(model.last, (UICanvasChunkKey{-15624997, 15625001, 0}));
    const auto before = context->statistics();
    constexpr int Steps = 2048;
    for (int i = 1; i <= Steps; ++i)
    {
        ASSERT_TRUE(canvas.setView({.pan = {1.0e9F - 64.0F * static_cast<float>(i), -1.0e9F}}));
        ASSERT_TRUE(canvas.sync(tree));
        ASSERT_TRUE(context->publication().commitLayout({720, 640}));
    }
    const auto after = context->statistics();
    EXPECT_EQ(model.calls, 8u + 2u * Steps);
    EXPECT_EQ(after.pmrAllocationCount, before.pmrAllocationCount);
    EXPECT_EQ(after.pmrCurrentBytes, before.pmrCurrentBytes);
    EXPECT_EQ(context->liveNodeCount(), 2u);
    const auto images = chunkImages(*context);
    ASSERT_EQ(images.size(), 8u);
    EXPECT_EQ(images.back().worldRect, (UILogicalRect{192, 64, 64, 64}));
}

TEST_F(UIEditingControlTest, PrimaryPressInterruptsMiddlePanAndRetargetsWithoutLeavingStaleCapture)
{
    UIZoomCanvas canvas;
    UIPropertyGrid grid;
    ASSERT_TRUE(canvas.build(tree, root.rootNodeId(), {.size = {300, 160}}));
    ASSERT_TRUE(grid.buildDragNumberField(tree, root.rootNodeId(), {.label = "Weight"}, fixed(320, 32)));
    commit();
    const auto handle = point(grid.find()->handles[0]);
    send(Kind::ButtonDown, {50, 60}, Button::Middle);
    send(Kind::Move, handle, Button::Middle);
    ASSERT_TRUE(canvas.dragging());
    EXPECT_NE(canvas.view(), UICanvasView{});
    send(Kind::ButtonDown, handle);
    EXPECT_FALSE(canvas.dragging());
    EXPECT_EQ(canvas.view(), UICanvasView{});
    EXPECT_TRUE(grid.dragging());
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), grid.root());
    send(Kind::ButtonUp, {handle.x + 8, handle.y});
    EXPECT_FALSE(grid.dragging());
    EXPECT_GT(grid.value().value(), 0);
    drag({50, 60}, {80, 90}, Button::Middle);
    EXPECT_EQ(canvas.view().pan, (UILogicalPoint{30, 30}));
}

TEST_F(UIEditingControlTest, CanvasCullsOffscreenLinksAndRetriesAfterCommandCapacityFailure)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 12, .rootCapacity = 1,
        .paintSnapshotCapacity = 32, .canvasCommandCapacity = 4,
        .routePathCapacity = 12, .routedPointerListenerCapacity = 8});
    ASSERT_TRUE(small) << small.error().message;
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    UIZoomCanvas canvas;
    const auto parent = owner.rootNodeId();
    EXPECT_FALSE(canvas.build(updater, parent, {.size = {400, 160}, .grid = 16}));
    EXPECT_FALSE(canvas.root().hasValue());
    EXPECT_EQ((*small)->liveNodeCount(), 1u);
    ASSERT_TRUE(canvas.build(updater, parent, {.size = {400, 160}, .grid = 0}));
    ASSERT_TRUE(canvas.addNode(updater, {1, {-200, 300, 50, 40}}, "A"));
    ASSERT_TRUE(canvas.addNode(updater, {2, {600, 300, 50, 40}}, "B"));
    ASSERT_TRUE(canvas.connect({1, 2}));
    ASSERT_TRUE(canvas.sync(updater));
    // Both nodes remain outside, but the visible cable needs eight segments.
    ASSERT_TRUE(canvas.setView({.pan = {0, -240}}));
    const auto crossed = canvas.sync(updater);
    ASSERT_FALSE(crossed);
    EXPECT_EQ(crossed.error().code, UIErrorCode::CapacityExceeded);
    ASSERT_TRUE(canvas.setView({}));
    ASSERT_TRUE(canvas.sync(updater));
    EXPECT_EQ(canvas.links().size(), 1u);
}

TEST_F(UIEditingControlTest, ShortcutCapturesOneChordAndBreadcrumbNavigatesByStableKey)
{
    auto field = tree.buildShortcutField(root.rootNodeId(), {}, fixed(200, 34));
    ASSERT_TRUE(field);
    const std::array path{UIBreadcrumbItem{12, "Assets"}, UIBreadcrumbItem{32, "Models"}, UIBreadcrumbItem{45, "Tree"}};
    u64 destination = 0;
    auto crumbs = buildBreadcrumb(tree, root.rootNodeId(), {.path = path, .state = &destination,
        .navigate = [](void* result, u64 key) noexcept { *static_cast<u64*>(result) = key; }, .layout = fixed(500, 44)});
    ASSERT_TRUE(crumbs) << crumbs.error().message;
    commit();
    ok(tree.requestFocus(*field));
    auto router = context->input();
    EXPECT_TRUE(router.routeShortcutKey(Platform::Key::K, true, {.control = true, .shift = true}).value());
    EXPECT_EQ(tree.text(*field).value(), "Ctrl+Shift+K");
    EXPECT_FALSE(router.defaultActionFocus());
    EXPECT_TRUE(router.routeShortcutKey(Platform::Key::K, false).value());
    EXPECT_FALSE(router.routeShortcutKey(Platform::Key::K, false).value());
    ok(tree.requestFocus(*field));
    EXPECT_TRUE(router.routeShortcutKey(Platform::Key::Escape, true).value());
    EXPECT_EQ(tree.shortcutValue(*field)->key, Platform::Key::K);
    ok(tree.requestFocus(*field));
    EXPECT_TRUE(router.routeShortcutKey(Platform::Key::Backspace, true).value());
    EXPECT_EQ(tree.shortcutValue(*field).value(), UIShortcut{});
    EXPECT_FALSE(tree.setShortcutValue(*field, {.key = Platform::Key::LeftAlt}));
    EXPECT_FALSE(tree.shortcutValue(crumbs->items[1]));
    const auto target = point(crumbs->items[1], 2, 2);
    send(Kind::ButtonDown, target);
    send(Kind::ButtonUp, target);
    EXPECT_EQ(destination, 32u);
    EXPECT_FALSE(tree.requestFocus(crumbs->items[2]));
}

class UIDragDropTest : public UIEditingControlTest {
  protected:
    void SetUp() override
    {
        UIEditingControlTest::SetUp();
        const auto box = [](float x) {
            auto layout = fixed(120, 50);
            layout.placement = UILayoutPlacement::Overlay;
            layout.overlay.offset = {UILayoutLength::Px(x), UILayoutLength::Px(10)};
            return layout;
        };
        source = tree.createElement(root.rootNodeId(), makeButtonElement("Item", box(10))).value();
        first = tree.createElement(root.rootNodeId(), makePanelElement(box(200))).value();
        child = tree.createElement(first, makeButtonElement("Child", fixed(60, 40))).value();
        second = tree.createElement(root.rootNodeId(), makeButtonElement("Second", box(400))).value();
        ok(tree.setButtonAction(source, UIButtonActionCallback{[this](const UIButtonActionEvent&) noexcept { ++clicks; }}));
        phases.reserve(32);
        ok(binding.bind(tree, source, config()));
        commit();
    }

    UIDragDropConfig config()
    {
        return {.state = this,
            .pick = [](const void* data, const UIRoutedPointerEvent&) noexcept {
                return UIDragPayload{7, static_cast<const UIDragDropTest*>(data)->key};
            },
            .accept = [](const void* data, const UIDragPreview& item) noexcept {
                const auto& self = *static_cast<const UIDragDropTest*>(data);
                return self.allowed && (item.target == self.first || item.target == self.second);
            },
            .notify = [](void* data, UIDragPhase phase, const UIDragPreview& item) noexcept {
                auto& self = *static_cast<UIDragDropTest*>(data);
                self.phases.push_back(phase);
                if (phase == UIDragPhase::Leave) self.left = item.target;
                if (phase == UIDragPhase::Drop) self.dropped = item;
            }};
    }

    UINodeId source{}, first{}, child{}, second{}, left{};
    u64 key = 42;
    bool allowed = true;
    unsigned clicks = 0;
    std::vector<UIDragPhase> phases;
    UIDragPreview dropped{};
    UIDragDrop binding;
};

TEST_F(UIDragDropTest, ShortPressStillClicksButCrossingThresholdSuppressesActivationEvenAfterReturning)
{
    const auto start = point(source);
    send(Kind::ButtonDown, start);
    send(Kind::Move, point(source, 8));
    EXPECT_EQ(binding.preview(), nullptr);
    send(Kind::ButtonUp, start);
    EXPECT_EQ(clicks, 1u);
    EXPECT_TRUE(phases.empty());
    send(Kind::ButtonDown, start);
    send(Kind::Move, point(source, 9));
    ASSERT_NE(binding.preview(), nullptr);
    EXPECT_FALSE(binding.preview()->target);
    send(Kind::ButtonUp, start);
    EXPECT_EQ(phases, (std::vector{UIDragPhase::Start, UIDragPhase::Cancel}));
    EXPECT_EQ(clicks, 1u);
    EXPECT_FALSE(tree.isButtonPressed(source).value());
    EXPECT_EQ(binding.preview(), nullptr);
    key = 0;
    send(Kind::ButtonDown, start);
    send(Kind::ButtonUp, start);
    EXPECT_EQ(clicks, 2u);
    EXPECT_EQ(phases.size(), 2u);
}

TEST_F(UIDragDropTest, CapturedDragFindsParentUnderPointerAndResolvesNewTargetOnRelease)
{
    const auto start = point(source);
    send(Kind::ButtonDown, start);
    key = 99;
    send(Kind::Move, point(child));
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), source);
    ASSERT_NE(binding.preview(), nullptr);
    EXPECT_EQ(binding.preview()->target, first);
    EXPECT_EQ(binding.preview()->origin, start);
    EXPECT_EQ(binding.preview()->targetRect, tree.committedLayoutRect(first).value());
    send(Kind::Move, point(child, 12));
    send(Kind::ButtonUp, point(second), Button::Primary, {.control = true});
    EXPECT_EQ(phases, (std::vector{UIDragPhase::Start, UIDragPhase::Enter, UIDragPhase::Over,
                                UIDragPhase::Leave, UIDragPhase::Enter, UIDragPhase::Drop}));
    EXPECT_EQ(left, first);
    EXPECT_EQ(dropped.payload, (UIDragPayload{7, 42}));
    EXPECT_EQ(dropped.source, source);
    EXPECT_EQ(dropped.target, second);
    EXPECT_EQ(dropped.position, point(second));
    EXPECT_TRUE(dropped.modifiers.control);
    EXPECT_EQ(binding.preview(), nullptr);
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId));
    EXPECT_EQ(clicks, 0u);
}

TEST_F(UIDragDropTest, RevalidatesBusinessRulesAndNeverDropsThroughDisabledOrStaleChildren)
{
    const auto target = point(child);
    for (int scenario = 0; scenario < 3; ++scenario)
    {
        phases.clear();
        send(Kind::ButtonDown, point(source));
        send(Kind::Move, target);
        ASSERT_NE(binding.preview(), nullptr);
        ASSERT_EQ(binding.preview()->target, first);
        if (scenario == 0) allowed = false;
        if (scenario == 1) ok(tree.setEnabled(child, false));
        if (scenario == 2)
        {
            ok(tree.destroy(child));
            // No layout commit. The physical hit still contains the old generation.
            auto replacement = tree.createElement(first, makeButtonElement("New", fixed(60, 40)));
            ASSERT_TRUE(replacement);
            EXPECT_NE(*replacement, child);
        }
        send(Kind::ButtonUp, target);
        EXPECT_EQ(phases, (std::vector{UIDragPhase::Start, UIDragPhase::Enter, UIDragPhase::Leave, UIDragPhase::Cancel}));
        EXPECT_FALSE(dropped.target);
        EXPECT_EQ(binding.preview(), nullptr);
        allowed = true;
        if (scenario == 1) ok(tree.setEnabled(child, true));
    }
}

TEST_F(UIDragDropTest, PointerAndWindowCancellationLeaveOnceAndAllowNewPress)
{
    for (int scenario = 0; scenario < 3; ++scenario)
    {
        phases.clear();
        send(Kind::ButtonDown, point(source));
        send(Kind::Move, point(second));
        ok(context->input().cancelPointerInteraction(window, 1));
        ASSERT_NE(binding.preview(), nullptr);
        EXPECT_EQ(binding.preview()->target, second);
        if (scenario == 0) ok(context->input().cancelPointerInteraction(window, Platform::PrimaryPointerId));
        if (scenario == 1) ok(context->input().cancelPointerInteraction(window));
        if (scenario == 2) ok(tree.setEnabled(source, false));
        EXPECT_EQ(binding.preview(), nullptr);
        EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId));
        ok(context->input().cancelPointerInteraction(window));
        EXPECT_EQ(phases, (std::vector{UIDragPhase::Start, UIDragPhase::Enter, UIDragPhase::Leave, UIDragPhase::Cancel}));
        EXPECT_FALSE(dropped.target);
        if (scenario == 2) ok(tree.setEnabled(source, true));
    }
    phases.clear();
    send(Kind::ButtonDown, point(source));
    send(Kind::ButtonUp, point(second));
    EXPECT_EQ(phases, (std::vector{UIDragPhase::Start, UIDragPhase::Enter, UIDragPhase::Drop}));
}

TEST_F(UIDragDropTest, DisablingSecondSourceCancelsOnlyItsFingerAndKeepsTheFirstDragAlive)
{
    UIDragDrop other;
    ok(other.bind(tree, second, config()));
    send(Kind::ButtonDown, point(source));
    send(Kind::Move, point(child));
    send(Kind::ButtonDown, point(second), Button::Primary, {}, 0, 1);
    send(Kind::Move, point(child), Button::Primary, {}, 0, 1);
    ASSERT_NE(binding.preview(), nullptr);
    ASSERT_NE(other.preview(), nullptr);
    ASSERT_EQ(other.preview()->pointer, 1);
    phases.clear();
    ok(tree.setEnabled(second, false));
    EXPECT_EQ(other.preview(), nullptr);
    EXPECT_FALSE(context->input().pointerCapture(1));
    EXPECT_NE(binding.preview(), nullptr);
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), source);
    EXPECT_EQ(phases, (std::vector{UIDragPhase::Leave, UIDragPhase::Cancel}));
    send(Kind::ButtonUp, point(child));
    EXPECT_EQ(dropped.source, source);
    EXPECT_EQ(dropped.target, first);
}

TEST_F(UIDragDropTest, RepeatedTargetSwitchesReuseContextStorageAndListeners)
{
    const auto a = point(child);
    const auto b = point(second);
    send(Kind::ButtonDown, point(source));
    send(Kind::Move, a);
    const auto before = context->statistics();
    for (usize i = 0; i < 2048; ++i)
    {
        phases.clear();
        send(Kind::Move, i % 2 == 0 ? b : a);
        ASSERT_NE(binding.preview(), nullptr);
        ASSERT_EQ(binding.preview()->target, i % 2 == 0 ? second : first);
    }
    send(Kind::ButtonUp, a);
    const auto after = context->statistics();
    EXPECT_EQ(dropped.target, first);
    EXPECT_EQ(after.pmrAllocationCount, before.pmrAllocationCount);
    EXPECT_EQ(after.pmrCurrentBytes, before.pmrCurrentBytes);
    EXPECT_EQ(after.routedPointerListenerHighWater, before.routedPointerListenerHighWater);
}

TEST_F(UIDragDropTest, DelegatedSourceCannotStartThroughModalAndWorksAfterDismissal)
{
    UIDragDrop delegated;
    ok(delegated.bind(tree, root.rootNodeId(), config()));
    auto modal = tree.createElement(root.rootNodeId(), makeModalElement(fixed(160, 60))).value();
    auto button = tree.createElement(modal, makeButtonElement("Modal", fixed(100, 40))).value();
    ok(tree.setButtonAction(button, UIButtonActionCallback{[this](const UIButtonActionEvent&) noexcept { ++clicks; }}));
    commit();
    ASSERT_EQ(context->input().activeModal(), modal);
    send(Kind::ButtonDown, point(button));
    send(Kind::Move, point(button, 20));
    EXPECT_EQ(delegated.preview(), nullptr);
    send(Kind::ButtonUp, point(button));
    EXPECT_EQ(clicks, 1u);
    EXPECT_TRUE(phases.empty());
    ok(tree.destroy(modal));
    commit();
    drag(point(child), point(second));
    EXPECT_EQ(dropped.source, root.rootNodeId());
    EXPECT_EQ(dropped.target, second);
}

TEST_F(UIDragDropTest, BindingFailurePreservesBorrowedNodeAndRollsBackListeners)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 8, .rootCapacity = 1,
        .routePathCapacity = 8, .routedPointerListenerCapacity = 3});
    ASSERT_TRUE(small);
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    auto node = updater.createElement(owner.rootNodeId(), makeButtonElement()).value();
    UIDragDrop other;
    auto invalid = config();
    invalid.threshold = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(other.bind(updater, node, invalid));
    auto status = other.bind(updater, node, config());
    ASSERT_FALSE(status);
    EXPECT_EQ(status.error().code, UIErrorCode::CapacityExceeded);
    EXPECT_EQ((*small)->statistics().activeRoutedPointerListenerCount, 0u);
    EXPECT_EQ((*small)->liveNodeCount(), 2u);
    EXPECT_FALSE(binding.bind(tree, second, config()));
    EXPECT_EQ(context->statistics().activeRoutedPointerListenerCount, 4u);
}

TEST_F(UIEditingControlTest, FailedListenerReservationAndInvalidInputLeaveNoSubtree)
{
    auto small = UIContext::Create(window, {.nodeCapacity = 32, .rootCapacity = 1,
        .routePathCapacity = 32, .routedPointerListenerCapacity = 2});
    ASSERT_TRUE(small);
    auto owner = (*small)->authoring().rootBuilder().createRoot().value();
    auto updater = (*small)->authoring().treeUpdater(owner).value();
    UIPropertyGrid grid;
    EXPECT_FALSE(grid.buildDragNumberField(updater, owner.rootNodeId(), {.label = "Offset"}));
    EXPECT_EQ(grid.find(), nullptr);
    UIDockLayout failedDock;
    const std::array panels{UIDockPanel{1, "View"}, UIDockPanel{2, "Properties"}};
    EXPECT_FALSE(failedDock.build(updater, owner.rootNodeId(), panels, {500, 320}));
    EXPECT_EQ(failedDock.panel(1), nullptr);
    UITrackEditor failedTrack;
    const std::array seed{UITrackKey{.key = 8}};
    EXPECT_FALSE(failedTrack.build(updater, owner.rootNodeId(), {.keys = seed}));
    EXPECT_TRUE(failedTrack.keys().empty());
    EXPECT_EQ((*small)->liveNodeCount(), 1u);
    UITrackEditor curve;
    const std::array invalid{UITrackKey{.key = 3}, UITrackKey{.key = 4}};
    EXPECT_FALSE(curve.build(tree, root.rootNodeId(), {.keys = invalid}));
    EXPECT_EQ(context->liveNodeCount(), 1u);
    EXPECT_TRUE(curve.keys().empty());
    UIDockLayout dock;
    const std::array duplicate{UIDockPanel{1, "Left"}, UIDockPanel{1, "Right"}};
    EXPECT_FALSE(dock.build(tree, root.rootNodeId(), duplicate, {500, 320}));
    EXPECT_EQ(context->liveNodeCount(), 1u);
}

} // namespace
} // namespace Tina::Tests
