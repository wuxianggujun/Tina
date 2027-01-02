#pragma once

#include "PcmMix.hpp"
#include "../../core/cpu/BatchTarget.hpp"

#include <array>

namespace Tina::Audio::Detail {

inline void mixScalar(float* output, const float* input, usize samples,
                      float gain, float left, float right) noexcept
{
    for (usize i = 0; i < samples; ++i)
        output[i] += input[i] * gain * ((i & 1U) == 0 ? left : right);
}

#if defined(TINA_CPU_BATCH)
template<class Arch>
void mixBatch(float* output, const float* input, usize samples,
              float gain, float left, float right) noexcept
{
    using V = xsimd::batch<float, Arch>;
    static_assert(V::size % 2 == 0);
    std::array<float, V::size> pan;
    for (usize i = 0; i < V::size; i += 2)
    {
        pan[i] = left;
        pan[i + 1] = right;
    }
    const V balance = V::load_unaligned(pan.data());
    const V level(gain);
    for (; samples >= V::size; samples -= V::size, input += V::size, output += V::size)
    {
        const V mixed = V::load_unaligned(output) + V::load_unaligned(input) * level * balance;
        mixed.store_unaligned(output);
    }
    mixScalar(output, input, samples, gain, left, right);
}
#endif

#if defined(TINA_ENABLE_AVX2) && defined(TINA_CPU_X64)
extern const MixPcm Avx2Mixer;
#endif

} // namespace Tina::Audio::Detail
