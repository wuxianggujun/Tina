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
constexpr std::string_view Document = "生命魔法背包装备";
constexpr std::u32string_view Original = U"生命魔法背包装备";
constexpr std::u32string_view SingleReference = U"生命魔法背包装备技能书";
constexpr std::u32string_view Reference = U"生命魔法背包装备技能书页";
static_assert(Reference.starts_with(SingleReference) && SingleReference.starts_with(Original));
// Exactly two full-width glyphs per row. The line stride and viewport edges
// project to whole pixels at all five scales, independent of baseline snapping.
constexpr u32 Columns = 2;
constexpr float WrapWidth = 24, RowHeight = 20;
static_assert(Columns * Advance <= WrapWidth && WrapWidth < (Columns + 1) * Advance);
enum class Mode { Drag, Ime, Multiline };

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

// The IME replaces 背包 at [4,6). Keep input independent of the expected
// composed line: cursor-only updates must move the caret even with identical bytes.
using Stage = P::TextCompositionStage;
enum class View { Wide, Selected, ShortPreview, Preview, Committed, Blurred };
struct ImeStep {
    std::optional<Stage> stage;
    std::string_view text;
    u32 cursor;
    View view;
    u32 caret, first;
};
constexpr ImeStep ImeSteps[]{
    {{}, {}, 0, View::Wide, 0, 0},
    {{}, {}, 0, View::Selected, 6, 2},
    {Stage::Started, "技", 1, View::ShortPreview, 5, 2},
    {Stage::Updated, "技能书", 1, View::Preview, 5, 2},
    {Stage::Updated, "技能书", 3, View::Preview, 7, 3},
    {Stage::Cancelled, {}, 0, View::Selected, 6, 2},
    {Stage::Started, "技能书", 2, View::Preview, 6, 2},
    {Stage::Updated, "技能书", 3, View::Preview, 7, 3},
    {Stage::Ended, "技能书", 0, View::Committed, 7, 3},
    {{}, {}, 0, View::Committed, 7, 3}, // No duplicate commit on an idle frame.
    {{}, {}, 0, View::Blurred, 0, 0},
};

// first is the document index at the top left. The original bottom rows are
// 背包 / 装备. At the end of the preview they are 书页 / 装备, with the
// insertion point on the downstream side of the wrap, just before 装.
constexpr ImeStep WrappedSteps[]{
    {{}, {}, 0, View::Wide, 0, 0},
    {{}, {}, 0, View::Selected, 6, 4},
    {Stage::Started, "技", 1, View::ShortPreview, 5, 4},
    {Stage::Updated, "技能书页", 1, View::Preview, 5, 4},
    {Stage::Updated, "技能书页", 2, View::Preview, 6, 4},
    {Stage::Updated, "技能书页", 3, View::Preview, 7, 4},
    {Stage::Updated, "技能书页", 4, View::Preview, 8, 6},
    {Stage::Updated, "技能书页", 1, View::Preview, 5, 4},
    {Stage::Updated, "技能书页", 4, View::Preview, 8, 6},
    {Stage::Cancelled, {}, 0, View::Selected, 6, 4},
    {Stage::Started, "技能书页", 3, View::Preview, 7, 4},
    {Stage::Updated, "技能书页", 4, View::Preview, 8, 6},
    {Stage::Ended, "技能书页", 0, View::Committed, 8, 6},
    {{}, {}, 0, View::Committed, 8, 6},
    {{}, {}, 0, View::Blurred, 8, 6}, // Keep vertical scroll after focus leaves.
};

struct Probe final : Core::IMonotonicClock {
    Mode mode = Mode::Drag;
    P::WindowMetricsSnapshot metrics{};
    std::optional<P::TextInputPlacement> placement;
    usize step = 0, checked = 0;

    bool ime() const noexcept { return mode != Mode::Drag; }
    bool wrapped() const noexcept { return mode == Mode::Multiline; }
    const ImeStep& imeStep() const { return wrapped() ? WrappedSteps[step] : ImeSteps[step]; }
    usize frameCount() const
    {
        if (!ime()) return std::size(Steps);
        return wrapped() ? std::size(WrappedSteps) : std::size(ImeSteps);
    }
    int elapsedMs() const noexcept { return ime() ? static_cast<int>(step) * 16 : Steps[step].ms; }
    Core::MonotonicTimePoint now() const noexcept override
    {
        return Core::MonotonicTimePoint{} + std::chrono::milliseconds{elapsedMs()};
    }
    Core::Error error(std::string_view reason) const
    {
        return Core::Error{Core::CoreErrorCode::Internal, std::format("{}px frame {} ({}ms): {}",
            metrics.framebufferExtent.width, step, elapsedMs(), reason)};
    }
};

