#include "BatchKernels.hpp"

#if defined(TINA_CPU_X64)
namespace Tina::Math::Detail {
// Data-only dispatch table. No AVX instructions may execute at startup.
constinit const Kernels Avx2Kernels = makeKernels<xsimd::batch<float, xsimd::avx2>, xsimd::batch<double, xsimd::avx2>>();
} // namespace Tina::Math::Detail
#endif
