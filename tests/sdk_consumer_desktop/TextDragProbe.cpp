#include <tina/core/id/GenerationPool.hpp>
#include <tina/desktop/UiFontFile.hpp>
#include <tina/runtime/EngineHost.hpp>
#include <tina/runtime/GameApplication.hpp>
#include <tina/runtime/spi/EngineCompositionFactories.hpp>
#include <tina/task/disabled/DisabledTaskSystemFactory.hpp>
#include <tina/ui/UI.hpp>
#include <tina/ui/text/FreeTypeTextRasterizerFactory.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace {
using namespace Tina;
namespace P = Platform;
constexpr float Left = 12, Top = 12, Advance = 11.875F, Stroke = 2;
constexpr u32 Anchor = 3, Visible = 4;
constexpr float Start = Left + Anchor * Advance, Right = 148, Back = 4, Inside = Left + Advance;
constexpr UI::UITextStyle Style{.logicalSize = Advance, .color = UI::rgb(0xFF0000),
                                .pixelSnap = UI::UITextPixelSnap::RunOrigin};

// Absolute times on the UI clock. Unchanged positions emit no move event.
// caret and first are the expected insertion point and first visible character
// AFTER publication. Only x and held drive the platform backend.
struct Step {
    int ms;
    float x;
    bool held;
    u32 caret, first;
};
constexpr Step Steps[]{
    {0, Start, false, 0, 0}, // Wide reference with eight distinct glyphs.
    {1, Start, false, 0, 0}, // Publish the narrow hit box before pressing.
    {2, Start, true, 3, 0},
    {10, Right, true, 4, 0}, {59, Right, true, 4, 0}, {60, Right, true, 5, 1},
    {110, Right, true, 6, 2}, {160, Right, true, 7, 3},
    {205, Back, true, 3, 3}, // Reversing after 45 ms restarts the interval.
    {254, Back, true, 3, 3}, {255, Back, true, 2, 2}, {305, Back, true, 1, 1},
    {355, Back, true, 0, 0}, {405, Back, true, 0, 0},
    {410, Right, true, 4, 0}, {460, Right, true, 5, 1}, {510, Right, true, 6, 2},
    {520, Inside, true, 3, 2}, {620, Inside, true, 3, 2}, // Hit the scrolled text.
    {630, Right, true, 6, 2}, {680, Right, true, 7, 3},
    {690, Right, false, 7, 3}, {790, Right, false, 7, 3}, {800, Back, false, 7, 3},
};

struct Probe final : Core::IMonotonicClock {
    P::WindowMetricsSnapshot metrics{};
    std::optional<P::TextInputPlacement> placement;
    usize step = 0, checked = 0;

    Core::MonotonicTimePoint now() const noexcept override
    {
        return Core::MonotonicTimePoint{} + std::chrono::milliseconds{Steps[step].ms};
    }
    Core::Error error(std::string_view reason) const
    {
        return Core::Error{Core::CoreErrorCode::Internal, std::format("{}px frame {} ({}ms): {}",
            metrics.framebufferExtent.width, step, Steps[step].ms, reason)};
    }
};