class InputBackend final : public P::IPlatformBackend {
  public:
    InputBackend(Probe& probe, P::PlatformFrameBuilder builder) : probe_(probe), builder_(std::move(builder)) {}
    Core::Result<std::optional<P::WindowMetricsSnapshot>> initialPrimaryWindowMetrics() override
    {
        return probe_.metrics;
    }
    Core::Result<P::PlatformPollResult> pollFrame() override
    {
        if (next_ == probe_.frameCount()) return P::PlatformPollResult::Exit();
        const usize i = next_++;
        probe_.step = i;
        const auto& metrics = probe_.metrics;
        if (auto s = builder_.beginFrame({i + 1}); !s) return Core::failure(s.error());
        P::WindowInputSnapshot input{.window = metrics.window, .sourceMetricsRevision = metrics.revision};
        if (auto s = probe_.ime() ? appendIme(input, probe_.imeStep()) : appendPointer(input, i); !s)
            return Core::failure(s.error());
        auto frame = builder_.finishFrame();
        if (!frame) return Core::failure(frame.error());
        return P::PlatformPollResult::Continue(*frame);
    }
    Core::Status updateTextInputPlacement(std::optional<P::TextInputPlacement> placement) override
    {
        // Keep the latest value like a real backend. An unchanged hint can be reused.
        probe_.placement = placement;
        return Core::success();
    }
    Core::Status setPointerCaptureMode(P::PointerCaptureMode) override { return Core::success(); }
    P::IClipboard* clipboard() noexcept override { return nullptr; }
    P::IShellReveal* shellReveal() noexcept override { return nullptr; }
    P::ISoftKeyboard* softKeyboard() noexcept override { return nullptr; }
    void shutdown() noexcept override {}

  private:
    Core::Status appendIme(const P::WindowInputSnapshot& input, const ImeStep& step)
    {
        if (!builder_.setPrimaryWindowSnapshot(probe_.metrics, input)) return Core::failure(probe_.error("Bad snapshot"));
        if (!step.stage) return Core::success();
        // GLFW/IMM32 drains Ended and the actual commit as separate transitions in one frame.
        const bool commit = *step.stage == Stage::Ended;
        if (builder_.appendInputTransition(P::TextCompositionTransition{
                .window = input.window, .preeditUtf8 = commit ? std::string_view{} : step.text,
                .cursorCodepoint = step.cursor, .stage = *step.stage}) != P::FrameBatchAppendResult::Appended)
            return Core::failure(probe_.error("Composition rejected"));
        if (commit && builder_.appendInputTransition(P::TextInputTransition{
                .window = input.window, .committedUtf8 = step.text}) != P::FrameBatchAppendResult::Appended)
            return Core::failure(probe_.error("Commit rejected"));
        return Core::success();
    }
    Core::Status appendPointer(P::WindowInputSnapshot& input, usize i)
    {
        const auto& metrics = probe_.metrics;
        const auto& current = Steps[i];
        const auto& previous = Steps[i ? i - 1 : 0];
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
        return Core::success();
    }
    Probe& probe_;
    P::PlatformFrameBuilder builder_;
    usize next_ = 0;
};

