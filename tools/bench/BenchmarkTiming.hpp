#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/text/JsonWriter.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace Tina::Bench {

struct TimingSummary final {
    u64 p50 = 0;
    u64 p95 = 0;
    u64 p99 = 0;
    u64 max = 0;
    double mean = 0.0;
    usize count = 0;
};

// All schema v1 workloads round the rank to the nearest observed sample.
[[nodiscard]] inline TimingSummary summarize(std::vector<u64> samples)
{
    TimingSummary summary{.count = samples.size()};
    if (samples.empty()) return summary;

    std::sort(samples.begin(), samples.end());
    const auto nearestRank = [&](double quantile) {
        const auto last = samples.size() - 1;
        const auto index = static_cast<usize>(std::llround(quantile * static_cast<double>(last)));
        return samples[(std::min)(index, last)];
    };
    summary.p50 = nearestRank(0.50);
    summary.p95 = nearestRank(0.95);
    summary.p99 = nearestRank(0.99);
    summary.max = samples.back();
    long double sum = 0.0L;
    for (const u64 sample : samples) sum += static_cast<long double>(sample);
    summary.mean = static_cast<double>(sum / static_cast<long double>(samples.size()));
    return summary;
}

inline void writeTimingSummary(Core::JsonWriter& writer, const TimingSummary& summary,
                               std::optional<u64> wall = std::nullopt)
{
    writer.member("p50", summary.p50);
    writer.member("p95", summary.p95);
    writer.member("p99", summary.p99);
    writer.member("max", summary.max);
    writer.member("mean", summary.mean);
    writer.member("count", summary.count);
    if (wall) writer.member("wall", *wall);
}

} // namespace Tina::Bench
