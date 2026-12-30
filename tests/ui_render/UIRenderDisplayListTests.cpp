#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>

#include <tina/core/id/GenerationPool.hpp>
#include <tina/integration/UIRenderDisplayList.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderErrors.hpp>
#include <tina/ui/UI.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <memory_resource>
#include <new>
#include <numbers>
#include <optional>
#include <span>
#include <utility>

namespace Tina::Tests {
namespace {

using WindowPool = Core::GenerationPool<int, Platform::WindowRegistryTag>;

class TrackingMemoryResource final : public std::pmr::memory_resource {
public:
    [[nodiscard]] usize allocationCount() const noexcept
    {
        return m_allocationCount;
    }

private:
    void* do_allocate(usize bytes, usize alignment) override
    {
        ++m_allocationCount;
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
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

    usize m_allocationCount = 0;
};

[[nodiscard]] Render::UIDisplayListBuilder createBuilder(
    Render::UIDisplayListCapacity capacity,
    std::pmr::memory_resource& storage = *std::pmr::get_default_resource())
{
    auto result = Render::UIDisplayListBuilder::Create(capacity, storage);
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return std::move(*result);
}

template <usize Count>
[[nodiscard]] UI::UICommittedPaintView paintView(
    const std::array<UI::UICommittedPaintEntry, Count>& entries,
    UI::UILogicalSize viewport)
{
    return UI::UICommittedPaintView{entries, viewport, 1, 1, 1, 1};
}

[[nodiscard]] UI::UICommittedPaintEntry solidEntry(
    u32 ordinal,
    UI::UILogicalRect bounds,
    UI::UILogicalRect clip,
    UI::UIPremultipliedRgba8Color color = {20, 40, 60, 255}) noexcept
{
    return UI::UICommittedPaintEntry{
        .worldRect = bounds,
        .effectiveClip = clip,
        .paintOrdinal = ordinal,
        .solidFill = color,
    };
}

[[nodiscard]] UI::UICommittedPaintEntry glyphEntry(
    u32 ordinal,
    UI::UILogicalRect bounds,
    UI::UILogicalRect clip,
    Render::UIPixelRect atlasUv,
    u32 atlasPage,
    UI::UIPremultipliedRgba8Color color = {80, 60, 40, 128}) noexcept
{
    return UI::UICommittedPaintEntry{
        .worldRect = bounds,
        .effectiveClip = clip,
        .paintOrdinal = ordinal,
        .solidFill = color,
        .kind = UI::UICommittedPaintKind::Glyph,
        .atlasX = static_cast<u32>(atlasUv.x),
        .atlasY = static_cast<u32>(atlasUv.y),
        .atlasWidth = atlasUv.width,
        .atlasHeight = atlasUv.height,
        .atlasPage = atlasPage,
    };
}

[[nodiscard]] Core::AssetId imageAsset()
{
    const auto parsed = Core::AssetId::parseCanonical("00112233445566778899aabbccddeeff");
    EXPECT_TRUE(parsed.has_value());
    return parsed.value_or(Core::AssetId{});
}

[[nodiscard]] UI::UICommittedPaintEntry imageEntry(
    u32 ordinal, UI::UINodeId root, Core::AssetId asset,
    UI::UIImagePixelRect sourcePixels = {.x = 4, .y = 2, .width = 16, .height = 8},
    UI::UIImageSampling sampling = UI::UIImageSampling::Nearest) noexcept
{
    return UI::UICommittedPaintEntry{
        .node = root,
        .root = root,
        .worldRect = {.x = 0.0F, .y = 0.0F, .width = 50.0F, .height = 25.0F},
        .effectiveClip = {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F},
        .paintOrdinal = ordinal,
        .solidFill = {.red = 255, .green = 255, .blue = 255, .alpha = 255},
        .kind = UI::UICommittedPaintKind::Image,
        .imageSource = {
            .texture = asset,
            .sourcePixels = sourcePixels,
            .texturePixelExtent = {.width = 32, .height = 16},
            .intrinsicLogicalSize = {.width = 32.0F, .height = 16.0F},
        },
        .imageSampling = sampling,
    };
}

[[nodiscard]] Render::FrameResourceRef internTexture(Render::RenderFramePacket& packet, u64 bindingKey)
{
    auto result = packet.intern(
        {
            .kind = Render::FrameResourceKind::Texture2D,
            .deviceBindingKey = bindingKey,
        },
        Render::FramePin{Render::FramePinKind::Custom, bindingKey, nullptr, nullptr});
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? *result : Render::FrameResourceRef{};
}

struct ImageResolverState final {
    UI::UINodeId root{};
    Render::FrameResourceRef texture{};
    u32 pixelWidth = 32;
    u32 pixelHeight = 16;
    u32 callCount = 0;
    bool available = true;
    bool fail = false;
    bool internThroughSink = false;
    u64 sinkBindingKey = 0;
    Render::Texture2DFrameResourceResolver resolver{};

    static Core::Result<std::optional<Render::Texture2DFrameResourceResolution>>
    resolve(void* userData, Core::AssetId, Render::FrameResourceSink& sink) noexcept
    {
        auto& state = *static_cast<ImageResolverState*>(userData);
        ++state.callCount;
        if (state.fail)
        {
            return Core::failure(Core::CoreErrorCode::Internal, "Test image resolver failure");
        }
        if (!state.available)
        {
            return std::optional<Render::Texture2DFrameResourceResolution>{};
        }

        Render::FrameResourceRef texture = state.texture;
        if (state.internThroughSink)
        {
            auto interned = sink.intern(
                {
                    .kind = Render::FrameResourceKind::Texture2D,
                    .deviceBindingKey = state.sinkBindingKey,
                },
                Render::FramePin{Render::FramePinKind::Custom, state.sinkBindingKey, nullptr, nullptr});
            if (!interned)
            {
                return Core::failure(std::move(interned.error()));
            }
            texture = *interned;
        }
        return std::optional<Render::Texture2DFrameResourceResolution>{
            Render::Texture2DFrameResourceResolution{
                .resource = texture,
                .pixelWidth = state.pixelWidth,
                .pixelHeight = state.pixelHeight,
            }};
    }

    void initializeResolver() noexcept
    {
        resolver = {
            .userData = this,
            .resolve = &resolve,
        };
    }
};

[[nodiscard]] const Render::Texture2DFrameResourceResolver*
findImageResolver(const void* userData, UI::UINodeId root) noexcept
{
    const auto& state = *static_cast<const ImageResolverState*>(userData);
    return state.root == root ? &state.resolver : nullptr;
}

class RejectingFrameResourceSink final : public Render::FrameResourceSink {
  public:
    [[nodiscard]] Core::Result<Render::FrameResourceRef>
    intern(Render::FrameResourceDescriptor, Render::FramePin&&) noexcept override
    {
        ++internCount;
        return Core::failure(Render::RenderErrorCode::InvalidFrameResource, "Test frame resource sink failure");
    }

    [[nodiscard]] u32 resourceCount() const noexcept override
    {
        return 0;
    }

    u32 internCount = 0;
};

[[nodiscard]] std::unique_ptr<UI::UIContext> createContext(
    Platform::WindowId window, usize paintCapacity = 0)
{
    auto result = UI::UIContext::Create(
        window,
        {.nodeCapacity = 3, .rootCapacity = 1, .paintSnapshotCapacity = paintCapacity});
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : nullptr;
}

[[nodiscard]] UI::UIRootOwner createRoot(UI::UIContext& context)
{
    auto result = context.authoring().rootBuilder().createRoot();
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? std::move(*result) : UI::UIRootOwner{};
}

class UIRenderDisplayListTest : public testing::Test {
protected:
    void SetUp() override
    {
        auto poolResult = WindowPool::Create(1);
        ASSERT_TRUE(poolResult.has_value()) << poolResult.error().message;
        windows.emplace(std::move(*poolResult));
        auto windowResult = windows->tryEmplace(0);
        ASSERT_TRUE(windowResult.has_value()) << windowResult.error().message;
        window = *windowResult;
    }

    std::optional<WindowPool> windows;
    Platform::WindowId window{};
};

TEST_F(UIRenderDisplayListTest, ConvertsCommittedUISolidFillAndIntegerPremultiplicationEndToEnd)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto panelResult = context->authoring().rootBuilder().createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panelResult.has_value()) << panelResult.error().message;
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value()) << updaterResult.error().message;

    UI::UILayoutStyle style;
    style.size.width = UI::UILayoutLength::Px(10.0F);
    style.size.height = UI::UILayoutLength::Px(20.0F);
    ASSERT_TRUE(updaterResult->setLayoutStyle(*panelResult, style).has_value());
    UI::UIBoxPaint paint;
    paint.solidFill = UI::UISolidFill{
        .color = {.red = 200, .green = 100, .blue = 50, .alpha = 128},
    };
    ASSERT_TRUE(updaterResult->setBoxPaint(*panelResult, paint).has_value());
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 50.0F}).has_value());

    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});
    auto result = Integration::buildUIDisplayList(
        builder,
        context->publication().committedPaint(),
        {.framebufferViewport = {0, 0, 200, 100}});
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{0, 0, 20, 40}));
    EXPECT_EQ(
        command.color,
        (Render::UIPremultipliedRgba8{100, 50, 25, 128}));
    EXPECT_FALSE(command.clip.hasClip());
    EXPECT_EQ(result->statistics.sourcePaintEntryCount, 1U);
    EXPECT_EQ(result->statistics.submittedSolidQuadCount, 1U);
}

TEST_F(UIRenderDisplayListTest, PreservesMixedSolidAndGlyphPaintOrderClipAndBatchBoundaries)
{
    constexpr UI::UILogicalRect sharedClip{
        .x = 10.0F,
        .y = 10.0F,
        .width = 40.0F,
        .height = 40.0F,
    };
    const std::array entries{
        solidEntry(3, {0.0F, 15.0F, 20.0F, 10.0F}, sharedClip),
        glyphEntry(
            7,
            {5.0F, 20.0F, 15.0F, 12.0F},
            sharedClip,
            {11, 13, 7, 9},
            2),
        glyphEntry(
            11,
            {45.0F, 22.0F, 10.0F, 14.0F},
            sharedClip,
            {23, 29, 8, 10},
            2),
        solidEntry(20, {40.0F, 30.0F, 20.0F, 10.0F}, sharedClip),
    };
    auto builder = createBuilder({.commandCount = 4, .clipCount = 1, .batchCount = 3});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 200, 100}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 4U);
    EXPECT_EQ(commands[0].paintOrdinal, 3U);
    EXPECT_EQ(commands[1].paintOrdinal, 7U);
    EXPECT_EQ(commands[2].paintOrdinal, 11U);
    EXPECT_EQ(commands[3].paintOrdinal, 20U);
    EXPECT_EQ(commands[0].kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(commands[1].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(commands[2].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(commands[3].kind, Render::UIDrawCommandKind::SolidQuad);

    EXPECT_EQ(commands[1].atlasPage, 2U);
    EXPECT_EQ(commands[1].atlasUv, (Render::UIPixelRect{11, 13, 7, 9}));
    EXPECT_EQ(commands[2].atlasPage, 2U);
    EXPECT_EQ(commands[2].atlasUv, (Render::UIPixelRect{23, 29, 8, 10}));

    ASSERT_EQ(result->displayList.clips().size(), 1U);
    ASSERT_TRUE(commands[0].clip.hasClip());
    EXPECT_EQ(commands[1].clip, commands[0].clip);
    EXPECT_EQ(commands[2].clip, commands[0].clip);
    EXPECT_EQ(commands[3].clip, commands[0].clip);
    const Render::UIPixelRect* resolvedClip =
        result->displayList.resolveClip(commands[0].clip);
    ASSERT_NE(resolvedClip, nullptr);
    EXPECT_EQ(*resolvedClip, (Render::UIPixelRect{20, 10, 80, 40}));

    const auto batches = result->displayList.batches();
    ASSERT_EQ(batches.size(), 3U);
    EXPECT_EQ(batches[0].kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(batches[0].clip, commands[0].clip);
    EXPECT_EQ(batches[0].firstCommand, 0U);
    EXPECT_EQ(batches[0].commandCount, 1U);
    EXPECT_EQ(batches[1].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(batches[1].clip, commands[0].clip);
    EXPECT_EQ(batches[1].atlasPage, 2U);
    EXPECT_EQ(batches[1].firstCommand, 1U);
    EXPECT_EQ(batches[1].commandCount, 2U);
    EXPECT_EQ(batches[2].kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(batches[2].clip, commands[0].clip);
    EXPECT_EQ(batches[2].firstCommand, 3U);
    EXPECT_EQ(batches[2].commandCount, 1U);

    EXPECT_EQ(result->statistics.sourcePaintEntryCount, 4U);
    EXPECT_EQ(result->statistics.submittedSolidQuadCount, 2U);
    EXPECT_EQ(result->statistics.submittedGlyphCount, 2U);
    EXPECT_EQ(result->displayList.statistics().solidQuadCommandCount, 2U);
    EXPECT_EQ(result->displayList.statistics().glyphCommandCount, 2U);
}

TEST_F(UIRenderDisplayListTest, UsesOutwardFractionalRoundingAndRetainsBoundsOutsideFramebufferViewport)
{
    const std::array entries{
        solidEntry(
            4,
            {.x = -0.25F, .y = 0.2F, .width = 1.5F, .height = 0.8F},
            {.x = -10.0F, .y = -10.0F, .width = 30.0F, .height = 30.0F}),
    };
    auto builder = createBuilder({.commandCount = 2, .clipCount = 2, .batchCount = 2});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {3.0F, 2.0F}),
        {.framebufferViewport = {10, 20, 7, 5}});
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    EXPECT_EQ(
        result->displayList.commands().front().bounds,
        (Render::UIPixelRect{9, 20, 4, 3}));
    const Render::UIClipId clipId = result->displayList.commands().front().clip;
    ASSERT_TRUE(clipId.hasClip());
    const Render::UIPixelRect* clip = result->displayList.resolveClip(clipId);
    ASSERT_NE(clip, nullptr);
    EXPECT_EQ(*clip, (Render::UIPixelRect{10, 20, 7, 5}));
}

TEST_F(UIRenderDisplayListTest, SquarePanelKeepsBevelWidthsAndCornersAcrossDpiAndOffsets)
{
    auto context = createContext(window, 5);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updater);
    auto panel = updater->createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panel);
    UI::UIBoxPaint paint;
    paint.solidFill = UI::UISolidFill{.color = UI::rgb(0x204060)};
    paint.borderLight = UI::rgb(0xFFFFFF, 128);
    paint.borderDark = UI::rgb(0x101010);
    paint.borderWidth = 1.0F;
    ASSERT_TRUE(updater->setBoxPaint(*panel, paint));
    TrackingMemoryResource storage;
    auto builder = createBuilder({.commandCount = 5, .clipCount = 0, .batchCount = 1}, storage);
    const auto allocations = storage.allocationCount();
    for (int i = 0; i < 8; ++i)
    {
        const float offset = static_cast<float>(i) * 0.5F;
        UI::UILayoutStyle style;
        style.size = {UI::UILayoutLength::Px(20.0F), UI::UILayoutLength::Px(16.0F)};
        style.margin = UI::UIEdgeSpacing::All(offset);
        ASSERT_TRUE(updater->setLayoutStyle(*panel, style));
        const auto committed = context->publication().commitLayout({100, 100});
        ASSERT_TRUE(committed) << committed.error().message;
        const auto view = context->publication().committedPaint();
        ASSERT_EQ(view.size(), 5U);
        ASSERT_EQ(view.entries()[0].worldRect, (UI::UILogicalRect{offset, offset, 20, 16}));
        for (const auto& edge : view.entries().subspan(1))
        {
            EXPECT_EQ(edge.worldRect, view.entries()[0].worldRect);
            EXPECT_EQ(edge.borderWidth, 1.0F);
        }
        for (const u32 dpi : {100U, 125U, 150U, 200U})
        {
            SCOPED_TRACE(testing::Message() << dpi << "% offset " << offset);
            auto result = Integration::buildUIDisplayList(builder, view, {.framebufferViewport = {7, 9, dpi, dpi}});
            ASSERT_TRUE(result.has_value()) << result.error().message;
            const auto commands = result->displayList.commands();
            ASSERT_EQ(commands.size(), 5U);
            EXPECT_EQ(result->displayList.batches().size(), 1U);
            const auto box = commands[0].bounds;
            const u32 t = dpi < 150 ? 1U : 2U;
            const i32 right = box.x + static_cast<i32>(box.width - t);
            const i32 bottom = box.y + static_cast<i32>(box.height - t);
            EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{box.x, box.y, box.width, t}));
            EXPECT_EQ(commands[2].bounds, (Render::UIPixelRect{box.x, box.y + static_cast<i32>(t), t, box.height - t}));
            EXPECT_EQ(commands[3].bounds, (Render::UIPixelRect{box.x, bottom, box.width, t}));
            EXPECT_EQ(commands[4].bounds, (Render::UIPixelRect{right, box.y, t, box.height - t}));
            EXPECT_EQ(commands[1].color.alpha, 128U);
            EXPECT_EQ(commands[2].color, commands[1].color);
            EXPECT_EQ(commands[3].color.red, 16U);
            EXPECT_EQ(commands[4].color, commands[3].color);
        }
    }
    EXPECT_EQ(storage.allocationCount(), allocations);
}