class PointerBackend final : public P::IPlatformBackend {
  public:
    PointerBackend(Probe& probe, P::PlatformFrameBuilder builder) : probe_(probe), builder_(std::move(builder)) {}
    Core::Result<std::optional<P::WindowMetricsSnapshot>> initialPrimaryWindowMetrics() override
    {
        return probe_.metrics;
    }
    Core::Result<P::PlatformPollResult> pollFrame() override
    {
        if (next_ == std::size(Steps)) return P::PlatformPollResult::Exit();
        const usize i = next_++;
        probe_.step = i;
        const auto& current = Steps[i];
        const auto& previous = Steps[i ? i - 1 : 0];
        const auto& metrics = probe_.metrics;
        if (auto s = builder_.beginFrame({i + 1}); !s) return Core::failure(s.error());
        P::WindowInputSnapshot input{.window = metrics.window, .sourceMetricsRevision = metrics.revision};
        auto& mouse = input.pointers[P::PrimaryPointerId];
        mouse.logicalX = current.x;
        mouse.logicalY = Top + 6;
        mouse.accumulatedDeltaX = current.x - previous.x;
        mouse.heldButtons.set(static_cast<usize>(P::PointerButton::Primary), current.held);
        if (!builder_.setPrimaryWindowSnapshot(metrics, input)) return Core::failure(probe_.error("Bad snapshot"));
        if (current.x != previous.x && builder_.appendInputTransition(P::PointerMoveTransition{
                .window = metrics.window, .logicalX = current.x, .logicalY = mouse.logicalY,
                .deltaX = mouse.accumulatedDeltaX}) != P::FrameBatchAppendResult::Appended)
            return Core::failure(probe_.error("Move rejected"));
        if (current.held != previous.held && builder_.appendInputTransition(P::PointerButtonTransition{
                .window = metrics.window, .state = current.held ? P::DigitalTransition::Down : P::DigitalTransition::Up,
                .logicalX = current.x, .logicalY = mouse.logicalY}) != P::FrameBatchAppendResult::Appended)
            return Core::failure(probe_.error("Button transition rejected"));
        auto frame = builder_.finishFrame();
        if (!frame) return Core::failure(frame.error());
        return P::PlatformPollResult::Continue(*frame);
    }
    Core::Status updateTextInputPlacement(std::optional<P::TextInputPlacement> placement) override
    {
        probe_.placement = placement;
        return Core::success();
    }
    Core::Status setPointerCaptureMode(P::PointerCaptureMode) override { return Core::success(); }
    P::IClipboard* clipboard() noexcept override { return nullptr; }
    P::IShellReveal* shellReveal() noexcept override { return nullptr; }
    P::ISoftKeyboard* softKeyboard() noexcept override { return nullptr; }
    void shutdown() noexcept override {}
  private:
    Probe& probe_;
    P::PlatformFrameBuilder builder_;
    usize next_ = 0;
};

class DragState final : public IGameState {
  public:
    explicit DragState(const Probe& probe) : probe_(probe) {}
    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto ui = builder->treeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        auto field = UI::makeTextEditElement("生命魔法背包装备");
        field.contentAlignment = {};
        field.visual = {.boxPaint = UI::makeSolidBox(UI::rgb(0))};
        field.textStyle = Style;
        field.layout.margin = {.left = Left, .top = Top};
        field.layout.size.width = UI::UILayoutLength::Px(132);
        field.layout.size.height = UI::UILayoutLength::Px(32);
        auto edit = ui->createElement(root_.rootNodeId(), field);
        if (!edit) return Core::failure(edit.error());
        edit_ = *edit;
        narrow_ = field.layout;
        narrow_.size.width = UI::UILayoutLength::Px(Visible * Advance + Stroke);
        return ui->setTextEditPaint(edit_, {.selectionBackgroundColor = UI::rgb(0x00FF00),
                                           .caretColor = UI::rgb(0x0000FF)});
    }
    Core::Status updateUI(UIUpdateContext& context) override
    {
        const usize i = probe_.step;
        if (!i) return Core::success();
        auto ui = context.primaryWindowUITreeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        if (i == 1) return ui->setLayoutStyle(edit_, narrow_);
        // Input has been routed. Stationary auto-scroll runs later, during commit.
        auto selection = ui->textSelection(edit_);
        if (!selection) return Core::failure(selection.error());
        const bool routed = Steps[i].held && (!Steps[i - 1].held || Steps[i].x != Steps[i - 1].x);
        const u32 expected = Steps[routed ? i : i - 1].caret;
        if (*selection != UI::UITextSelection{Anchor, expected})
            return Core::failure(probe_.error(std::format("Selection ({},{}) expected ({},{})",
                selection->anchorCodepoint, selection->caretCodepoint, Anchor, expected)));
        return Core::success();
    }
  private:
    const Probe& probe_;
    UI::UIRootOwner root_;
    UI::UINodeId edit_{};
    UI::UILayoutStyle narrow_{};
};

bool nearPixel(double a, double b) { return std::abs(a - b) < .001; }