class EditState final : public IGameState {
  public:
    explicit EditState(const Probe& probe) : probe_(probe) {}
    Core::Status onEnter(GameStateEnterContext& context) override
    {
        auto builder = context.primaryWindowUIRootBuilder();
        if (!builder) return Core::failure(builder.error());
        auto root = builder->createRoot();
        if (!root) return Core::failure(root.error());
        root_ = std::move(*root);
        auto ui = builder->treeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        const auto reference = probe_.wrapped() ? "生命魔法背包装备技能书页" : "生命魔法背包装备技能书";
        auto field = UI::makeTextEditElement(probe_.ime() ? reference : Document);
        field.contentAlignment = {};
        field.visual = {.boxPaint = UI::makeSolidBox(UI::rgb(0))};
        field.textStyle = Style;
        field.layout.margin = {.left = Left, .top = Top};
        field.layout.size.width = UI::UILayoutLength::Px(probe_.wrapped() ? 144 : 132);
        field.layout.size.height = UI::UILayoutLength::Px(probe_.wrapped() ? 2 * RowHeight : 32);
        if (probe_.wrapped())
        {
            field.textStyle->lineHeightScale = RowHeight / Advance;
            field.textEditMultiline = {.enabled = true, .wrapMode = UI::UITextEditWrapMode::SoftWrap,
                                       .maximumVisualLines = 5};
        }
        auto edit = ui->createElement(root_.rootNodeId(), field);
        if (!edit) return Core::failure(edit.error());
        edit_ = *edit;
        narrow_ = field.layout;
        narrow_.size.width = UI::UILayoutLength::Px(probe_.wrapped() ? WrapWidth : Visible * Advance + Stroke);
        return ui->setTextEditPaint(edit_, {.selectionBackgroundColor = UI::rgb(0x00FF00),
                                           .caretColor = UI::rgb(0x0000FF)});
    }
    Core::Status updateUI(UIUpdateContext& context) override
    {
        const usize i = probe_.step;
        if (!i) return Core::success();
        auto ui = context.primaryWindowUITreeUpdater(root_);
        if (!ui) return Core::failure(ui.error());
        if (i == 1)
        {
            if (auto s = ui->setLayoutStyle(edit_, narrow_); !s) return s;
            if (!probe_.ime()) return Core::success();
            if (auto s = ui->setText(edit_, Document); !s) return s;
            if (auto s = ui->requestFocus(edit_); !s) return s;
            if (auto s = ui->setTextSelection(edit_, {4, 6}); !s) return s;
        }
        if (probe_.ime())
        {
            const View view = probe_.imeStep().view;
            const bool committed = view == View::Committed || view == View::Blurred;
            const auto replacement = probe_.wrapped() ? "生命魔法技能书页装备" : "生命魔法技能书装备";
            const u32 end = probe_.wrapped() ? 8 : 7;
            auto text = ui->text(edit_);
            if (!text) return Core::failure(text.error());
            if (*text != (committed ? replacement : Document))
                return Core::failure(probe_.error("Incorrect committed document during IME input"));
            auto selection = ui->textSelection(edit_);
            if (!selection) return Core::failure(selection.error());
            if (*selection != (committed ? UI::UITextSelection{end, end} : UI::UITextSelection{4, 6}))
                return Core::failure(probe_.error("Incorrect document selection during IME input"));
            return view == View::Blurred ? ui->clearFocus() : Core::success();
        }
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

bool clippedToViewport(Render::UIDisplayListView list, const Render::UIDrawCommand& cmd,
                       const Render::UIPixelRect& viewport)
{
    if (cmd.clip)
    {
        const auto* clip = list.resolveClip(cmd.clip);
        return clip && *clip == viewport;
    }
    // The renderer elides redundant scissors for fully contained commands.
    const auto& b = cmd.bounds;
    return b.x >= viewport.x && b.y >= viewport.y &&
           i64{b.x} + b.width <= i64{viewport.x} + viewport.width &&
           i64{b.y} + b.height <= i64{viewport.y} + viewport.height;
}

class EditDevice final : public Render::IRenderDevice {
  public:
    explicit EditDevice(Probe& probe) : probe_(probe) {}
    Core::Result<Render::RenderFrameSubmission> submitFrame(const Render::RenderFrame& frame) override
    {
        const usize i = probe_.step;
        if (i != probe_.checked) return Core::failure(probe_.error("Skipped or repeated submission"));
        if (!i && probe_.placement) return Core::failure(probe_.error("Unexpected initial placement"));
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
                    return Core::failure(probe_.error("Expected distinct CJK reference glyphs"));
                glyphs_[index] = cmd.atlasUv;
                origins_[index++] = cmd.vertices->topLeft;
            }
            const auto reference = probe_.wrapped() ? Reference : probe_.ime() ? SingleReference : Original;
            if (index != reference.size())
                return Core::failure(probe_.error("Incomplete wide reference"));
        }
        else if (probe_.ime())
        {
            const auto& step = probe_.imeStep();
            std::u32string_view text = probe_.wrapped() ? U"生命魔法技能书页装备" : U"生命魔法技能书装备";
            if (step.view == View::Selected) text = Original;
            if (step.view == View::ShortPreview) text = U"生命魔法技装备";
            const u32 anchor = step.view == View::Selected ? 4 : step.caret;
            if (auto s = checkText(list, text, step.first, step.caret, anchor, step.view); !s)
                return Core::failure(s.error());
        }
        else if (i >= 2)
        {
            const auto& step = Steps[i];
            if (auto s = checkText(list, Original, step.first, step.caret, Anchor, View::Selected); !s)
                return Core::failure(s.error());
        }
        ++probe_.checked;
        return Render::RenderFrameSubmission::Submitted(stats_.submitted++);
    }
    Core::Status present() override { ++stats_.presented; return Core::success(); }
    Render::RenderStatistics statistics() const noexcept override { return stats_; }
    void shutdown() noexcept override {}

