#include <tina/math/Batch.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>

namespace Tina::Math {
namespace {

TEST(MathBatchTest, MatrixProductsRoundOnlyAfterDoubleReductionAndAllowAliasing)
{
    std::array<float, 49> a{}, b{}, expected{};
    a[0] = b[0] = expected[0] = -12.0F;
    for (usize i = 1; i < a.size(); ++i) {
        a[i] = static_cast<float>(i % 7) - 3.125F;
        b[i] = static_cast<float>(i % 5) - 1.5F;
    }
    a[1] = 16777216.0F;
    a[5] = 1.0F;
    a[9] = -16777216.0F;
    a[13] = 0.0F;
    b[1] = b[2] = b[3] = 1.0F;
    for (usize offset = 1; offset < a.size(); offset += 16) {
        Mat4 left, right;
        std::copy_n(a.data() + offset, 16, left.columns.data());
        std::copy_n(b.data() + offset, 16, right.columns.data());
        const auto product = left * right;
        for (usize col = 0; col < 16; col += 4) {
            for (usize row = 0; row < 4; ++row) {
                double sum = 0.0;
                for (usize k = 0; k < 4; ++k)
                    sum += static_cast<double>(a[offset + k * 4 + row]) * b[offset + col + k];
                expected[offset + col + row] = static_cast<float>(sum);
                EXPECT_EQ(product.columns[col + row], static_cast<float>(sum));
            }
        }
    }
    auto left = std::span{a}.subspan(1);
    auto right = std::span{b}.subspan(1);
    auto result = b;
    EXPECT_TRUE(multiplyMatrices(left, std::span{result}.subspan(1), std::span{result}.subspan(1)));
    EXPECT_EQ(result, expected);
    EXPECT_TRUE(multiplyMatrices(left, right, left));
    EXPECT_EQ(a, expected);
    EXPECT_EQ(a[1], 1.0F);
    EXPECT_FALSE(multiplyMatrices(a, b, a));
    EXPECT_FALSE(multiplyMatrices(std::span{a}.first(48), right, left));
    EXPECT_EQ(a, expected);
    EXPECT_TRUE(multiplyMatrices({}, {}, {}));
}

TEST(MathBatchTest, InPlaceVectorsMatchSingleCallsForAllTails)
{
    Mat4 m;
    for (usize i = 0; i < 16; ++i) m.columns[i] = static_cast<float>(i) - 4.5F;
    for (usize n = 0; n <= 35; ++n) {
        std::array<Vec3, 37> storage{}, targets{};
        std::array<Vec4, 37> values{};
        for (usize i = 0; i < storage.size(); ++i) {
            const float x = static_cast<float>(i);
            storage[i] = {x, 3.0F, -x};
            targets[i] = {-x, 0.0F, x};
            values[i] = {x, 3.0F, -x, x * 0.5F};
        }
        const auto original = storage;
        const auto vectors = values;
        auto points = std::span{storage}.subspan(1, n);
        auto full = std::span{values}.subspan(1, n);
        ASSERT_TRUE(transformPoints(m, points, points));
        ASSERT_TRUE(transformVectors(m, full, full));
        for (usize i = 1; i <= n; ++i) {
            EXPECT_EQ(storage[i], transformPoint(m, original[i]));
            EXPECT_EQ(values[i], transformVec4(m, vectors[i]));
        }
        EXPECT_EQ(storage[n + 1], original[n + 1]);
        ASSERT_TRUE(transformDirections(m, std::span{original}.subspan(1, n), points));
        for (usize i = 1; i <= n; ++i) EXPECT_EQ(storage[i], transformDirection(m, original[i]));
        ASSERT_TRUE(lerpVectors(std::span{original}.subspan(1, n), std::span{targets}.subspan(1, n), 0.25F, points));
        for (usize i = 1; i <= n; ++i) EXPECT_EQ(storage[i], lerp(original[i], targets[i], 0.25F));
    }
}

TEST(MathBatchTest, InvalidViewsLeaveDestinationsUntouched)
{
    std::array<Vec3, 10> data{};
    data[0].x = 9.0F;
    const auto original = data;
    auto a = std::span{data}.first(9), b = std::span{data}.last(9);
    EXPECT_FALSE(transformPoints({}, a, b));
    EXPECT_FALSE(transformDirections({}, b, a));
    EXPECT_FALSE(lerpVectors(a, b, 0.5F, a));
    EXPECT_FALSE(transformPoints({}, data, a));
    EXPECT_EQ(original, data);
}

TEST(MathBatchTest, FrustumMasksAndCameraDepthPreservePlaneBoundaries)
{
    const auto frustum = frustumFromPerspective({}, {0, 0, -1}, {0, 1, 0}, radians(90.0F), 1, 1, 10);
    ASSERT_TRUE(frustum);
    const auto camera = preparePerspectiveCuller({}, {0, 0, -1}, {0, 1, 0}, 90, 1, 1, 10);
    std::array<Sphere, 35> spheres{};
    std::array<Aabb3, 35> boxes{};
    std::array<u8, 35> sphereMask{}, boxMask{};
    std::array<SphereVisibility, 35> result{};
    for (usize i = 0; i < spheres.size(); ++i) {
        const float depth = static_cast<float>(i % 13);
        const Vec3 p{static_cast<float>(i % 7) - 3, 0, -depth};
        spheres[i] = {p, 0};
        boxes[i] = {p - Vec3{1, 1, 1}, p + Vec3{1, 1, 1}};
    }
    ASSERT_TRUE(cullSpheres(*frustum, spheres, sphereMask));
    ASSERT_TRUE(cullBoxes(*frustum, boxes, boxMask));
    for (usize i = 0; i < spheres.size(); ++i) {
        EXPECT_EQ(sphereMask[i], static_cast<u8>(intersects(*frustum, spheres[i])));
        EXPECT_EQ(boxMask[i], static_cast<u8>(intersects(*frustum, boxes[i])));
    }
    spheres[0] = {{0, 0, 0}, 1};
    spheres[1] = {{0, 0, -11}, 1};
    spheres[2].radius = (std::numeric_limits<float>::infinity)();
    spheres[3].radius = -1.0F;
    spheres.back().center.x = (std::numeric_limits<float>::quiet_NaN)();
    ASSERT_TRUE(cullPerspectiveSpheres(camera, spheres, result));
    EXPECT_TRUE(result[0].visible);
    EXPECT_TRUE(result[1].visible);
    EXPECT_FALSE(result[2].visible);
    EXPECT_FALSE(result[3].visible);
    EXPECT_FALSE(result.back().visible);
    for (usize i = 4; i + 1 < spheres.size(); ++i) {
        const auto p = spheres[i].center;
        EXPECT_EQ(result[i].depth, -p.z);
        EXPECT_EQ(result[i].visible, -p.z >= 1 && -p.z <= 10 && std::abs(p.x) <= -p.z * camera.tangentX);
    }
    EXPECT_FALSE(cullSpheres(*frustum, spheres, std::span{sphereMask}.subspan(1)));
}

} // namespace
} // namespace Tina::Math
