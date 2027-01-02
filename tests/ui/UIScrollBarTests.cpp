#include <gtest/gtest.h>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/ui/UI.hpp>

#include "detail/UIControlGeometry.hpp"

#include <limits>
#include <memory>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

void expectOk(Core::Status status)
{
    EXPECT_TRUE(status.has_value()) << (status ? "" : status.error().message);
}

TEST(UIScrollBarGeometryTest, PageProportionUsesOffsetSpanAndVisiblePage)
{
    const UI::UIScrollBarConfig config{.pageSize = 25.0F};
    const auto vertical = UI::Detail::makeStandaloneScrollBarGeometry(
        {10.0F, 20.0F, 16.0F, 200.0F}, 0.0F, 75.0F, 25.0F,
        config, UI::UISliderOrientation::Vertical);
    EXPECT_TRUE(vertical.visible);
    EXPECT_EQ(vertical.thumb, (UI::UILogicalRect{10.0F, 70.0F, 16.0F, 50.0F}));
    const auto horizontal = UI::Detail::makeStandaloneScrollBarGeometry(
        {10.0F, 20.0F, 200.0F, 16.0F}, -25.0F, 50.0F, 50.0F,
        config, UI::UISliderOrientation::Horizontal);
    EXPECT_EQ(horizontal.thumb, (UI::UILogicalRect{160.0F, 20.0F, 50.0F, 16.0F}));
}

TEST(UIScrollBarGeometryTest, MinimumThumbAndFullPageStayInsideTrack)
{
    const auto minimum = UI::Detail::makeStandaloneScrollBarGeometry(
        {0.0F, 0.0F, 16.0F, 200.0F}, 0.0F, 10000.0F, 10000.0F,
        {.pageSize = 0.0F, .minimumThumbExtent = 24.0F}, UI::UISliderOrientation::Vertical);
    EXPECT_EQ(minimum.thumb, (UI::UILogicalRect{0.0F, 176.0F, 16.0F, 24.0F}));
    const auto full = UI::Detail::makeStandaloneScrollBarGeometry(
        {0.0F, 0.0F, 16.0F, 10.0F}, 5.0F, 5.0F, 5.0F,
        {.pageSize = 100.0F}, UI::UISliderOrientation::Vertical);
    EXPECT_EQ(full.thumb, full.track);
    const float largest = (std::numeric_limits<float>::max)();
    const auto extreme = UI::Detail::makeStandaloneScrollBarGeometry(
        {0.0F, 0.0F, 16.0F, 200.0F}, -largest, largest, 0.0F,
        {.pageSize = largest}, UI::UISliderOrientation::Vertical);
    EXPECT_NEAR(extreme.thumb.height, 200.0F / 3.0F, 0.001F);
    EXPECT_NEAR(extreme.thumb.y, 200.0F / 3.0F, 0.001F);
}

class UIScrollBarTest : public testing::Test {
  protected:
    void SetUp() override
    {
        auto pool = WindowPool::Create(1);
        ASSERT_TRUE(pool.has_value());
        windows = std::make_unique<WindowPool>(std::move(*pool));
        auto id = windows->tryEmplace(1);
        ASSERT_TRUE(id.has_value());
        window = *id;
        UI::UIContextCapacityConfig capacity{};
        capacity.nodeCapacity = 16;
        capacity.rootCapacity = 1;
        capacity.applyDefaultProductChrome = false;
        auto created = UI::UIContext::Create(window, capacity);
        ASSERT_TRUE(created.has_value()) << (created ? "" : created.error().message);
        context = std::move(*created);
        auto rootResult = context->authoring().rootBuilder().createRoot();
        ASSERT_TRUE(rootResult.has_value());
        root = std::move(*rootResult);
        auto update = context->authoring().treeUpdater(root);
        ASSERT_TRUE(update.has_value());
        updater = std::move(*update);
        UI::UILayoutStyle rootLayout{};
        rootLayout.size = {.width = UI::UILayoutLength::Px(200.0F),
                           .height = UI::UILayoutLength::Px(240.0F)};
        expectOk(updater.setLayoutStyle(root.rootNodeId(), rootLayout));
        auto descriptor = UI::makeVScrollBarElement({.pageSize = 25.0F});
        descriptor.layout.size.height = UI::UILayoutLength::Px(200.0F);
        descriptor.semantics.name = "Document position";
        auto result = updater.createElement(root.rootNodeId(), descriptor);
        ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
        bar = *result;
        expectOk(updater.setSliderRange(bar, 0.0F, 75.0F));
        expectOk(updater.setSliderPaint(bar, {
            .trackColor = UI::rgb(0x202020), .thumbColor = UI::rgb(0xAAAAAA)}));
        commit();
    }

