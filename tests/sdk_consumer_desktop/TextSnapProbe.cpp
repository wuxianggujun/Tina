#include <tina/desktop/DesktopEngine.hpp>
#include <tina/desktop/UiFontFile.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/GameState.hpp>
#include <tina/runtime/PhaseContexts.hpp>
#include <tina/runtime/RunExitReason.hpp>
#include <tina/ui/UI.hpp>
#include <tina/ui/text/TextShaper.h>

#include <algorithm>
#include <array>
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

struct LineMetrics {
    float baseline;
    std::array<float, 9> caretX{};
};

Core::Result<LineMetrics> measureLine(const Desktop::UiFontFile& font)
{
    if (!font.bytes)
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Set TINA_UI_FONT_PATH to a CJK outline font");
    auto shaper = UI::TextShaper::Create();
    if (!shaper) return Core::failure(shaper.error());
    auto face = (*shaper)->openFace(*font.bytes);
    if (!face) return Core::failure(face.error());
    auto run = (*shaper)->shape(*face, Text, Style);
    if (!run) return Core::failure(run.error());
    if (run->missingGlyphCount || run->glyphs.size() != 8 || run->scalars.size() != 8)
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Font must contain all eight CJK glyphs");
    LineMetrics line{run->baselineFromLineTop};
    for (usize i = 0; i < run->scalars.size(); ++i)
    {
        const auto& scalar = run->scalars[i];
        if (!scalar.hasVisualPosition || scalar.rightToLeft || !(scalar.visualEndX > line.caretX[i]))
            return Core::failure(Core::CoreErrorCode::InvalidArgument, "Expected eight positioned LTR glyphs");
        line.caretX[i + 1] = scalar.visualEndX;
    }
    return line;
}

int redAt(const Frame& frame, int x, int y)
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
            const int ink = redAt(frame, x, y);
            const int original = redAt(reference, x, y);
            const int shifted = redAt(reference, x - dx, y - dy);
            change += std::abs(ink - original);
            full += std::abs(shifted - original);
            forward += std::abs(ink - shifted);
            backward += std::abs(ink - redAt(reference, x + dx, y + dy));
        }
    }
    std::cout << "quarter" << (dx ? 'X' : 'Y') << " change=" << change << " full=" << full << '\n';
    if (change * 8 < full || change * 2 > full || forward >= backward)
        return Core::failure(Core::CoreErrorCode::Internal, "Expected a visible forward subpixel shift");
    return Core::success();
}

class CaptureState : public IGameState {
  public:
    explicit CaptureState(usize captures) : captures_(captures) {}

    Core::Status onEnter(GameStateEnterContext& context) final
    {
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto ui = builder->treeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        if (auto s = ui->setBoxPaint(root_.rootNodeId(), UI::makeSolidBox(UI::rgb(0))); !s) return s;
        return build(*ui, root_.rootNodeId());
    }

    Core::Status updateFrame(FrameUpdateContext& context) final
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
            if (++step_ == captures_)
            {
                context.requestExitAfterFrame();
                return Core::success();
            }
        }
        return device->requestPrimaryFrameCaptureOnNextPresent();
    }

    Core::Status updateUI(UIUpdateContext& context) final
    {
        if (step_ == captures_) return Core::success();
        auto ui = context.primaryWindowUITreeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        return prepare(*ui);
    }

  protected:
    u32 width_ = 0, height_ = 0;
    usize step_ = 0;

  private:
    virtual Core::Status build(PrimaryWindowUITreeUpdater&, UI::UINodeId) = 0;
    virtual Core::Status prepare(PrimaryWindowUITreeUpdater&) = 0;
    virtual Core::Status check(Frame&) = 0;
    UI::UIRootOwner root_;
    usize captures_;
};

class SnapState final : public CaptureState {
  public:
    explicit SnapState(float baseline) : CaptureState(std::size(Steps)), baseline_(baseline) {}

  private:
    Core::Status build(PrimaryWindowUITreeUpdater& ui, UI::UINodeId root) override
    {
        auto label = ui.createElement(root, UI::makeLabelElement(Text));
        if (!label) return Core::failure(label.error());
        label_ = *label;
        return ui.setContentAlignment(label_, {});
    }

    Core::Status prepare(PrimaryWindowUITreeUpdater& ui) override
    {
        const auto [mode, x, y] = Steps[step_];
        if (!step_ || x != Steps[step_ - 1].x || y != Steps[step_ - 1].y)
        {
            const float sx = static_cast<float>(width_) / Window.width;
            const float sy = static_cast<float>(height_) / Window.height;
            UI::UILayoutStyle layout;
            layout.padding.left = (std::round(12 * sx) + x) / sx;
            layout.padding.top = (std::round((12 + baseline_) * sy) + y) / sy - baseline_;
            if (auto s = ui.setLayoutStyle(label_, layout); !s) return s;
        }
        auto style = Style;
        style.pixelSnap = mode;
        return ui.setTextStyle(label_, style);
    }

