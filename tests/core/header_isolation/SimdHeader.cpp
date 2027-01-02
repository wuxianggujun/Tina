#include <tina/core/cpu/Simd.hpp>

static_assert(noexcept(Tina::Core::Simd::backend()));
static_assert(noexcept(Tina::Core::Simd::allFinite({})));
