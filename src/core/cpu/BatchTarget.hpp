#pragma once

#include "CpuTarget.hpp"
#include <tina/core/cpu/Simd.hpp>

#if defined(TINA_ENABLE_CPU_SIMD) && (defined(TINA_CPU_X64) || defined(TINA_CPU_ARM64_NEON) || defined(TINA_CPU_WASM_SIMD128))
#define TINA_CPU_BATCH 1
#include <xsimd/xsimd.hpp>

namespace Tina::Core::Simd::Detail {
#if defined(TINA_CPU_X64)
using Baseline = xsimd::sse2;
#elif defined(TINA_CPU_ARM64_NEON)
using Baseline = xsimd::neon64;
#else
using Baseline = xsimd::wasm;
#endif
} // namespace Tina::Core::Simd::Detail
#endif