TEST_F(UIRenderDisplayListTest, EqualFlexButtonsKeepBothTrailingBorderPixelsAtDoubleScale)
{
    auto created = UI::UIContext::Create(window, {
        .nodeCapacity = 5, .rootCapacity = 1, .paintSnapshotCapacity = 15, .applyDefaultProductChrome = false});
    ASSERT_TRUE(created) << created.error().message;
    auto context = std::move(*created);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updater);
    UI::UILayoutStyle row;
    row.placement = UI::UILayoutPlacement::Overlay;
    row.overlay.horizontal = row.overlay.vertical = UI::UIAxisAlignment::Center;
    row.size = {UI::UILayoutLength::Percent(92), UI::UILayoutLength::Percent(18)};
    row.padding = UI::UIEdgeSpacing::All(8);
    row.flexContainer.direction = UI::UIFlexDirection::Row;
    row.flexContainer.gap = UI::UILayoutGap::All(8);
    auto panel = updater->createElement(root.rootNodeId(), UI::makePanelElement(row));
    ASSERT_TRUE(panel);
    UI::UILayoutStyle item;
    item.size.width = UI::UILayoutLength::Px(0);
    item.flexItem.grow = 1;
    auto button = UI::makeButtonElement({}, item);
    button.visual.styleRole = UI::UIStyleRoleId::None;
    UI::UIBoxPaint paint;
    paint.solidFill = UI::UISolidFill{.color = UI::rgb(0x2F2C26)};
    paint.borderLight = paint.borderDark = UI::rgb(0x806545);
    paint.borderWidth = 1;
    button.visual.boxPaint = paint;
    for (int i = 0; i < 3; ++i)
    {
        ASSERT_TRUE(updater->createElement(*panel, button));
    }

    TrackingMemoryResource storage;
    auto builder = createBuilder({.commandCount = 15, .clipCount = 0, .batchCount = 1}, storage);
    const auto allocations = storage.allocationCount();
    struct WindowSize { u32 width; u32 height; i32 right; };
    constexpr WindowSize sizes[] = {{1600, 900, 1520}, {1200, 900, 1136}, {1537, 865, 1460}, {1366, 768, 1296}};
    for (const auto [width, height, right] : sizes)
    {
        SCOPED_TRACE(testing::Message() << width << 'x' << height);
        ASSERT_TRUE(context->publication().commitLayout({static_cast<float>(width) * 0.5F,
                                                         static_cast<float>(height) * 0.5F}));
        auto result = Integration::buildUIDisplayList(builder, context->publication().committedPaint(),
                                                      {.framebufferViewport = {0, 0, width, height}});
        ASSERT_TRUE(result) << result.error().message;
        const auto commands = result->displayList.commands();
        ASSERT_EQ(commands.size(), 15U);
        EXPECT_EQ(result->displayList.batches().size(), 1U);
        EXPECT_EQ(result->statistics.redundantClipElisionCount, 15U);
        for (usize i = 0; i < commands.size(); i += 5)
        {
            const auto box = commands[i].bounds;
            EXPECT_EQ(commands[i + 1].bounds.height, 2U);
            EXPECT_EQ(commands[i + 2].bounds.width, 2U);
            EXPECT_EQ(commands[i + 3].bounds.height, 2U);
            EXPECT_EQ(commands[i + 4].bounds, (Render::UIPixelRect{
                box.x + static_cast<i32>(box.width) - 2, box.y, 2, box.height - 2}));
        }
        EXPECT_EQ(commands.back().bounds.x, right - 2);
    }
    EXPECT_EQ(storage.allocationCount(), allocations);
}

TEST_F(UIRenderDisplayListTest, SharedBottomEdgeKeepsThicknessWhileRealRightClipCutsOnePixel)
{
    // The bottom is exactly 760 in layout. Adding the same floats in double
    // would put the projected end just beyond pixel 1520. The right cut is real.
    constexpr UI::UILogicalRect box{10, 525.3333740234375F, 20, 234.666656494140625F};
    constexpr UI::UILogicalRect clip{box.x, box.y, 19.5F, box.bottom() - box.y};
    auto bottom = solidEntry(1, box, clip);
    bottom.borderEdge = UI::UICommittedBorderEdge::Bottom;
    bottom.borderWidth = 1;
    auto right = bottom;
    right.paintOrdinal = 2;
    right.borderEdge = UI::UICommittedBorderEdge::Right;
    const std::array entries{bottom, right};
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 800}),
                                                  {.framebufferViewport = {7, 9, 200, 1600}});
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{27, 1527, 40, 2}));
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{65, 1059, 2, 468}));
    const auto* scissor = result->displayList.resolveClip(commands[1].clip);
    ASSERT_NE(scissor, nullptr);
    EXPECT_EQ(*scissor, (Render::UIPixelRect{27, 1059, 39, 470}));
}

TEST_F(UIRenderDisplayListTest, UnfilledPanelCanDrawEitherBorderPairAtDifferentAxisScales)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updater);
    auto panel = updater->createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panel);
    UI::UILayoutStyle style;
    style.size = {UI::UILayoutLength::Px(20), UI::UILayoutLength::Px(16)};
    ASSERT_TRUE(updater->setLayoutStyle(*panel, style));
    auto builder = createBuilder({.commandCount = 2, .clipCount = 0, .batchCount = 1});
    for (bool light : {true, false})
    {
        UI::UIBoxPaint paint;
        (light ? paint.borderLight : paint.borderDark) = UI::rgb(0x204060);
        paint.borderWidth = 1.0F;
        ASSERT_TRUE(updater->setBoxPaint(*panel, paint));
        ASSERT_TRUE(context->publication().commitLayout({100, 100}));
        const auto view = context->publication().committedPaint();
        ASSERT_EQ(view.size(), 2U);
        auto result = Integration::buildUIDisplayList(builder, view, {.framebufferViewport = {0, 0, 125, 150}});
        ASSERT_TRUE(result.has_value()) << result.error().message;
        const auto commands = result->displayList.commands();
        ASSERT_EQ(commands.size(), 2U);
        EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{0, light ? 0 : 22, 25, 2}));
        EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{light ? 0 : 24, light ? 2 : 0, 1, 22}));
    }
}

TEST_F(UIRenderDisplayListTest, SquareBorderProjectsBeforeClippingAndRespectsNarrowInteriors)
{
    using Edge = UI::UICommittedBorderEdge;
    auto edge = solidEntry(1, {-2, 0, 12, 10}, {0, 0, 100, 100});
    edge.borderEdge = Edge::Left;
    edge.borderWidth = 1;
    auto top = edge;
    top.paintOrdinal = 2;
    top.borderEdge = Edge::Top;
    auto thicker = top;
    thicker.paintOrdinal = 3;
    thicker.borderWidth = 2;
    auto narrow = edge;
    narrow.paintOrdinal = 4;
    narrow.worldRect = {0, 0, 2.5F, 10};
    auto ordinary = solidEntry(5, {0, 0, 1, 10}, edge.effectiveClip);
    const std::array entries{edge, top, thicker, narrow, ordinary};
    auto builder = createBuilder({.commandCount = 4, .clipCount = 1, .batchCount = 2});
    auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                  {.framebufferViewport = {0, 0, 150, 150}});
    ASSERT_TRUE(result.has_value()) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 4U);
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{-3, 0, 18, 2}));
    EXPECT_TRUE(commands[0].clip.hasClip());
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{-3, 0, 18, 3}));
    EXPECT_EQ(commands[2].bounds, (Render::UIPixelRect{0, 2, 1, 13}));
    EXPECT_EQ(commands[3].bounds, (Render::UIPixelRect{0, 0, 2, 15}));
}

TEST_F(UIRenderDisplayListTest, RejectsMalformedSquareEdgeMetadataBeforePublication)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    const auto reject = [&](UI::UICommittedPaintEntry entry) {
        const std::array entries{entry};
        auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                      {.framebufferViewport = {0, 0, 125, 125}});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
        EXPECT_TRUE(builder.publishedView().empty());
    };
    auto edge = solidEntry(1, {0, 0, 20, 16}, {0, 0, 100, 100});
    edge.borderWidth = 1;
    reject(edge);
    edge.borderEdge = static_cast<UI::UICommittedBorderEdge>(255);
    reject(edge);
    edge.borderEdge = UI::UICommittedBorderEdge::Right;
    for (float width : {0.0F, -1.0F, 8.0F, (std::numeric_limits<float>::quiet_NaN)()})
    {
        edge.borderWidth = width;
        reject(edge);
    }
    edge.borderWidth = 1;
    edge.rotationRadians = 1;
    reject(edge);
    edge.rotationRadians = 0;
    edge.cornerRadii = UI::UILogicalCornerRadii::uniform(1);
    reject(edge);
    edge.cornerRadii = {};
    edge.gridPart = UI::UICommittedGridPart::Right;
    reject(edge);
    edge.borderEdge = UI::UICommittedBorderEdge::None;
    edge.borderWidth = 0;
    edge.cornerRadii = UI::UILogicalCornerRadii::uniform(1);
    reject(edge);
    edge.cornerRadii = {};
    edge.gridPart = static_cast<UI::UICommittedGridPart>(255);
    reject(edge);
}

TEST_F(UIRenderDisplayListTest, GridRulesFitNarrowCellsAndDoNotChangeOrdinaryClips)
{
    const UI::UILogicalRect clip{0.5F, 0.5F, 12, 12};
    auto right = solidEntry(1, {2, 2, 0.5F, 1}, clip);
    right.gridPart = UI::UICommittedGridPart::Right;
    auto bottom = right;
    bottom.paintOrdinal = 2;
    bottom.gridPart = UI::UICommittedGridPart::Bottom;
    auto background = solidEntry(3, {0, 0, 20, 20}, clip);
    background.gridPart = UI::UICommittedGridPart::Background;
    const std::array entries{right, bottom, background, solidEntry(4, background.worldRect, clip)};
    auto builder = createBuilder({.commandCount = 4, .clipCount = 2, .batchCount = 3});
    auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                  {.framebufferViewport = {0, 0, 125, 150}});
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 2U); // Both x cuts round to 3, so both rules vanish.
    ASSERT_EQ(result->displayList.clips().size(), 2U);
    EXPECT_EQ(result->displayList.clips()[0], (Render::UIPixelRect{1, 1, 15, 18}));
    EXPECT_EQ(result->displayList.clips()[1], (Render::UIPixelRect{0, 0, 16, 19}));
}

void checkDataGridCoverage(Platform::WindowId window, std::array<float, 3> widths, float rowHeight,
                           bool styledCells = false)
{
    SCOPED_TRACE(testing::Message() << "row height " << rowHeight);
    auto created = UI::UIContext::Create(window, {.nodeCapacity = 64, .rootCapacity = 1, .paintSnapshotCapacity = 64});
    ASSERT_TRUE(created) << created.error().message;
    auto& context = **created;
    auto root = createRoot(context);
    ASSERT_TRUE(root);
    auto updater = context.authoring().treeUpdater(root);
    ASSERT_TRUE(updater);
    auto grid = updater->createElement(root.rootNodeId(), UI::makeDataGridElement(
        {.columnCapacity = 3, .materializedRowCapacity = 6}));
    ASSERT_TRUE(grid);
    UI::UILayoutStyle style;
    style.size = {UI::UILayoutLength::Px(40), UI::UILayoutLength::Px(40)};
    ASSERT_TRUE(updater->setLayoutStyle(*grid, style));
    // Exclude the theme's outer panel and inset fill from the cell coverage map.
    ASSERT_TRUE(updater->setBoxPaint(*grid, {}));
    ASSERT_TRUE(updater->setDataGridStyle(*grid, {.columnHeaderHeight = 9.5F, .rowHeight = rowHeight,
        .overscanRows = 0, .scrollBarVisibility = UI::UIScrollBarVisibility::Hidden, .wheelStep = 0.5F}));
    ASSERT_TRUE(updater->setDataGridPaint(*grid, {.columnHeaderBackgroundColor = UI::rgb(0x102030),
                                                 .gridLineColor = UI::rgb(0xFFFFFF, 128)}));
    ASSERT_TRUE(updater->setDataGridDataSource(*grid, {
        .state = widths.data(),
        .rowCount = [](const void*) noexcept -> u64 { return 20; },
        .columnCount = [](const void*) noexcept -> u32 { return 3; },
        .resolveRow = [](const void*, u64 row, UI::UIDataGridRowDescriptor& out) noexcept {
            out.key = row + 1;
            return true;
        },
        .resolveColumn = [](const void* state, u32 column, UI::UIDataGridColumnDescriptor& out) noexcept {
            out = {.key = column + 1, .width = static_cast<const float*>(state)[column]};
            return true;
        },
        .resolveCell = [](const void*, u64, u32, UI::UIDataGridCellDescriptor&) noexcept { return true; },
    }));
    TrackingMemoryResource storage;
    auto builder = createBuilder({.commandCount = 64, .clipCount = 64, .batchCount = 64}, storage);
    const auto allocations = storage.allocationCount();
    u64 sequence = 0;
    UI::UINodeId styledCell{};
    if (styledCells)
    {
        ASSERT_TRUE(context.publication().commitLayout({40, 40}));
        UI::UINodeId header{};
        for (const auto& entry : context.publication().committedPaint().entries())
        {
            if (entry.gridPart != UI::UICommittedGridPart::Right || entry.worldRect.x != widths[0]) { continue; }
            if (entry.worldRect.y == 0) { header = entry.node; }
            if (entry.worldRect.y == 9.5F) { styledCell = entry.node; }
        }
        ASSERT_TRUE(header.hasValue() && styledCell.hasValue());
        UI::UIBoxPaint paint{
            .solidFill = UI::UISolidFill{.color = UI::rgb(0x224466, 160)},
            .borderLight = UI::rgb(0xFFFFFF, 180), .borderDark = UI::rgb(0x112233, 180), .borderWidth = 2,
        };
        ASSERT_TRUE(updater->setBoxPaint(styledCell, paint));
        paint.cornerRadii = UI::UILogicalCornerRadii::uniform(3);
        ASSERT_TRUE(updater->setBoxPaint(header, paint));
    }
    // Keep the same fractional scroll throughout hover, press and release.
    float offset = 0;
    for (int step = 0; step < (styledCells ? 4 : 8); ++step)
    {
        if (styledCells && step >= 2)
        {
            using Kind = UI::UIRoutedPointerEventKind;
            ++sequence;
            auto routed = context.input().routePointerInput({.platformFrame = Platform::PlatformFrameId{sequence},
                .sourceSequence = sequence, .window = window, .pointer = Platform::PrimaryPointerId,
                .kind = step == 2 ? Kind::ButtonDown : Kind::ButtonUp, .position = {16, 20},
                .button = Platform::PointerButton::Primary});
            ASSERT_TRUE(routed && routed->consumed);
            if (step == 2) { ASSERT_EQ(context.input().pointerCapture(Platform::PrimaryPointerId), styledCell); }
            else { ASSERT_EQ(context.input().defaultActionFocus(), *grid); }
        }
        else if (step != 0)
        {
            offset += 0.5F;
            for (const auto delta : {UI::UILogicalPoint{-1, 0}, UI::UILogicalPoint{0, -1}})
            {
                ++sequence;
                auto routed = context.input().routePointerInput({.platformFrame = Platform::PlatformFrameId{sequence},
                    .sourceSequence = sequence, .window = window, .pointer = Platform::PrimaryPointerId,
                    .kind = UI::UIRoutedPointerEventKind::Wheel, .position = {16, 20}, .delta = delta});
                ASSERT_TRUE(routed && routed->consumed);
            }
        }
        const auto committed = context.publication().commitLayout({40, 40});
        ASSERT_TRUE(committed) << committed.error().message;
        ASSERT_EQ(updater->dataGridMetrics(*grid).value().scrollOffset, (UI::UIScrollOffset{offset, offset}));
        const auto view = context.publication().committedPaint();
        if (styledCells)
        {
            usize edges = 0;
            usize insets = 0;
            for (const auto& entry : view.entries())
            {
                if (entry.borderEdge != UI::UICommittedBorderEdge::None) { ++edges; }
                if (entry.roundedBorderInset != 0) { ++insets; }
            }
            ASSERT_EQ(edges, 4U);
            ASSERT_EQ(insets, 1U);
        }
        for (const u32 size : {40U, 50U, 60U, 80U})
        {
            SCOPED_TRACE(testing::Message() << size << "px offset " << offset);
            auto result = Integration::buildUIDisplayList(builder, view, {.framebufferViewport = {0, 0, size, size}});
            ASSERT_TRUE(result) << result.error().message;
            // Count writes after scissoring. A background painted over a prior
            // rule, or a rule blended twice, must also fail this check.
            std::array<u8, 80 * 80> pixels{};
            for (const auto& cmd : result->displayList.commands())
            {
                const auto* clip = result->displayList.resolveClip(cmd.clip);
                const Render::UIPixelRect scissor = clip ? *clip : Render::UIPixelRect{0, 0, size, size};
                const auto b = cmd.bounds;
                const i32 endX = (std::min)(b.x + static_cast<i32>(b.width), scissor.x + static_cast<i32>(scissor.width));
                const i32 endY = (std::min)(b.y + static_cast<i32>(b.height), scissor.y + static_cast<i32>(scissor.height));
                ASSERT_LE(endX, static_cast<i32>(size));
                ASSERT_LE(endY, static_cast<i32>(size));
                ASSERT_GE(scissor.x, 0);
                ASSERT_GE(scissor.y, 0);
                for (i32 y = (std::max)(b.y, scissor.y); y < endY; ++y)
                {
                    for (i32 x = (std::max)(b.x, scissor.x); x < endX; ++x)
                    {
                        auto& pixel = pixels[static_cast<usize>(y * 80 + x)];
                        if (cmd.color.alpha == 128) { ++pixel; }
                        else
                        {
                            ASSERT_EQ(pixel, 0) << "at " << x << ", " << y << " ordinal " << cmd.paintOrdinal
                                << " red " << +cmd.color.red << " alpha " << +cmd.color.alpha
                                << " bounds " << b.x << ", " << b.y << " " << b.width << "x" << b.height;
                            // Only header backgrounds are required. A themed
                            // hover fill may appear in the body while scrolling.
                            if (cmd.color.alpha == 255) { pixel = 4; }
                        }
                    }
                }
            }
            // Project each absolute cut independently of the emitted cell sizes.
            const auto snap = [scale = size / 40.0](double v) {
                return static_cast<i32>(std::round(static_cast<float>(v) * scale));
            };
            const i32 header = snap(9.5);
            const i32 column1 = snap(static_cast<double>(widths[0]) - offset);
            const i32 column2 = snap(static_cast<double>(widths[0]) + widths[1] - offset);
            const i32 row1 = snap(9.5 + rowHeight - offset);
            const i32 row2 = snap(9.5 + 2.0 * rowHeight - offset);
            const i32 row3 = snap(9.5 + 3.0 * rowHeight - offset);
            const auto onRule = [t = snap(1)](i32 p, i32 end) { return p >= end - t && p < end; };
            for (i32 y = 0; y < static_cast<i32>(size); ++y)
            {
                const bool horizontal = onRule(y, header) || onRule(y, row1) || onRule(y, row2) || onRule(y, row3);
                for (i32 x = 0; x < static_cast<i32>(size); ++x)
                {
                    const bool vertical = onRule(x, column1) || onRule(x, column2);
                    ASSERT_EQ(pixels[static_cast<usize>(y * 80 + x)], (y < header ? 4 : 0) + (horizontal || vertical))
                        << "at " << x << ", " << y;
                }
            }
        }
    }
    EXPECT_EQ(storage.allocationCount(), allocations);
}

