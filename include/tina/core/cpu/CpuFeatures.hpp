#pragma once

#include <tina/core/base/Platform.hpp>

namespace Tina::Core {

// Features usable by this process. The architecture comes from the linked SDK
// slice, including when the OS runs it under translation. Web SIMD is fixed at
// module load time. These flags do not imply that a given kernel was built.
struct CpuFeatures final {
    Architecture architecture = Architecture::Unknown;
    bool sse2 = false;
    bool sse41 = false;
    bool sse42 = false;
    bool avx = false;
    bool avx2 = false;
    bool fma = false;
    bool neon = false;
    bool wasmSimd128 = false;
};

// Immutable for the process lifetime. No allocation or EngineHost required.
[[nodiscard]] const CpuFeatures& cpuFeatures() noexcept;

} // namespace Tina::Core
