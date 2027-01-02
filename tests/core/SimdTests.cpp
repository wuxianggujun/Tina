#include <tina/core/cpu/Simd.hpp>

#include "core/cpu/FiniteKernels.hpp"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <limits>

namespace Tina::Tests {
namespace {

using Core::Simd::Backend;
using Core::Simd::Detail::selectFiniteKernel;

TEST(SimdTest, SelectionCanOnlyUseCompiledKernelsAndUsableFeatures)
{
    const auto& cpu = Core::cpuFeatures();
    EXPECT_EQ(Core::Simd::backend(), selectFiniteKernel(cpu).backend);
    EXPECT_EQ(selectFiniteKernel({}).backend, Backend::Scalar);
    auto restricted = cpu;
    restricted.avx = false;
    EXPECT_NE(selectFiniteKernel(restricted).backend, Backend::Avx2);
    restricted.avx2 = false;
    restricted.fma = false;
    if (TINA_TEST_CPU_SIMD && cpu.sse2)
    {
        EXPECT_EQ(selectFiniteKernel(restricted).backend, Backend::Sse2);
        EXPECT_EQ(Core::Simd::backend(), (TINA_TEST_AVX2 && cpu.avx2) ? Backend::Avx2 : Backend::Sse2);
    }
    else if (TINA_TEST_CPU_SIMD && cpu.neon)
    {
        EXPECT_EQ(Core::Simd::backend(), Backend::Neon);
    }
    else if (TINA_TEST_CPU_SIMD && cpu.wasmSimd128)
    {
        EXPECT_EQ(Core::Simd::backend(), Backend::WasmSimd128);
    }
    else
    {
        EXPECT_EQ(Core::Simd::backend(), Backend::Scalar);
    }
}

TEST(SimdTest, EveryUsableKernelHandlesUnalignedInputAndPartialVectors)
{
    EXPECT_TRUE(Core::Simd::allFinite({}));
    const auto& cpu = Core::cpuFeatures();
    auto baseline = cpu;
    baseline.avx2 = false;
    alignas(32) std::array<float, 48> data{};
    constexpr std::array<u32, 6> invalid{
        0x7F800000U, 0xFF800000U, 0x7FC00000U, 0xFFC00000U, 0x7F800001U, 0xFF800001U};
    constexpr std::array<u32, 8> valid{
        0, 0x80000000U, 1, 0x80000001U, 0x007FFFFFU, 0x00800000U, 0x7F7FFFFFU, 0xFF7FFFFFU};
    for (const auto kernel : {selectFiniteKernel({}), selectFiniteKernel(baseline), selectFiniteKernel(cpu)})
    {
        SCOPED_TRACE(static_cast<unsigned>(kernel.backend));
        for (usize offset = 1; offset <= 8; ++offset)
        {
            for (usize count = 0; count <= 33; ++count)
            {
                SCOPED_TRACE(offset);
                SCOPED_TRACE(count);
                data.fill(std::numeric_limits<float>::infinity());
                auto values = std::span{data}.subspan(offset, count);
                for (usize i = 0; i < count; ++i) values[i] = std::bit_cast<float>(valid[i % valid.size()]);
                ASSERT_TRUE(kernel.check(values.data(), count));
                for (usize i = 0; i < count; ++i)
                {
                    const float previous = values[i];
                    values[i] = std::bit_cast<float>(invalid[(i + offset) % invalid.size()]);
                    ASSERT_FALSE(kernel.check(values.data(), count)) << "lane " << i;
                    values[i] = previous;
                }
            }
        }
    }
}

TEST(SimdTest, SyntheticFeatureCombinationsSelectButNeverExecuteUnsupportedCode)
{
    if constexpr (Core::CurrentArchitecture == Core::Architecture::X64)
    {
        Core::CpuFeatures cpu{.architecture = Core::Architecture::X64, .sse2 = true};
        for (const bool avx : {false, true})
            for (const bool avx2 : {false, true})
            {
                cpu.avx = avx;
                cpu.avx2 = avx2;
                EXPECT_EQ(selectFiniteKernel(cpu).backend, !TINA_TEST_CPU_SIMD ? Backend::Scalar :
                    (avx && avx2 && TINA_TEST_AVX2 ? Backend::Avx2 : Backend::Sse2));
            }
    }
}

} // namespace
} // namespace Tina::Tests