TEST_F(UIRenderDisplayListTest, DataGridRulesCoverEachPixelOnceAcrossDpiAndFractionalScrolling)
{
    checkDataGridCoverage(window, {16, 16, 16}, 12.5F);
}

TEST_F(UIRenderDisplayListTest, DataGridCellAndHeaderBordersPreserveRulesDuringPointerInteraction)
{
    checkDataGridCoverage(window, {16, 16, 16}, 12.5F, true);
}

TEST_F(UIRenderDisplayListTest, DataGridDecimalExtentsShareEdgesAtHalfPixelTies)
{
    // At 125% and a 0.5 scroll the second column and row both end at
    // 31.6 logical px. Independent float sums used to overlap X and gap Y.
    checkDataGridCoverage(window, {14.5F, 17.6F, 16}, 11.3F);
    // With a 3.5 scroll the rounding error on the second row reverses.
    checkDataGridCoverage(window, {14.5F, 17.6F, 16}, 11.2F);
}

TEST_F(UIRenderDisplayListTest, RoundedPanelSnapsOppositeBorderWidthsTogetherAcrossDpiAndOffsets)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updater);
    auto panel = updater->createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panel);
    UI::UIBoxPaint paint;
    paint.solidFill = UI::UISolidFill{.color = UI::rgb(0x204060)};
    paint.borderDark = UI::rgb(0x101010);
    paint.borderWidth = 1.0F;
    paint.cornerRadii = {4.0F, 0.5F, 0.0F, 3.0F};
    ASSERT_TRUE(updater->setBoxPaint(*panel, paint));
    auto builder = createBuilder({.commandCount = 2, .clipCount = 0, .batchCount = 1});
    for (int i = 0; i < 8; ++i)
    {
        const float offset = static_cast<float>(i) * 0.5F;
        UI::UILayoutStyle style;
        style.size = {UI::UILayoutLength::Px(20.0F), UI::UILayoutLength::Px(16.0F)};
        style.margin = UI::UIEdgeSpacing::All(offset);
        ASSERT_TRUE(updater->setLayoutStyle(*panel, style));
        ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}));
        const auto view = context->publication().committedPaint();
        ASSERT_EQ(view.size(), 2U);
        ASSERT_EQ(view.entries()[0].worldRect, (UI::UILogicalRect{offset, offset, 20, 16}));
        EXPECT_EQ(view.entries()[1].roundedBorderInset, 1.0F);
        for (const u32 dpi : {100U, 125U, 150U, 200U})
        {
            SCOPED_TRACE(testing::Message() << dpi << "% offset " << offset);
            auto result = Integration::buildUIDisplayList(builder, view, {.framebufferViewport = {7, 9, dpi, dpi}});
            ASSERT_TRUE(result.has_value()) << result.error().message;
            const auto commands = result->displayList.commands();
            ASSERT_EQ(commands.size(), 2U);
            EXPECT_EQ(result->displayList.batches().size(), 1U);
            const auto outer = commands[0].bounds;
            const i32 thickness = dpi < 150 ? 1 : 2;
            const u32 total = static_cast<u32>(2 * thickness);
            EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{outer.x + thickness, outer.y + thickness,
                                                              outer.width - total, outer.height - total}));
            const auto radii = commands[0].cornerRadii;
            const float inset = static_cast<float>(thickness);
            EXPECT_EQ(commands[1].cornerRadii, (Render::UIPixelCornerRadii{
                radii.topLeft - inset, 0.0F, 0.0F, radii.bottomLeft - inset}));
        }
    }
}

TEST_F(UIRenderDisplayListTest, RoundedInsetPreservesTinyInteriorsAndOnlyAffectsThePairedFill)
{
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    auto border = solidEntry(1, {0, 0, 2.5F, 10}, clip);
    border.cornerRadii = UI::UILogicalCornerRadii::uniform(4.0F);
    auto fill = solidEntry(2, {1, 1, 0.5F, 8}, clip);
    fill.cornerRadii = UI::UILogicalCornerRadii::uniform(3.0F);
    fill.roundedBorderInset = 1.0F;
    auto ordinary = fill;
    ordinary.paintOrdinal = 3;
    ordinary.roundedBorderInset = 0.0F;
    auto builder = createBuilder({.commandCount = 3, .clipCount = 0, .batchCount = 1});
    const std::array entries{border, fill, ordinary};
    auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                  {.framebufferViewport = {0, 0, 150, 175}});
    ASSERT_TRUE(result.has_value()) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{0, 0, 4, 18}));
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{1, 2, 2, 14}));
    EXPECT_EQ(commands[1].cornerRadii, Render::UIPixelCornerRadii::uniform(1.0F));
    EXPECT_EQ(commands[2].bounds, (Render::UIPixelRect{1, 1, 2, 15}));
    EXPECT_EQ(commands[2].cornerRadii, Render::UIPixelCornerRadii::uniform(1.0F));
}

TEST_F(UIRenderDisplayListTest, RejectsOrphanedOrMismatchedRoundedInsetsBeforePublication)
{
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    auto border = solidEntry(1, {0, 0, 20, 16}, clip);
    border.cornerRadii = UI::UILogicalCornerRadii::uniform(4.0F);
    auto fill = solidEntry(2, {1, 1, 18, 14}, clip);
    fill.cornerRadii = UI::UILogicalCornerRadii::uniform(3.0F);
    fill.roundedBorderInset = 1.0F;
    auto builder = createBuilder({.commandCount = 2, .clipCount = 0, .batchCount = 1});
    const auto reject = [&](const auto& entries) {
        auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                      {.framebufferViewport = {0, 0, 125, 125}});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
        EXPECT_TRUE(builder.publishedView().empty());
    };
    reject(std::array{fill});
    fill.layoutOrdinal = 1;
    reject(std::array{border, fill});
    fill.layoutOrdinal = 0;
    fill.gridPart = UI::UICommittedGridPart::Background;
    reject(std::array{border, fill});
    fill.gridPart = UI::UICommittedGridPart::None;
    fill.roundedBorderInset = 2.0F;
    reject(std::array{border, fill});
    fill.roundedBorderInset = (std::numeric_limits<float>::quiet_NaN)();
    reject(std::array{border, fill});
}

TEST_F(UIRenderDisplayListTest, ProjectsAndClampsLogicalCornerRadiusWithAnisotropicScale)
{
    auto rounded = solidEntry(
        1,
        {.x = 10.0F, .y = 10.0F, .width = 10.0F, .height = 8.0F},
        {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F});
    rounded.cornerRadii = UI::UILogicalCornerRadii::uniform(20.0F);
    const std::array entries{rounded};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 200, 100}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{20, 10, 20, 8}));
    EXPECT_EQ(command.cornerRadii, Render::UIPixelCornerRadii::uniform(4.0F));
}

TEST_F(UIRenderDisplayListTest, ProjectsAsymmetricCornerRadiiWithAnisotropicScaleAndChecksumsThem)
{
    const auto build = [](Render::UIDisplayListBuilder& builder,
                          UI::UILogicalCornerRadii cornerRadii) {
        auto rounded = solidEntry(
            1,
            {.x = 10.0F, .y = 10.0F, .width = 10.0F, .height = 8.0F},
            {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F});
        rounded.cornerRadii = cornerRadii;
        const std::array entries{rounded};
        return Integration::buildUIDisplayList(
            builder,
            paintView(entries, {100.0F, 100.0F}),
            {.framebufferViewport = {0, 0, 200, 100}});
    };

    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    const UI::UILogicalCornerRadii radii{
        .topLeft = 1.25F,
        .topRight = 3.0F,
        .bottomRight = 20.0F,
        .bottomLeft = 0.5F,
    };
    auto first = build(builder, radii);
    ASSERT_TRUE(first.has_value()) << (first ? "" : first.error().message);
    ASSERT_EQ(first->displayList.commands().size(), 1U);
    EXPECT_EQ(first->displayList.commands().front().cornerRadii,
              (Render::UIPixelCornerRadii{
                  .topLeft = 1.25F,
                  .topRight = 3.0F,
                  .bottomRight = 4.0F,
                  .bottomLeft = 0.5F,
              }));
    const u64 firstChecksum = first->displayList.paintOrderChecksum();

    auto repeated = build(builder, radii);
    ASSERT_TRUE(repeated.has_value()) << (repeated ? "" : repeated.error().message);
    EXPECT_EQ(repeated->displayList.paintOrderChecksum(), firstChecksum);

    UI::UILogicalCornerRadii changedRadii = radii;
    changedRadii.topLeft = 1.5F;
    auto changed = build(builder, changedRadii);
    ASSERT_TRUE(changed.has_value()) << (changed ? "" : changed.error().message);
    EXPECT_NE(changed->displayList.paintOrderChecksum(), firstChecksum);
}

TEST_F(UIRenderDisplayListTest, RejectsInvalidLogicalCornerRadiiBeforeEmission)
{
    const auto verifyRejected = [](UI::UICommittedPaintEntry entry) {
        const std::array entries{entry};
        auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});
        auto result = Integration::buildUIDisplayList(
            builder,
            paintView(entries, {10.0F, 10.0F}),
            {.framebufferViewport = {0, 0, 10, 10}});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
        EXPECT_TRUE(builder.publishedView().empty());
    };

    auto notFinite = solidEntry(
        1, {.width = 10.0F, .height = 10.0F},
        {.width = 10.0F, .height = 10.0F});
    notFinite.cornerRadii.topLeft = (std::numeric_limits<float>::quiet_NaN)();
    verifyRejected(notFinite);

    auto negative = solidEntry(
        1, {.width = 10.0F, .height = 10.0F},
        {.width = 10.0F, .height = 10.0F});
    negative.cornerRadii.bottomRight = -1.0F;
    verifyRejected(negative);

    auto nonQuad = glyphEntry(
        1, {.width = 10.0F, .height = 10.0F},
        {.width = 10.0F, .height = 10.0F},
        {.width = 1, .height = 1}, 0);
    nonQuad.cornerRadii.topRight = 1.0F;
    verifyRejected(nonQuad);
}

TEST_F(UIRenderDisplayListTest, Projects45DegreeSolidLineAsExactParallelogramWithConservativeAabb)
{
    constexpr float RootTwo = 1.4142135623730951F;
    const std::array entries{
        UI::UICommittedPaintEntry{
            .worldRect = {
                .x = 5.0F - RootTwo,
                .y = 5.0F - RootTwo,
                .width = 20.0F + 2.0F * RootTwo,
                .height = 20.0F + 2.0F * RootTwo,
            },
            .effectiveClip = {.width = 40.0F, .height = 40.0F},
            .paintOrdinal = 1,
            .solidFill = {20, 40, 60, 255},
            .kind = UI::UICommittedPaintKind::SolidLine,
            .lineStart = {.x = 5.0F, .y = 5.0F},
            .lineEnd = {.x = 25.0F, .y = 25.0F},
            .lineThickness = 4.0F,
        },
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {40.0F, 40.0F}),
        {.framebufferViewport = {0, 0, 80, 40}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{7, 3, 46, 24}));
    EXPECT_TRUE(command.lineCoverage);
    ASSERT_TRUE(command.vertices.has_value());
    EXPECT_FLOAT_EQ(command.vertices->topLeft.x, 10.0F + 2.0F * RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->topLeft.y, 5.0F - RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->topRight.x, 50.0F + 2.0F * RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->topRight.y, 25.0F - RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->bottomRight.x, 50.0F - 2.0F * RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->bottomRight.y, 25.0F + RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->bottomLeft.x, 10.0F - 2.0F * RootTwo);
    EXPECT_FLOAT_EQ(command.vertices->bottomLeft.y, 5.0F + RootTwo);
    EXPECT_FALSE(command.clip.hasClip());
    EXPECT_EQ(result->statistics.submittedSolidLineCount, 1U);
    EXPECT_EQ(result->statistics.submittedSolidQuadCount, 0U);
    EXPECT_EQ(result->displayList.statistics().solidQuadCommandCount, 1U);
}

TEST_F(UIRenderDisplayListTest, SnapsOnlyOnePixelLineNormalsBeforeRoundingFractionalVertices)
{
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    auto horizontal = solidEntry(0, {2, 10, 17, 2}, clip);
    horizontal.kind = UI::UICommittedPaintKind::SolidLine;
    horizontal.lineStart = {18.5F, 10.6F};
    horizontal.lineEnd = {2.5F, 10.6F};
    horizontal.lineThickness = 100.0F / 150;
    auto vertical = solidEntry(1, {10, 2, 2, 17}, clip);
    vertical.kind = UI::UICommittedPaintKind::SolidLine;
    vertical.lineStart = {10.6F, 2.5F};
    vertical.lineEnd = {10.6F, 18.5F};
    vertical.lineThickness = 100.0F / 125;
    auto thinner = horizontal;
    thinner.paintOrdinal = 2;
    thinner.lineThickness = std::nextafter(horizontal.lineThickness, 0.0F);
    const std::array entries{horizontal, vertical, thinner};
    auto builder = createBuilder({.commandCount = 3, .clipCount = 0, .batchCount = 1});
    const auto result = Integration::buildUIDisplayList(
        builder, paintView(entries, {100, 100}), {.framebufferViewport = {3, 2, 125, 150}});
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), entries.size());
    ASSERT_EQ(result->displayList.batches().size(), 1U);
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{6, 17, 21, 1}));
    EXPECT_EQ(commands[0].vertices, (Render::UISolidQuadVertices{
        {26.125F, 18}, {6.125F, 18}, {6.125F, 17}, {26.125F, 17}}));
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{16, 5, 1, 25}));
    EXPECT_EQ(commands[1].vertices, (Render::UISolidQuadVertices{
        {17, 5.75F}, {17, 29.75F}, {16, 29.75F}, {16, 5.75F}}));
    ASSERT_TRUE(commands[2].vertices);
    EXPECT_FLOAT_EQ(commands[2].vertices->topLeft.y, 18.4F);
    EXPECT_FLOAT_EQ(commands[2].vertices->bottomLeft.y, 17.4F);
}

