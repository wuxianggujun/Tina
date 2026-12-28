#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/render/RenderDevice.hpp>
#include <tina/runtime/FrameTiming.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace Tina::EditorApp::WorkspaceInternal {

struct EditorFrameTimingStatistics final {
    Core::u64 sampleCount = 0;
    double totalSeconds = 0.0;
    double maximumSeconds = 0.0;
};

inline bool recordEditorFrameTiming(
    EditorFrameTimingStatistics& statistics, double frameSeconds) noexcept
{
    if (!(frameSeconds > 0.0) || !std::isfinite(frameSeconds)) {
        return false;
    }
    ++statistics.sampleCount;
    statistics.totalSeconds += frameSeconds;
    statistics.maximumSeconds =
        (std::max)(statistics.maximumSeconds, frameSeconds);
    return true;
}

// One workspace frame, completed when the next Runtime interval arrives.
// Import, source watch and the requested delay are nested in updateFrame.
struct EditorFrameWork final {
    std::optional<Core::u64> frameIndex{};
    double updateFrameSeconds = 0.0;
    double sourceImportSeconds = 0.0;
    double sourceWatchSeconds = 0.0;
    double delaySeconds = 0.0;
    double extractSceneSeconds = 0.0;
    double updateUiSeconds = 0.0;
    std::optional<Render::RenderFrameTiming> render{};
};

struct EditorFrameIntervalStatistics final {
    EditorFrameTimingStatistics intervals{};
    Core::u64 clampedFrames = 0;
    EditorFrameWork worstFrame{};

    void record(const FrameTiming& timing, const EditorFrameWork& previous) noexcept
    {
        const double seconds = timing.realDelta.count();
        const auto maximum = intervals.maximumSeconds;
        if (!recordEditorFrameTiming(intervals, seconds)) return;
        if (timing.rejectedRealDelta.count() > 0.0) ++clampedFrames;
        if (seconds > maximum) {
            // The initial interval has no preceding workspace frame. Never
            // borrow work across a gap in state dispatch or a skipped present.
            worstFrame = timing.frameIndex != 0 && previous.frameIndex == timing.frameIndex - 1
                ? previous : EditorFrameWork{};
            if (worstFrame.render && worstFrame.render->frameIndex != worstFrame.frameIndex) {
                worstFrame.render.reset();
            }
        }
    }
};

void writeFrameTimingStatistics(Core::JsonWriter& writer, std::string_view key,
                                const EditorFrameIntervalStatistics& statistics);

} // namespace Tina::EditorApp::WorkspaceInternal
