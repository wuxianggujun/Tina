#pragma once

#include "FiniteKernels.hpp"

#include <xsimd/xsimd.hpp>

namespace Tina::Core::Simd::Detail {

// Instantiate only for the ISA enabled in the current translation unit. PCM
// following a wire header is float-aligned but may straddle a vector boundary.
template <typename Arch>
[[nodiscard]] bool finiteBatch(const float* data, usize count) noexcept
{
    using Samples = xsimd::batch<float, Arch>;
    const xsimd::batch<u32, Arch> mask(ExponentMask);
    for (; count >= Samples::size; count -= Samples::size, data += Samples::size)
    {
        const auto bits = xsimd::bitwise_cast<u32>(Samples::load_unaligned(data));
        if (xsimd::any((bits & mask) == mask)) return false;
    }
    return finiteScalar(data, count);
}

} // namespace Tina::Core::Simd::Detail