  private:
    Core::Status checkText(Render::UIDisplayListView list, std::u32string_view text,
                           u32 first, u32 caretIndex, u32 anchorIndex, View view)
    {
        const bool focused = view != View::Blurred;
        const bool preview = view == View::ShortPreview || view == View::Preview;
        const bool wrapped = probe_.wrapped();
        const float logical = wrapped ? Left : Left - first * Advance;
        const float height = wrapped ? RowHeight : Advance * Style.lineHeightScale;
        const auto offsetX = [=](usize slot) { return (wrapped ? slot % Columns : slot) * Advance; };
        const auto offsetY = [=](usize slot) {
            // Glyphs with overhang can be submitted from above the clip, too.
            return wrapped ? (static_cast<float>(slot / Columns) - first / Columns) * height : 0.F;
        };
        const auto& placement = probe_.placement;
        if (placement.has_value() != focused) return Core::failure(probe_.error("Missing or stale placement"));
        if (placement && (placement->window != probe_.metrics.window ||
            !nearPixel(placement->caret.x, logical + offsetX(caretIndex)) ||
            !nearPixel(placement->caret.y, Top + offsetY(caretIndex)) ||
            !nearPixel(placement->caret.width, Stroke) || !nearPixel(placement->caret.height, height)))
            return Core::failure(probe_.error("Incorrect logical text input placement"));

        const float scale = static_cast<float>(probe_.metrics.framebufferExtent.width) / probe_.metrics.logicalExtent.width;
        const float origin = std::round(logical * scale);
        const float shift = origin - std::round(Left * scale);
        const float caret = origin + offsetX(caretIndex) * scale;
        const float anchor = origin + offsetX(anchorIndex) * scale;
        // The selection covers 背包 to the end of its row. The caret starts the next row.
        const float selectionEnd = wrapped ? origin + Columns * Advance * scale : caret;
        const Render::UIPixelRect viewport{static_cast<i32>(Left * scale), static_cast<i32>(Top * scale),
            static_cast<u32>(WrapWidth * scale), static_cast<u32>(2 * RowHeight * scale)};
        std::array<bool, Reference.size()> seen{};
        std::optional<float> selectionY;
        bool cursor = false;
        for (const auto& cmd : list.commands())
        {
            constexpr Render::UIPremultipliedRgba8 green{0, 255, 0, 255}, blue{0, 0, 255, 255};
            if (wrapped && (cmd.kind == Render::UIDrawCommandKind::Glyph || cmd.color == green || cmd.color == blue) &&
                !clippedToViewport(list, cmd, viewport))
                return Core::failure(probe_.error("Incorrect wrapped text clip"));
            if (cmd.kind == Render::UIDrawCommandKind::Glyph)
            {
                const auto it = std::ranges::find(glyphs_, cmd.atlasUv);
                const auto index = static_cast<usize>(it - glyphs_.begin());
                if (it == glyphs_.end()) return Core::failure(probe_.error("Unrecognized glyph"));
                // A replacement can move the suffix as well as the viewport.
                const auto slot = text.find(Reference[index]);
                if (slot == text.npos || seen[slot] || !cmd.vertices || cursor ||
                    !nearPixel(cmd.vertices->topLeft.x, origins_[index].x + shift +
                        (offsetX(slot) - static_cast<float>(index) * Advance) * scale) ||
                    !nearPixel(cmd.vertices->topLeft.y, origins_[index].y + offsetY(slot) * scale))
                    return Core::failure(probe_.error("Glyph did not follow the scrolled run"));
                const bool inPreedit = preview && slot >= 4 && slot < text.size() - 2;
                constexpr Render::UIPremultipliedRgba8 body{255, 0, 0, 255};
                const bool tinted = cmd.color != body;
                if (probe_.ime() && (cmd.color.transparent() || tinted != inPreedit))
                    return Core::failure(probe_.error("Wrong preedit tint range"));
                seen[slot] = true;
            }
            else if (cmd.color == green)
            {
                if (selectionY || cursor || seen[first] || !cmd.vertices ||
                    !nearPixel(cmd.vertices->topLeft.x, std::min(anchor, selectionEnd)) ||
                    !nearPixel(cmd.vertices->topRight.x, std::max(anchor, selectionEnd)) ||
                    !nearPixel(cmd.vertices->bottomLeft.y, cmd.vertices->topLeft.y + height * scale))
                    return Core::failure(probe_.error("Selection did not follow the scrolled run"));
                selectionY = cmd.vertices->topLeft.y;
            }
            else if (cmd.color == blue)
            {
                if (cursor || !cmd.vertices || !nearPixel(cmd.vertices->topLeft.x, caret) ||
                    !nearPixel(cmd.vertices->topRight.x, caret + Stroke * scale))
                    return Core::failure(probe_.error("Caret did not follow the scrolled run"));
                // Only the row changes. The snapped baseline offset must stay constant.
                const float y = cmd.vertices->topLeft.y;
                const float top = y - offsetY(caretIndex) * scale;
                if (std::abs(top - Top * scale) > .501F || !nearPixel(cmd.vertices->bottomLeft.y, y + height * scale) ||
                    (selectionY && !nearPixel(*selectionY, top)) || (caretY_ && !nearPixel(top, *caretY_)))
                    return Core::failure(probe_.error("Incorrect caret or selection row geometry"));
                caretY_ = top;
                cursor = true;
            }
        }
        const usize end = std::min<usize>(text.size(), first + Visible);
        for (usize j = first; j < end; ++j)
            if (!seen[j]) return Core::failure(probe_.error("Missing visible glyph"));
        if (cursor != focused || selectionY.has_value() != (caretIndex != anchorIndex))
            return Core::failure(probe_.error("Missing or stale selection/caret"));
        return Core::success();
    }
    Probe& probe_;
    Render::RenderStatistics stats_{};
    // Retain values only. RenderFrame and its command and atlas views expire on return.
    std::array<Render::UIPixelRect, Reference.size()> glyphs_{};
    std::array<Render::UISubpixelPoint, Reference.size()> origins_{};
    std::optional<float> caretY_;
};

