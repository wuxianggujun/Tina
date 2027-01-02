#pragma once

// Only native slices may include the corresponding compiler intrinsics. Both
// Emscripten and ARM64EC can advertise compatibility macros for another ISA.
// xsimd 14.2 gates its wasm backend on Emscripten, so generic wasm32 builds
// stay on the scalar path instead of instantiating an unsupported arch type.
#if defined(__EMSCRIPTEN__)
#if defined(__wasm_simd128__)
#define TINA_CPU_WASM_SIMD128 1
#endif
#elif !defined(_M_ARM64EC) && !defined(__arm64ec__)
#if defined(_M_ARM64) || defined(__aarch64__) || defined(__arm64__)
#if defined(_M_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)
#define TINA_CPU_ARM64_NEON 1
#endif
#elif defined(_M_X64) || defined(__x86_64__)
#define TINA_CPU_X64 1
#endif
#endif
