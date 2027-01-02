#pragma once

#include <tina/math/Frustum.hpp>

#include <span>

namespace Tina::Math {

// No allocation, padding or vector alignment required. All views are borrowed
// for this call. Output must have the same element count. Exact in-place use is
// supported for like types. A size mismatch or partial overlap leaves it untouched.
[[nodiscard]] bool transformPoints(const Mat4& matrix, std::span<const Vec3> input,
                                   std::span<Vec3> output) noexcept;
[[nodiscard]] bool transformDirections(const Mat4& matrix, std::span<const Vec3> input,
                                       std::span<Vec3> output) noexcept;
[[nodiscard]] bool transformVectors(const Mat4& matrix, std::span<const Vec4> input,
                                    std::span<Vec4> output) noexcept;
[[nodiscard]] bool lerpVectors(std::span<const Vec3> from, std::span<const Vec3> to,
                               float alpha, std::span<Vec3> output) noexcept;

// Pairwise A[i] * B[i] over contiguous palettes. Each matrix occupies 16
// column-major floats. Accumulate each row in double and round just once.
[[nodiscard]] bool multiplyMatrices(std::span<const float> left, std::span<const float> right,
                                    std::span<float> output) noexcept;

// One byte (0 or 1) per primitive in input order. Same conservative boundary
// convention and finite, valid geometry preconditions as intersects().
[[nodiscard]] bool cullSpheres(const Frustum& frustum, std::span<const Sphere> input,
                               std::span<u8> visible) noexcept;
[[nodiscard]] bool cullBoxes(const Frustum& frustum, std::span<const Aabb3> input,
                             std::span<u8> visible) noexcept;

// Float camera-space test for render ordering. The camera basis is already
// orthonormal. The angle is in degrees, as stored by the render camera.
struct PerspectiveCuller final {
    Vec3 position, forward, up, right;
    float nearPlane, farPlane, tangentX, tangentY, horizontalScale, verticalScale;
};
struct SphereVisibility final {
    float depth;
    bool visible;
};
// `forward` and `up` must be finite, orthonormal unit vectors. Projection values
// must be finite, with 0 < fov < 180, aspect > 0, and 0 < near < far.
[[nodiscard]] PerspectiveCuller preparePerspectiveCuller(Vec3 position, Vec3 forward, Vec3 up,
    float verticalFovDegrees, float aspectRatio, float nearPlane, float farPlane) noexcept;
[[nodiscard]] bool cullPerspectiveSpheres(const PerspectiveCuller& camera,
    std::span<const Sphere> input, std::span<SphereVisibility> output) noexcept;

} // namespace Tina::Math
