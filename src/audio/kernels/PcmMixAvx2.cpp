#include "PcmMixBatch.hpp"

#if defined(TINA_CPU_X64)
namespace Tina::Audio::Detail {
constinit const MixPcm Avx2Mixer = mixBatch<xsimd::avx2>;
} // namespace Tina::Audio::Detail
#endif