    void commit()
    {
        expectOk(context->publication().commitLayout({.width = 200.0F, .height = 240.0F}));
    }

    void pointer(UI::UIRoutedPointerEventKind kind, float y, float wheel = 0.0F,
                 Platform::PointerId pointerId = Platform::PrimaryPointerId)
    {
        ++sequence;
        auto routed = context->input().routePointerInput({
            .platformFrame = Platform::PlatformFrameId{sequence},
            .transitionOrdinal = static_cast<usize>(sequence - 1),
            .sourceSequence = sequence, .window = window,
            .pointer = pointerId, .kind = kind,
            .position = {.x = 8.0F, .y = y}, .delta = {.y = wheel},
            .button = Platform::PointerButton::Primary});
        ASSERT_TRUE(routed.has_value()) << (routed ? "" : routed.error().message);
    }

    void command(UI::UIRangeInputCommand command, Platform::Key key)
    {
        const Platform::DigitalControlIdentity control = Platform::KeyControlIdentity{window, key};
        ++sequence;
        auto down = context->input().routeRangeInputCommand(
            Platform::PlatformFrameId{sequence}, sequence, command, true, control);
        ASSERT_TRUE(down.has_value()) << (down ? "" : down.error().message);
        ++sequence;
        auto up = context->input().routeRangeInputCommand(
            Platform::PlatformFrameId{sequence}, sequence, command, false, control);
        ASSERT_TRUE(up.has_value());
        EXPECT_EQ(up->consumed, down->consumed);
    }

    float value()
    {
        auto current = updater.sliderValue(bar);
        EXPECT_TRUE(current.has_value());
        return current ? *current : -1.0F;
    }

    std::unique_ptr<WindowPool> windows;
    Platform::WindowId window{};
    std::unique_ptr<UI::UIContext> context;
    UI::UIRootOwner root;
    UI::UITreeUpdater updater;
    UI::UINodeId bar{};
    u64 sequence = 0;
};

TEST_F(UIScrollBarTest, TrackClickPagesOnceAndReleaseDoesNotJump)
{
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 190.0F);
    EXPECT_FLOAT_EQ(value(), 25.0F);
    auto dragging = updater.isSliderDragging(bar);
    ASSERT_TRUE(dragging.has_value());
    EXPECT_FALSE(*dragging);
    pointer(UI::UIRoutedPointerEventKind::Move, 170.0F);
    EXPECT_FLOAT_EQ(value(), 25.0F);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 190.0F);
    EXPECT_FLOAT_EQ(value(), 25.0F);
}

TEST_F(UIScrollBarTest, ThumbDragKeepsGrabPositionAndReachesBottom)
{
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 10.0F);
    EXPECT_FLOAT_EQ(value(), 0.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 110.0F);
    EXPECT_FLOAT_EQ(value(), 50.0F);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 160.0F);
    EXPECT_FLOAT_EQ(value(), 75.0F);
    auto dragging = updater.isSliderDragging(bar);
    ASSERT_TRUE(dragging.has_value());
    EXPECT_FALSE(*dragging);
}

TEST_F(UIScrollBarTest, PageAndEndpointKeysShareRangeBehavior)
{
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 10.0F);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 10.0F);
    command(UI::UIRangeInputCommand::IncreasePage, Platform::Key::PageDown);
    EXPECT_FLOAT_EQ(value(), 25.0F);
    command(UI::UIRangeInputCommand::DecreasePage, Platform::Key::PageUp);
    EXPECT_FLOAT_EQ(value(), 0.0F);
    expectOk(updater.setSliderRange(bar, 0.0F, 75.0F, 7.0F));
    command(UI::UIRangeInputCommand::ToMaximum, Platform::Key::End);
    EXPECT_FLOAT_EQ(value(), 75.0F);
    command(UI::UIRangeInputCommand::ToMinimum, Platform::Key::Home);
    EXPECT_FLOAT_EQ(value(), 0.0F);
    command(UI::UIRangeInputCommand::Decrease, Platform::Key::Down);
    EXPECT_FLOAT_EQ(value(), 7.0F);
    command(UI::UIRangeInputCommand::Increase, Platform::Key::Up);
    EXPECT_FLOAT_EQ(value(), 0.0F);
}