TEST_F(UIRenderDisplayListTest, RetainsOffscreenSolidLineGeometryAndSubmitsViewportScissor)
{
    const std::array entries{
        UI::UICommittedPaintEntry{
            .worldRect = {.x = -10.0F, .y = 9.0F, .width = 20.0F, .height = 2.0F},
            .effectiveClip = {.width = 20.0F, .height = 20.0F},
            .paintOrdinal = 1,
            .solidFill = {20, 40, 60, 255},
            .kind = UI::UICommittedPaintKind::SolidLine,
            .lineStart = {.x = -10.0F, .y = 10.0F},
            .lineEnd = {.x = 10.0F, .y = 10.0F},
            .lineThickness = 2.0F,
        },
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {20.0F, 20.0F}),
        {.framebufferViewport = {0, 0, 20, 20}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{-10, 9, 20, 2}));
    ASSERT_TRUE(command.vertices.has_value());
    EXPECT_EQ(command.vertices->topLeft, (Render::UISubpixelPoint{-10.0F, 9.0F}));
    EXPECT_EQ(command.vertices->topRight, (Render::UISubpixelPoint{10.0F, 9.0F}));
    EXPECT_EQ(command.vertices->bottomRight, (Render::UISubpixelPoint{10.0F, 11.0F}));
    EXPECT_EQ(command.vertices->bottomLeft, (Render::UISubpixelPoint{-10.0F, 11.0F}));
    ASSERT_TRUE(command.clip.hasClip());
    const Render::UIPixelRect* clip = result->displayList.resolveClip(command.clip);
    ASSERT_NE(clip, nullptr);
    EXPECT_EQ(*clip, (Render::UIPixelRect{0, 0, 20, 20}));
}

TEST_F(UIRenderDisplayListTest, ConvertsCommittedSolidEllipseToEllipseCommand)
{
    const std::array entries{
        UI::UICommittedPaintEntry{
            .worldRect = {.x = 10.0F, .y = 20.0F, .width = 20.0F, .height = 10.0F},
            .effectiveClip = {.width = 100.0F, .height = 100.0F},
            .paintOrdinal = 3,
            .solidFill = {20, 40, 60, 255},
            .kind = UI::UICommittedPaintKind::SolidEllipse,
            .ellipseStrokeWidth = 3.0F,
        },
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 200, 100}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.kind, Render::UIDrawCommandKind::SolidEllipse);
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{20, 20, 40, 10}));
    EXPECT_FLOAT_EQ(command.strokeWidth, 3.0F);
    EXPECT_FALSE(command.clip.hasClip());
    EXPECT_EQ(result->statistics.submittedSolidEllipseCount, 1U);
    EXPECT_EQ(result->statistics.submittedSolidQuadCount, 0U);
    EXPECT_EQ(result->displayList.statistics().solidEllipseCommandCount, 1U);
}

TEST_F(UIRenderDisplayListTest, PrunesEmptyCommittedSolidEllipseWithoutFailingTheFrame)
{
    const std::array entries{
        UI::UICommittedPaintEntry{
            .worldRect = {.x = 10.0F, .y = 20.0F, .width = 0.0F, .height = 10.0F},
            .effectiveClip = {.width = 100.0F, .height = 100.0F},
            .paintOrdinal = 3,
            .solidFill = {20, 40, 60, 255},
            .kind = UI::UICommittedPaintKind::SolidEllipse,
            .ellipseStrokeWidth = 3.0F,
        },
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 100, 100}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    EXPECT_TRUE(result->displayList.empty());
    EXPECT_EQ(result->statistics.submittedSolidEllipseCount, 1U);
    EXPECT_EQ(result->displayList.statistics().prunedEmptyBoundsCount, 1U);
}

TEST_F(UIRenderDisplayListTest, ElidesAClipThatCoversTheProjectedCommand)
{
    const std::array entries{
        solidEntry(
            1,
            {.x = 10.0F, .y = 10.0F, .width = 20.0F, .height = 20.0F},
            {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}),
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 100, 100}});
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    EXPECT_FALSE(result->displayList.commands().front().clip.hasClip());
    EXPECT_TRUE(result->displayList.clips().empty());
    EXPECT_EQ(result->statistics.redundantClipElisionCount, 1U);
}

TEST_F(UIRenderDisplayListTest, InternsAndResolvesAPartialProjectedClip)
{
    const std::array entries{
        solidEntry(
            7,
            {.x = 10.0F, .y = 10.0F, .width = 50.0F, .height = 50.0F},
            {.x = 20.0F, .y = 20.0F, .width = 10.0F, .height = 10.0F}),
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 200, 100}});
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{20, 10, 100, 50}));
    ASSERT_TRUE(command.clip.hasClip());
    const Render::UIPixelRect* clip = result->displayList.resolveClip(command.clip);
    ASSERT_NE(clip, nullptr);
    EXPECT_EQ(*clip, (Render::UIPixelRect{40, 20, 20, 10}));
}

TEST_F(UIRenderDisplayListTest, SharedClipRechecksCoverageAndTracksClipAndViewportChanges)
{
    constexpr UI::UILogicalRect clip{2.5F, 3.5F, 8.0F, 8.0F};
    constexpr UI::UILogicalRect bounds{0.0F, 0.0F, 16.0F, 16.0F};
    const std::array entries{
        solidEntry(1, {4.0F, 4.0F, 2.0F, 2.0F}, clip),
        glyphEntry(2, bounds, clip, {0, 0, 16, 16}, 0),
        solidEntry(3, bounds, clip),
        solidEntry(4, bounds, {2.5F, 3.5F, 8.0F, 4.0F}),
        solidEntry(5, bounds, clip),
    };
    auto builder = createBuilder({.commandCount = 5, .clipCount = 2, .batchCount = 5});
    const auto view = paintView(entries, {16.0F, 16.0F});
    const auto check = [&](Render::UIPixelRect viewport, Render::UIPixelRect full,
                           Render::UIPixelRect shorter) {
        auto result = Integration::buildUIDisplayList(builder, view, {.framebufferViewport = viewport});
        ASSERT_TRUE(result.has_value()) << result.error().message;
        const auto commands = result->displayList.commands();
        ASSERT_EQ(commands.size(), 5U);
        EXPECT_EQ(result->statistics.redundantClipElisionCount, 1U);
        EXPECT_FALSE(commands[0].clip.hasClip());
        ASSERT_EQ(result->displayList.clips().size(), 2U);
        for (usize i = 1; i < commands.size(); ++i)
        {
            const auto* resolved = result->displayList.resolveClip(commands[i].clip);
            ASSERT_NE(resolved, nullptr);
            EXPECT_EQ(*resolved, i == 3 ? shorter : full);
        }
    };
    check({0, 0, 16, 16}, {2, 3, 9, 9}, {2, 3, 9, 5});
    check({7, 9, 32, 24}, {12, 14, 16, 13}, {12, 14, 16, 7});
}

TEST_F(UIRenderDisplayListTest, RejectsDuplicateOrDescendingSourcePaintOrdinals)
{
    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});
    const auto verifyRejected = [&builder](u32 secondOrdinal) {
        const std::array entries{
            solidEntry(5, {0.0F, 0.0F, 10.0F, 10.0F}, {0.0F, 0.0F, 10.0F, 10.0F}),
            solidEntry(secondOrdinal, {10.0F, 0.0F, 10.0F, 10.0F}, {10.0F, 0.0F, 10.0F, 10.0F}),
        };
        auto result = Integration::buildUIDisplayList(
            builder,
            paintView(entries, {20.0F, 10.0F}),
            {.framebufferViewport = {0, 0, 20, 10}});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
        EXPECT_TRUE(builder.publishedView().empty());
    };

    verifyRejected(5);
    verifyRejected(4);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 2U);
}

TEST_F(UIRenderDisplayListTest, EmptyLogicalOrFramebufferViewportCommitsAnEmptyList)
{
    const std::array entries{
        solidEntry(1, {0.0F, 0.0F, 10.0F, 10.0F}, {0.0F, 0.0F, 10.0F, 10.0F}),
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});

    auto noLogicalWidth = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {0.0F, 10.0F}),
        {.framebufferViewport = {0, 0, 100, 100}});
    ASSERT_TRUE(noLogicalWidth.has_value()) << noLogicalWidth.error().message;
    EXPECT_TRUE(noLogicalWidth->displayList.empty());
    EXPECT_EQ(noLogicalWidth->statistics.sourcePaintEntryCount, 1U);
    EXPECT_EQ(noLogicalWidth->statistics.submittedSolidQuadCount, 0U);

    auto noFramebufferWidth = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {10.0F, 10.0F}),
        {.framebufferViewport = {0, 0, 0, 100}});
    ASSERT_TRUE(noFramebufferWidth.has_value()) << noFramebufferWidth.error().message;
    EXPECT_TRUE(noFramebufferWidth->displayList.empty());
}

TEST_F(UIRenderDisplayListTest, RejectsNonFiniteNegativeAndUnrepresentableGeometry)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 2, .batchCount = 2});
    const std::array validEntries{
        solidEntry(1, {0.0F, 0.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}),
    };

    auto nonFiniteViewport = Integration::buildUIDisplayList(
        builder,
        paintView(
            validEntries,
            {(std::numeric_limits<float>::quiet_NaN)(), 1.0F}),
        {.framebufferViewport = {0, 0, 1, 1}});
    ASSERT_FALSE(nonFiniteViewport.has_value());
    EXPECT_EQ(nonFiniteViewport.error().code, Core::CoreErrorCode::InvalidArgument);

    const std::array negativeExtent{
        solidEntry(1, {0.0F, 0.0F, -1.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}),
    };
    auto negative = Integration::buildUIDisplayList(
        builder,
        paintView(negativeExtent, {1.0F, 1.0F}),
        {.framebufferViewport = {0, 0, 1, 1}});
    ASSERT_FALSE(negative.has_value());
    EXPECT_EQ(negative.error().code, Core::CoreErrorCode::InvalidArgument);

    auto overflow = Integration::buildUIDisplayList(
        builder,
        paintView(validEntries, {1.0F, 1.0F}),
        {.framebufferViewport = {
             (std::numeric_limits<i32>::max)(), 0, 2, 1}});
    ASSERT_FALSE(overflow.has_value());
    EXPECT_EQ(overflow.error().code, Core::CoreErrorCode::InvalidArgument);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 3U);
}

TEST_F(UIRenderDisplayListTest, RejectsNonPremultipliedSourceColorBeforeEmission)
{
    const std::array entries{
        solidEntry(
            1,
            {0.0F, 0.0F, 1.0F, 1.0F},
            {0.0F, 0.0F, 1.0F, 1.0F},
            {.red = 200, .green = 10, .blue = 10, .alpha = 128}),
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {1.0F, 1.0F}),
        {.framebufferViewport = {0, 0, 1, 1}});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 1U);
    EXPECT_EQ(builder.statistics().invalidInputFailureCount, 0U);
}

TEST_F(UIRenderDisplayListTest, PrunesTransparentEmptyAndOutsideEntriesWithoutBreakingPaintOrder)
{
    const std::array entries{
        solidEntry(
            2,
            {0.0F, 0.0F, 10.0F, 10.0F},
            {0.0F, 0.0F, 100.0F, 100.0F},
            {}),
        solidEntry(
            4,
            {20.0F, 20.0F, 0.0F, 10.0F},
            {0.0F, 0.0F, 100.0F, 100.0F}),
        solidEntry(
            8,
            {200.0F, 20.0F, 10.0F, 10.0F},
            {0.0F, 0.0F, 100.0F, 100.0F}),
        solidEntry(
            9,
            {30.0F, 30.0F, 10.0F, 10.0F},
            {0.0F, 0.0F, 100.0F, 100.0F}),
    };
    auto builder = createBuilder({.commandCount = 4, .clipCount = 1, .batchCount = 4});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 100, 100}});

    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    EXPECT_EQ(result->displayList.commands().front().paintOrdinal, 9U);
    EXPECT_EQ(result->statistics.sourcePaintEntryCount, 4U);
    EXPECT_EQ(result->statistics.submittedSolidQuadCount, 4U);
    EXPECT_EQ(result->statistics.redundantClipElisionCount, 2U);
    EXPECT_EQ(result->displayList.statistics().prunedTransparentCount, 1U);
    EXPECT_EQ(result->displayList.statistics().prunedEmptyBoundsCount, 1U);
    EXPECT_EQ(result->displayList.statistics().prunedOutsideClipCount, 1U);
}

TEST_F(UIRenderDisplayListTest, CapacityFailureAfterSuccessLeavesNoOldOrTruncatedPublishedView)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    const std::array firstEntries{
        solidEntry(1, {0.0F, 0.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}),
    };
    auto first = Integration::buildUIDisplayList(
        builder,
        paintView(firstEntries, {2.0F, 1.0F}),
        {.framebufferViewport = {0, 0, 2, 1}});
    ASSERT_TRUE(first.has_value()) << first.error().message;
    ASSERT_EQ(first->displayList.commands().size(), 1U);

    const std::array replacementEntries{
        solidEntry(2, {0.0F, 0.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}),
        solidEntry(3, {1.0F, 0.0F, 1.0F, 1.0F}, {1.0F, 0.0F, 1.0F, 1.0F}),
    };
    auto replacement = Integration::buildUIDisplayList(
        builder,
        paintView(replacementEntries, {2.0F, 1.0F}),
        {.framebufferViewport = {0, 0, 2, 1}});
    ASSERT_FALSE(replacement.has_value());
    EXPECT_EQ(
        replacement.error().code,
        Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_EQ(builder.statistics().committedBuildCount, 1U);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 1U);
}

TEST_F(UIRenderDisplayListTest, AlreadyOpenBuilderTransactionRemainsOwnedByTheCaller)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 2});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 9,
                        .bounds = {1, 2, 3, 4},
                        .color = {1, 2, 3, 255},
                    })
                    .has_value());
    const std::array entries{
        solidEntry(1, {0.0F, 0.0F, 1.0F, 1.0F}, {0.0F, 0.0F, 1.0F, 1.0F}),
    };
    auto rejected = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {1.0F, 1.0F}),
        {.framebufferViewport = {0, 0, 1, 1}});
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(
        rejected.error().code,
        Render::RenderErrorCode::DisplayListBuildAlreadyOpen);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 0U);

    auto callerCommit = builder.commit();
    ASSERT_TRUE(callerCommit.has_value()) << callerCommit.error().message;
    ASSERT_EQ(callerCommit->commands().size(), 1U);
    EXPECT_EQ(callerCommit->commands().front().paintOrdinal, 9U);
}

TEST_F(UIRenderDisplayListTest, ReusesFixedBuilderStorageForThreeHundredBuilds)
{
    TrackingMemoryResource storage;
    auto builder = createBuilder(
        {.commandCount = 2, .clipCount = 2, .batchCount = 2}, storage);
    const usize allocationCount = storage.allocationCount();
    const std::array entries{
        solidEntry(
            1,
            {.x = 0.25F, .y = 0.25F, .width = 1.0F, .height = 1.0F},
            {.x = 0.0F, .y = 0.0F, .width = 2.0F, .height = 2.0F}),
    };

    for (usize frame = 0; frame < 300; ++frame)
    {
        auto result = Integration::buildUIDisplayList(
            builder,
            paintView(entries, {2.0F, 2.0F}),
            {.framebufferViewport = {0, 0, 200, 100}});
        ASSERT_TRUE(result.has_value())
            << "frame=" << frame << " " << result.error().message;
        ASSERT_EQ(result->displayList.commands().size(), 1U);
    }
    EXPECT_EQ(storage.allocationCount(), allocationCount);
    EXPECT_EQ(builder.statistics().committedBuildCount, 300U);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 0U);
}

