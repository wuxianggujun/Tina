#include <tina/desktop/DesktopEngine.hpp>
#include <tina/desktop/UiFontFile.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/GameState.hpp>
#include <tina/runtime/PhaseContexts.hpp>
#include <tina/runtime/RunExitReason.hpp>
#include <tina/ui/UI.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <utility>

namespace {
using namespace Tina;

// At 200% this creates the 1366x768 client that lost its top and bottom margins.
constexpr Platform::LogicalExtent Window{683, 384};
constexpr float Margin = 16.0F;
constexpr float SurfaceWidth = 540.0F;
constexpr auto Scrim = UI::rgb(0x111A25);
constexpr auto Border = UI::rgb(0x806545);
constexpr auto Button = UI::rgb(0x365883);
constexpr auto Upper = UI::rgb(0x45776D);
constexpr auto Lower = UI::rgb(0x565182);

UI::UIStraightSrgba8Color pixel(const Render::Rgba8FrameCapture& frame, u32 x, u32 y)
{
    const auto* p = frame.rgba8Pixels.data() + (static_cast<usize>(y) * frame.width + x) * 4;
    return UI::rgba8(std::to_integer<u8>(p[0]), std::to_integer<u8>(p[1]), std::to_integer<u8>(p[2]));
}

Core::Status checkFrames(const Render::Rgba8FrameCapture& before, const Render::Rgba8FrameCapture& after,
                         UI::UILogicalRect content)
{
    const auto w = before.width;
    const auto h = before.height;
    const double sx = static_cast<double>(w) / Window.width;
    const double sy = static_cast<double>(h) / Window.height;
    // Use the requested viewport and dialog dimensions, never the surface's
    // committed rect. A layout regression must not move the expected edges.
    const auto left = static_cast<u32>(std::floor((Window.width - SurfaceWidth) * 0.5 * sx));
    const auto top = static_cast<u32>(std::floor(Margin * sy));
    const auto dx = static_cast<u32>(std::round(sx));
    const auto dy = static_cast<u32>(std::round(sy));
    usize buttonPixels = 0;
    usize scrolledPixels = 0;
    for (u32 y = 0; y < h; ++y)
    {
        for (u32 x = 0; x < w; ++x)
        {
            const auto first = pixel(before, x, y);
            const auto last = pixel(after, x, y);
            const bool outside = x < left || x >= w - left || y < top || y >= h - top;
            const bool edge = !outside && (x < left + dx || x >= w - left - dx ||
                                           y < top + dy || y >= h - top - dy);
            const bool inContent = x >= std::floor(content.x * sx) && x < std::ceil(content.right() * sx) &&
                                   y >= std::floor(content.y * sy) && y < std::ceil(content.bottom() * sy);
            if ((outside && (first != Scrim || last != Scrim)) || (first == Border) != edge ||
                (last == Border) != edge || (!inContent && first != last))
            {
                return Core::failure(Core::CoreErrorCode::Internal,
                    std::format("Unexpected dialog pixel at ({},{}) outside={} edge={} changed={}",
                                x, y, outside, edge, first != last));
            }
            if (y >= std::ceil(content.bottom() * sy) && first == Button) ++buttonPixels;
            if (inContent && first == Upper && last == Lower) ++scrolledPixels;
        }
    }
    std::cout << "framebuffer=" << w << 'x' << h << " marginLTRB=" << left << ',' << top << ',' << left << ','
              << top << " borderXY=" << dx << ',' << dy << " buttonPixels=" << buttonPixels
              << " scrolledPixels=" << scrolledPixels << '\n';
    if (buttonPixels == 0 || scrolledPixels == 0)
        return Core::failure(Core::CoreErrorCode::Internal, "Missing pinned action or visible scroll transition");
    return Core::success();
}

class DialogState final : public IGameState {
  public:
    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto ui = builder->treeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        const std::array actions{UI::UIDialogActionConfig{.text = "Return"}};
        UI::UIDialogConfig config{.title = "Map", .actions = actions};
        config.style.viewportMargin = Margin;
        config.style.contentOverflow = UI::UIDialogContentOverflow::Scroll;
        config.surfaceLayout.size.width = UI::UILayoutLength::Px(SurfaceWidth);
        config.surfaceLayout.padding = UI::UIEdgeSpacing::All(16);
        config.surfaceLayout.flexContainer.gap = UI::UILayoutGap::All(10);
        auto dialog = ui->buildDialog(root_.rootNodeId(), config);
        if (!dialog) return Core::failure(dialog.error());
        content_ = dialog->content;
        auto surface = UI::makeSolidBox(UI::rgb(0x2F2C26));
        surface.borderLight = surface.borderDark = Border;
        surface.borderWidth = 1;
        if (auto s = ui->setBoxPaint(dialog->modal, UI::makeSolidBox(Scrim)); !s) return s;
        if (auto s = ui->setBoxPaint(dialog->surface, surface); !s) return s;
        if (auto s = ui->setBoxPaint(dialog->actions[0], UI::makeSolidBox(Button)); !s) return s;
        if (auto s = ui->setButtonPaint(dialog->actions[0], {}); !s) return s;
        for (const auto color : {Upper, Lower})
        {
            auto panel = UI::makePanelElement();
            panel.layout.size = {UI::UILayoutLength::Px(400), UI::UILayoutLength::Px(240)};
            panel.layout.flexItem.shrink = 0;
            panel.visual.boxPaint = UI::makeSolidBox(color);
            if (auto item = ui->createElement(content_, panel); !item) return Core::failure(item.error());
        }
        return ui->openDialog(dialog->modal);
    }

