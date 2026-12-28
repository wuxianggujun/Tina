#include "EditorFrameProfile.hpp"

#include <tina/core/text/JsonDocument.hpp>
#include <tina/core/time/FixedStepAccumulator.hpp>

#include <gtest/gtest.h>

#include <limits>
#include <sstream>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

Core::JsonValue report(const EditorFrameIntervalStatistics& statistics)
{
    std::ostringstream stream;
    Core::JsonWriter writer(stream);
    writer.beginObject();
    writeFrameTimingStatistics(writer, "during", statistics);
    writer.endObject();
    EXPECT_TRUE(writer.balanced());
    EXPECT_FALSE(writer.failed());
    return Core::JsonDocument::parse(stream.str()).value().root().member("during").value();
}

TEST(EditorFrameProfileTests, ReportsRealTimeAcrossClampingSlowMotionAndPause)
{
    auto clock = Core::FixedStepAccumulator::Create({}).value();
    EditorFrameIntervalStatistics statistics{};
    const auto sample = [&](double seconds, double scale, const EditorFrameWork& work) {
        const auto plan = clock.advance(Core::Duration{seconds}, scale).value();
        statistics.record({.realDelta = plan.realDelta, .acceptedRealDelta = plan.acceptedRealDelta,
                           .rejectedRealDelta = plan.rejectedRealDelta, .updateDelta = plan.updateDelta,
                           .frameIndex = *work.frameIndex + 1}, work);
        return plan.updateDelta.count();
    };
    EXPECT_DOUBLE_EQ(sample(0.517, 1.0, {.frameIndex = 0, .updateFrameSeconds = 0.300,
        .sourceImportSeconds = 0.007, .sourceWatchSeconds = 0.002, .delaySeconds = 0.280,
        .extractSceneSeconds = 0.003, .updateUiSeconds = 0.030,
        .render = Render::RenderFrameTiming{.frameIndex = 0, .presentMilliseconds = 14.5}}), 0.25);
    EXPECT_DOUBLE_EQ(sample(0.020, 0.5, {.frameIndex = 1}), 0.010);
    EXPECT_DOUBLE_EQ(sample(0.015, 0.0, {.frameIndex = 2}), 0.0);

    const auto summary = report(statistics);
    EXPECT_EQ(summary.member("samples").value().asUnsignedInteger().value(), 3U);
    EXPECT_EQ(summary.member("clampedFrames").value().asUnsignedInteger().value(), 1U);
    EXPECT_DOUBLE_EQ(summary.member("worstFrameMilliseconds").value().asNumber().value(), 517.0);
    EXPECT_DOUBLE_EQ(summary.member("averageFrameMilliseconds").value().asNumber().value(), 184.0);
    EXPECT_DOUBLE_EQ(summary.member("averageFramesPerSecond").value().asNumber().value(), 3.0 / 0.552);
    const auto frame = summary.member("worstFrame").value();
    EXPECT_EQ(frame.member("frameIndex").value().asUnsignedInteger().value(), 0U);
    EXPECT_DOUBLE_EQ(frame.member("updateFrameMilliseconds").value().asNumber().value(), 300.0);
    EXPECT_DOUBLE_EQ(frame.member("sourceImportMilliseconds").value().asNumber().value(), 7.0);
    EXPECT_DOUBLE_EQ(frame.member("sourceWatchMilliseconds").value().asNumber().value(), 2.0);
    EXPECT_DOUBLE_EQ(frame.member("delayMilliseconds").value().asNumber().value(), 280.0);
    EXPECT_DOUBLE_EQ(frame.member("extractSceneMilliseconds").value().asNumber().value(), 3.0);
    EXPECT_DOUBLE_EQ(frame.member("updateUiMilliseconds").value().asNumber().value(), 30.0);
    const auto render = frame.member("render").value();
    EXPECT_DOUBLE_EQ(render.member("presentMilliseconds").value().asNumber().value(), 14.5);
}

TEST(EditorFrameProfileTests, NeverAttachesWorkOrPresentationFromAnotherFrame)
{
    EditorFrameIntervalStatistics statistics{};
    statistics.record({.realDelta = Core::Duration{0.01}}, {});
    EXPECT_TRUE(report(statistics).member("worstFrame").value().isNull());
    statistics.record({.realDelta = Core::Duration{0.02}, .frameIndex = 3},
                      {.frameIndex = 2, .render = Render::RenderFrameTiming{.frameIndex = 1}});
    const auto skipped = report(statistics).member("worstFrame").value();
    EXPECT_EQ(skipped.member("frameIndex").value().asUnsignedInteger().value(), 2U);
    EXPECT_TRUE(skipped.member("render").value().isNull());
    statistics.record({.realDelta = Core::Duration{0.03}, .frameIndex = 6}, {.frameIndex = 3});
    EXPECT_TRUE(report(statistics).member("worstFrame").value().isNull());
    EXPECT_DOUBLE_EQ(statistics.intervals.maximumSeconds, 0.03);
}

TEST(EditorFrameProfileTests, IgnoresInvalidIntervalsAndKeepsFirstEqualPeak)
{
    EditorFrameIntervalStatistics statistics{};
    for (double invalid : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity()}) {
        statistics.record({.realDelta = Core::Duration{invalid}, .rejectedRealDelta = Core::Duration{0.1}}, {});
    }
    EXPECT_EQ(statistics.intervals.sampleCount, 0U);
    EXPECT_EQ(statistics.clampedFrames, 0U);
    statistics.record({.realDelta = Core::Duration{0.04}, .frameIndex = 2}, {.frameIndex = 1});
    statistics.record({.realDelta = Core::Duration{0.04}, .frameIndex = 3}, {.frameIndex = 2});
    EXPECT_EQ(statistics.intervals.sampleCount, 2U);
    EXPECT_EQ(statistics.worstFrame.frameIndex, 1U);
}

} // namespace
} // namespace Tina::EditorApp::WorkspaceInternal