// UI-003 first slice: content scale is carried only by the logical/framebuffer extent pair
// (see UIRenderViewportMapping). 100%/150%/200% DPI-like mappings must be deterministic.
TEST_F(UIRenderDisplayListTest, ContentScale100_150_200PercentMapsLogicalRectDeterministically)
{
    // Logical design rect: x=10,y=20,w=40,h=30 in a 100x100 logical viewport.
    const std::array entries{
        solidEntry(
            1,
            {.x = 10.0F, .y = 20.0F, .width = 40.0F, .height = 30.0F},
            {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}),
    };
    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});

    struct Case final {
        const char* label = nullptr;
        u32 framebufferW = 0;
        u32 framebufferH = 0;
        Render::UIPixelRect expected{};
    };
    // scale = framebuffer / logical. Clip covers full viewport so elides.
    const std::array cases{
        Case{"100%", 100, 100, {10, 20, 40, 30}},
        Case{"150%", 150, 150, {15, 30, 60, 45}},
        Case{"200%", 200, 200, {20, 40, 80, 60}},
    };

    for (const Case& c : cases)
    {
        auto result = Integration::buildUIDisplayList(
            builder,
            paintView(entries, {100.0F, 100.0F}),
            {.framebufferViewport = {0, 0, c.framebufferW, c.framebufferH}});
        ASSERT_TRUE(result.has_value()) << c.label << " " << (result ? "" : result.error().message);
        ASSERT_EQ(result->displayList.commands().size(), 1U) << c.label;
        EXPECT_EQ(result->displayList.commands().front().bounds, c.expected) << c.label;
        EXPECT_EQ(result->statistics.submittedSolidQuadCount, 1U) << c.label;
    }
}

TEST_F(UIRenderDisplayListTest, ContentScale150PercentProjectsPartialClip)
{
    // Logical: command 0..100, clip 20..40 (10x10). At 150%: command 0..150, clip 30..60 (15x15).
    const std::array entries{
        solidEntry(
            1,
            {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F},
            {.x = 20.0F, .y = 20.0F, .width = 10.0F, .height = 10.0F}),
    };
    auto builder = createBuilder({.commandCount = 1, .clipCount = 1, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(
        builder,
        paintView(entries, {100.0F, 100.0F}),
        {.framebufferViewport = {0, 0, 150, 150}});
    ASSERT_TRUE(result.has_value()) << result.error().message;
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    const Render::UIDrawCommand& command = result->displayList.commands().front();
    EXPECT_EQ(command.bounds, (Render::UIPixelRect{0, 0, 150, 150}));
    ASSERT_TRUE(command.clip.hasClip());
    const Render::UIPixelRect* clip = result->displayList.resolveClip(command.clip);
    ASSERT_NE(clip, nullptr);
    EXPECT_EQ(*clip, (Render::UIPixelRect{30, 30, 15, 15}));
}

TEST_F(UIRenderDisplayListTest, ResolvesAndDeduplicatesImageResourcesWithExactUvSamplingAndBatch)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const Render::FrameResourceRef texture = internTexture(packet, 81);
    ASSERT_TRUE(texture.hasValue());

    ImageResolverState resolverState{
        .root = root.rootNodeId(),
        .texture = texture,
    };
    resolverState.initializeResolver();
    const Core::AssetId asset = imageAsset();
    const std::array entries{
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(2, root.rootNodeId(), asset),
    };
    std::array<Integration::UIRenderImageResolutionCacheEntry, 2> cache{};
    auto builder = createBuilder({.commandCount = 2, .clipCount = 0, .batchCount = 2});

    auto result = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 200, 100}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &resolverState, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    EXPECT_EQ(resolverState.callCount, 1U);
    EXPECT_EQ(packet.resourceCount(), 1U);
    EXPECT_EQ(result->statistics.resolvedImageResourceCount, 1U);
    EXPECT_EQ(result->statistics.submittedImageQuadCount, 2U);
    ASSERT_EQ(result->displayList.commands().size(), 2U);
    const Render::UIDrawCommand& first = result->displayList.commands().front();
    EXPECT_EQ(first.kind, Render::UIDrawCommandKind::ImageQuad);
    EXPECT_EQ(first.texture, texture);
    EXPECT_EQ(first.resourceOrdinal, 0U);
    EXPECT_EQ(first.uv, (Render::UINormalizedUvRect{.u0 = 0.125F, .v0 = 0.125F, .u1 = 0.625F, .v1 = 0.625F}));
    EXPECT_EQ(first.sampling, Render::UITextureSampling::Nearest);
    ASSERT_EQ(result->displayList.batches().size(), 1U);
    EXPECT_EQ(result->displayList.batches().front().kind, Render::UIDrawCommandKind::ImageQuad);
    EXPECT_EQ(result->displayList.batches().front().texture, texture);
    EXPECT_EQ(result->displayList.batches().front().sampling, Render::UITextureSampling::Nearest);
    EXPECT_EQ(result->displayList.batches().front().commandCount, 2U);
}

TEST_F(UIRenderDisplayListTest, FullNonPowerOfTwoImageRetainsExactUvForMipSelection)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1));
    ImageResolverState state{.root = root.rootNodeId(), .texture = internTexture(packet, 81),
                             .pixelWidth = 41, .pixelHeight = 47};
    state.initializeResolver();
    std::array entries{imageEntry(1, state.root, imageAsset(), {.width = 41, .height = 47},
                                  UI::UIImageSampling::Linear)};
    entries[0].imageSource.texturePixelExtent = {.width = 41, .height = 47};
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    auto result = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 125, 125}},
        {.resourceSink = &packet.resourceSink(),
         .resolverLookup = {.userData = &state, .find = &findImageResolver}, .cache = cache});
    ASSERT_TRUE(result);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    EXPECT_EQ(result->displayList.commands().front().uv, Render::UINormalizedUvRect{});
}

TEST_F(UIRenderDisplayListTest, ImageScratchSkipsInactiveFramesAndResetsOnlyTheActivePrefixAfterRollback)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto owner = createRoot(*context);
    ASSERT_TRUE(owner);
    const auto root = owner.rootNodeId();
    const auto asset = imageAsset();
    constexpr UI::UILogicalRect rect{0, 0, 100, 100};
    constexpr Integration::UIRenderViewportMapping mapping{{0, 0, 100, 100}};
    const std::array solid{solidEntry(1, rect, rect)};
    const std::array image{imageEntry(1, root, asset)};
    const std::array repeated{imageEntry(1, root, asset), imageEntry(2, root, asset)};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    ImageResolverState state{.root = root, .texture = internTexture(packet, 81)};
    state.initializeResolver();
    std::array<Integration::UIRenderImageResolutionCacheEntry, 8> cache{};
    using State = Integration::UIRenderImageResolutionState;
    cache.fill({.root = root, .asset = asset, .resourceOrdinal = 99, .state = State::Unavailable});
    Integration::UIRenderImageBuildContext images{
        .resourceSink = &packet.resourceSink(),
        .resolverLookup = {.userData = &state, .find = &findImageResolver},
        .cache = cache,
    };

    auto plain = Integration::buildUIDisplayList(builder, paintView(solid, {100, 100}), mapping, images);
    ASSERT_TRUE(plain.has_value());
    EXPECT_EQ(plain->statistics.submittedSolidQuadCount, 1U);
    auto suspended = Integration::buildUIDisplayList(builder, paintView(image, {100, 100}), {}, images);
    ASSERT_TRUE(suspended.has_value());
    EXPECT_TRUE(suspended->displayList.empty());
    EXPECT_EQ(state.callCount, 0U);
    for (const auto& slot : cache)
    {
        EXPECT_EQ(slot.state, State::Unavailable);
        EXPECT_EQ(slot.resourceOrdinal, 99U);
    }

    // A second command overflows the builder after the first lookup succeeded.
    auto failed = Integration::buildUIDisplayList(builder, paintView(repeated, {100, 100}), mapping, images);
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_EQ(state.callCount, 1U);
    EXPECT_EQ(cache[4].state, State::Unavailable);

    Render::RenderFramePacket nextPacket;
    ASSERT_TRUE(nextPacket.beginFrame(2).has_value());
    images.resourceSink = &nextPacket.resourceSink();
    state.texture = internTexture(nextPacket, 82);
    auto retry = Integration::buildUIDisplayList(builder, paintView(image, {100, 100}), mapping, images);
    ASSERT_TRUE(retry.has_value());
    ASSERT_EQ(retry->displayList.commands().size(), 1U);
    EXPECT_EQ(retry->displayList.commands().front().texture, state.texture);
    EXPECT_EQ(retry->displayList.commands().front().resourceOrdinal, 0U);
    EXPECT_EQ(state.callCount, 2U);
    EXPECT_EQ(images.cache.size(), cache.size());

    // Growing the prefix again must not revive either packet's texture.
    state.available = false;
    auto unavailable = Integration::buildUIDisplayList(builder, paintView(repeated, {100, 100}), mapping, images);
    ASSERT_TRUE(unavailable.has_value());
    EXPECT_TRUE(unavailable->displayList.empty());
    EXPECT_EQ(unavailable->statistics.skippedImageUnavailableCount, 1U);
    EXPECT_EQ(state.callCount, 3U);
}

TEST_F(UIRenderDisplayListTest, FullImageScratchFindsCollidingKeysAndRejectsAnExtraKey)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto owner = createRoot(*context);
    ASSERT_TRUE(owner);
    const auto root = owner.rootNodeId();
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    ImageResolverState state{.root = root, .texture = internTexture(packet, 83)};
    state.initializeResolver();
    std::array<Integration::UIRenderImageResolutionCacheEntry, 2> cache{};
    auto builder = createBuilder({.commandCount = 4, .clipCount = 0, .batchCount = 4});
    // Equal low bits collide in the two-slot table. Exercise both starting slots.
    for (const int lowBit : {0, 1})
    {
        const auto asset = [lowBit](u8 index) {
            auto bytes = imageAsset().bytes();
            bytes.back() = static_cast<std::byte>(index * 2 + lowBit);
            return *Core::AssetId::fromBytes(bytes);
        };
        std::array entries{imageEntry(1, root, asset(0)), imageEntry(2, root, asset(1)),
                           imageEntry(3, root, asset(0)), imageEntry(4, root, asset(1))};
        const auto build = [&] {
            return Integration::buildUIDisplayList(
                builder, paintView(entries, {100, 100}), {.framebufferViewport = {0, 0, 100, 100}},
                {.resourceSink = &packet.resourceSink(),
                 .resolverLookup = {.userData = &state, .find = &findImageResolver},
                 .cache = cache});
        };
        state.callCount = 0;
        auto full = build();
        ASSERT_TRUE(full.has_value());
        EXPECT_EQ(state.callCount, 2U);
        ASSERT_EQ(full->displayList.commands().size(), 4U);
        EXPECT_EQ(full->displayList.commands()[2].resourceOrdinal, 0U);
        EXPECT_EQ(full->displayList.commands()[3].resourceOrdinal, 1U);

        entries.back() = imageEntry(4, root, asset(2));
        auto overflow = build();
        ASSERT_FALSE(overflow.has_value());
        EXPECT_EQ(overflow.error().code, Core::CoreErrorCode::CapacityExceeded);
        EXPECT_EQ(state.callCount, 4U);
        EXPECT_TRUE(builder.publishedView().empty());
    }
}

TEST_F(UIRenderDisplayListTest, RepeatedImageLookupTracksRootAssetExtentAndBuildLifetime)
{
    auto context = UI::UIContext::Create(window, {.nodeCapacity = 4, .rootCapacity = 2});
    ASSERT_TRUE(context.has_value());
    auto first = createRoot(**context);
    auto second = createRoot(**context);
    ASSERT_TRUE(first && second);
    const auto root = first.rootNodeId();
    const auto asset = imageAsset();
    const auto other = Core::AssetId::parseCanonical("00112233445566778899aabbccddee01");
    ASSERT_TRUE(other.has_value());
    std::array entries{
        imageEntry(1, root, asset),
        imageEntry(2, root, asset),
        imageEntry(3, second.rootNodeId(), asset),
        imageEntry(4, second.rootNodeId(), asset),
        imageEntry(5, root, asset),
        imageEntry(6, root, *other),
        imageEntry(7, root, *other),
        imageEntry(8, root, asset),
    };
    entries[1].imageSource.texturePixelExtent.width = 64;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    ImageResolverState state{.root = root, .texture = internTexture(packet, 81)};
    state.initializeResolver();
    std::array<Integration::UIRenderImageResolutionCacheEntry, 3> cache{};
    auto builder = createBuilder({.commandCount = 8, .clipCount = 0, .batchCount = 8});
    const auto build = [&] {
        return Integration::buildUIDisplayList(
            builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
            {.resourceSink = &packet.resourceSink(),
             .resolverLookup = {.userData = &state, .find = &findImageResolver},
             .cache = cache});
    };

    auto ready = build();
    ASSERT_TRUE(ready.has_value()) << ready.error().message;
    EXPECT_EQ(state.callCount, 2U);
    EXPECT_EQ(ready->statistics.skippedImageMissingResolverCount, 1U);
    EXPECT_EQ(ready->statistics.skippedImageExtentMismatchCount, 1U);
    const auto commands = ready->displayList.commands();
    ASSERT_EQ(commands.size(), 5U);
    EXPECT_EQ(commands[0].resourceOrdinal, 0U);
    EXPECT_EQ(commands[1].resourceOrdinal, 0U);
    EXPECT_EQ(commands[2].resourceOrdinal, 2U);
    EXPECT_EQ(commands[3].resourceOrdinal, 2U);
    EXPECT_EQ(commands[4].resourceOrdinal, 0U);

    state.available = false;
    auto unavailable = build();
    ASSERT_TRUE(unavailable.has_value()) << unavailable.error().message;
    EXPECT_TRUE(unavailable->displayList.empty());
    EXPECT_EQ(state.callCount, 4U);
    EXPECT_EQ(unavailable->statistics.skippedImageUnavailableCount, 2U);
    EXPECT_EQ(unavailable->statistics.skippedImageMissingResolverCount, 1U);
}

TEST_F(UIRenderDisplayListTest, IndependentFractionalImageRetainsCoverProjection)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const Render::FrameResourceRef texture = internTexture(packet, 83);
    ASSERT_TRUE(texture.hasValue());
    ImageResolverState resolverState{
        .root = root.rootNodeId(),
        .texture = texture,
    };
    resolverState.initializeResolver();

    UI::UICommittedPaintEntry image = imageEntry(1, root.rootNodeId(), imageAsset());
    image.worldRect = {.x = 0.6F, .y = 0.6F, .width = 0.2F, .height = 0.2F};
    image.effectiveClip = {.width = 1.0F, .height = 1.0F};
    const std::array entries{image};
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder, paintView(entries, {1.0F, 1.0F}), {.framebufferViewport = {0, 0, 1, 1}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &resolverState, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    ASSERT_EQ(result->displayList.commands().size(), 1U);
    EXPECT_EQ(result->displayList.commands().front().bounds, (Render::UIPixelRect{0, 0, 1, 1}));
}