    Core::Status updateFrame(FrameUpdateContext& context) override
    {
        auto* device = context.renderDevice();
        const auto metrics = context.primaryWindowMetrics();
        if (!device || !metrics || metrics->logicalExtent != Window || metrics->visible)
            return Core::failure(Core::CoreErrorCode::Internal, "Expected the hidden 683x384 logical window");
        ++frame_;
        if (frame_ == 1)
        {
            std::cout << "scale=" << metrics->contentScale.x << 'x' << metrics->contentScale.y << '\n';
            return device->requestPrimaryFrameCaptureOnNextPresent();
        }
        auto capture = device->collectPrimaryFrameCapture();
        if (!capture) return Core::failure(capture.error());
        if (capture->empty() || capture->width != metrics->framebufferExtent.width ||
            capture->height != metrics->framebufferExtent.height ||
            capture->byteCount() != static_cast<usize>(capture->width) * capture->height * 4)
            return Core::failure(Core::CoreErrorCode::Internal, "Capture does not match the framebuffer");
        if (frame_ == 2)
        {
            before_ = std::move(*capture);
            return device->requestPrimaryFrameCaptureOnNextPresent();
        }
        if (capture->width != before_.width || capture->height != before_.height)
            return Core::failure(Core::CoreErrorCode::Internal, "Framebuffer resized between captures");
        context.requestExitAfterFrame();
        return checkFrames(before_, *capture, contentRect_);
    }

    Core::Status updateUI(UIUpdateContext& context) override
    {
        // The first present has completed. Scroll before the second UI publication.
        if (frame_ != 2) return Core::success();
        auto ui = context.primaryWindowUITreeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        auto rect = ui->committedLayoutRect(content_);
        if (!rect) return Core::failure(rect.error());
        contentRect_ = *rect;
        auto scroll = ui->scrollViewMetrics(content_);
        if (!scroll) return Core::failure(scroll.error());
        return ui->setScrollViewOffset(content_, {.y = scroll->maxOffsetY()});
    }

  private:
    UI::UIRootOwner root_;
    UI::UINodeId content_{};
    UI::UILogicalRect contentRect_{};
    Render::Rgba8FrameCapture before_;
    int frame_ = 0;
};

class Application final : public IGameApplication {
  public:
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    {
        return std::unique_ptr<IGameState>{std::make_unique<DialogState>()};
    }
};

Core::Status run()
{
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina SDK dialog pixels";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = Window;
    config.primaryWindow.initiallyVisible = false;
    config.rendererApi = Render::RendererApi::Direct3D11;
    config.renderMsaaSamples = 0;
    auto font = Desktop::resolveUiFontBytes();
    if (!font) return Core::failure(font.error());
    auto host = Desktop::CreateEngine(config, {.uiFontBytes = font->bytes});
    if (!host) return Core::failure(host.error());
    Application application;
    auto exit = (*host)->run(application);
    if (!exit) return Core::failure(exit.error());
    if (*exit != RunExitReason::GameRequestedExitAfterCurrentFrame)
        return Core::failure(Core::CoreErrorCode::Internal, "Probe exited before completing both captures");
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
