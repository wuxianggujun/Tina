#include "BgfxFrameDiagnostics.hpp"
#include "BgfxTransientFrameBudget.hpp"

#include <gtest/gtest.h>

#include <limits>

namespace Tina::Render::Bgfx {
namespace {

TEST(BgfxTransientFrameBudgetTest, EmptyRequestsDoNotAlignOrAdvanceEitherCursor)
{
    BgfxTransientGeometryBytes measured{};
    ASSERT_TRUE(measured.append(0U, 0U));
    EXPECT_EQ(measured.vertex, 0U);
    EXPECT_EQ(measured.index, 0U);
    ASSERT_TRUE(measured.append(1U, 20U, 3U));
    ASSERT_TRUE(measured.append(0U, 12U));
    EXPECT_EQ(measured.vertex, 20U);
    EXPECT_EQ(measured.index, 12U);
}

TEST(BgfxTransientFrameBudgetTest, ChargesOnlyPaddingRequiredByTheNextLayout)
{
    BgfxTransientGeometryBytes measured{};
    ASSERT_TRUE(measured.append(3U, 80U));
    ASSERT_TRUE(measured.append(8U, 20U, 12U));
    EXPECT_EQ(measured.vertex, 400U);
    ASSERT_TRUE(measured.append(16U, 12U, 18U)); // align 400 to 408
    EXPECT_EQ(measured.vertex, 600U);
    EXPECT_EQ(measured.index, 120U);
}

TEST(BgfxTransientFrameBudgetTest, FirstUiQuadFitsAnExactVertexLimit)
{
    BgfxTransientGeometryBytes measured{};
    ASSERT_TRUE(measured.append(4U, 52U, 6U));
    RenderGeometryBudget budget{.vertexLimitBytes = 208U, .indexLimitBytes = 32U};
    EXPECT_TRUE(recordTransientGeometryCheck(budget, 0U, measured));
    EXPECT_EQ(budget.requestedVertexBytes, 208U);
    EXPECT_EQ(budget.requestedIndexBytes, 24U);
    EXPECT_EQ(budget.rejectedByLimit, 0U);
}

TEST(BgfxTransientFrameBudgetTest, OffscreenAndPrimaryShareAnOrderDependentVertexCursor)
{
    BgfxTransientGeometryBytes spritesThenUi{};
    ASSERT_TRUE(spritesThenUi.append(4U, 48U, 6U));
    ASSERT_TRUE(spritesThenUi.append(4U, 52U, 6U));
    BgfxTransientGeometryBytes uiThenSprites{};
    ASSERT_TRUE(uiThenSprites.append(4U, 52U, 6U));
    ASSERT_TRUE(uiThenSprites.append(4U, 48U, 6U));
    EXPECT_EQ(spritesThenUi.vertex, 416U);
    EXPECT_EQ(uiThenSprites.vertex, 432U);
    EXPECT_EQ(spritesThenUi.index, 48U);
    EXPECT_EQ(uiThenSprites.index, 48U);
    RenderGeometryBudget budget{.vertexLimitBytes = 416U, .indexLimitBytes = 48U};
    EXPECT_TRUE(recordTransientGeometryCheck(budget, 0U, spritesThenUi));
    EXPECT_FALSE(recordTransientGeometryCheck(budget, 1U, uiThenSprites));
    EXPECT_EQ(budget.rejectedByLimit, 1U);
}

TEST(BgfxTransientFrameBudgetTest, NonEmptyVertexRequestRequiresStride)
{
    BgfxTransientGeometryBytes measured{};
    const auto status = measured.append(1U, 0U, 3U);
    ASSERT_FALSE(status.has_value());
    EXPECT_EQ(status.error().code, Core::CoreErrorCode::InvalidArgument);
    EXPECT_EQ(measured.vertex, 0U);
    EXPECT_EQ(measured.index, 0U);
}

TEST(BgfxTransientFrameBudgetTest, OverflowLeavesBothCursorsUnchanged)
{
    constexpr u64 Maximum = (std::numeric_limits<u64>::max)();
    BgfxTransientGeometryBytes vertices{Maximum - 4U, 12U};
    const auto vertexStatus = vertices.append(1U, 4U, 3U); // Only the padding overflows.
    ASSERT_FALSE(vertexStatus.has_value());
    EXPECT_EQ(vertexStatus.error().code, RenderErrorCode::TransientBufferCapacityExceeded);
    EXPECT_EQ(vertices.vertex, Maximum - 4U);
    EXPECT_EQ(vertices.index, 12U);

    BgfxTransientGeometryBytes indices{20U, Maximum - 3U};
    const auto indexStatus = indices.append(1U, 12U, 1U);
    ASSERT_FALSE(indexStatus.has_value());
    EXPECT_EQ(indexStatus.error().code, RenderErrorCode::TransientBufferCapacityExceeded);
    EXPECT_EQ(indices.vertex, 20U);
    EXPECT_EQ(indices.index, Maximum - 3U);
}

TEST(BgfxTransientFrameBudgetTest, RetainsLargeRequestsAndPeaksAfterLimitRejection)
{
    constexpr u32 MaximumCount = (std::numeric_limits<u32>::max)();
    BgfxTransientGeometryBytes measured{};
    ASSERT_TRUE(measured.append(MaximumCount, 2U, MaximumCount));
    ASSERT_TRUE(measured.append(0U, 0U, 1U));
    EXPECT_EQ(measured.vertex, 2ULL * MaximumCount);
    EXPECT_EQ(measured.index, 4ULL * (1ULL + MaximumCount));

    RenderGeometryBudget budget{.vertexLimitBytes = 32U, .indexLimitBytes = 16U};
    EXPECT_FALSE(recordTransientGeometryCheck(budget, 2U, measured));
    EXPECT_EQ(budget.requestedVertexBytes, measured.vertex);
    EXPECT_EQ(budget.requestedIndexBytes, measured.index);
    EXPECT_TRUE(recordTransientGeometryCheck(budget, 3U, {32U, 16U}));
    EXPECT_FALSE(recordTransientGeometryCheck(budget, 4U, {0U, 20U}));
    EXPECT_EQ(budget.lastCheckedFrameIndex, 4U);
    EXPECT_EQ(budget.requestedVertexBytes, 0U);
    EXPECT_EQ(budget.requestedIndexBytes, 20U);
    EXPECT_EQ(budget.peakRequestedVertexBytes, measured.vertex);
    EXPECT_EQ(budget.peakRequestedIndexBytes, measured.index);
    EXPECT_EQ(budget.rejectedByLimit, 2U);
    EXPECT_EQ(budget.rejectedByBackend, 0U);
}

TEST(BgfxFrameDiagnosticsTest, ReservationCanShrinkBelowTheLogicalLimitAndNeverExceedsIt)
{
    constexpr auto normal = BgfxTransientReservation::forLimits(6U << 20, 2U << 20);
    EXPECT_EQ(normal.vertex, 512U * 1024U);
    EXPECT_EQ(normal.index, 128U * 1024U);
    constexpr auto mixed = BgfxTransientReservation::forLimits(208U, 8U << 20);
    EXPECT_EQ(mixed.vertex, 208U);
    EXPECT_EQ(mixed.index, normal.index);
    EXPECT_EQ(BgfxTransientReservation::forLimits(16U, 32U).index, 32U);
}

TEST(BgfxFrameDiagnosticsTest, IdleShadowGraceIsIndependentAndResetsOnUse)
{
    BgfxShadowActivity directional{}, point{};
    for (u32 i = 1; i < BgfxShadowActivity::IdlePresentLimit; ++i)
    {
        EXPECT_FALSE(directional.onPresent(true));
        EXPECT_FALSE(point.onPresent(true));
    }
    point.used = true;
    EXPECT_TRUE(directional.onPresent(true));
    EXPECT_FALSE(point.onPresent(true));
    EXPECT_EQ(point.idlePresents, 0U);
    point.used = false;
    EXPECT_FALSE(point.onPresent(true));
    EXPECT_FALSE(directional.onPresent(false));
    EXPECT_EQ(directional.idlePresents, 0U);
    EXPECT_EQ(point.idlePresents, 1U);
}

TEST(BgfxFrameDiagnosticsTest, TimingRetainsZeroWaitButRejectsUnavailableCounters)
{
    EXPECT_EQ(backendMilliseconds(0, 1000), 0.0);
    EXPECT_EQ(backendMilliseconds(75, 10000), 7.5);
    EXPECT_FALSE(backendMilliseconds(-1, 10000));
    EXPECT_FALSE(backendMilliseconds(75, 0));
}

TEST(BgfxFrameDiagnosticsTest, NestedMeshUploadIsCountedOnlyOnce)
{
    RenderFrameTiming timing{};
    bool active = false;
    {
        const BgfxUploadTimer skin{timing, active};
        {
            const BgfxUploadTimer mesh{timing, active};
            EXPECT_TRUE(active);
        }
        EXPECT_TRUE(active);
        EXPECT_EQ(timing.uploadCalls, 0U);
    }
    EXPECT_FALSE(active);
    EXPECT_EQ(timing.uploadCalls, 1U);
    EXPECT_GE(timing.uploadMilliseconds, 0.0);
}

} // namespace
} // namespace Tina::Render::Bgfx