class DragDevice final : public Render::IRenderDevice {
  public:
    explicit DragDevice(Probe& probe) : probe_(probe) {}
    Core::Result<Render::RenderFrameSubmission> submitFrame(const Render::RenderFrame& frame) override
    {
        const usize i = probe_.step;
        if (i != probe_.checked) return Core::failure(probe_.error("Skipped or repeated submission"));
        const auto list = frame.primaryWindowUIDisplayList;
        if (!i)
        {
            if (!frame.primaryWindowUIGlyphAtlas || frame.primaryWindowUIGlyphAtlas->pixels.empty())
                return Core::failure(probe_.error("Missing outline font atlas"));
            usize index = 0;
            for (const auto& cmd : list.commands())
            {
                if (cmd.kind != Render::UIDrawCommandKind::Glyph) continue;
                if (index == glyphs_.size() || !cmd.vertices || cmd.atlasUv.empty() ||
                    std::ranges::find(glyphs_, cmd.atlasUv) != glyphs_.end())
                    return Core::failure(probe_.error("Expected eight distinct CJK glyphs"));
                glyphs_[index] = cmd.atlasUv;
                origins_[index++] = cmd.vertices->topLeft;
            }
            if (index != glyphs_.size()) return Core::failure(probe_.error("Incomplete wide reference"));
        }
        else if (i >= 2)
        {
            if (auto s = checkDrag(list); !s) return Core::failure(s.error());
        }
        ++probe_.checked;
        return Render::RenderFrameSubmission::Submitted(stats_.submitted++);
    }
    Core::Status present() override { ++stats_.presented; return Core::success(); }
    Render::RenderStatistics statistics() const noexcept override { return stats_; }
    void shutdown() noexcept override {}

  private:
    Core::Status checkDrag(Render::UIDisplayListView list) const
    {
        const auto& step = Steps[probe_.step];
        const float logical = Left - step.first * Advance;
        const auto& placement = probe_.placement;
        if (!placement || placement->window != probe_.metrics.window ||
            !nearPixel(placement->caret.x, logical + step.caret * Advance) || !nearPixel(placement->caret.y, Top) ||
            !nearPixel(placement->caret.width, Stroke) || !nearPixel(placement->caret.height, Advance * Style.lineHeightScale))
            return Core::failure(probe_.error("Incorrect logical text input placement"));

        const float scale = static_cast<float>(probe_.metrics.framebufferExtent.width) / probe_.metrics.logicalExtent.width;
        const float origin = std::round(logical * scale);
        const float shift = origin - std::round(Left * scale);
        const float caret = origin + step.caret * Advance * scale;
        const float anchor = origin + Anchor * Advance * scale;
        std::array<bool, 8> seen{};
        bool selected = false, cursor = false;
        for (const auto& cmd : list.commands())
        {
            if (cmd.kind == Render::UIDrawCommandKind::Glyph)
            {
                const auto it = std::ranges::find(glyphs_, cmd.atlasUv);
                const auto index = static_cast<usize>(it - glyphs_.begin());
                if (it == glyphs_.end() || seen[index] || !cmd.vertices || cursor ||
                    !nearPixel(cmd.vertices->topLeft.x, origins_[index].x + shift) ||
                    !nearPixel(cmd.vertices->topLeft.y, origins_[index].y))
                    return Core::failure(probe_.error("Glyph did not follow the scrolled run"));
                seen[index] = true;
            }
            else if (cmd.color == Render::UIPremultipliedRgba8{0, 255, 0, 255})
            {
                if (selected || cursor || seen[step.first] || !cmd.vertices ||
                    !nearPixel(cmd.vertices->topLeft.x, std::min(anchor, caret)) ||
                    !nearPixel(cmd.vertices->topRight.x, std::max(anchor, caret)))
                    return Core::failure(probe_.error("Selection did not follow the scrolled run"));
                selected = true;
            }
            else if (cmd.color == Render::UIPremultipliedRgba8{0, 0, 255, 255})
            {
                if (cursor || !cmd.vertices || !nearPixel(cmd.vertices->topLeft.x, caret) ||
                    !nearPixel(cmd.vertices->topRight.x, caret + Stroke * scale))
                    return Core::failure(probe_.error("Caret did not follow the scrolled run"));
                cursor = true;
            }
        }
        for (u32 j = step.first; j < step.first + Visible; ++j)
            if (!seen[j]) return Core::failure(probe_.error("Missing visible glyph"));
        if (!cursor || selected != (step.caret != Anchor))
            return Core::failure(probe_.error("Missing or stale selection/caret"));
        return Core::success();
    }
    Probe& probe_;
    Render::RenderStatistics stats_{};
    // Retain values only. RenderFrame and its command and atlas views expire on return.
    std::array<Render::UIPixelRect, 8> glyphs_{};
    std::array<Render::UISubpixelPoint, 8> origins_{};
};

