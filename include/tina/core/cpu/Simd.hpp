#pragma once

#include <tina/core/base/Types.hpp>

#include <span>

namespace Tina::Core::Simd {

enum class Backend : u8 {
    Scalar,
    Sse2,
    Avx2,
    Neon,
    WasmSimd128,
};

// The implementation selected from the kernels compiled into this SDK.
[[nodiscard]] Backend backend() noexcept;

// No vector alignment or trailing padding is required. An empty span is finite.
// The input is borrowed only for the duration of the call.
[[nodiscard]] bool allFinite(std::span<const float> values) noexcept;

} // namespace Tina::Core::Simd
