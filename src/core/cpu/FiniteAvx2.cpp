#include "CpuTarget.hpp"

#if defined(TINA_CPU_X64)
#include "FiniteBatch.hpp"

namespace Tina::Core::Simd::Detail {

// Only this translation unit is compiled with AVX2. Keep the boundary intact
// under link-time optimization and avoid any pre-main code in this file.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
bool finiteAvx2(const float* data, usize count) noexcept
{
    return finiteBatch<xsimd::avx2>(data, count);
}

} // namespace Tina::Core::Simd::Detail
#endif
