#pragma once

#include "VectorKernels.hpp"

#include <cmath>
#include <limits>

namespace Tina::Math::Detail {

template<class V, class Shape>
void classify(const Frustum& frustum, const Shape* input, u8* output, usize count) noexcept
{
    forBatches<V>(count, [&]<class F>(usize start) {
        if constexpr (std::is_same_v<F, float>)
        {
            output[start] = static_cast<u8>(intersects(frustum, input[start]));
        }
        else
        {
            auto coordinate = [&](float Vec3::*axis, bool extent) {
                return gather<F>([&](usize i) {
                    const auto& shape = input[start + i];
                    if constexpr (std::is_same_v<Shape, Sphere>) return shape.center.*axis;
                    else return (extent ? halfExtents(shape) : center(shape)).*axis;
                });
            };
            const auto x = coordinate(&Vec3::x, false), y = coordinate(&Vec3::y, false), z = coordinate(&Vec3::z, false);
            F hx, hy, hz;
            if constexpr (std::is_same_v<Shape, Sphere>)
                hx = gather<F>([&](usize i) { return input[start + i].radius; });
            else
            {
                hx = coordinate(&Vec3::x, true);
                hy = coordinate(&Vec3::y, true);
                hz = coordinate(&Vec3::z, true);
            }
            typename F::batch_bool_type excluded(false);
            for (const auto& plane : frustum.planes)
            {
                const auto n = plane.normal;
                const F distance = F(n.x) * x + F(n.y) * y + F(n.z) * z + F(plane.distance);
                if constexpr (std::is_same_v<Shape, Sphere>) excluded = excluded | (distance < -hx);
                else
                {
                    const F radius = F(std::abs(n.x)) * hx + F(std::abs(n.y)) * hy + F(std::abs(n.z)) * hz;
                    excluded = excluded | (distance + radius < F(0.0F));
                }
            }
            bool outside[Width<F>];
            excluded.store_unaligned(outside);
            for (usize i = 0; i < Width<F>; ++i) output[start + i] = static_cast<u8>(!outside[i]);
        }
    });
}

template<class V>
void perspective(const PerspectiveCuller& camera, const Sphere* input, SphereVisibility* output, usize count) noexcept
{
    forBatches<V>(count, [&]<class F>(usize start) {
        auto relative = [&](float Vec3::*axis) {
            return gather<F>([&](usize i) { return input[start + i].center.*axis; }) - F(camera.position.*axis);
        };
        const F dx = relative(&Vec3::x), dy = relative(&Vec3::y), dz = relative(&Vec3::z);
        auto project = [&](Vec3 axis) { return dx * F(axis.x) + dy * F(axis.y) + dz * F(axis.z); };
        const F x = project(camera.right), y = project(camera.up), depth = project(camera.forward);
        const F radius = gather<F>([&](usize i) { return input[start + i].radius; });
        const F horizontal = depth * F(camera.tangentX), vertical = depth * F(camera.tangentY);
        const F minX = -radius * F(camera.horizontalScale), minY = -radius * F(camera.verticalScale);
        auto finite = [](F value) {
            const F largest((std::numeric_limits<float>::max)());
            return (value <= largest) && (value >= -largest);
        };
        const auto visible = finite(x) && finite(y) && finite(depth) && finite(radius)
            && (radius >= F(0.0F))
            && (depth + radius >= F(camera.nearPlane)) && (depth - radius <= F(camera.farPlane))
            && (horizontal + x >= minX) && (horizontal - x >= minX)
            && (vertical + y >= minY) && (vertical - y >= minY);
        if constexpr (std::is_same_v<F, float>) output[start] = {depth, visible};
        else
        {
            const auto depths = lanes(depth);
            bool flags[Width<F>];
            visible.store_unaligned(flags);
            for (usize i = 0; i < Width<F>; ++i) output[start + i] = {depths[i], flags[i]};
        }
    });
}

} // namespace Tina::Math::Detail