class Application final : public IGameApplication {
  public:
    explicit Application(const Probe& probe) : probe_(probe) {}
    Core::Result<std::unique_ptr<IGameState>> createInitialState(GameStartupContext&) override
    {
        return std::unique_ptr<IGameState>{std::make_unique<EditState>(probe_)};
    }
  private:
    const Probe& probe_;
};

Core::Status run(const Desktop::UiFontFile& font, u32 percent, Mode mode)
{
    auto pool = Core::GenerationPool<int, P::WindowRegistryTag>::Create(1);
    if (!pool) return Core::failure(pool.error());
    auto window = pool->tryEmplace(0);
    if (!window) return Core::failure(window.error());
    Probe probe;
    probe.mode = mode;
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
                return std::unique_ptr<P::IPlatformBackend>{std::make_unique<InputBackend>(probe, std::move(*builder))};
            },
            .createRenderDevice = [&](const Render::RenderDeviceCreateParams&)
                -> Core::Result<std::unique_ptr<Render::IRenderDevice>> {
                return std::unique_ptr<Render::IRenderDevice>{std::make_unique<EditDevice>(probe)};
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
    if (*exit != RunExitReason::PrimaryWindowRequestedClose || probe.checked != probe.frameCount())
        return Core::failure(probe.error("Incomplete input sequence"));
    std::cout << "scale=" << percent << "% frames=" << probe.checked
              << (probe.wrapped() ? " wrappedImeFrames=" : probe.ime() ? " imeFrames=" : " dragFrames=")
              << probe.checked - (probe.ime() ? 1 : 2) << '\n';
    return Core::success();
}
} // namespace

int main(int argc, char** argv)
{
    Mode mode = Mode::Drag;
    if (argc == 2 && std::string_view{argv[1]} == "--ime") mode = Mode::Ime;
    else if (argc == 2 && std::string_view{argv[1]} == "--ime-multiline") mode = Mode::Multiline;
    else if (argc != 1)
    {
        std::cerr << "Usage: tina_sdk_text_drag_probe [--ime|--ime-multiline]\n";
        return 1;
    }
    auto font = Desktop::resolveUiFontBytes();
    if (!font || !font->bytes)
    {
        std::cerr << (font ? "Set TINA_UI_FONT_PATH to Source Han Sans SC" : font.error().message) << '\n';
        return 1;
    }
    for (const u32 percent : {100U, 125U, 150U, 175U, 200U})
    {
        if (auto status = run(*font, percent, mode); !status)
        {
            std::cerr << status.error().message << '\n';
            return 1;
        }
    }
    return 0;
}
