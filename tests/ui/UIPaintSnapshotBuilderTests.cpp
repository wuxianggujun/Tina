#include <gtest/gtest.h>

#include <tina/ui/UIErrors.hpp>

#include "detail/UIPaintSnapshotBuilder.hpp"

#include <algorithm>
#include <array>
#include <memory_resource>
#include <span>
#include <vector>

namespace Tina::Tests {
namespace {

struct PaintSnapshotSource final {
    mutable usize countCallCount = 0;
    usize appendCallCount = 0;
    bool rejectNegativeX = false;
};

[[nodiscard]] Core::Result<usize> countEntries(const void* context, const UI::UICommittedLayoutEntry& layoutEntry)
{
    const auto& source = *static_cast<const PaintSnapshotSource*>(context);
    ++source.countCallCount;
    if (source.rejectNegativeX && layoutEntry.worldRect.x < 0.0F)
    {
        return Core::failure(UI::UIErrorCode::InvalidNode, "test paint source rejected the node");
    }
    return static_cast<usize>(layoutEntry.worldRect.width);
}

Core::Status appendEntries(void* context, std::pmr::vector<UI::UICommittedPaintEntry>& output,
                           const UI::UICommittedLayoutEntry& layoutEntry, u32& nextPaintOrdinal)
{
    auto& source = *static_cast<PaintSnapshotSource*>(context);
    ++source.appendCallCount;
    const usize entryCount = static_cast<usize>(layoutEntry.worldRect.width);
    for (usize index = 0; index < entryCount; ++index)
    {
        output.push_back(UI::UICommittedPaintEntry{
            .node = layoutEntry.node,
            .worldRect = layoutEntry.worldRect,
            .effectiveClip = layoutEntry.effectiveClip,
            .paintOrdinal = nextPaintOrdinal++,
        });
    }
    return Core::success();
}

constexpr UI::Detail::UIPaintSnapshotSourceAdapter PaintSourceAdapter{
    .countEntries = &countEntries,
    .appendEntries = &appendEntries,
};

TEST(UIPaintSnapshotBuilderTests, ResetTouchesOnlyTheBorrowedBytesIncludingThePartialTail)
{
    std::array<u8, 4096> scratch{};
    const auto check = [&](usize entries, usize expectedBytes) {
        SCOPED_TRACE(entries);
        scratch.fill(0xff);
        const auto mask = UI::Detail::UIPaintSnapshotBuilder::resetMask(scratch, entries);
        ASSERT_EQ(mask.size(), expectedBytes);
        EXPECT_EQ(mask.data(), scratch.data());
        EXPECT_TRUE(std::ranges::all_of(mask, [](u8 value) { return value == 0; }));
        const auto tail = std::span{scratch}.subspan(expectedBytes);
        EXPECT_TRUE(std::ranges::all_of(tail, [](u8 value) { return value == 0xff; }));
    };
    check(0, 0);
    check(1, 1);
    check(8, 1);
    check(9, 2);
    check(66, 9);
    check(4096, 512);

    std::array<u8, 1> shortScratch{0xff};
    EXPECT_TRUE(UI::Detail::UIPaintSnapshotBuilder::resetMask(shortScratch, 9).empty());
    EXPECT_EQ(shortScratch.front(), 0xff);
}

TEST(UIPaintSnapshotBuilderTests, SkipsInvisibleEntriesAndBuildsStableOrdinals)
{
    UI::Detail::UIPaintSnapshotBuilder builder(4);
    PaintSnapshotSource source{};
    const std::array layoutEntries{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 2.0F}},
        UI::UICommittedLayoutEntry{
            .worldRect = {.width = 4.0F},
            .effectiveVisibility = UI::UIVisibility::Hidden,
        },
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };

    std::array<u8, 1> scratch{};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(4);
    output.push_back(UI::UICommittedPaintEntry{.paintOrdinal = 99});
    const Core::Status buildStatus = builder.build(output, layoutEntries, scratch, &source, PaintSourceAdapter);
    ASSERT_TRUE(buildStatus.has_value()) << buildStatus.error().message;

    EXPECT_EQ(source.countCallCount, 2U);
    ASSERT_EQ(output.size(), 3U);
    EXPECT_EQ(output[0].paintOrdinal, 1U);
    EXPECT_EQ(output[1].paintOrdinal, 2U);
    EXPECT_EQ(output[2].paintOrdinal, 3U);
    EXPECT_EQ(source.appendCallCount, 2U);
}