TEST_F(UIScrollBarTest, WheelAndAccessibilityUseTheSameRange)
{
    expectOk(updater.setSliderRange(bar, 0.0F, 75.0F, 5.0F));
    pointer(UI::UIRoutedPointerEventKind::Wheel, 100.0F, -1.0F);
    EXPECT_FLOAT_EQ(value(), 5.0F);
    commit();
    const auto entries = context->publication().committedSemantics().entries();
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.front().role, UI::UISemanticsRole::ScrollBar);
    EXPECT_FLOAT_EQ(entries.front().maxValue, 75.0F);
    EXPECT_FLOAT_EQ(entries.front().value, 5.0F);
    expectOk(context->input().performAccessibilityAction({
        .kind = UI::UIAccessibilityActionKind::SetRangeValue, .node = bar, .rangeValue = 55.0}));
    EXPECT_FLOAT_EQ(value(), 55.0F);
}

TEST_F(UIScrollBarTest, FullPageHasNoScrollTravelAndConfigRejectsInvalidSizes)
{
    expectOk(updater.setSliderRange(bar, 0.0F, 0.0F));
    expectOk(updater.setScrollBarConfig(bar, {.pageSize = 100.0F}));
    EXPECT_FALSE(updater.setScrollBarConfig(bar, {.pageSize = -1.0F}).has_value());
    EXPECT_FALSE(updater.setScrollBarConfig(bar, {
        .pageSize = (std::numeric_limits<float>::quiet_NaN)()}).has_value());
    auto config = updater.scrollBarConfig(bar);
    ASSERT_TRUE(config.has_value());
    EXPECT_FLOAT_EQ(config->pageSize, 100.0F);
    expectOk(updater.setSliderValue(bar, 500.0F));
    commit();
    const auto paint = context->publication().committedPaint().entries();
    ASSERT_EQ(paint.size(), 2U);
    EXPECT_EQ(paint.front().worldRect, paint.back().worldRect);
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 10.0F);
    pointer(UI::UIRoutedPointerEventKind::Move, 190.0F);
    pointer(UI::UIRoutedPointerEventKind::ButtonUp, 190.0F);
    EXPECT_FLOAT_EQ(value(), 0.0F);
}

TEST_F(UIScrollBarTest, OtherPointerPreservesGrabOffsetAndDisableReleasesCapture)
{
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 10.0F);
    EXPECT_EQ(context->input().pointerCapture(Platform::PrimaryPointerId), bar);
    pointer(UI::UIRoutedPointerEventKind::Move, 230.0F, 0.0F, Platform::PointerId{1});
    pointer(UI::UIRoutedPointerEventKind::Move, 110.0F);
    EXPECT_FLOAT_EQ(value(), 50.0F);
    expectOk(updater.setEnabled(bar, false));
    commit();
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    pointer(UI::UIRoutedPointerEventKind::Move, 150.0F);
    EXPECT_FLOAT_EQ(value(), 50.0F);
}

TEST_F(UIScrollBarTest, DestroyAndReuseClearsScrollBarState)
{
    pointer(UI::UIRoutedPointerEventKind::ButtonDown, 10.0F);
    expectOk(updater.destroy(bar));
    EXPECT_FALSE(context->input().pointerCapture(Platform::PrimaryPointerId).hasValue());
    auto slider = updater.createElement(root.rootNodeId(), UI::makeVSliderElement());
    ASSERT_TRUE(slider.has_value());
    EXPECT_FALSE(updater.scrollBarConfig(*slider).has_value());
    EXPECT_FALSE(updater.setSliderRange(*slider, 0.0F, 0.0F).has_value());
}

TEST_F(UIScrollBarTest, InvalidDescriptorAndOrdinarySliderRejectScrollBarConfig)
{
    auto invalid = UI::makeHScrollBarElement({.minimumThumbExtent = 0.0F});
    EXPECT_FALSE(updater.createElement(root.rootNodeId(), invalid).has_value());
    auto slider = updater.createElement(root.rootNodeId(), UI::makeHSliderElement());
    ASSERT_TRUE(slider.has_value());
    EXPECT_FALSE(updater.setScrollBarConfig(*slider, {}).has_value());
    EXPECT_FALSE(updater.scrollBarConfig(*slider).has_value());
    EXPECT_FALSE(updater.setSliderRange(*slider, 0.0F, 0.0F).has_value());
}

} // namespace
} // namespace Tina::Tests