    Core::Status check(Frame& frame) override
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
                const int error = std::abs(redAt(frame, col, row) - redAt(reference, col - dx, row - dy));
                maxError_ = std::max(maxError_, error);
                if (error > 1 || (mode == Snap::None && error))
                    return Core::failure(Core::CoreErrorCode::Internal,
                        std::format("Step {} pixel ({},{}) differs by {} after shift ({},{})", step_, col, row, error, dx, dy));
            }
        }
        if (step_ + 1 == std::size(Steps))
            std::cout << "captures=" << step_ + 1 << " maxSnapError=" << maxError_ << '\n';
        return Core::success();
    }

    UI::UINodeId label_{};
    Frame aligned_, fractionalX_;
    float baseline_;
    int maxError_ = 0;
};

// Focused frames between a wide reference and a narrow, unfocused field.
// Reversing and then collapsing inside the viewport must not move the text.
struct EditStep {
    UI::UITextSelection selection;
    bool atEnd;
};
constexpr EditStep Edits[]{
    {{5, 8}, true}, {{8, 5}, true}, {{5, 5}, true}, {{5, 0}, false}, {{0, 8}, true},
};

class EditState final : public CaptureState {
  public:
    explicit EditState(LineMetrics line) : CaptureState(std::size(Edits) + 2), line_(line) {}

  private:
    Core::Status build(PrimaryWindowUITreeUpdater& ui, UI::UINodeId root) override
    {
        auto field = UI::makeTextEditElement(Text);
        field.contentAlignment = {};
        field.visual = {.boxPaint = UI::makeSolidBox(UI::rgb(0))};
        field.textStyle = Style;
        field.textStyle->pixelSnap = Snap::RunOrigin;
        field.textStyle->color = UI::rgb(0xFF0000);
        auto edit = ui.createElement(root, field);
        if (!edit) return Core::failure(edit.error());
        edit_ = *edit;
        return ui.setTextEditPaint(edit_, {.selectionBackgroundColor = UI::rgb(0x00FF00),
                                          .caretColor = UI::rgb(0x0000FF)});
    }

    Core::Status prepare(PrimaryWindowUITreeUpdater& ui) override
    {
        if (step_ > std::size(Edits)) return ui.clearFocus();
        if (step_ <= 1)
        {
            const float sx = static_cast<float>(width_) / Window.width;
            left_ = static_cast<int>(std::round(12 * sx));
            right_ = left_ + static_cast<int>(std::round(56 * sx));
            UI::UILayoutStyle layout;
            // Both clip edges round out to known pixels. Leave the scrolled
            // origin fractional so snapping only the glyphs is observable.
            layout.padding = {.left = (left_ + .125F) / sx, .top = Top};
            layout.size.width = UI::UILayoutLength::Px(step_ ? (right_ - Inset) / sx : 140.0F);
            layout.size.height = UI::UILayoutLength::Px(40.0F);
            if (auto s = ui.setLayoutStyle(edit_, layout); !s) return s;
            if (!step_) return Core::success();
            if (auto s = ui.requestFocus(edit_); !s) return s;
        }
        return ui.setTextSelection(edit_, Edits[step_ - 1].selection);
    }

