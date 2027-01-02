#pragma once

#include <tina/math/Batch.hpp>

#include <array>
#include <type_traits>

namespace Tina::Math::Detail {

// Access actual members, never use a float pointer across struct boundaries.
// For a scalar tail the same arithmetic runs on exactly one live element.
template<class V>
inline constexpr usize Width = [] {
    if constexpr (std::is_same_v<V, float>) return usize{1};
    else return V::size;
}();

template<class V, class Read>
V gather(Read read) noexcept
{
    if constexpr (std::is_same_v<V, float>) return read(0);
    else
    {
        std::array<float, V::size> values;
        for (usize i = 0; i < V::size; ++i) values[i] = read(i);
        return V::load_unaligned(values.data());
    }
}

template<class V>
std::array<float, Width<V>> lanes(V value) noexcept
{
    std::array<float, Width<V>> result;
    if constexpr (std::is_same_v<V, float>) result[0] = value;
    else value.store_unaligned(result.data());
    return result;
}

template<class V, class F>
void forBatches(usize count, F operation) noexcept
{
    usize i = 0;
    for (; count - i >= Width<V>; i += Width<V>) operation.template operator()<V>(i);
    if constexpr (Width<V> > 1)
        for (; i < count; ++i) operation.template operator()<float>(i);
}

template<class V, class Point, bool translate>
void transform(const Mat4& matrix, const Point* input, Point* output, usize count) noexcept
{
    const auto& m = matrix.columns;
    forBatches<V>(count, [&]<class F>(usize start) {
        const auto x = gather<F>([&](usize i) { return input[start + i].x; });
        const auto y = gather<F>([&](usize i) { return input[start + i].y; });
        const auto z = gather<F>([&](usize i) { return input[start + i].z; });
        auto row = [&](usize index) {
            F value = x * F(m[index]) + y * F(m[4 + index]) + z * F(m[8 + index]);
            if constexpr (std::is_same_v<Point, Vec4>)
            {
                const auto w = gather<F>([&](usize i) { return input[start + i].w; });
                value += w * F(m[12 + index]);
            }
            else if constexpr (translate) value += F(m[12 + index]);
            return lanes(value);
        };
        const auto a = row(0), b = row(1), c = row(2);
        if constexpr (std::is_same_v<Point, Vec4>)
        {
            const auto d = row(3);
            for (usize i = 0; i < Width<F>; ++i) output[start + i] = {a[i], b[i], c[i], d[i]};
        }
        else for (usize i = 0; i < Width<F>; ++i) output[start + i] = {a[i], b[i], c[i]};
    });
}

template<class V>
void interpolate(const Vec3* from, const Vec3* to, float alpha, Vec3* output, usize count) noexcept
{
    forBatches<V>(count, [&]<class F>(usize start) {
        auto component = [&](float Vec3::*field) {
            const auto a = gather<F>([&](usize i) { return from[start + i].*field; });
            const auto b = gather<F>([&](usize i) { return to[start + i].*field; });
            return lanes(a + (b - a) * F(alpha));
        };
        const auto x = component(&Vec3::x), y = component(&Vec3::y), z = component(&Vec3::z);
        for (usize i = 0; i < Width<F>; ++i) output[start + i] = {x[i], y[i], z[i]};
    });
}

} // namespace Tina::Math::Detail
