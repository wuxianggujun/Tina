#include "BatchKernels.hpp"

#include <functional>

namespace Tina::Math {
namespace {

const Detail::Kernels& kernels() noexcept
{
    static constexpr auto scalar = Detail::makeKernels<float, double>();
#if defined(TINA_CPU_BATCH)
    using Arch = Core::Simd::Detail::Baseline;
    static constexpr auto baseline = Detail::makeKernels<xsimd::batch<float, Arch>, xsimd::batch<double, Arch>>();
    static const Detail::Kernels* const selected = [] {
        const auto backend = Core::Simd::backend();
#if defined(TINA_ENABLE_AVX2) && defined(TINA_CPU_X64)
        if (backend == Core::Simd::Backend::Avx2) return &Detail::Avx2Kernels;
#endif
        return backend == Core::Simd::Backend::Scalar ? &scalar : &baseline;
    }();
    return *selected;
#else
    return scalar;
#endif
}

template<class T, class U>
bool compatible(std::span<const T> input, std::span<U> output) noexcept
{
    if (input.size() != output.size()) return false;
    if (input.empty()) return true;
    if constexpr (std::is_same_v<T, U>)
        if (input.data() == output.data()) return true;
    const std::less<const void*> before;
    return !before(input.data(), output.data() + output.size()) || !before(output.data(), input.data() + input.size());
}

} // namespace

Mat4 multiply(const Mat4& left, const Mat4& right) noexcept
{
    Mat4 result;
    kernels().matrices(left.columns.data(), right.columns.data(), result.columns.data(), 1);
    return result;
}

bool multiplyMatrices(std::span<const float> left, std::span<const float> right, std::span<float> output) noexcept
{
    if (output.size() % 16 != 0 || !compatible(left, output) || !compatible(right, output)) return false;
    kernels().matrices(left.data(), right.data(), output.data(), output.size() / 16);
    return true;
}

bool transformPoints(const Mat4& matrix, std::span<const Vec3> input, std::span<Vec3> output) noexcept
{
    if (!compatible(input, output)) return false;
    kernels().points(matrix, input.data(), output.data(), input.size());
    return true;
}

bool transformDirections(const Mat4& matrix, std::span<const Vec3> input, std::span<Vec3> output) noexcept
{
    if (!compatible(input, output)) return false;
    kernels().directions(matrix, input.data(), output.data(), input.size());
    return true;
}

bool transformVectors(const Mat4& matrix, std::span<const Vec4> input, std::span<Vec4> output) noexcept
{
    if (!compatible(input, output)) return false;
    kernels().vectors(matrix, input.data(), output.data(), input.size());
    return true;
}

bool lerpVectors(std::span<const Vec3> from, std::span<const Vec3> to, float alpha, std::span<Vec3> output) noexcept
{
    if (!compatible(from, output) || !compatible(to, output)) return false;
    kernels().lerp(from.data(), to.data(), alpha, output.data(), output.size());
    return true;
}

bool cullSpheres(const Frustum& frustum, std::span<const Sphere> input, std::span<u8> visible) noexcept
{
    if (!compatible(input, visible)) return false;
    kernels().spheres(frustum, input.data(), visible.data(), input.size());
    return true;
}

bool cullBoxes(const Frustum& frustum, std::span<const Aabb3> input, std::span<u8> visible) noexcept
{
    if (!compatible(input, visible)) return false;
    kernels().boxes(frustum, input.data(), visible.data(), input.size());
    return true;
}

PerspectiveCuller preparePerspectiveCuller(Vec3 position, Vec3 forward, Vec3 up, float verticalFovDegrees,
    float aspectRatio, float nearPlane, float farPlane) noexcept
{
    const float y = std::tan(verticalFovDegrees * Pi / 360.0F);
    const float x = y * aspectRatio;
    return {position, forward, up, cross(forward, up), nearPlane, farPlane, x, y,
            std::sqrt(x * x + 1.0F), std::sqrt(y * y + 1.0F)};
}

bool cullPerspectiveSpheres(const PerspectiveCuller& camera, std::span<const Sphere> input,
                            std::span<SphereVisibility> output) noexcept
{
    if (!compatible(input, output)) return false;
    kernels().camera(camera, input.data(), output.data(), input.size());
    return true;
}

} // namespace Tina::Math
