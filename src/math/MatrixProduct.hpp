#pragma once

#include <tina/math/Mat4.hpp>

#include <algorithm>
#include <type_traits>

namespace Tina::Math::Detail {

// Independent rows occupy lanes. Keep the reduction in column order and never
// assume that adjacent Mat4 objects form one C++ array of floats.
template<class D>
void matrixProduct(const float* left, const float* right, float* output, usize count) noexcept
{
    constexpr usize width = [] {
        if constexpr (std::is_same_v<D, double>) return usize{1};
        else return D::size;
    }();
    static_assert(4 % width == 0);
    for (usize index = 0; index < count; ++index, left += 16, right += 16, output += 16)
    {
        std::array<float, 16> result;
        for (usize row = 0; row < 4; row += width)
        {
            D columns[4];
            for (usize k = 0; k < 4; ++k)
            {
                const float* start = left + k * 4 + row;
                if constexpr (std::is_same_v<D, double>) columns[k] = *start;
                else columns[k] = D::load_unaligned(start);
            }
            for (usize column = 0; column < 16; column += 4)
            {
                D sum(0.0);
                for (usize k = 0; k < 4; ++k)
                    sum += columns[k] * D(static_cast<double>(right[column + k]));
                if constexpr (std::is_same_v<D, double>) result[column + row] = static_cast<float>(sum);
                else
                {
                    std::array<double, width> values;
                    sum.store_unaligned(values.data());
                    for (usize i = 0; i < width; ++i)
                        result[column + row + i] = static_cast<float>(values[i]);
                }
            }
        }
        std::copy(result.begin(), result.end(), output);
    }
}

} // namespace Tina::Math::Detail
