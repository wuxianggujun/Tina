#include <tina/core/cpu/CpuFeatures.hpp>

#include "CpuTarget.hpp"

#if defined(TINA_CPU_X64) || defined(TINA_CPU_ARM64_NEON)
#include <xsimd/config/xsimd_cpu_features.hpp>
#endif

namespace Tina::Core {
namespace {

[[nodiscard]] CpuFeatures detectCpuFeatures() noexcept
{
    CpuFeatures result{.architecture = CurrentArchitecture};
#if defined(TINA_CPU_X64)
    static_assert(CurrentArchitecture == Architecture::X64);
    // SSE2 is part of the x86_64 ABI; do not turn an unavailable XCR0 probe
    // into a false negative for the architecture's mandatory baseline.
    result.sse2 = true;
    // The xsimd probe lazily caches CPUID leaves and checks OSXSAVE/XCR0.
    // Keep its mutable cache local to this one initialization.
    const xsimd::cpu_features cpu{};
    result.sse41 = cpu.sse4_1();
    result.sse42 = cpu.sse4_2();
    result.avx = cpu.avx();
    result.avx2 = result.avx && cpu.avx2();
    result.fma = result.avx && cpu.fma3();
#elif defined(TINA_CPU_ARM64_NEON)
    static_assert(CurrentArchitecture == Architecture::Arm64);
    result.neon = xsimd::cpu_features{}.neon64();
#elif defined(TINA_CPU_WASM_SIMD128)
    // Emscripten alone does not imply that the module enables SIMD128.
    result.wasmSimd128 = true;
#endif
    return result;
}

} // namespace

const CpuFeatures& cpuFeatures() noexcept
{
    static const CpuFeatures features = detectCpuFeatures();
    return features;
}

} // namespace Tina::Core
