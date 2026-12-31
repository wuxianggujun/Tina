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

TEST(UIPaintSnapshotBuilderTests, LocalChangesReuseCleanBlocksAndRenumberTheirEntries)
{
    constexpr usize size = 65'537;
    std::vector<UI::UICommittedLayoutEntry> layout(size);
    for (const usize i : {0U, 31U, 32U, 65'536U})
    {
        layout[i].worldRect = {.x = static_cast<float>(i), .width = 1.0F};
    }
    UI::Detail::UIPaintSnapshotBuilder builder(5, size, *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> previous, output;
    previous.reserve(5);
    output.reserve(5);
    ASSERT_TRUE(builder.build(output, layout, previous, &source, PaintSourceAdapter));
    builder.publish(previous, output);
    ASSERT_EQ(source.countCallCount, size);
    layout[31].worldRect.width = 2.0F;
    builder.invalidateEntry(31);
    builder.invalidateEntry(0);
    source = {};
    ASSERT_TRUE(builder.build(output, layout, previous, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, 32U);
    EXPECT_EQ(source.appendCallCount, 2U);
    ASSERT_EQ(output.size(), 5U);
    EXPECT_EQ(output[3].worldRect.x, 32.0F);
    EXPECT_EQ(output[4].worldRect.x, 65'536.0F);
    for (usize i = 0; i < output.size(); ++i) { EXPECT_EQ(output[i].paintOrdinal, i + 1); }
    builder.publish(previous, output);

    // The last clean block pushes the dirty prefix over capacity.
    layout[0].worldRect.width = 2.0F;
    builder.invalidateEntry(0);
    const auto failed = builder.build(output, layout, previous, &source, PaintSourceAdapter);
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(output.size(), 4U);
    layout[0].worldRect.width = 0.0F;
    source = {};
    ASSERT_TRUE(builder.build(output, layout, previous, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, size);
    ASSERT_EQ(output.size(), 4U);
    EXPECT_EQ(output.back().paintOrdinal, 4U);
    // Simulate rejection by the later semantics stage. The unpublished
    // offsets must not become the basis for a second candidate.
    source = {};
    ASSERT_TRUE(builder.build(output, layout, previous, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, size);
    builder.publish(previous, output);
    builder.invalidateEntry(65'536);
    layout.back().worldRect.width = 0.0F;
    source = {};
    ASSERT_TRUE(builder.build(output, layout, previous, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, 1U);
    ASSERT_EQ(output.size(), 3U);
    EXPECT_EQ(output.back().worldRect.x, 32.0F);
}

TEST(UIPaintSnapshotBuilderTests, LocalRangeStaysPrivateUntilPublicationAndFallsBackOnLengthChange)
{
    std::array<UI::UICommittedLayoutEntry, 225> layout{};
    for (usize i = 0; i < layout.size(); i += 32)
    {
        layout[i].worldRect = {.x = static_cast<float>(i), .width = 1.0F};
    }
    UI::Detail::UIPaintSnapshotBuilder builder(9, layout.size(), *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> published, candidate;
    published.reserve(9);
    candidate.reserve(9);
    const auto build = [&] { return builder.build(candidate, layout, published, &source, PaintSourceAdapter); };
    ASSERT_TRUE(build());
    builder.publish(published, candidate);
    ASSERT_EQ(published.size(), 8U);
    const auto* original = published.data();

    // Two edits shift a clean middle block but preserve the total length.
    layout[64].worldRect.width = 2.0F;
    layout[128].worldRect.width = 0.0F;
    builder.invalidateEntry(64);
    builder.invalidateEntry(128);
    ASSERT_TRUE(build());
    ASSERT_EQ(candidate.size(), 3U);
    EXPECT_EQ(candidate[2].paintOrdinal, 5U);
    EXPECT_EQ(candidate[2].worldRect.x, 96.0F);
    EXPECT_EQ(published[2].worldRect.width, 1.0F);
    EXPECT_EQ(published[4].worldRect.x, 128.0F);
    builder.publish(published, candidate);
    EXPECT_EQ(published.data(), original);
    EXPECT_EQ(published[2].worldRect.width, 2.0F);
    EXPECT_EQ(published[4].worldRect.x, 96.0F);

    ASSERT_TRUE(build());
    EXPECT_TRUE(candidate.empty());
    builder.publish(published, candidate);
    layout[128].worldRect.width = 1.0F;
    builder.invalidateEntry(128);
    source = {};
    ASSERT_TRUE(build());
    EXPECT_EQ(source.appendCallCount, 1U);
    ASSERT_EQ(candidate.size(), 9U);
    EXPECT_EQ(published.size(), 8U);
    builder.publish(published, candidate);
    constexpr std::array expectedX{0, 32, 64, 64, 96, 128, 160, 192, 224};
    ASSERT_EQ(published.size(), expectedX.size());
    for (usize i = 0; i < expectedX.size(); ++i)
    {
        EXPECT_EQ(published[i].worldRect.x, static_cast<float>(expectedX[i]));
        EXPECT_EQ(published[i].paintOrdinal, i + 1);
    }

    // Reject an equal-length candidate after paint and retry a different edit.
    layout[224].worldRect.x = 999.0F;
    builder.invalidateEntry(224);
    ASSERT_TRUE(build());
    ASSERT_EQ(candidate.size(), 1U);
    EXPECT_EQ(candidate.front().paintOrdinal, 9U);
    EXPECT_EQ(published.back().worldRect.x, 224.0F);
    layout[224].worldRect.x = 224.0F;
    layout[0].worldRect.x = 42.0F;
    source = {};
    ASSERT_TRUE(build());
    EXPECT_EQ(source.countCallCount, layout.size());
    builder.publish(published, candidate);
    EXPECT_EQ(published.front().worldRect.x, 42.0F);
    EXPECT_EQ(published.back().worldRect.x, 224.0F);
}

TEST(UIPaintSnapshotBuilderTests, DistantChangesStageOnlyTheirOwnEntriesAndPublishTogether)
{
    std::array<UI::UICommittedLayoutEntry, 257> layout{};
    for (usize i = 0; i < layout.size(); ++i) { layout[i].worldRect = {.x = static_cast<float>(i), .width = 1.0F}; }
    UI::Detail::UIPaintSnapshotBuilder builder(layout.size(), layout.size(), *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> published, candidate;
    published.reserve(layout.size());
    candidate.reserve(layout.size());
    const auto build = [&] { return builder.build(candidate, layout, published, &source, PaintSourceAdapter); };
    ASSERT_TRUE(build());
    builder.publish(published, candidate);
    const auto* original = published.data();

    for (const u32 i : {0U, 129U, 256U})
    {
        layout[i].worldRect.x += 1000.0F;
        builder.invalidateEntry(i);
    }
    source = {};
    ASSERT_TRUE(build());
    EXPECT_EQ(source.countCallCount, 65U);
    EXPECT_EQ(source.appendCallCount, 65U);
    ASSERT_EQ(candidate.size(), 65U);
    EXPECT_EQ(candidate[32].paintOrdinal, 129U);
    EXPECT_EQ(candidate.back().paintOrdinal, 257U);
    EXPECT_EQ(published.front().worldRect.x, 0.0F);
    EXPECT_EQ(published[129].worldRect.x, 129.0F);
    EXPECT_EQ(published.back().worldRect.x, 256.0F);
    builder.publish(published, candidate);
    EXPECT_EQ(published.data(), original);
    for (usize i = 0; i < layout.size(); ++i)
    {
        EXPECT_EQ(published[i].worldRect.x, layout[i].worldRect.x);
        EXPECT_EQ(published[i].paintOrdinal, i + 1);
    }

    // Reject a sparse candidate at the next stage. No partial edits escape,
    // and a retry cannot use the rejected offsets or the old staging flags.
    layout[0].worldRect.x = 42.0F;
    layout[256].worldRect.x = 43.0F;
    builder.invalidateEntry(0);
    builder.invalidateEntry(256);
    ASSERT_TRUE(build());
    ASSERT_EQ(candidate.size(), 33U);
    EXPECT_EQ(published.front().worldRect.x, 1000.0F);
    EXPECT_EQ(published.back().worldRect.x, 1256.0F);
    layout[256].worldRect.x = 44.0F;
    source = {};
    ASSERT_TRUE(build());
    EXPECT_EQ(source.countCallCount, layout.size());
    builder.publish(published, candidate);
    EXPECT_EQ(published.front().worldRect.x, 42.0F);
    EXPECT_EQ(published.back().worldRect.x, 44.0F);

    // Toggle the final quad alongside an edit at the opposite end of the HUD.
    const auto* storage = published.data();
    for (const usize count : {0U, 1U})
    {
        layout.front().worldRect.x += 1.0F;
        layout.back().worldRect.width = static_cast<float>(count);
        builder.invalidateEntry(0);
        builder.invalidateEntry(256);
        ASSERT_TRUE(build());
        EXPECT_EQ(candidate.size(), 32U + count);
        EXPECT_EQ(published.size(), 257U - count);
        EXPECT_EQ(published.front().worldRect.x, layout.front().worldRect.x - 1.0F);
        builder.publish(published, candidate);
        EXPECT_EQ(published.data(), storage);
        ASSERT_EQ(published.size(), 256U + count);
        EXPECT_EQ(published.back().paintOrdinal, published.size());
        EXPECT_EQ(published.back().worldRect.x, layout[published.size() - 1].worldRect.x);
    }
}

TEST(UIPaintSnapshotBuilderTests, DisjointUpdatesKeepGapsWhenClippingChangesTheActualLength)
{
    std::array<UI::UICommittedLayoutEntry, 385> layout{};
    for (usize i = 0; i < layout.size(); i += 32) { layout[i].worldRect = {.x = static_cast<float>(i), .width = 1.0F}; }
    // The preflight bound stays fixed while actual glyph counts grow and shrink.
    auto adapter = PaintSourceAdapter;
    adapter.countEntries = [](const void* context, const UI::UICommittedLayoutEntry& entry) -> Core::Result<usize> {
        if (entry.worldRect.x != 0.0F) { return usize{3}; }
        return countEntries(context, entry);
    };
    UI::Detail::UIPaintSnapshotBuilder builder(37, layout.size(), *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> published, candidate;
    published.reserve(37);
    candidate.reserve(37);
    const auto build = [&] { return builder.build(candidate, layout, published, &source, adapter); };
    const auto check = [&] {
        usize pos = 0;
        for (const auto& entry : layout)
        {
            for (usize j = 0; j < static_cast<usize>(entry.worldRect.width); ++j)
            {
                ASSERT_LT(pos, published.size());
                EXPECT_EQ(published[pos].worldRect.x, entry.worldRect.x);
                EXPECT_EQ(published[pos].paintOrdinal, pos + 1);
                ++pos;
            }
        }
        EXPECT_EQ(pos, published.size());
    };
    ASSERT_TRUE(build());
    builder.publish(published, candidate);
    const auto* storage = published.data();
    // The first edit shifts one middle entry. Later edits shift the two
    // suffix entries instead. The two aligned gaps never need staging.
    struct Change final { float width; usize staged; };
    constexpr std::array changes{Change{1.0F, 5}, Change{3.0F, 8}, Change{0.0F, 5}, Change{1.0F, 6}};
    for (const auto [width, staged] : changes)
    {
        layout[32].worldRect.width = 2.0F;
        layout[96].worldRect.width = 0.0F;
        layout[224].worldRect.x += 1.0F;
        layout[320].worldRect.width = width;
        for (const u32 i : {32U, 96U, 224U, 320U}) { builder.invalidateEntry(i); }
        source = {};
        const usize oldSize = published.size();
        ASSERT_TRUE(build());
        EXPECT_EQ(source.appendCallCount, 4U);
        EXPECT_EQ(candidate.size(), staged);
        EXPECT_EQ(published.size(), oldSize);
        builder.publish(published, candidate);
        EXPECT_EQ(published.data(), storage);
        check();
    }
}

TEST(UIPaintSnapshotBuilderTests, DynamicBlockUsesActualOffsetsAndCleanBlocksReserveTheirUpperBound)
{
    std::array<UI::UICommittedLayoutEntry, 65> layout{};
    layout[0].worldRect = {.x = 1.0F, .width = 1.0F};
    layout[32].worldRect = {.x = 2.0F, .width = 1.0F};
    layout[64].worldRect = {.x = 3.0F, .width = 1.0F};
    constexpr UI::Detail::UIPaintSnapshotSourceAdapter adapter{
        .countEntries = [](const void* context, const UI::UICommittedLayoutEntry& entry) -> Core::Result<usize> {
            // One glyph in the first block is clipped during assembly.
            if (entry.worldRect.x == 1.0F) { return usize{2}; }
            return countEntries(context, entry);
        },
        .appendEntries = &appendEntries,
        .requiresRefresh = [](const void*, const UI::UICommittedLayoutEntry& entry) noexcept {
            return entry.worldRect.x == 2.0F;
        },
    };
    UI::Detail::UIPaintSnapshotBuilder builder(4, layout.size(), *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> previous, output;
    previous.reserve(4);
    output.reserve(4);
    ASSERT_TRUE(builder.build(output, layout, previous, &source, adapter));
    builder.publish(previous, output);
    ASSERT_EQ(previous.size(), 3U);

    // No explicit invalidation. The middle block must refresh even at zero output.
    layout[32].worldRect.width = 0.0F;
    source = {};
    ASSERT_TRUE(builder.build(output, layout, previous, &source, adapter));
    EXPECT_EQ(source.countCallCount, 32U);
    EXPECT_EQ(source.appendCallCount, 0U);
    ASSERT_EQ(output.size(), 2U);
    EXPECT_EQ(output[0].worldRect.x, 1.0F);
    EXPECT_EQ(output[1].worldRect.x, 3.0F);
    EXPECT_EQ(output[1].paintOrdinal, 2U);
    builder.publish(previous, output);

    layout[32].worldRect.width = 2.0F;
    const auto rejected = builder.build(output, layout, previous, &source, adapter);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::CapacityExceeded);
    EXPECT_EQ(output.size(), 3U);
    EXPECT_EQ(previous.size(), 2U);
}

TEST(UIPaintSnapshotBuilderTests, SkipsInvisibleEntriesAndBuildsStableOrdinals)
{
    UI::Detail::UIPaintSnapshotBuilder builder(4, 3, *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    const std::array layoutEntries{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 2.0F}},
        UI::UICommittedLayoutEntry{
            .worldRect = {.width = 4.0F},
            .effectiveVisibility = UI::UIVisibility::Hidden,
        },
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(4);
    output.push_back(UI::UICommittedPaintEntry{.paintOrdinal = 99});
    const Core::Status buildStatus = builder.build(output, layoutEntries, {}, &source, PaintSourceAdapter);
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
    // Cross a block boundary and the partial last block. Deliberately use a
    // different preorder to model layout entries sorted by paint layer.
    constexpr std::array<usize, 4> positions{0, 31, 32, LayoutSize - 1};
    for (usize i = 0; i < positions.size(); ++i)
    {
        auto& entry = layout[positions[i]];
        entry.layoutOrdinal = static_cast<u32>(positions.size() - i);
        entry.worldRect = {.x = static_cast<float>(entry.layoutOrdinal), .width = 1.0F};
    }

    UI::Detail::UIPaintSnapshotBuilder builder(positions.size(), LayoutSize, *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(positions.size());
    const auto status = builder.build(output, layout, {}, &source, PaintSourceAdapter);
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

TEST(UIPaintSnapshotBuilderTests, ReusedBlocksDropOldBitsAcrossDenseSparseAndEmptyBuilds)
{
    std::array<UI::UICommittedLayoutEntry, 9> layout{};
    for (auto& entry : layout) { entry.worldRect.width = 1.0F; }
    UI::Detail::UIPaintSnapshotBuilder builder(layout.size(), layout.size(), *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(layout.size());
    ASSERT_TRUE(builder.build(output, layout, {}, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, layout.size());
    EXPECT_EQ(output.size(), layout.size());

    source = {};
    layout = {};
    layout[4].worldRect.width = 2.0F;
    ASSERT_TRUE(builder.build(output, layout, {}, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, 1U);
    ASSERT_EQ(output.size(), 2U);
    EXPECT_EQ(output[0].paintOrdinal, 1U);
    EXPECT_EQ(output[1].paintOrdinal, 2U);

    source = {};
    layout[4].effectiveVisibility = UI::UIVisibility::Collapsed;
    ASSERT_TRUE(builder.build(output, layout, {}, &source, PaintSourceAdapter));
    EXPECT_EQ(source.countCallCount, layout.size() - 1);
    EXPECT_EQ(source.appendCallCount, 0U);
    EXPECT_TRUE(output.empty());
    ASSERT_TRUE(builder.build(output, {}, {}, &source, PaintSourceAdapter));
    EXPECT_TRUE(output.empty());
}

TEST(UIPaintSnapshotBuilderTests, ReportsCapacityAndSourceFailures)
{
    UI::Detail::UIPaintSnapshotBuilder builder(2, 2, *std::pmr::get_default_resource());
    PaintSnapshotSource source{};
    const std::array oversized{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 2.0F}},
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };

    std::pmr::vector<UI::UICommittedPaintEntry> output;
    output.reserve(2);
    output.push_back(UI::UICommittedPaintEntry{.paintOrdinal = 99});
    const auto exhausted = builder.build(output, oversized, {}, &source, PaintSourceAdapter);
    ASSERT_FALSE(exhausted.has_value());
    EXPECT_EQ(exhausted.error().code, UI::UIErrorCode::CapacityExceeded);

    source.rejectNegativeX = true;
    const std::array invalid{
        UI::UICommittedLayoutEntry{.worldRect = {.width = 3.0F}},
        UI::UICommittedLayoutEntry{.worldRect = {.x = -1.0F, .width = 1.0F}},
    };
    const auto rejected = builder.build(output, invalid, {}, &source, PaintSourceAdapter);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, UI::UIErrorCode::InvalidNode);

    const auto missingSource = builder.build(output, invalid, {}, nullptr, PaintSourceAdapter);
    ASSERT_FALSE(missingSource.has_value());
    EXPECT_EQ(missingSource.error().code, Core::CoreErrorCode::Internal);
    UI::Detail::UIPaintSnapshotBuilder empty(2, 0, *std::pmr::get_default_resource());
    const auto missingBlocks = empty.build(output, oversized, {}, &source, PaintSourceAdapter);
    ASSERT_FALSE(missingBlocks.has_value());
    EXPECT_EQ(missingBlocks.error().code, Core::CoreErrorCode::Internal);
    EXPECT_EQ(source.appendCallCount, 0U);
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output.front().paintOrdinal, 99U);

    const std::array retry{
        UI::UICommittedLayoutEntry{},
        UI::UICommittedLayoutEntry{.worldRect = {.width = 1.0F}},
    };
    ASSERT_TRUE(builder.build(output, retry, {}, &source, PaintSourceAdapter));
    EXPECT_EQ(source.appendCallCount, 1U);
    ASSERT_EQ(output.size(), 1U);
    EXPECT_EQ(output.front().paintOrdinal, 1U);
}

} // namespace
} // namespace Tina::Tests
