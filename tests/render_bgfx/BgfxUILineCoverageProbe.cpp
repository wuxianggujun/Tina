#include <tina/integration/UIRenderDisplayList.hpp>
#include <tina/ui/UI.hpp>

#include "BgfxUIReadback.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <numbers>

namespace Tina::Render::Bgfx {
namespace {

// The five scales divide 210 exactly. Use one swap chain and vary only the
// logical viewport, with no OS DPI changes or window resize between frames.
constexpr u32 Extent = 210;
constexpr std::array Scales{1.0F, 1.25F, 1.5F, 1.75F, 2.0F};

struct Rule {
    float center;
    float start;
    float end;
    float width;
    bool physical;
};

// The horizontal and transposed vertical strips never overlap each other
// or the diagonal. Exercise both the aligned path and fractional end caps.
constexpr std::array Rules{
    Rule{4, 48, 96, 1, true},
    // One fifth of a 53-unit panel is not exactly representable as a float.
    Rule{10.6F, 48.25F, 96.75F, 1, true},
    Rule{16, 48, 96, 1, false},
    Rule{22.5F, 48.25F, 96.75F, 1, false},
    Rule{28.75F, 48.25F, 96.75F, 0.5F, false},
};

auto lines(float scale)
{
    constexpr auto white = UI::rgb(0xFFFFFF);
    std::array<UI::UICanvasCommand, Rules.size() * 2 + 1> commands{};
    usize i = 0;
    for (const auto& rule : Rules)
    {
        const float width = rule.physical ? rule.width / scale : rule.width;
        commands[i++] = UI::makeCanvasLine({rule.start, rule.center}, {rule.end, rule.center}, width, white);
        commands[i++] = UI::makeCanvasLine({rule.center, rule.end}, {rule.center, rule.start}, width, white);
    }
    // Place the caps beyond the scissor so that every visible diagonal pixel
    // is an intersection of the unit square and an infinite strip.
    commands.back() = UI::makeCanvasLine({-4, -4}, {220, 220}, 1, white);
    return commands;
}

double overlap(double pixel, double lo, double hi)
{
    return std::max(0.0, std::min(pixel + 1.0, hi) - std::max(pixel, lo));
}

double expectedCoverage(i32 x, i32 y, double scale)
{
    // For the 45 degree strip, integrate |X - Y| <= scale / sqrt(2) over
    // this pixel by subtracting the two triangles outside the strip.
    const auto below = [](double t) {
        const double side = std::max(0.0, 1.0 - std::abs(t));
        const double triangle = 0.5 * side * side;
        return t < 0.0 ? triangle : 1.0 - triangle;
    };
    const double radius = scale / std::numbers::sqrt2;
    double area = below(y - x + radius) - below(y - x - radius);
    for (const auto& rule : Rules)
    {
        const double width = rule.physical ? rule.width : rule.width * scale;
        double center = rule.center * scale;
        if (width == 1.0)
        {
            center = std::floor(center) + 0.5;
        }
        const double lo = center - 0.5 * width;
        const double hi = center + 0.5 * width;
        const double start = rule.start * scale;
        const double end = rule.end * scale;
        area += overlap(x, start, end) * overlap(y, lo, hi);
        area += overlap(y, start, end) * overlap(x, lo, hi);
    }
    return area;
}

void checkPixels(const Rgba8FrameCapture& frame, float scale)
{
    const auto channel = [&](i32 x, i32 y, i32 c) {
        return std::to_integer<i32>(frame.rgba8Pixels[(y * Extent + x) * 4 + c]);
    };
    const auto profile = [&](i32 x, i32 y) {
        return std::format("[{},{},{}]", channel(x, y - 1, 0), channel(x, y, 0), channel(x, y + 1, 0));
    };
    const auto sampleX = static_cast<i32>(60 * scale);
    ::testing::Test::RecordProperty(std::format("Scale{}", static_cast<i32>(100 * scale)),
        std::format("1px={} fractionalOrigin={} 1logical={} diagonal={}",
                    profile(sampleX, static_cast<i32>(Rules[0].center * scale)),
                    profile(sampleX, static_cast<i32>(Rules[1].center * scale)),
                    profile(sampleX, static_cast<i32>(Rules[2].center * scale)), profile(sampleX, sampleX)));
    for (i32 y = 0; y < static_cast<i32>(Extent); ++y)
    {
        for (i32 x = 0; x < static_cast<i32>(Extent); ++x)
        {
            const double coverage = expectedCoverage(x, y, scale);
            const i32 expected = static_cast<i32>(std::lround(255 * coverage));
            const i32 tolerance = coverage == 0.0 || coverage == 1.0 ? 0 : 1;
            for (i32 c = 0; c < 3; ++c)
            {
                const auto actual = channel(x, y, c);
                ASSERT_LE(std::abs(actual - expected), tolerance)
                    << "pixel=(" << x << "," << y << ") channel=" << c << " expected=" << expected
                    << " actual=" << actual;
            }
        }
    }
}

TEST(BgfxUILineCoverageProbe, CanvasLinesMatchPixelAreaAcrossFractionalScales)
{
    BgfxUIReadback probe;
    ASSERT_NO_FATAL_FAILURE(probe.initialize(Extent, Extent));
    auto windows = Core::GenerationPool<int, Platform::WindowRegistryTag>::Create(1);
    ASSERT_TRUE(windows);
    const auto window = windows->tryEmplace(0);
    ASSERT_TRUE(window);
    RenderFramePacket packet;
    auto scene = RenderSceneBuilder::Create();
    ASSERT_TRUE(scene);
    for (usize i = 0; i < Scales.size(); ++i)
    {
        const float scale = Scales[i];
        SCOPED_TRACE(scale);
        const float size = Extent / scale;
        const auto commands = lines(scale);
        auto created = UI::UIContext::Create(*window, {
            .nodeCapacity = 2, .rootCapacity = 1, .paintSnapshotCapacity = commands.size(),
            .canvasCommandCapacity = commands.size(), .applyDefaultProductChrome = false,
        });
        ASSERT_TRUE(created) << created.error().message;
        auto& context = **created;
        auto root = context.authoring().rootBuilder().createRoot();
        ASSERT_TRUE(root) << root.error().message;
        UI::UILayoutStyle layout;
        layout.size = {UI::UILayoutLength::Px(size), UI::UILayoutLength::Px(size)};
        auto panel = UI::makePanelElement(layout);
        panel.visual.canvas = commands;
        ASSERT_TRUE(context.authoring().rootBuilder().createElement(root->rootNodeId(), panel));
        ASSERT_TRUE(context.publication().commitLayout({size, size}));
        auto builder = UIDisplayListBuilder::Create({.commandCount = commands.size(), .clipCount = 1, .batchCount = 2});
        ASSERT_TRUE(builder);
        auto list = Integration::buildUIDisplayList(*builder, context.publication().committedPaint(),
                                                    {.framebufferViewport = {0, 0, Extent, Extent}});
        ASSERT_TRUE(list) << list.error().message;
        ASSERT_EQ(list->statistics.submittedSolidLineCount, commands.size());

        ASSERT_TRUE(packet.beginFrame(i));
        ASSERT_TRUE(scene->beginFrame());
        ASSERT_TRUE(scene->writer().setClearColor({0, 0, 0, 1}));
        auto world = scene->commit();
        ASSERT_TRUE(world) << world.error().message;
        Rgba8FrameCapture frame;
        ASSERT_NO_FATAL_FAILURE(probe.capture(packet, list->displayList, *world, frame));
        checkPixels(frame, scale);
    }
}

} // namespace
} // namespace Tina::Render::Bgfx
