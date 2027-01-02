#pragma once

#include <tina/core/cpu/CpuFeatures.hpp>
#include <tina/core/cpu/Simd.hpp>

namespace Tina::Core::Simd::Detail {

// IEEE binary32 NaNs and infinities are exactly the values with all exponent
// bits set. No floating-point comparisons, even for signaling NaNs.
inline constexpr u32 ExponentMask = 0x7F80'0000U;

struct FiniteKernel final {
    Backend backend;
    bool (*check)(const float*, usize) noexcept;
};

[[nodiscard]] FiniteKernel selectFiniteKernel(const CpuFeatures& available) noexcept;
[[nodiscard]] bool finiteScalar(const float* data, usize count) noexcept;
[[nodiscard]] bool finiteAvx2(const float* data, usize count) noexcept;

} // namespace Tina::Core::Simd::Detail