TEST_F(UIRenderDisplayListTest, NineSliceUsesSharedFractionalBoundariesOneResolveAndOneBatch)
{
    auto contextResult = UI::UIContext::Create(
        window,
        {
            .nodeCapacity = 2,
            .rootCapacity = 1,
            .paintSnapshotCapacity = 9,
            .canvasCommandCapacity = 1,
            .applyDefaultProductChrome = false,
        });
    ASSERT_TRUE(contextResult.has_value()) << (contextResult ? "" : contextResult.error().message);
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value()) << updaterResult.error().message;

    UI::UILayoutStyle layout{};
    layout.size = {
        .width = UI::UILayoutLength::Px(10.0F),
        .height = UI::UILayoutLength::Px(10.0F),
    };
    const UI::UICanvasCommand nineSlice{
        .kind = UI::UICanvasCommandKind::NineSlice,
        .bounds = {.width = 10.0F, .height = 10.0F},
        .color = UI::rgba8(255, 255, 255),
        .imageSource = {
            .texture = imageAsset(),
            .sourcePixels = {.x = 1, .y = 1, .width = 9, .height = 9},
            .texturePixelExtent = {.width = 32, .height = 16},
            .intrinsicLogicalSize = {.width = 9.0F, .height = 9.0F},
        },
        .imageSourceInsets = {.left = 1, .top = 1, .right = 1, .bottom = 1},
        .imageDestinationInsets = UI::UIEdgeSpacing::All(1.0F),
        .imageSampling = UI::UIImageSampling::Nearest,
    };
    UI::UIElementDescriptor descriptor = UI::makePanelElement(layout);
    descriptor.visual.canvas = std::span(&nineSlice, 1);
    auto element = updaterResult->createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(element.has_value()) << element.error().message;
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}).has_value());
    ASSERT_EQ(context->publication().committedPaint().size(), 9U);
    for (const UI::UICommittedPaintEntry& entry : context->publication().committedPaint())
    {
        EXPECT_EQ(entry.imageBoundsProjection, UI::UICommittedImageBoundsProjection::SharedBoundary);
    }

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const Render::FrameResourceRef texture = internTexture(packet, 84);
    ASSERT_TRUE(texture.hasValue());
    ImageResolverState resolverState{
        .root = root.rootNodeId(),
        .texture = texture,
    };
    resolverState.initializeResolver();
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 9, .clipCount = 0, .batchCount = 1});

    auto result = Integration::buildUIDisplayList(
        builder, context->publication().committedPaint(), {.framebufferViewport = {0, 0, 150, 150}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &resolverState, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    EXPECT_EQ(resolverState.callCount, 1U);
    EXPECT_EQ(packet.resourceCount(), 1U);
    EXPECT_EQ(result->statistics.resolvedImageResourceCount, 1U);
    EXPECT_EQ(result->statistics.submittedImageQuadCount, 9U);
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 9U);
    for (usize row = 0; row < 3; ++row)
    {
        for (usize column = 0; column < 3; ++column)
        {
            const usize index = row * 3 + column;
            EXPECT_EQ(commands[index].kind, Render::UIDrawCommandKind::ImageQuad);
            if (column > 0)
            {
                const Render::UIPixelRect& previous = commands[index - 1].bounds;
                EXPECT_EQ(static_cast<i64>(previous.x) + previous.width, commands[index].bounds.x);
            }
            if (row > 0)
            {
                const Render::UIPixelRect& previous = commands[index - 3].bounds;
                EXPECT_EQ(static_cast<i64>(previous.y) + previous.height, commands[index].bounds.y);
            }
        }
    }
    ASSERT_EQ(result->displayList.batches().size(), 1U);
    EXPECT_EQ(result->displayList.batches().front().kind, Render::UIDrawCommandKind::ImageQuad);
    EXPECT_EQ(result->displayList.batches().front().commandCount, 9U);
    EXPECT_EQ(commands.front().bounds.x, 0);
    EXPECT_EQ(commands.front().bounds.y, 0);
    EXPECT_EQ(static_cast<i64>(commands.back().bounds.x) + commands.back().bounds.width, 15);
    EXPECT_EQ(static_cast<i64>(commands.back().bounds.y) + commands.back().bounds.height, 15);

    auto limitedBuilder = createBuilder({.commandCount = 8, .clipCount = 0, .batchCount = 1});
    auto rejected = Integration::buildUIDisplayList(
        limitedBuilder, context->publication().committedPaint(), {.framebufferViewport = {0, 0, 150, 150}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &resolverState, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(limitedBuilder.publishedView().empty());
    EXPECT_EQ(limitedBuilder.statistics().rolledBackBuildCount, 1U);
}

TEST_F(UIRenderDisplayListTest, SkipsImagesWithoutAResolverWhenUnavailableOrWithMismatchedExtent)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const Core::AssetId asset = imageAsset();
    const std::array entries{imageEntry(1, root.rootNodeId(), asset)};
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    auto missingResolver = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
        {.resourceSink = &packet.resourceSink(), .cache = cache});
    ASSERT_TRUE(missingResolver.has_value()) << (missingResolver ? "" : missingResolver.error().message);
    EXPECT_TRUE(missingResolver->displayList.empty());
    EXPECT_EQ(missingResolver->statistics.skippedImageMissingResolverCount, 1U);

    ImageResolverState unavailable{
        .root = root.rootNodeId(),
        .available = false,
    };
    unavailable.initializeResolver();
    auto unavailableBuild = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &unavailable, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_TRUE(unavailableBuild.has_value()) << (unavailableBuild ? "" : unavailableBuild.error().message);
    EXPECT_TRUE(unavailableBuild->displayList.empty());
    EXPECT_EQ(unavailableBuild->statistics.skippedImageUnavailableCount, 1U);

    const Render::FrameResourceRef texture = internTexture(packet, 82);
    ASSERT_TRUE(texture.hasValue());
    ImageResolverState mismatch{
        .root = root.rootNodeId(),
        .texture = texture,
        .pixelWidth = 64,
        .pixelHeight = 16,
    };
    mismatch.initializeResolver();
    auto mismatchBuild = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &mismatch, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_TRUE(mismatchBuild.has_value()) << (mismatchBuild ? "" : mismatchBuild.error().message);
    EXPECT_TRUE(mismatchBuild->displayList.empty());
    EXPECT_EQ(mismatchBuild->statistics.resolvedImageResourceCount, 1U);
    EXPECT_EQ(mismatchBuild->statistics.skippedImageExtentMismatchCount, 1U);
}

TEST_F(UIRenderDisplayListTest, ResolverAndSinkFailuresRollBackTheDisplayList)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const Core::AssetId asset = imageAsset();
    const std::array entries{imageEntry(1, root.rootNodeId(), asset)};
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});

    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    ImageResolverState resolverFailure{
        .root = root.rootNodeId(),
        .fail = true,
    };
    resolverFailure.initializeResolver();
    auto failedResolverBuild = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
        {
            .resourceSink = &packet.resourceSink(),
            .resolverLookup = {.userData = &resolverFailure, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_FALSE(failedResolverBuild.has_value());
    EXPECT_EQ(failedResolverBuild.error().code, Core::CoreErrorCode::Internal);
    EXPECT_TRUE(builder.publishedView().empty());

    RejectingFrameResourceSink rejectingSink;
    ImageResolverState sinkFailure{
        .root = root.rootNodeId(),
        .internThroughSink = true,
        .sinkBindingKey = 83,
    };
    sinkFailure.initializeResolver();
    auto failedSinkBuild = Integration::buildUIDisplayList(
        builder, paintView(entries, {100.0F, 100.0F}), {.framebufferViewport = {0, 0, 100, 100}},
        {
            .resourceSink = &rejectingSink,
            .resolverLookup = {.userData = &sinkFailure, .find = &findImageResolver},
            .cache = cache,
        });
    ASSERT_FALSE(failedSinkBuild.has_value());
    EXPECT_EQ(failedSinkBuild.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(rejectingSink.internCount, 1U);
    EXPECT_TRUE(builder.publishedView().empty());
}

TEST_F(UIRenderDisplayListTest, RejectsMalformedImageMetadataBeforeResolverInvocation)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    const Core::AssetId asset = imageAsset();

    ImageResolverState resolverState{
        .root = root.rootNodeId(),
    };
    resolverState.initializeResolver();
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());

    std::array malformedEntries{
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(1, root.rootNodeId(), asset),
        imageEntry(1, root.rootNodeId(), asset),
    };
    malformedEntries[0].imageSource.sourcePixels.width = 64;
    malformedEntries[1].imageSource.texturePixelExtent.width = 0;
    malformedEntries[2].imageSource.intrinsicLogicalSize.width =
        (std::numeric_limits<float>::quiet_NaN)();
    malformedEntries[3].imageSampling = static_cast<UI::UIImageSampling>(255);
    malformedEntries[4].imageBoundsProjection = static_cast<UI::UICommittedImageBoundsProjection>(255);
    malformedEntries[5].imageBoundsProjection = UI::UICommittedImageBoundsProjection::SharedBoundary;
    malformedEntries[5].imageProjectionEnd = {.x = 49.0F, .y = 25.0F};

    for (const UI::UICommittedPaintEntry& malformed : malformedEntries)
    {
        const std::array entries{malformed};
        auto result = Integration::buildUIDisplayList(
            builder, paintView(entries, {100.0F, 100.0F}),
            {.framebufferViewport = {0, 0, 100, 100}},
            {
                .resourceSink = &packet.resourceSink(),
                .resolverLookup = {.userData = &resolverState, .find = &findImageResolver},
                .cache = cache,
            });
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
        EXPECT_TRUE(builder.publishedView().empty());
    }
    EXPECT_EQ(resolverState.callCount, 0U);
    EXPECT_EQ(packet.resourceCount(), 0U);
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, malformedEntries.size());
}

TEST_F(UIRenderDisplayListTest, LayoutDebugOrdinalsFollowSourceEvenWhenTheLastImageIsSkipped)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    constexpr UI::UILogicalSize viewport{100, 100};
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    const std::array layout{UI::UILayoutDebugEntry{.node = root.rootNodeId(), .worldRect = clip}};
    const Integration::UIRenderLayoutDebugOverlay overlay{
        .options = {.enabled = true, .showAllVisibleBounds = true},
        .snapshot = {layout, 1, 1, viewport}};
    const Integration::UIRenderViewportMapping mapping{.framebufferViewport = {0, 0, 100, 100}};
    auto builder = createBuilder({.commandCount = 8, .clipCount = 0, .batchCount = 8});
    std::array<Integration::UIRenderImageResolutionCacheEntry, 1> cache{};
    std::array entries{solidEntry(3, clip, clip), imageEntry(97, root.rootNodeId(), imageAsset())};
    auto skipped = Integration::buildUIDisplayList(
        builder, paintView(entries, viewport), mapping, {.cache = cache}, overlay);
    ASSERT_TRUE(skipped.has_value()) << skipped.error().message;
    EXPECT_EQ(skipped->statistics.skippedImageMissingResolverCount, 1U);
    ASSERT_GT(skipped->displayList.commands().size(), 1U);
    EXPECT_EQ(skipped->displayList.commands()[1].paintOrdinal, 98U);

    entries.back().paintOrdinal = (std::numeric_limits<u32>::max)();
    auto exhausted = Integration::buildUIDisplayList(
        builder, paintView(entries, viewport), mapping, {.cache = cache}, overlay);
    ASSERT_FALSE(exhausted.has_value());
    EXPECT_EQ(exhausted.error().code, Core::CoreErrorCode::CapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());

    const std::array<UI::UICommittedPaintEntry, 0> empty{};
    auto overlayOnly = Integration::buildUIDisplayList(
        builder, paintView(empty, viewport), mapping, {}, overlay);
    ASSERT_TRUE(overlayOnly.has_value()) << overlayOnly.error().message;
    ASSERT_FALSE(overlayOnly->displayList.empty());
    EXPECT_EQ(overlayOnly->displayList.commands().front().paintOrdinal, 0U);
}

TEST_F(UIRenderDisplayListTest, LayoutDebugExclusionUsesPreorderForBoundsAndSelection)
{
    auto context = UI::UIContext::Create(window, {.nodeCapacity = 4, .rootCapacity = 1});
    ASSERT_TRUE(context.has_value());
    auto root = createRoot(**context);
    ASSERT_TRUE(root);
    auto author = (*context)->authoring().rootBuilder();
    auto panel = author.createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panel.has_value());
    auto child = author.createElement(*panel, UI::makePanelElement());
    auto sibling = author.createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(child.has_value());
    ASSERT_TRUE(sibling.has_value());

    constexpr UI::UILogicalSize viewport{100, 100};
    // The sibling ends the panel's subtree but comes first in storage. The
    // child extends outside the panel, so a screen cutout alone cannot hide it.
    std::array layout{
        UI::UILayoutDebugEntry{.node = root.rootNodeId()},
        UI::UILayoutDebugEntry{.node = *sibling, .depth = 1, .preorder = 3, .worldRect = {60, 10, 10, 10}},
        UI::UILayoutDebugEntry{.node = *panel, .depth = 1, .preorder = 1, .worldRect = {10, 10, 10, 10}},
        UI::UILayoutDebugEntry{.node = *child, .depth = 2, .preorder = 2, .worldRect = {30, 10, 10, 10}}};
    const std::array<UI::UICommittedPaintEntry, 0> paint{};
    auto builder = createBuilder({.commandCount = 16, .clipCount = 0, .batchCount = 16});
    const auto build = [&](UI::UINodeId selected, bool showAll) {
        return Integration::buildUIDisplayList(
            builder, paintView(paint, viewport), {.framebufferViewport = {0, 0, 100, 100}}, {},
            {.options = {.enabled = true, .showAllVisibleBounds = showAll,
                         .selectedNode = selected, .excludedSubtreeRoot = *panel},
             .snapshot = {layout, 1, 1, viewport}});
    };
    for (const bool showAll : {false, true})
    {
        SCOPED_TRACE(showAll);
        auto hidden = build(*child, showAll);
        ASSERT_TRUE(hidden.has_value()) << hidden.error().message;
        EXPECT_EQ(hidden->statistics.layoutDebugSelectedEntryCount, 0U);
        EXPECT_EQ(hidden->displayList.commands().size(), showAll ? 4U : 0U);
        for (const auto& command : hidden->displayList.commands())
        {
            EXPECT_GE(command.bounds.x, 60);
        }

        auto visible = build(*sibling, showAll);
        ASSERT_TRUE(visible.has_value()) << visible.error().message;
        EXPECT_EQ(visible->statistics.layoutDebugSelectedEntryCount, 1U);
        EXPECT_EQ(visible->displayList.commands().size(), showAll ? 8U : 4U);
    }
}

TEST_F(UIRenderDisplayListTest, LayoutDebugOverlaySkipsExcludedWindowArea)
{
    auto contextResult = UI::UIContext::Create(
        window, {.nodeCapacity = 8, .rootCapacity = 1, .layoutDebuggerSnapshotCapacity = 8});
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);

    // A full-viewport panel plus a smaller floating window. The wide panel's
    // outline would otherwise paint straight across the excluded window.
    UI::UILayoutStyle wideStyle;
    wideStyle.size.width = UI::UILayoutLength::Px(100.0F);
    wideStyle.size.height = UI::UILayoutLength::Px(100.0F);
    auto wideResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement(wideStyle));
    ASSERT_TRUE(wideResult.has_value()) << wideResult.error().message;

    UI::UILayoutStyle windowStyle;
    windowStyle.size.width = UI::UILayoutLength::Px(60.0F);
    windowStyle.size.height = UI::UILayoutLength::Px(60.0F);
    windowStyle.placement = UI::UILayoutPlacement::Overlay;
    windowStyle.overlay.horizontal = UI::UIAxisAlignment::Start;
    windowStyle.overlay.vertical = UI::UIAxisAlignment::Start;
    windowStyle.overlay.offset.x = UI::UILayoutLength::Px(20.0F);
    windowStyle.overlay.offset.y = UI::UILayoutLength::Px(20.0F);
    auto windowResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement(windowStyle));
    ASSERT_TRUE(windowResult.has_value()) << windowResult.error().message;
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}).has_value());

    const auto snapshot = context->publication().committedLayoutDebugSnapshot();
    ASSERT_FALSE(snapshot.empty());
    const auto paint = context->publication().committedPaint();
    const Render::UIPixelRect blocked{.x = 20, .y = 20, .width = 60, .height = 60};

    auto builder = createBuilder({.commandCount = 256, .clipCount = 16, .batchCount = 256});
    auto unexcluded = Integration::buildUIDisplayList(
        builder, paint, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {.enabled = true, .showAllVisibleBounds = true},
            .snapshot = snapshot,
        });
    ASSERT_TRUE(unexcluded.has_value())
        << (unexcluded ? "" : unexcluded.error().message);
    ASSERT_GT(unexcluded->statistics.submittedLayoutDebugQuadCount, 0U);
    const auto overlapsBlocked = [&blocked](const Render::UIPixelRect& bounds) {
        const i64 left = bounds.x;
        const i64 top = bounds.y;
        const i64 right = left + bounds.width;
        const i64 bottom = top + bounds.height;
        return !(right <= blocked.x || left >= blocked.x + blocked.width ||
                 bottom <= blocked.y || top >= blocked.y + blocked.height);
    };
    // Baseline: without an exclusion at least one outline does cross the window,
    // so the excluded run below is a real assertion and not vacuously true.
    usize baselineOverlaps = 0;
    for (const Render::UIDrawCommand& command : unexcluded->displayList.commands())
    {
        if (command.paintOrdinal >= paint.size() && overlapsBlocked(command.bounds))
        {
            ++baselineOverlaps;
        }
    }
    EXPECT_GT(baselineOverlaps, 0U);

    auto excluded = Integration::buildUIDisplayList(
        builder, paint, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {.enabled = true,
                        .showAllVisibleBounds = true,
                        .excludedSubtreeRoot = *windowResult},
            .snapshot = snapshot,
        });
    ASSERT_TRUE(excluded.has_value()) << (excluded ? "" : excluded.error().message);
    u32 previousOverlayOrdinal = 0;
    bool sawOverlay = false;
    for (const Render::UIDrawCommand& command : excluded->displayList.commands())
    {
        if (command.paintOrdinal < paint.size())
        {
            continue; // ordinary UI content, not an overlay quad
        }
        EXPECT_FALSE(overlapsBlocked(command.bounds))
            << "overlay quad (" << command.bounds.x << "," << command.bounds.y << ","
            << command.bounds.width << "," << command.bounds.height
            << ") paints inside the excluded window";
        if (sawOverlay)
        {
            EXPECT_GT(command.paintOrdinal, previousOverlayOrdinal);
        }
        previousOverlayOrdinal = command.paintOrdinal;
        sawOverlay = true;
    }
    EXPECT_TRUE(sawOverlay);
}

