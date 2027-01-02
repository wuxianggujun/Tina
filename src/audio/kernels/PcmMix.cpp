#include "PcmMixBatch.hpp"

namespace Tina::Audio::Detail {

MixPcm selectPcmMixer() noexcept
{
#if defined(TINA_CPU_BATCH)
    const auto backend = Core::Simd::backend();
#if defined(TINA_ENABLE_AVX2) && defined(TINA_CPU_X64)
    if (backend == Core::Simd::Backend::Avx2) return Avx2Mixer;
#endif
    if (backend != Core::Simd::Backend::Scalar) return mixBatch<Core::Simd::Detail::Baseline>;
#endif
    return mixScalar;
}

} // namespace Tina::Audio::Detail
