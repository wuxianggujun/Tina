#include <tina/math/Batch.hpp>

static_assert(noexcept(Tina::Math::multiplyMatrices({}, {}, {})));
static_assert(noexcept(Tina::Math::transformPoints({}, {}, {})));
static_assert(noexcept(Tina::Math::cullPerspectiveSpheres({}, {}, {})));