class Application final : public IGameApplication {
  public:
    explicit Application(const Probe& probe) : probe_(probe) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    {
        return std::unique_ptr<IGameState>{std::make_unique<DragState>(probe_)};
    }
  private:
    const Probe& probe_;
};

Core::Status run(const Desktop::UiFontFile& font, u32 percent)
{
    auto pool = Core::GenerationPool<int, P::WindowRegistryTag>::Create(1);
    if (!pool) return Core::failure(pool.error());
    auto window = pool->tryEmplace(0);
    if (!window) return Core::failure(window.error());
    Probe probe;
    probe.metrics = {.window = *window, .logicalExtent = {160, 64},
                     .framebufferExtent = {160 * percent / 100, 64 * percent / 100},
                     .contentScale = {percent / 100.F, percent / 100.F},
                     .revision = 1, .focused = true, .visible = true};
    auto config = EngineConfig::Defaults();
    config.primaryWindow.initialLogicalExtent = probe.metrics.logicalExtent;
    auto host = EngineHost::Create(config, {
        .createMonotonicClock = []() -> Core::Result<std::unique_ptr<Core::IMonotonicClock>> {
            return std::unique_ptr<Core::IMonotonicClock>{std::make_unique<Core::SteadyMonotonicClock>()};
        },
        .createTaskSystem = Task::createDisabledTaskSystem,
        .platformRender = IndependentPlatformRenderFactories{
            .createPlatformBackend = [&](const P::PlatformBackendCreateParams& params)
                -> Core::Result<std::unique_ptr<P::IPlatformBackend>> {
                auto builder = P::PlatformFrameBuilder::Create(params.frameCapacities);
                if (!builder) return Core::failure(builder.error());
                return std::unique_ptr<P::IPlatformBackend>{std::make_unique<PointerBackend>(probe, std::move(*builder))};
            },
            .createRenderDevice = [&](const Render::RenderDeviceCreateParams&)
                -> Core::Result<std::unique_ptr<Render::IRenderDevice>> {
                return std::unique_ptr<Render::IRenderDevice>{std::make_unique<DragDevice>(probe)};
            },
        },
        .createPrimaryWindowUIContext = [&](P::WindowId owner, const UI::UIContextCapacityConfig& capacities,
                                             std::pmr::memory_resource& resource) -> Core::Result<std::unique_ptr<UI::UIContext>> {
            auto rasterizer = UI::createFreeTypeTextRasterizer({}, resource);
            if (!rasterizer) return Core::failure(rasterizer.error());
            auto ui = UI::UIContext::Create(owner, capacities, std::move(*rasterizer), resource);
            if (!ui) return Core::failure(ui.error());
            if (auto s = (*ui)->text().openTextFont(*font.bytes); !s) return Core::failure(s.error());
            if (auto s = (*ui)->motion().setMotionClock(&probe); !s) return Core::failure(s.error());
            return std::move(*ui);
        },
    });
    if (!host) return Core::failure(host.error());
    Application application(probe);
    auto exit = (*host)->run(application);
    if (!exit) return Core::failure(exit.error());
    if (*exit != RunExitReason::PrimaryWindowRequestedClose || probe.checked != std::size(Steps))
        return Core::failure(probe.error("Incomplete pointer sequence"));
    std::cout << "scale=" << percent << "% frames=" << probe.checked << " dragFrames=" << probe.checked - 2 << '\n';
    return Core::success();
}
} // namespace

int main()
{
    auto font = Desktop::resolveUiFontBytes();
    if (!font || !font->bytes)
    {
        std::cerr << (font ? "Set TINA_UI_FONT_PATH to Source Han Sans SC" : font.error().message) << '\n';
        return 1;
    }
    for (const u32 percent : {100U, 125U, 150U, 175U, 200U})
    {
        if (auto status = run(*font, percent); !status)
        {
            std::cerr << status.error().message << '\n';
            return 1;
        }
    }
    return 0;
}