TEST_F(UIRenderDisplayListTest, GlyphsKeepFractionalEdgesAndOnlySnapTheSharedRunOrigin)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 2, .batchCount = 2});
    std::array entries{
        glyphEntry(0, {2.2F, 2.2F, 1.25F, 5.5F}, {0, 0, 100, 100}, {1, 1, 10, 20}, 0),
        glyphEntry(1, {4.4F, 2.2F, 1.25F, 5.5F}, {0, 0, 100, 100}, {12, 1, 10, 20}, 0)};
    for (auto& entry : entries)
    {
        entry.glyphRunOrigin = {2.2F, 10.2F};
        entry.glyphPixelSnap = UI::UITextPixelSnap::Baseline;
        entry.glyphImageKind = UI::UIGlyphImageKind::Msdf;
        entry.glyphDistanceRange = 4.0F;
    }
    auto result = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                 {.framebufferViewport = {0, 0, 150, 150}});
    ASSERT_TRUE(result);
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), 2U);
    ASSERT_TRUE(commands[0].vertices);
    ASSERT_TRUE(commands[1].vertices);
    EXPECT_NEAR(commands[0].vertices->topLeft.x, 3.3F, 0.00001F);
    EXPECT_NEAR(commands[0].vertices->topLeft.y, 3.0F, 0.00001F);
    EXPECT_NEAR(commands[0].vertices->topRight.x - commands[0].vertices->topLeft.x, 1.875F, 0.00001F);
    EXPECT_NEAR(commands[1].vertices->topLeft.x - commands[0].vertices->topLeft.x, 3.3F, 0.00001F);
    EXPECT_EQ(commands[0].glyphImageKind, Render::UIGlyphImageKind::Msdf);
    EXPECT_FLOAT_EQ(commands[0].glyphDistanceRange, 4.0F);
    for (const u32 size : {100U, 125U, 150U, 200U})
    {
        const float scale = static_cast<float>(size) / 100.0F;
        auto scaled = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
            {.framebufferViewport = {0, 0, size, size}});
        ASSERT_TRUE(scaled);
        const auto run = scaled->displayList.commands();
        ASSERT_EQ(run.size(), 2U);
        ASSERT_TRUE(run[0].vertices && run[1].vertices);
        const auto& first = *run[0].vertices;
        const auto& second = *run[1].vertices;
        EXPECT_NEAR(first.topLeft.y + 8.0F * scale, std::round(10.2F * scale), 0.00001F);
        EXPECT_FLOAT_EQ(first.topLeft.y, second.topLeft.y);
        EXPECT_NEAR(first.topRight.x - first.topLeft.x, 1.25F * scale, 0.00001F);
        EXPECT_NEAR(second.topLeft.x - first.topLeft.x, 2.2F * scale, 0.00001F);
        EXPECT_FALSE(run[0].lineCoverage);
    }
    entries[0].glyphPixelSnap = UI::UITextPixelSnap::None;
    auto unsnapped = Integration::buildUIDisplayList(builder, paintView(entries, {100, 100}),
                                                    {.framebufferViewport = {0, 0, 150, 150}});
    ASSERT_TRUE(unsnapped);
    EXPECT_NEAR(unsnapped->displayList.commands()[0].vertices->topLeft.y, 3.3F, 0.00001F);
}

TEST_F(UIRenderDisplayListTest, ScrolledTextEditProjectsSelectionGlyphAndCaretTogether)
{
    for (const auto snap : {UI::UITextPixelSnap::None, UI::UITextPixelSnap::Baseline, UI::UITextPixelSnap::RunOrigin})
    {
        SCOPED_TRACE(static_cast<int>(snap));
        // Fixed 5 x 15 cells make the selection and glyph edges directly comparable.
        auto rasterizer = UI::createPlaceholderTextRasterizer();
        ASSERT_TRUE(rasterizer);
        auto created = UI::UIContext::Create(window, {.nodeCapacity = 8, .rootCapacity = 1,
            .paintSnapshotCapacity = 16, .routePathCapacity = 8, .textByteCapacity = 64}, std::move(*rasterizer));
        ASSERT_TRUE(created);
        auto& context = **created;
        auto root = createRoot(context);
        auto updater = context.authoring().treeUpdater(root);
        ASSERT_TRUE(updater);
        auto descriptor = UI::makeTextEditElement("A中");
        descriptor.layout.size.width = UI::UILayoutLength::Px(12.25F);
        descriptor.layout.size.height = UI::UILayoutLength::Px(24.0F);
        descriptor.layout.padding.left = 2.5F;
        descriptor.textStyle = UI::UITextStyle{.logicalSize = 10.0F, .advanceScale = 0.5F,
                                               .lineHeightScale = 1.5F, .pixelSnap = snap};
        auto edit = updater->createElement(root.rootNodeId(), descriptor);
        ASSERT_TRUE(edit);
        ASSERT_TRUE(context.publication().commitLayout({100, 100}));
        ASSERT_TRUE(context.input().requestFocus(*edit));
        ASSERT_TRUE(updater->setTextSelection(*edit, {.anchorCodepoint = 1, .caretCodepoint = 2}));
        ASSERT_TRUE(context.publication().commitLayout({100, 100}));

        const auto caret = context.publication().committedTextInputCaretRect();
        ASSERT_TRUE(caret);
        // 9.75 available, 10 text + 2 caret. Scrolling by 2.25 leaves the run at x = 0.25.
        EXPECT_FLOAT_EQ(caret->x, 10.25F);
        EXPECT_FLOAT_EQ(caret->y, 4.5F);
        const auto paint = context.publication().committedPaint();
        auto builder = createBuilder({.commandCount = 16, .clipCount = 16, .batchCount = 16});
        for (const u32 extent : {100U, 125U, 150U, 175U, 200U})
        {
            SCOPED_TRACE(extent);
            auto result = Integration::buildUIDisplayList(builder, paint, {.framebufferViewport = {0, 0, extent, extent}});
            ASSERT_TRUE(result) << result.error().message;
            const auto commands = result->displayList.commands();
            ASSERT_GE(commands.size(), 4U);
            const auto row = commands.last(4);
            ASSERT_TRUE(row[0].vertices && row[2].vertices && row[3].vertices);
            const auto& selection = *row[0].vertices;
            const auto& glyph = *row[2].vertices;
            const auto& cursor = *row[3].vertices;
            const float scale = static_cast<float>(extent) / 100.0F;
            const float origin = 0.25F * scale;
            const float baseline = 19.5F * scale;
            const float x = snap == UI::UITextPixelSnap::RunOrigin ? std::round(origin) : origin;
            const float y = snap == UI::UITextPixelSnap::None ? baseline : std::round(baseline);
            EXPECT_FLOAT_EQ(glyph.topLeft.x, x + 5.0F * scale);
            EXPECT_FLOAT_EQ(glyph.bottomLeft.y, y);
            EXPECT_FLOAT_EQ(selection.topLeft.x, glyph.topLeft.x);
            EXPECT_FLOAT_EQ(selection.topLeft.y, glyph.topLeft.y);
            EXPECT_FLOAT_EQ(selection.bottomRight.x, glyph.bottomRight.x);
            EXPECT_FLOAT_EQ(selection.bottomRight.y, glyph.bottomRight.y);
            EXPECT_FLOAT_EQ(cursor.topLeft.x, selection.topRight.x);
            EXPECT_FLOAT_EQ(cursor.topLeft.y, glyph.topLeft.y);
            EXPECT_FLOAT_EQ(cursor.bottomLeft.y, y);
            EXPECT_FLOAT_EQ(cursor.topRight.x - cursor.topLeft.x, 2.0F * scale);
        }
    }
}

TEST_F(UIRenderDisplayListTest, GlyphBoundsRoundOutwardAcrossZeroAndGuardFloatOverflow)
{
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    constexpr float wide = 2147483648.0F;
    auto builder = createBuilder({.commandCount = 3, .clipCount = 1, .batchCount = 3});
    const auto build = [&](const auto& entries) {
        return Integration::buildUIDisplayList(
            builder, paintView(entries, {100, 100}), {.framebufferViewport = {0, 0, 100, 100}});
    };
    // The projected right edge fits in i32 as a double but rounds to 2^31
    // as a GPU float. Reject it before converting that edge to an integer.
    auto overflow = build(std::array{glyphEntry(0, {-2, 0, wide, 4}, clip, {0, 0, 4, 4}, 0)});
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, Core::CoreErrorCode::InvalidArgument);

    const std::array entries{
        glyphEntry(0, {-0.75F, -1.25F, 1.5F, 2.25F}, clip, {0, 0, 4, 4}, 0),
        glyphEntry(1, {1.75F, 2, 1.25F, 2.25F}, clip, {0, 0, 4, 4}, 0),
        glyphEntry(2, {-128, 0, wide, 4}, clip, {0, 0, 4, 4}, 0)};
    const auto result = build(entries);
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), entries.size());
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{-1, -2, 2, 3}));
    ASSERT_TRUE(commands[0].vertices);
    EXPECT_EQ(commands[0].vertices->topLeft, (Render::UISubpixelPoint{-0.75F, -1.25F}));
    EXPECT_EQ(commands[0].vertices->bottomRight, (Render::UISubpixelPoint{0.75F, 1}));
    EXPECT_TRUE(commands[0].clip.hasClip());
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{1, 2, 2, 3}));
    EXPECT_FALSE(commands[1].clip.hasClip());
    EXPECT_EQ(commands[2].bounds, (Render::UIPixelRect{-128, 0, 2147483648U, 4}));
}

TEST_F(UIRenderDisplayListTest, GlyphSnapTracksEachAxisAcrossModesOriginsAndViewportChanges)
{
    using Snap = UI::UITextPixelSnap;
    const auto glyph = [](u32 ordinal, Snap snap, UI::UILogicalPoint origin) {
        auto entry = glyphEntry(ordinal, {10.25F, 20.25F, 4, 6}, {0, 0, 100, 100}, {0, 0, 4, 6}, 0);
        entry.glyphRunOrigin = origin;
        entry.glyphPixelSnap = snap;
        return entry;
    };
    const std::array entries{
        glyph(0, Snap::RunOrigin, {1.25F, 2.25F}),
        glyph(1, Snap::Baseline,  {1.25F, 2.25F}),
        glyph(2, Snap::None,      {1.25F, 2.25F}),
        glyph(3, Snap::RunOrigin, {1.75F, 2.25F}),
        glyph(4, Snap::RunOrigin, {1.75F, 2.75F}),
        glyph(5, Snap::RunOrigin, {1.25F, 2.25F}),
    };
    auto builder = createBuilder({.commandCount = 6, .clipCount = 1, .batchCount = 1});
    const auto verify = [&](Render::UIPixelRect viewport,
                            const std::array<Render::UISubpixelPoint, 6>& expected) {
        auto result = Integration::buildUIDisplayList(
            builder, paintView(entries, {100, 100}), {.framebufferViewport = viewport});
        ASSERT_TRUE(result.has_value()) << result.error().message;
        const auto commands = result->displayList.commands();
        ASSERT_EQ(commands.size(), expected.size());
        for (usize i = 0; i < expected.size(); ++i)
        {
            ASSERT_TRUE(commands[i].vertices);
            EXPECT_EQ(commands[i].vertices->topLeft, expected[i]) << i;
        }
    };
    verify({0, 0, 100, 100}, {{{10, 20}, {10.25F, 20}, {10.25F, 20.25F},
                               {10.5F, 20}, {10.5F, 20.5F}, {10, 20}}});
    verify({1, 2, 200, 300}, {{{22, 63}, {21.5F, 63}, {21.5F, 62.75F},
                               {22, 63}, {22, 62.5F}, {22, 63}}});
}

TEST_F(UIRenderDisplayListTest, TransientTransformPreservesSharedGridEdgesAndLocalClips)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto moving = context->authoring().rootBuilder().createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(moving);
    constexpr UI::UILogicalSize viewport{100, 100};
    constexpr UI::UILogicalRect windowClip{0, 0, 100, 100};
    const std::array layout{
        UI::UILayoutDebugEntry{.node = root.rootNodeId(), .effectiveClip = windowClip},
        UI::UILayoutDebugEntry{.node = *moving, .depth = 1, .preorder = 1}};
    constexpr UI::UILogicalPoint offset{0.2F, 0.6F};
    constexpr UI::UILogicalRect cell{13, 3.1F, 17.6F, 9.5F};
    // The stationary box has the same translated origin and extent, but its
    // far edges round down at 125%. It must not share either cached projection.
    constexpr UI::UILogicalRect fixed{cell.x + offset.x, cell.y + offset.y, cell.width, cell.height};
    const auto grid = [](u32 ordinal, u32 layoutOrdinal, UI::UILogicalRect bounds, UI::UILogicalRect clip,
                         UI::UICommittedGridPart part = UI::UICommittedGridPart::Background) {
        auto entry = solidEntry(ordinal, bounds, clip);
        entry.layoutOrdinal = layoutOrdinal;
        entry.gridPart = part;
        return entry;
    };
    const std::array entries{
        grid(0, 0, fixed, windowClip),
        grid(1, 1, cell, windowClip),
        grid(2, 1, cell, windowClip, UI::UICommittedGridPart::Right),
        grid(3, 1, cell, windowClip, UI::UICommittedGridPart::Bottom),
        grid(4, 1, {cell.right(), cell.bottom(), 8, 8}, windowClip),
        grid(5, 1, windowClip, cell),
        grid(6, 0, windowClip, fixed)};
    TrackingMemoryResource storage;
    auto builder = createBuilder({.commandCount = 7, .clipCount = 2, .batchCount = 7}, storage);
    const auto allocations = storage.allocationCount();
    const auto result = Integration::buildUIDisplayList(
        builder, paintView(entries, viewport), {.framebufferViewport = {0, 0, 125, 125}}, {},
        {.options = {.enabled = true, .excludedSubtreeRoot = root.rootNodeId(),
                     .transientTransformRoot = *moving, .transientTransformOffset = offset},
         .snapshot = {layout, 1, 1, viewport}});
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_EQ(commands.size(), entries.size());
    EXPECT_EQ(commands[0].bounds, (Render::UIPixelRect{16, 5, 22, 11}));
    EXPECT_EQ(commands[1].bounds, (Render::UIPixelRect{16, 5, 23, 12}));
    EXPECT_EQ(commands[2].bounds, (Render::UIPixelRect{38, 5, 1, 11}));
    EXPECT_EQ(commands[3].bounds, (Render::UIPixelRect{16, 16, 23, 1}));
    EXPECT_EQ(commands[4].bounds.x, 39);
    EXPECT_EQ(commands[4].bounds.y, 17);
    const auto* movedClip = result->displayList.resolveClip(commands[5].clip);
    const auto* fixedClip = result->displayList.resolveClip(commands[6].clip);
    ASSERT_NE(movedClip, nullptr);
    ASSERT_NE(fixedClip, nullptr);
    EXPECT_EQ(*movedClip, commands[1].bounds);
    EXPECT_EQ(*fixedClip, commands[0].bounds);
    EXPECT_EQ(storage.allocationCount(), allocations);
}

TEST_F(UIRenderDisplayListTest, TransientTransformMovesLinePivotAndGlyphOriginWithoutChangingSnapshot)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    constexpr UI::UILogicalSize viewport{100, 100};
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    const std::array layout{UI::UILayoutDebugEntry{.node = root.rootNodeId(), .effectiveClip = clip}};
    auto line = solidEntry(0, {10, 9, 10, 2}, clip);
    line.kind = UI::UICommittedPaintKind::SolidLine;
    line.lineStart = {10, 10};
    line.lineEnd = {20, 10};
    line.lineThickness = 2;
    line.rotationPivot = line.lineStart;
    line.rotationRadians = std::numbers::pi_v<float> / 2;
    auto glyph = glyphEntry(1, {21.25F, 25, 4, 6}, clip, {0, 0, 4, 6}, 0);
    glyph.glyphRunOrigin = {20.25F, 25};
    glyph.glyphPixelSnap = UI::UITextPixelSnap::RunOrigin;
    const std::array entries{line, glyph};
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 2});
    const Integration::UIRenderViewportMapping mapping{.framebufferViewport = {0, 0, 100, 100}};
    auto moved = Integration::buildUIDisplayList(
        builder, paintView(entries, viewport), mapping, {},
        {.options = {.enabled = true,
                     .excludedSubtreeRoot = root.rootNodeId(),
                     .transientTransformRoot = root.rootNodeId(),
                     .transientTransformOffset = {4.5F, 2.75F}},
         .snapshot = {layout, 1, 1, viewport}});
    ASSERT_TRUE(moved.has_value()) << moved.error().message;
    const auto commands = moved->displayList.commands();
    ASSERT_EQ(commands.size(), 2U);
    ASSERT_TRUE(commands[0].vertices);
    EXPECT_FLOAT_EQ(commands[0].vertices->topLeft.x, 15.5F);
    EXPECT_FLOAT_EQ(commands[0].vertices->topLeft.y, 12.75F);
    EXPECT_FLOAT_EQ(commands[0].vertices->topRight.x, 15.5F);
    EXPECT_FLOAT_EQ(commands[0].vertices->topRight.y, 22.75F);
    ASSERT_TRUE(commands[1].vertices);
    EXPECT_EQ(commands[1].vertices->topLeft, (Render::UISubpixelPoint{26, 28}));

    auto original = Integration::buildUIDisplayList(builder, paintView(entries, viewport), mapping);
    ASSERT_TRUE(original.has_value()) << original.error().message;
    const auto restored = original->displayList.commands();
    ASSERT_EQ(restored.size(), 2U);
    ASSERT_TRUE(restored[0].vertices);
    EXPECT_FLOAT_EQ(restored[0].vertices->topRight.x, 11.0F);
    EXPECT_FLOAT_EQ(restored[0].vertices->topRight.y, 20.0F);
    ASSERT_TRUE(restored[1].vertices);
    EXPECT_EQ(restored[1].vertices->topLeft, (Render::UISubpixelPoint{21, 25}));
}