TEST(UIPaintSnapshotBuilderTests, SparseLayoutOnlyAppendsContributorsInLayoutBufferOrder)
{
    constexpr usize LayoutSize = 65'537;
    std::vector<UI::UICommittedLayoutEntry> layout(LayoutSize);
    // Cross a byte boundary and the partial last byte. Deliberately use a
    // different preorder to model layout entries sorted by paint layer.
    constexpr std::array<usize, 4> positions{0, 7, 8, LayoutSize - 1};
    for (usize i = 0; i < positions.size(); ++i)
    {
        auto& entry = layout[positions[i]];
        entry.layoutOrdinal = static_cast<u32>(positions.size() - i);
        entry.worldRect = {.x = static_cast<float>(entry.layoutOrdinal), .width = 1.0F};
    }

    UI::Detail::UIPaintSnapshotBuilder builder(positions.size());
    PaintSnapshotSource source{};
    std::vector<u8> scratch((LayoutSize + 7) / 8, 0xff);
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(positions.size());
    const auto status = builder.build(output, layout, scratch, &source, PaintSourceAdapter);
    ASSERT_TRUE(status.has_value()) << status.error().message;
    EXPECT_EQ(source.countCallCount, LayoutSize);
    EXPECT_EQ(source.appendCallCount, positions.size());
    ASSERT_EQ(output.size(), positions.size());
    for (usize i = 0; i < positions.size(); ++i)
    {
        EXPECT_EQ(output[i].worldRect.x, layout[positions[i]].worldRect.x);
        EXPECT_EQ(output[i].paintOrdinal, i + 1);
    }
}

TEST(UIPaintSnapshotBuilderTests, ReusedScratchDropsOldBitsAcrossDenseSparseAndEmptyBuilds)
{
    std::array<UI::UICommittedLayoutEntry, 9> layout{};
    for (auto& entry : layout) { entry.worldRect.width = 1.0F; }
    UI::Detail::UIPaintSnapshotBuilder builder(layout.size());
    PaintSnapshotSource source{};
    std::array<u8, 2> scratch{};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(layout.size());
    ASSERT_TRUE(builder.build(output, layout, scratch, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, layout.size());
    EXPECT_EQ(output.size(), layout.size());

    source = {};
    layout = {};
    layout[4].worldRect.width = 2.0F;
    ASSERT_TRUE(builder.build(output, layout, scratch, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, 1U);
    ASSERT_EQ(output.size(), 2U);
    EXPECT_EQ(output[0].paintOrdinal, 1U);
    EXPECT_EQ(output[1].paintOrdinal, 2U);

    source = {};
    layout[4].effectiveVisibility = UI::UIVisibility::Collapsed;
    ASSERT_TRUE(builder.build(output, layout, scratch, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, layout.size() - 1);
    EXPECT_EQ(source.appendCallCount, 0U);
    EXPECT_TRUE(output.empty());
    ASSERT_TRUE(builder.build(output, {}, {}, &source, PaintSourceAdapter));
    EXPECT_TRUE(output.empty());
}

TEST(UIPaintSnapshotBuilderTests, ReportsCapacityAndSourceFailures)
{
    UI::Detail::UIPaintSnapshotBuilder builder(2);
    PaintSnapshotSource source{};
    const std::array oversized{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 2.0F}},
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };

    std::array<u8, 1> scratch{};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(2);
    output.push_back(UI::UICommittedPaintEntry{.paintOrdinal = 99});
    const auto exhausted = builder.build(output, oversized, scratch, &source, PaintSourceAdapter);
    ASSERT_FALSE(exhausted.has_value());
    EXPECT_EQ(exhausted.error().code, UI::UIErrorCode::CapacityExceeded);

    source.rejectNegativeX = true;
    const std::array invalid{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 3.0F}},
        UI::UICommittedLayoutEntry{.worldRect = {.x = -1.0F, .width = 1.0F}},
    };
    const auto rejected = builder.build(output, invalid, scratch, &source, PaintSourceAdapter);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidNode);

    const auto missingSource = builder.build(output, invalid, scratch, nullptr, PaintSourceAdapter);
    ASSERT_FALSE(missingSource.has_value());
    EXPECT_EQ(missingSource.error().code, Core::CoreErrorCode::Internal);
    const auto missingScratch = builder.build(output, oversized, {}, &source, PaintSourceAdapter);
    ASSERT_FALSE(missingScratch.has_value());
    EXPECT_EQ(missingScratch.error().code, Core::CoreErrorCode::Internal);
    EXPECT_EQ(source.appendCallCount, 0U);
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output.front().paintOrdinal, 99U);

    const std::array retry{
        UI::UICommittedLayoutEntry{},
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };
    ASSERT_TRUE(builder.build(output, retry, scratch, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, 1U);
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output.front().paintOrdinal, 1U);
}

} // namespace
} // namespace Tina::Tests
