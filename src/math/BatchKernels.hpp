#pragma once

#include "CullingKernels.hpp"
#include "MatrixProduct.hpp"
#include "../core/cpu/BatchTarget.hpp"

namespace Tina::Math::Detail {

struct Kernels final {
    decltype(&matrixProduct<double>) matrices;
    decltype(&transform<float, Vec3, true>) points;
    decltype(&transform<float, Vec3, false>) directions;
    decltype(&transform<float, Vec4, true>) vectors;
    decltype(&interpolate<float>) lerp;
    decltype(&classify<float, Sphere>) spheres;
    decltype(&classify<float, Aabb3>) boxes;
    decltype(&perspective<float>) camera;
};

template<class V, class D>
constexpr Kernels makeKernels() noexcept
{
    return {matrixProduct<D>, transform<V, Vec3, true>, transform<V, Vec3, false>, transform<V, Vec4, true>,
            interpolate<V>, classify<V, Sphere>, classify<V, Aabb3>, perspective<V>};
}

#if defined(TINA_ENABLE_AVX2) && defined(TINA_CPU_X64)
extern const Kernels Avx2Kernels;
#endif

} // namespace Tina::Math::Detail
