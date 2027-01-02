#include "SimdBenchmark.hpp"
#include "BenchmarkTiming.hpp"
#include <gtest/gtest.h>
#include <sstream>

namespace Tina::Bench {
TEST(BenchmarkTimingTest, MatchesSchemaOneRankForShortAndEmptySamples)
{
    const auto result = summarize({90, 10});
    EXPECT_EQ(result.p50, 90U);
    EXPECT_EQ(result.p95, 90U);
    EXPECT_EQ(result.p99, 90U);
    EXPECT_EQ(result.max, 90U);
    EXPECT_EQ(result.mean, 50.0);
    EXPECT_EQ(result.count, 2U);
    EXPECT_EQ(summarize({}).p99, 0U);
}

TEST(SimdBenchmarkTest, RejectsInvalidWorkloadsAndReportsSelectedBackend)
{
    std::ostringstream output, errors;
    EXPECT_EQ(runSimdBenchmark("unknown", 0, 1, 1, output, errors), 2);
    EXPECT_EQ(runSimdBenchmark("simd_pcm_v1", 0, 0, 1, output, errors), 2);
    EXPECT_TRUE(output.str().empty());
    EXPECT_EQ(runSimdBenchmark("simd_math_v1", 0, 1, 1, output, errors), 0);
    const auto json = output.str();
    for (const auto field : {"\"status\":\"ok\"", "\"backend\"", "matrix_palette", "sphere_visibility",
                             "\"p99\"", "\"checksum\""})
        EXPECT_NE(json.find(field), std::string::npos) << field;
    EXPECT_TRUE(errors.str().empty());
}
} // namespace Tina::Bench
