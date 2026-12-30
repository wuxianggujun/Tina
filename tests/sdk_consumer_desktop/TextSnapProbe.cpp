#include <tina/desktop/DesktopEngine.hpp>
#include <tina/desktop/UiFontFile.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/GameState.hpp>
#include <tina/runtime/PhaseContexts.hpp>
#include <tina/runtime/RunExitReason.hpp>
#include <tina/ui/UI.hpp>
#include <tina/ui/text/TextShaper.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iostream>
#include <iterator>
#include <memory>
#include <string_view>
#include <utility>

namespace {
using namespace Tina;
using Snap = UI::UITextPixelSnap;
using Frame = Render::Rgba8FrameCapture;
constexpr Platform::LogicalExtent Window{160, 64};
constexpr std::string_view Text = "生命魔法背包装备";
// At 200% each full-width advance is 23.75 px, so rounding individual glyphs
// instead of the shared origin also changes the comparison.
constexpr UI::UITextStyle Style{.logicalSize = 11.875F, .color = UI::rgb(0xFFFFFF)};

struct Step {
    Snap mode;
    float x, y; // physical pixels relative to an integral origin and baseline
};
constexpr Step Steps[]{
    {Snap::None, 0, 0}, {Snap::None, .25F, 0}, // two independent references
    {Snap::Baseline, .25F, .25F}, {Snap::RunOrigin, .25F, .25F}, {Snap::None, .25F, .25F},
    {Snap::Baseline, .25F, .75F}, {Snap::RunOrigin, .75F, .25F},
    {Snap::RunOrigin, .25F, .75F}, {Snap::RunOrigin, .75F, .75F},
    {Snap::None, 0, 0},
};

Core::Result<float> baselineFor(const Desktop::UiFontFile& font)
{
    if (!font.bytes)
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Set TINA_UI_FONT_PATH to a CJK outline font");
    auto shaper = UI::TextShaper::Create();
    if (!shaper) return Core::failure(shaper.error());
    auto face = (*shaper)->openFace(*font.bytes);
    if (!face) return Core::failure(face.error());
    auto run = (*shaper)->shape(*face, Text, Style);
    if (!run) return Core::failure(run.error());
    if (run->missingGlyphCount || run->glyphs.size() != 8)
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Font must contain all eight CJK glyphs");
    return run->baselineFromLineTop;
}

int gray(const Frame& frame, int x, int y)
{
    if (x < 0 || y < 0 || static_cast<u32>(x) >= frame.width || static_cast<u32>(y) >= frame.height) return 0;
    return std::to_integer<u8>(frame.rgba8Pixels[4 * (static_cast<usize>(y) * frame.width + x)]);
}

// A quarter-pixel move is a positive control. Check the direction against
// opposite one-pixel translations, without assuming linear MSDF filtering.
Core::Status checkQuarter(const Frame& reference, const Frame& frame, int dx, int dy)
{
    u64 change = 0, full = 0, forward = 0, backward = 0;
    for (int y = 0; y < static_cast<int>(frame.height); ++y)
    {
        for (int x = 0; x < static_cast<int>(frame.width); ++x)
        {
            const int ink = gray(frame, x, y);
            const int original = gray(reference, x, y);
            const int shifted = gray(reference, x - dx, y - dy);
            change += std::abs(ink - original);
            full += std::abs(shifted - original);
            forward += std::abs(ink - shifted);
            backward += std::abs(ink - gray(reference, x + dx, y + dy));
        }
    }
    std::cout << "quarter" << (dx ? 'X' : 'Y') << " change=" << change << " full=" << full << '\n';
    if (change * 8 < full || change * 2 > full || forward >= backward)
        return Core::failure(Core::CoreErrorCode::Internal, "Expected a visible forward subpixel shift");
    return Core::success();
}

class SnapState final : public IGameState {
  public:
    explicit SnapState(float baseline) : baseline_(baseline) {}

    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto ui = builder->treeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        if (auto s = ui->setBoxPaint(root_.rootNodeId(), UI::makeSolidBox(UI::rgb(0))); !s) return s;
        auto label = ui->createElement(root_.rootNodeId(), UI::makeLabelElement(Text));
        if (!label) return Core::failure(label.error());
        label_ = *label;
        return ui->setContentAlignment(label_, {});
    }

    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        auto* device = context.renderDevice();
        const auto metrics = context.primaryWindowMetrics();
        if (!device || !metrics || metrics->visible || metrics->logicalExtent != Window)
            return Core::failure(Core::CoreErrorCode::Internal, "Expected a hidden 160x64 logical window");
        const auto extent = metrics->framebufferExtent;
        if (!extent.width || !extent.height)
            return Core::failure(Core::CoreErrorCode::Internal, "Expected a nonempty framebuffer");
        if (!width_)
        {
            width_ = extent.width;
            height_ = extent.height;
            std::cout << "framebuffer=" << width_ << 'x' << height_ << '\n';
        }
        else
        {
            auto capture = device->collectPrimaryFrameCapture();
            if (!capture) return Core::failure(capture.error());
            if (capture->empty() || extent.width != width_ || extent.height != height_ ||
                capture->width != width_ || capture->height != height_ ||
                capture->byteCount() != static_cast<usize>(width_) * height_ * 4)
                return Core::failure(Core::CoreErrorCode::Internal, "Capture or framebuffer size changed");
            if (auto s = check(*capture); !s) return s;
            if (++step_ == std::size(Steps))
            {
                std::cout << "captures=" << step_ << " maxSnapError=" << maxError_ << '\n';
                context.requestExitAfterFrame();
                return Core::success();
            }
        }
        return device->requestPrimaryFrameCaptureOnNextPresent();
    }

    Core::Status updateUI(UIUpdateContext& context) override
    {
        if (step_ == std::size(Steps)) return Core::success();
        auto ui = context.primaryWindowUITreeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        const auto [mode, x, y] = Steps[step_];
        if (!step_ || x != Steps[step_ - 1].x || y != Steps[step_ - 1].y)
        {
            const float sx = static_cast<float>(width_) / Window.width;
            const float sy = static_cast<float>(height_) / Window.height;
            UI::UILayoutStyle layout;
            layout.padding.left = (std::round(12 * sx) + x) / sx;
            layout.padding.top = (std::round((12 + baseline_) * sy) + y) / sy - baseline_;
            if (auto s = ui->setLayoutStyle(label_, layout); !s) return s;
        }
        auto style = Style;
        style.pixelSnap = mode;
        return ui->setTextStyle(label_, style);
    }

  private:
    Core::Status check(Frame& frame)
    {
        usize antialiased = 0;
        for (usize i = 0; i < frame.byteCount(); i += 4)
        {
            const auto* rgb = frame.rgba8Pixels.data() + i;
            if (rgb[0] != rgb[1] || rgb[0] != rgb[2])
                return Core::failure(Core::CoreErrorCode::Internal, "Expected grayscale glyphs on black");
            const int value = std::to_integer<u8>(rgb[0]);
            if (value > 0 && value < 255) ++antialiased;
        }
        if (!antialiased) return Core::failure(Core::CoreErrorCode::Internal, "No antialiased text pixels");
        if (step_ == 0)
        {
            std::cout << "edgePixels=" << antialiased << '\n';
            aligned_ = std::move(frame);
            return Core::success();
        }
        const auto [mode, x, y] = Steps[step_];
        if (mode == Snap::None && x != 0)
        {
            if (y != 0) return checkQuarter(fractionalX_, frame, 0, 1);
            if (auto s = checkQuarter(aligned_, frame, 1, 0); !s) return s;
            fractionalX_ = std::move(frame);
            return Core::success();
        }
        // Baseline retains the quarter-pixel X phase. RunOrigin discards it.
        const Frame& reference = mode == Snap::Baseline ? fractionalX_ : aligned_;
        const int dx = x > .5F, dy = y > .5F;
        for (int row = 0; row < static_cast<int>(height_); ++row)
        {
            for (int col = 0; col < static_cast<int>(width_); ++col)
            {
                const int error = std::abs(gray(frame, col, row) - gray(reference, col - dx, row - dy));
                maxError_ = std::max(maxError_, error);
                if (error > 1 || (mode == Snap::None && error))
                    return Core::failure(Core::CoreErrorCode::Internal,
                        std::format("Step {} pixel ({},{}) differs by {} after shift ({},{})", step_, col, row, error, dx, dy));
            }
        }
        return Core::success();
    }

    UI::UIRootOwner root_;
    UI::UINodeId label_{};
    Frame aligned_, fractionalX_;
    float baseline_;
    u32 width_ = 0, height_ = 0;
    usize step_ = 0;
    int maxError_ = 0;
};

