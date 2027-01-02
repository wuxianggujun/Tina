#include <tina/core/cpu/CpuFeatures.hpp>

#include <gtest/gtest.h>

namespace Tina::Tests {

TEST(CpuFeaturesTest, UsesStableTargetNamesAcrossToolchains)
{
    using Core::Architecture;
    static_assert(Core::architectureName(Architecture::X64) == "x86_64");
    static_assert(Core::architectureName(Architecture::Arm64) == "arm64");
    static_assert(Core::architectureName(Architecture::Arm64EC) == "arm64ec");
    static_assert(Core::architectureName(Architecture::Wasm32) == "wasm32");
    EXPECT_EQ(Core::architectureName(Architecture::Unknown), "unknown");
}

TEST(CpuFeaturesTest, LinkedSliceMatchesConsumerAndReportsOnlyUsableFeatures)
{
    const auto& cpu = Core::cpuFeatures();
    EXPECT_EQ(&cpu, &Core::cpuFeatures());
    EXPECT_EQ(cpu.architecture, Core::CurrentArchitecture);
    EXPECT_FALSE((cpu.avx2 || cpu.fma) && !cpu.avx);
    if (cpu.architecture == Core::Architecture::X64)
    {
        EXPECT_TRUE(cpu.sse2);
        EXPECT_EQ(Core::ProcessBitCount, 64U);
    }
    else
    {
        EXPECT_FALSE(cpu.sse2 || cpu.sse41 || cpu.sse42 || cpu.avx || cpu.avx2 || cpu.fma);
    }
    if (cpu.architecture != Core::Architecture::Arm64) EXPECT_FALSE(cpu.neon);
#if defined(_M_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)
    if (cpu.architecture == Core::Architecture::Arm64) EXPECT_TRUE(cpu.neon);
#endif
    if (cpu.architecture != Core::Architecture::Wasm32) EXPECT_FALSE(cpu.wasmSimd128);
#if defined(__EMSCRIPTEN__) && defined(__wasm_simd128__)
    EXPECT_TRUE(cpu.wasmSimd128);
#elif defined(__wasm32__)
    EXPECT_FALSE(cpu.wasmSimd128);
#endif
}

} // namespace Tina::Tests