    Core::Status check(Frame& frame) override
    {
        const float sx = static_cast<float>(width_) / Window.width;
        const float sy = static_cast<float>(height_) / Window.height;
        // The last insertion point leaves room for the two-logical-pixel stroke.
        // Snap the origin once, never the individual glyph advances.
        const int endOrigin = static_cast<int>(std::round(right_ - Inset - (line_.caretX.back() + 2) * sx));
        if (!step_)
        {
            if (endOrigin >= left_ || endOrigin + line_.caretX[5] * sx < left_ ||
                left_ + line_.caretX.back() * sx >= 140 * sx)
                return Core::failure(Core::CoreErrorCode::InvalidArgument, "Font does not fit the scroll fixture");
            // A cropped or empty reference must not pass by matching missing ink.
            for (usize i = 1; i < line_.caretX.size(); ++i)
            {
                const int begin = left_ + static_cast<int>(std::ceil(line_.caretX[i - 1] * sx));
                const int end = left_ + static_cast<int>(std::floor(line_.caretX[i] * sx));
                bool visible = false;
                for (int y = 0; y < static_cast<int>(height_) && !visible; ++y)
                    for (int x = begin; x < end; ++x)
                        if (redAt(frame, x, y) > 0) { visible = true; break; }
                if (!visible) return Core::failure(Core::CoreErrorCode::Internal, "Incomplete TextEdit reference");
            }
            reference_ = std::move(frame);
            return Core::success();
        }
        const bool focused = step_ <= std::size(Edits);
        const auto [selection, atEnd] = focused ? Edits[step_ - 1] : EditStep{};
        const int shift = atEnd ? left_ - endOrigin : 0;
        const float anchor = left_ - shift + line_.caretX[selection.anchorCodepoint] * sx;
        const float caret = left_ - shift + line_.caretX[selection.caretCodepoint] * sx;
        const float top = std::round((Top + line_.baseline) * sy) - line_.baseline * sy;
        const float bottom = top + Style.logicalSize * Style.lineHeightScale * sy;
        usize edges = 0, highlighted = 0, stroke = 0;
        int maxError = 0;
        for (int y = 0; y < static_cast<int>(height_); ++y)
        {
            const bool row = focused && y + .5F >= top && y + .5F < bottom;
            for (int x = 0; x < static_cast<int>(width_); ++x)
            {
                const bool inside = left_ <= x && x < right_;
                const float center = x + .5F;
                const bool cursor = inside && row && center >= caret && center < caret + 2 * sx;
                const bool selected = inside && row && !cursor && center >= std::min(anchor, caret) &&
                                      center < std::max(anchor, caret);
                const auto* pixel = frame.rgba8Pixels.data() + 4 * (static_cast<usize>(y) * width_ + x);
                const int r = std::to_integer<u8>(pixel[0]);
                const int g = std::to_integer<u8>(pixel[1]);
                const int b = std::to_integer<u8>(pixel[2]);
                // Red ink attenuates the green selection. An opaque blue caret
                // covers both layers. Everything outside the clip stays black.
                const int ink = inside && !cursor ? redAt(reference_, x + shift, y) : 0;
                const int error = std::abs(r - ink);
                maxError = std::max(maxError, error);
                if (error > (inside && !cursor && shift ? 1 : 0) ||
                    std::abs(g - (selected ? 255 - r : 0)) > (selected ? 1 : 0) || b != (cursor ? 255 : 0))
                    return Core::failure(Core::CoreErrorCode::Internal, std::format(
                        "Edit {} pixel ({},{}) RGB=({},{},{}) expected ink={} selected={} caret={} shift={}",
                        step_, x, y, r, g, b, ink, selected, cursor, shift));
                edges += r > 0 && r < 255;
                highlighted += g != 0;
                stroke += b != 0;
            }
        }
        const bool expectHighlight = focused && !selection.isCollapsed();
        if (!edges || (stroke != 0) != focused || (highlighted != 0) != expectHighlight)
            return Core::failure(Core::CoreErrorCode::Internal, "Missing or stale TextEdit layer");
        std::cout << "edit=" << step_ << " shift=" << shift << " edges=" << edges << " selection=" << highlighted
                  << " caret=" << stroke << " maxInkError=" << maxError << '\n';
        return Core::success();
    }

    static constexpr float Top = 12.0F, Inset = .375F;
    LineMetrics line_;
    UI::UINodeId edit_{};
    Frame reference_;
    int left_ = 0, right_ = 0;
};

class Application final : public IGameApplication {
  public:
    Application(LineMetrics line, bool edit) : line_(line), edit_(edit) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    {
        if (edit_) return std::unique_ptr<IGameState>{std::make_unique<EditState>(line_)};
        return std::unique_ptr<IGameState>{std::make_unique<SnapState>(line_.baseline)};
    }
  private:
    LineMetrics line_;
    bool edit_;
};

Core::Status run(bool edit)
{
    auto font = Desktop::resolveUiFontBytes();
    if (!font) return Core::failure(font.error());
    auto line = measureLine(*font);
    if (!line) return Core::failure(line.error());
    auto config = EngineConfig::Defaults();
    config.applicationName = "Tina SDK text snapping";
    config.primaryWindow.title = config.applicationName;
    config.primaryWindow.initialLogicalExtent = Window;
    config.primaryWindow.initiallyVisible = false;
    config.rendererApi = Render::RendererApi::Direct3D11;
    config.renderMsaaSamples = 0;
    auto host = Desktop::CreateEngine(config, {.uiFontBytes = font->bytes});
    if (!host) return Core::failure(host.error());
    Application application(*line, edit);
    auto exit = (*host)->run(application);
    if (!exit) return Core::failure(exit.error());
    if (*exit != RunExitReason::GameRequestedExitAfterCurrentFrame)
        return Core::failure(Core::CoreErrorCode::Internal, "Probe stopped before all captures");
    return Core::success();
}
} // namespace

int main(int argc, char** argv)
{
    if (argc > 2 || (argc == 2 && std::string_view(argv[1]) != "--edit"))
    {
        std::cerr << "Usage: tina_sdk_text_snap_probe [--edit]\n";
        return 2;
    }
    if (auto status = run(argc == 2); !status)
    {
        std::cerr << status.error().message << '\n';
        return 1;
    }
    return 0;
}
