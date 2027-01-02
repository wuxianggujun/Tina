#include <tina/core/cpu/CpuFeatures.hpp>

static_assert(noexcept(Tina::Core::cpuFeatures()));
static_assert(Tina::Core::CpuFeatures{}.architecture == Tina::Core::Architecture::Unknown);
