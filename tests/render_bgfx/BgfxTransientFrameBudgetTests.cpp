#include "BgfxTransientFrameBudget.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace Tina::Render::Bgfx {
namespace {

TEST(BgfxTransientFrameBudgetTest, EmptyAndZeroCountRequestsCostNoBytes)
{
    const auto empty = measureTransientGeometry({}, {});
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(empty->vertex, 0U);
    EXPECT_EQ(empty->index, 0U);

    constexpr std::array vertices{BgfxTransientVertexRequest{0U, 0U},
                                  BgfxTransientVertexRequest{0U, 12U}};
    constexpr std::array<u32, 1> indices{0U};
    const auto zero = measureTransientGeometry(vertices, indices);
    ASSERT_TRUE(zero.has_value());
    EXPECT_EQ(zero->vertex, 0U);
    EXPECT_EQ(zero->index, 0U);
}

TEST(BgfxTransientFrameBudgetTest, CombinesSceneGeometryWithVertexAlignmentSlack)
{
    constexpr std::array vertices{BgfxTransientVertexRequest{3U, 80U},
                                  BgfxTransientVertexRequest{8U, 20U},
                                  BgfxTransientVertexRequest{16U, 12U}};
    constexpr std::array<u32, 2> indices{12U, 18U};
    const auto measured = measureTransientGeometry(vertices, indices);
    ASSERT_TRUE(measured.has_value());
    EXPECT_EQ(measured->vertex, 701U);
    EXPECT_EQ(measured->index, 120U);
}

TEST(BgfxTransientFrameBudgetTest, NonEmptyVertexRequestRequiresStride)
{
    constexpr std::array vertices{BgfxTransientVertexRequest{1U, 0U}};
    const auto measured = measureTransientGeometry(vertices, {});
    ASSERT_FALSE(measured.has_value());
    EXPECT_EQ(measured.error().code, Core::CoreErrorCode::InvalidArgument);
}

TEST(BgfxTransientFrameBudgetTest, RetainsLargeRequestsAndPeaksAfterLimitRejection)
{
    constexpr u32 MaximumCount = (std::numeric_limits<u32>::max)();
    constexpr std::array vertices{BgfxTransientVertexRequest{MaximumCount, 2U}};
    constexpr std::array<u32, 2> indices{MaximumCount, 1U};
    const auto measured = measureTransientGeometry(vertices, indices);
    ASSERT_TRUE(measured.has_value());
    EXPECT_EQ(measured->vertex, 2ULL * MaximumCount + 1U);
    EXPECT_EQ(measured->index, 4ULL * (1ULL + MaximumCount));

    RenderGeometryBudget budget{.vertexLimitBytes = 32U, .indexLimitBytes = 16U};
    EXPECT_FALSE(recordTransientGeometryCheck(budget, 2U, *measured));
    EXPECT_EQ(budget.requestedVertexBytes, measured->vertex);
    EXPECT_EQ(budget.requestedIndexBytes, measured->index);
    EXPECT_TRUE(recordTransientGeometryCheck(budget, 3U, {32U, 16U}));
    EXPECT_FALSE(recordTransientGeometryCheck(budget, 4U, {0U, 20U}));
    EXPECT_EQ(budget.lastCheckedFrameIndex, 4U);
    EXPECT_EQ(budget.requestedVertexBytes, 0U);
    EXPECT_EQ(budget.requestedIndexBytes, 20U);
    EXPECT_EQ(budget.peakRequestedVertexBytes, measured->vertex);
    EXPECT_EQ(budget.peakRequestedIndexBytes, measured->index);
    EXPECT_EQ(budget.rejectedByLimit, 2U);
    EXPECT_EQ(budget.rejectedByBackend, 0U);
}

} // namespace
} // namespace Tina::Render::Bgfx