class Application final : public IGameApplication {
  public:
    explicit Application(float baseline) : baseline_(baseline) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    {
        return std::unique_ptr<IGameState>{std::make_unique<SnapState>(baseline_)};
    }
  private:
    float baseline_;
};

Core::Status run()
{
    auto font = Desktop::resolveUiFontBytes();
    if (!font) return Core::failure(font.error());
    auto baseline = baselineFor(*font);
    if (!baseline) return Core::failure(baseline.error());
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina SDK text snapping";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = Window;
    config.primaryWindow.initiallyVisible = false;
    config.rendererApi = Render::RendererApi::Direct3D11;
    config.renderMsaaSamples = 0;
    auto host = Desktop::CreateEngine(config, {.uiFontBytes = font->bytes});
    if (!host) return Core::failure(host.error());
    Application application(*baseline);
    auto exit = (*host)->run(application);
    if (!exit) return Core::failure(exit.error());
    if (*exit != RunExitReason::GameRequestedExitAfterCurrentFrame)
        return Core::failure(Core::CoreErrorCode::Internal, "Probe stopped before all captures");
    return Core::success();
}
} // namespace

int main()
{
    if (auto status = run(); !status)
    {
        std::cerr << status.error().message << '\n';
        return 1;
    }
    return 0;
}
