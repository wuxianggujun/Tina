#include <tina/core/cpu/Simd.hpp>

#include "CpuTarget.hpp"
#include "FiniteKernels.hpp"

#if defined(TINA_ENABLE_CPU_SIMD) && (defined(TINA_CPU_X64) || defined(TINA_CPU_ARM64_NEON) || defined(TINA_CPU_WASM_SIMD128))
#include "FiniteBatch.hpp"
#endif

#include <bit>
#include <limits>

namespace Tina::Core::Simd {
namespace Detail {

bool finiteScalar(const float* data, usize count) noexcept
{
    static_assert(sizeof(float) == sizeof(u32) && std::numeric_limits<float>::is_iec559);
    for (; count != 0; --count, ++data)
    {
        if ((std::bit_cast<u32>(*data) & ExponentMask) == ExponentMask) return false;
    }
    return true;
}

FiniteKernel selectFiniteKernel([[maybe_unused]] const CpuFeatures& available) noexcept
{
#if defined(TINA_ENABLE_CPU_SIMD) && defined(TINA_CPU_X64)
#if defined(TINA_ENABLE_AVX2)
    if (available.avx && available.avx2) return {Backend::Avx2, finiteAvx2};
#endif
    if (available.sse2) return {Backend::Sse2, finiteBatch<xsimd::sse2>};
#elif defined(TINA_ENABLE_CPU_SIMD) && defined(TINA_CPU_ARM64_NEON)
    if (available.neon) return {Backend::Neon, finiteBatch<xsimd::neon64>};
#elif defined(TINA_ENABLE_CPU_SIMD) && defined(TINA_CPU_WASM_SIMD128)
    if (available.wasmSimd128) return {Backend::WasmSimd128, finiteBatch<xsimd::wasm>};
#endif
    return {Backend::Scalar, finiteScalar};
}

} // namespace Detail

static const Detail::FiniteKernel& finiteKernel() noexcept
{
    static const auto kernel = Detail::selectFiniteKernel(cpuFeatures());
    return kernel;
}

Backend backend() noexcept
{
    return finiteKernel().backend;
}

bool allFinite(std::span<const float> values) noexcept
{
    return finiteKernel().check(values.data(), values.size());
}

} // namespace Tina::Core::Simd
