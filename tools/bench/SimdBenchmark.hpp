#pragma once

#include <tina/core/base/Types.hpp>
#include <iosfwd>
#include <string_view>

namespace Tina::Bench {

[[nodiscard]] constexpr bool isSimdWorkload(std::string_view id) noexcept
{
    return id == "simd_pcm_v1" || id == "simd_math_v1";
}

[[nodiscard]] int runSimdBenchmark(std::string_view id, u64 warmup, u64 samples, u64 seed,
                                   std::ostream& out, std::ostream& errors);

} // namespace Tina::Bench