TEST_F(UIRenderDisplayListTest, LayoutDebugTransientTransformMovesOnlyItsSubtree)
{
    auto contextResult = UI::UIContext::Create(
        window, {.nodeCapacity = 8, .rootCapacity = 1, .layoutDebuggerSnapshotCapacity = 8});
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);

    UI::UILayoutStyle staticStyle;
    staticStyle.size.width = UI::UILayoutLength::Px(10.0F);
    staticStyle.size.height = UI::UILayoutLength::Px(10.0F);
    auto staticResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement(staticStyle));
    ASSERT_TRUE(staticResult.has_value()) << staticResult.error().message;

    UI::UILayoutStyle movingStyle;
    movingStyle.size.width = UI::UILayoutLength::Px(20.0F);
    movingStyle.size.height = UI::UILayoutLength::Px(20.0F);
    movingStyle.placement = UI::UILayoutPlacement::Overlay;
    movingStyle.overlay.horizontal = UI::UIAxisAlignment::Start;
    movingStyle.overlay.vertical = UI::UIAxisAlignment::Start;
    movingStyle.overlay.offset.x = UI::UILayoutLength::Px(75.0F);
    movingStyle.overlay.offset.y = UI::UILayoutLength::Px(20.0F);
    auto movingResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement(movingStyle));
    ASSERT_TRUE(movingResult.has_value()) << movingResult.error().message;

    UI::UILayoutStyle childStyle;
    childStyle.size.width = UI::UILayoutLength::Px(8.0F);
    childStyle.size.height = UI::UILayoutLength::Px(6.0F);
    auto childResult = context->authoring().rootBuilder().createElement(
        *movingResult, UI::makePanelElement(childStyle));
    ASSERT_TRUE(childResult.has_value()) << childResult.error().message;

    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value()) << updaterResult.error().message;
    const UI::UIBoxPaint paint{
        .solidFill = UI::UISolidFill{
            .color = {.red = 40, .green = 80, .blue = 120, .alpha = 255},
        },
    };
    ASSERT_TRUE(updaterResult->setBoxPaint(*staticResult, paint).has_value());
    ASSERT_TRUE(updaterResult->setBoxPaint(*movingResult, paint).has_value());
    ASSERT_TRUE(updaterResult->setBoxPaint(*childResult, paint).has_value());
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}).has_value());

    const auto snapshot = context->publication().committedLayoutDebugSnapshot();
    const auto paintView = context->publication().committedPaint();
    ASSERT_FALSE(snapshot.empty());
    const auto findPaintEntry = [&paintView](UI::UINodeId node)
        -> const UI::UICommittedPaintEntry* {
        for (const UI::UICommittedPaintEntry& entry : paintView.entries())
        {
            if (entry.node == node && entry.kind == UI::UICommittedPaintKind::SolidQuad)
            {
                return &entry;
            }
        }
        return nullptr;
    };
    const UI::UICommittedPaintEntry* const staticPaint = findPaintEntry(*staticResult);
    const UI::UICommittedPaintEntry* const movingPaint = findPaintEntry(*movingResult);
    const UI::UICommittedPaintEntry* const childPaint = findPaintEntry(*childResult);
    ASSERT_NE(staticPaint, nullptr);
    ASSERT_NE(movingPaint, nullptr);
    ASSERT_NE(childPaint, nullptr);
    EXPECT_EQ(movingPaint->effectiveClip,
              (UI::UILogicalRect{.x = 75.0F, .y = 20.0F, .width = 20.0F, .height = 20.0F}));

    constexpr UI::UILogicalPoint transformOffset{.x = 15.0F, .y = 0.0F};
    auto builder = createBuilder({.commandCount = 8, .clipCount = 4, .batchCount = 8});
    auto result = Integration::buildUIDisplayList(
        builder, paintView, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {
                .enabled = true,
                .excludedSubtreeRoot = *movingResult,
                .transientTransformRoot = *movingResult,
                .transientTransformOffset = transformOffset,
            },
            .snapshot = snapshot,
        });
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);

    const auto findCommand = [&result](u32 paintOrdinal) -> const Render::UIDrawCommand* {
        for (const Render::UIDrawCommand& command : result->displayList.commands())
        {
            if (command.paintOrdinal == paintOrdinal)
            {
                return &command;
            }
        }
        return nullptr;
    };
    const Render::UIDrawCommand* const staticCommand = findCommand(staticPaint->paintOrdinal);
    const Render::UIDrawCommand* const movingCommand = findCommand(movingPaint->paintOrdinal);
    const Render::UIDrawCommand* const childCommand = findCommand(childPaint->paintOrdinal);
    ASSERT_NE(staticCommand, nullptr);
    ASSERT_NE(movingCommand, nullptr);
    ASSERT_NE(childCommand, nullptr);
    EXPECT_EQ(staticCommand->bounds.x, static_cast<i32>(staticPaint->worldRect.x));
    EXPECT_EQ(staticCommand->bounds.y, static_cast<i32>(staticPaint->worldRect.y));
    EXPECT_EQ(movingCommand->bounds.x,
              static_cast<i32>(movingPaint->worldRect.x + transformOffset.x));
    EXPECT_EQ(movingCommand->bounds.y,
              static_cast<i32>(movingPaint->worldRect.y + transformOffset.y));
    EXPECT_EQ(childCommand->bounds.x,
              static_cast<i32>(childPaint->worldRect.x + transformOffset.x));
    EXPECT_EQ(childCommand->bounds.y,
              static_cast<i32>(childPaint->worldRect.y + transformOffset.y));

    // The panel's own clip is local subtree geometry. It moves to x = 90 and
    // is then clamped by the fixed framebuffer viewport at x = 100. Keeping
    // it at x = 75 would submit a stale scissor.
    ASSERT_TRUE(movingCommand->clip.hasClip());
    ASSERT_EQ(result->displayList.clips().size(), 1U);
    EXPECT_EQ(result->displayList.clips().front(),
              (Render::UIPixelRect{.x = 90, .y = 20, .width = 10, .height = 20}));
}

TEST_F(UIRenderDisplayListTest, TransientTransformUsesPreorderAndCurrentTargetOnEachBuild)
{
    auto context = createContext(window);
    ASSERT_NE(context, nullptr);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto first = context->authoring().rootBuilder().createElement(root.rootNodeId(), UI::makePanelElement());
    auto second = context->authoring().rootBuilder().createElement(root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());

    constexpr UI::UILogicalSize viewport{100, 100};
    constexpr UI::UILogicalRect clip{0, 0, 100, 100};
    // The sibling ending the first subtree precedes it in storage.
    std::array layout{
        UI::UILayoutDebugEntry{.node = root.rootNodeId(), .effectiveClip = clip},
        UI::UILayoutDebugEntry{.node = *second, .depth = 1, .preorder = 2},
        UI::UILayoutDebugEntry{.node = *first, .depth = 1, .preorder = 1}};
    std::array entries{solidEntry(0, {10, 10, 5, 5}, clip), solidEntry(1, {30, 10, 5, 5}, clip)};
    entries[0].layoutOrdinal = 1;
    entries[1].layoutOrdinal = 2;
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 2});
    const auto build = [&](UI::UINodeId target) {
        return Integration::buildUIDisplayList(
            builder, paintView(entries, viewport), {.framebufferViewport = {0, 0, 100, 100}}, {},
            {.options = {.enabled = true, .transientTransformRoot = target,
                         .transientTransformOffset = {4, 0}},
             .snapshot = {layout, 1, 1, viewport}});
    };
    auto moved = build(*first);
    ASSERT_TRUE(moved.has_value()) << moved.error().message;
    ASSERT_EQ(moved->displayList.commands().size(), 2U);
    EXPECT_EQ(moved->displayList.commands()[0].bounds.x, 14);
    EXPECT_EQ(moved->displayList.commands()[1].bounds.x, 30);

    // A match must not stop validation of later entries outside the subtree.
    layout.back().worldRect.width = -1;
    auto invalid = build(*second);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Core::CoreErrorCode::InvalidArgument);
    layout.back().worldRect.width = 0;
    auto switched = build(*second);
    ASSERT_TRUE(switched.has_value()) << switched.error().message;
    ASSERT_EQ(switched->displayList.commands().size(), 2U);
    EXPECT_EQ(switched->displayList.commands()[0].bounds.x, 10);
    EXPECT_EQ(switched->displayList.commands()[1].bounds.x, 34);
}

TEST_F(UIRenderDisplayListTest, LayoutDebugTransientTransformKeepsViewportClipFixed)
{
    auto contextResult = UI::UIContext::Create(
        window, {.nodeCapacity = 4, .rootCapacity = 1, .layoutDebuggerSnapshotCapacity = 4});
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);

    UI::UILayoutStyle viewportStyle;
    viewportStyle.size.width = UI::UILayoutLength::Px(100.0F);
    viewportStyle.size.height = UI::UILayoutLength::Px(100.0F);
    viewportStyle.placement = UI::UILayoutPlacement::Overlay;
    viewportStyle.overlay.horizontal = UI::UIAxisAlignment::Start;
    viewportStyle.overlay.vertical = UI::UIAxisAlignment::Start;
    auto viewportResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement(viewportStyle));
    ASSERT_TRUE(viewportResult.has_value()) << viewportResult.error().message;
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value()) << updaterResult.error().message;
    const UI::UIBoxPaint paint{
        .solidFill = UI::UISolidFill{
            .color = {.red = 40, .green = 80, .blue = 120, .alpha = 255},
        },
    };
    ASSERT_TRUE(updaterResult->setBoxPaint(*viewportResult, paint).has_value());
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}).has_value());

    const auto snapshot = context->publication().committedLayoutDebugSnapshot();
    const auto paintView = context->publication().committedPaint();
    const UI::UICommittedPaintEntry* viewportPaint = nullptr;
    for (const UI::UICommittedPaintEntry& entry : paintView.entries())
    {
        if (entry.node == *viewportResult && entry.kind == UI::UICommittedPaintKind::SolidQuad)
        {
            viewportPaint = &entry;
            break;
        }
    }
    ASSERT_NE(viewportPaint, nullptr);
    EXPECT_EQ(viewportPaint->effectiveClip,
              (UI::UILogicalRect{.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}));

    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});
    auto result = Integration::buildUIDisplayList(
        builder, paintView, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {
                .enabled = true,
                .excludedSubtreeRoot = *viewportResult,
                .transientTransformRoot = *viewportResult,
                .transientTransformOffset = {.x = 15.0F, .y = 0.0F},
            },
            .snapshot = snapshot,
        });
    ASSERT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    const Render::UIDrawCommand* viewportCommand = nullptr;
    for (const Render::UIDrawCommand& command : result->displayList.commands())
    {
        if (command.paintOrdinal == viewportPaint->paintOrdinal)
        {
            viewportCommand = &command;
            break;
        }
    }
    ASSERT_NE(viewportCommand, nullptr);
    EXPECT_EQ(viewportCommand->bounds, (Render::UIPixelRect{.x = 15, .y = 0, .width = 100, .height = 100}));
    ASSERT_TRUE(viewportCommand->clip.hasClip());
    ASSERT_EQ(result->displayList.clips().size(), 1U);
    EXPECT_EQ(result->displayList.clips().front(),
              (Render::UIPixelRect{.x = 0, .y = 0, .width = 100, .height = 100}));
}

TEST_F(UIRenderDisplayListTest, LayoutDebugTransientTransformRevealsCanvasContentWithoutRecommit)
{
    auto contextResult = UI::UIContext::Create(window, {
        .nodeCapacity = 3, .rootCapacity = 1, .paintSnapshotCapacity = 1, .canvasCommandCapacity = 2,
        .layoutDebuggerSnapshotCapacity = 3, .applyDefaultProductChrome = false,
    });
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto updater = context->authoring().treeUpdater(root).value();
    const UI::UICanvasCommand command{.bounds = {105, 10, 5, 5}, .color = UI::rgb(0x2468AC)};
    UI::UILayoutStyle layout;
    layout.placement = UI::UILayoutPlacement::Overlay;
    layout.size = {UI::UILayoutLength::Px(120), UI::UILayoutLength::Px(100)};
    auto descriptor = UI::makePanelElement(layout);
    descriptor.visual.canvas = std::span(&command, 1);
    const auto viewport = updater.createElement(root.rootNodeId(), descriptor);
    ASSERT_TRUE(viewport);
    // This smaller clip moves with the primitive, so it can never reveal it.
    layout.size.width = UI::UILayoutLength::Px(50);
    auto local = UI::makePanelElement(layout);
    local.visual.canvas = std::span(&command, 1);
    ASSERT_TRUE(updater.createElement(*viewport, local));
    ASSERT_TRUE(context->publication().commitLayout({100, 100}));
    const auto paint = context->publication().committedPaint();
    ASSERT_EQ(paint.size(), 1U);
    EXPECT_EQ(paint.entries().front().node, *viewport);

    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});
    const auto result = Integration::buildUIDisplayList(
        builder, paint, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {
                .enabled = true, .excludedSubtreeRoot = *viewport, .transientTransformRoot = *viewport,
                .transientTransformOffset = {-15, 0},
            },
            .snapshot = context->publication().committedLayoutDebugSnapshot(),
        });
    ASSERT_TRUE(result) << result.error().message;
    const auto commands = result->displayList.commands();
    ASSERT_FALSE(commands.empty());
    EXPECT_EQ(commands.front().paintOrdinal, paint.entries().front().paintOrdinal);
    EXPECT_EQ(commands.front().bounds, (Render::UIPixelRect{90, 10, 5, 5}));
}

TEST_F(UIRenderDisplayListTest, LayoutDebugTransientTransformRejectsRootOutsideSnapshot)
{
    auto contextResult = UI::UIContext::Create(
        window, {.nodeCapacity = 4, .rootCapacity = 1, .layoutDebuggerSnapshotCapacity = 4});
    ASSERT_TRUE(contextResult.has_value()) << contextResult.error().message;
    auto context = std::move(*contextResult);
    auto root = createRoot(*context);
    ASSERT_TRUE(root);
    auto panelResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(panelResult.has_value()) << panelResult.error().message;
    auto updaterResult = context->authoring().treeUpdater(root);
    ASSERT_TRUE(updaterResult.has_value()) << updaterResult.error().message;
    const UI::UIBoxPaint paint{
        .solidFill = UI::UISolidFill{
            .color = {.red = 40, .green = 80, .blue = 120, .alpha = 255},
        },
    };
    ASSERT_TRUE(updaterResult->setBoxPaint(*panelResult, paint).has_value());
    ASSERT_TRUE(context->publication().commitLayout({100.0F, 100.0F}).has_value());

    const auto snapshot = context->publication().committedLayoutDebugSnapshot();
    const auto paintView = context->publication().committedPaint();
    auto outsideSnapshotResult = context->authoring().rootBuilder().createElement(
        root.rootNodeId(), UI::makePanelElement());
    ASSERT_TRUE(outsideSnapshotResult.has_value()) << outsideSnapshotResult.error().message;

    auto builder = createBuilder({.commandCount = 4, .clipCount = 4, .batchCount = 4});
    auto result = Integration::buildUIDisplayList(
        builder, paintView, {.framebufferViewport = {0, 0, 100, 100}}, {},
        Integration::UIRenderLayoutDebugOverlay{
            .options = {
                .enabled = true,
                .transientTransformRoot = *outsideSnapshotResult,
                .transientTransformOffset = {.x = 1.0F, .y = 1.0F},
            },
            .snapshot = snapshot,
        });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, Core::CoreErrorCode::InvalidArgument);
}

} // namespace
} // namespace Tina::Tests
