#include <gtest/gtest.h>

#include <tina/render/FramePin.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderErrors.hpp>
#include <tina/render/UIDisplayList.hpp>

#include <array>
#include <limits>
#include <memory_resource>
#include <new>
#include <optional>

namespace Tina::Tests {
namespace {

class TrackingMemoryResource final : public std::pmr::memory_resource {
  public:
    usize allocationCount = 0;
    usize deallocationCount = 0;
    bool rejectAllocations = false;

  private:
    void* do_allocate(usize bytes, usize alignment) override
    {
        if (rejectAllocations)
        {
            throw std::bad_alloc{};
        }
        ++allocationCount;
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }

    void do_deallocate(void* pointer, usize bytes, usize alignment) override
    {
        ++deallocationCount;
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }
};

[[nodiscard]] constexpr Render::UIPremultipliedRgba8 opaque(u8 red, u8 green, u8 blue) noexcept
{
    return {.red = red, .green = green, .blue = blue, .alpha = 255};
}

[[nodiscard]] Render::UIDisplayListBuilder
createBuilder(Render::UIDisplayListCapacity capacity,
              std::pmr::memory_resource& storage = *std::pmr::get_default_resource())
{
    auto result = Render::UIDisplayListBuilder::Create(capacity, storage);
    EXPECT_TRUE(result.has_value());
    return std::move(*result);
}

[[nodiscard]] Render::FrameResourceRef internTexture(Render::RenderFramePacket& packet, u64 bindingKey)
{
    auto result = packet.intern(
        {
            .kind = Render::FrameResourceKind::Texture2D,
            .deviceBindingKey = bindingKey,
        },
        Render::FramePin{Render::FramePinKind::Custom, bindingKey, nullptr, nullptr});
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? *result : Render::FrameResourceRef{};
}

} // namespace

TEST(UIDisplayListTest, RejectsInvalidCapacityAndFixedStorageAllocationFailure)
{
    auto noCommands = Render::UIDisplayListBuilder::Create({.commandCount = 0, .clipCount = 1, .batchCount = 1});
    ASSERT_FALSE(noCommands.has_value());
    EXPECT_EQ(noCommands.error().code, Render::RenderErrorCode::InvalidDisplayListCapacity);

    auto noBatches = Render::UIDisplayListBuilder::Create({.commandCount = 1, .clipCount = 1, .batchCount = 0});
    ASSERT_FALSE(noBatches.has_value());
    EXPECT_EQ(noBatches.error().code, Render::RenderErrorCode::InvalidDisplayListCapacity);

    TrackingMemoryResource storage;
    storage.rejectAllocations = true;
    auto unavailable =
        Render::UIDisplayListBuilder::Create({.commandCount = 1, .clipCount = 1, .batchCount = 1}, storage);
    ASSERT_FALSE(unavailable.has_value());
    EXPECT_EQ(unavailable.error().code, Render::RenderErrorCode::DisplayListStorageAllocationFailed);
}

TEST(UIDisplayListTest, ExactGlyphRectanglesKeepStrictConvexityAndIntegerBounds)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    const auto check = [&](Render::UIPixelRect bounds, Render::UISolidQuadVertices vertices, bool valid) {
        ASSERT_TRUE(builder.beginFrame());
        const auto added = builder.addGlyphQuad({.paintOrdinal = 1, .bounds = bounds,
            .color = opaque(255, 255, 255), .atlasUv = {0, 0, 8, 8}, .vertices = vertices});
        EXPECT_EQ(added.has_value(), valid);
        const auto display = builder.commit();
        ASSERT_EQ(display.has_value(), valid);
        if (valid)
        {
            ASSERT_EQ(display->commands().size(), 1U);
            EXPECT_EQ(display->commands()[0].vertices, vertices);
        }
    };
    constexpr Render::UIPixelRect bounds{-2, -1, 8, 9};
    check(bounds, {{-2, -1}, {6, -1}, {6, 8}, {-2, 8}}, true);
    check(bounds, {{6, -1}, {-2, -1}, {-2, 8}, {6, 8}}, true); // Mirrored winding.
    check(bounds, {{-2, -1}, {-2, -1}, {-2, 8}, {-2, 8}}, false);
    check(bounds, {{-2, -1}, {6, -1}, {6, -1}, {-2, -1}}, false);
    check(bounds, {{-2, -1}, {6, -1}, {6, 8}, {-2.25F, 8}}, false);
    check(bounds, {{-2, -1}, {6, -1}, {6, 8}, {5, 0}}, false); // Concave.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(bounds, {{-2, -1}, {6, nan}, {6, 8}, {-2, 8}}, false);
    const float inf = std::numeric_limits<float>::infinity();
    check(bounds, {{-2, -1}, {inf, -1}, {inf, 8}, {-2, 8}}, false);
    // Rounding the integer right edge to float would accept a one-pixel overrun.
    check({16777216, 0, 3, 8}, {{16777216, 0}, {16777220, 0}, {16777220, 8}, {16777216, 8}}, false);
}

TEST(UIDisplayListTest, BitmapAndOutlineGlyphsSplitBatchesBySamplingNotPerGlyphColor)
{
    auto builder = createBuilder({.commandCount = 5, .clipCount = 0, .batchCount = 5});
    ASSERT_TRUE(builder.beginFrame());
    const std::array kinds{Render::UIGlyphImageKind::BitmapCoverage, Render::UIGlyphImageKind::BitmapColor,
        Render::UIGlyphImageKind::Msdf, Render::UIGlyphImageKind::Color, Render::UIGlyphImageKind::BitmapColor};
    for (u32 index = 0; index < kinds.size(); ++index) {
        ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = index, .bounds = {0, 0, 8, 8},
            .color = opaque(20, 40, 60), .atlasUv = {0, 0, 8, 8}, .imageKind = kinds[index],
            .distanceRange = kinds[index] == Render::UIGlyphImageKind::Msdf ? 4.0F : 0.0F}));
    }
    const auto display = builder.commit();
    ASSERT_TRUE(display);
    ASSERT_EQ(display->batches().size(), 3U);
    EXPECT_EQ(display->batches()[0].sampling, Render::UITextureSampling::Nearest);
    EXPECT_EQ(display->batches()[0].commandCount, 2U);
    EXPECT_EQ(display->batches()[1].sampling, Render::UITextureSampling::Linear);
    EXPECT_EQ(display->batches()[1].commandCount, 2U);
    EXPECT_EQ(display->batches()[2].sampling, Render::UITextureSampling::Nearest);
    EXPECT_EQ(display->commands()[1].glyphImageKind, Render::UIGlyphImageKind::BitmapColor);
}

TEST(UIDisplayListTest, ChecksumsBlendModeIndependentlyForEveryDrawKindWithAndWithoutClipping)
{
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1));
    const auto texture = internTexture(packet, 71);
    auto builder = createBuilder({.commandCount = 4, .clipCount = 1, .batchCount = 4});
    constexpr Render::UIPixelRect bounds{0, 0, 12, 12};
    constexpr auto color = opaque(10, 20, 30);
    std::array<u64, 10> checksums{};
    usize count = 0;
    for (bool clipped : {false, true})
    {
        std::optional<Render::UIPixelRect> clip;
        if (clipped)
        {
            clip = Render::UIPixelRect{0, 0, 8, 8};
        }
        // First draw all four with the default mode, then switch just one at a time.
        for (u32 additiveOrdinal = 0; additiveOrdinal <= 4; ++additiveOrdinal)
        {
            const auto mode = [additiveOrdinal](u32 ordinal) {
                return ordinal == additiveOrdinal ? Core::BlendMode::Additive : Core::BlendMode::PremultipliedAlpha;
            };
            ASSERT_TRUE(builder.beginFrame());
            ASSERT_TRUE(builder.addSolidQuad({.paintOrdinal = 1, .bounds = bounds, .color = color,
                                              .effectiveClip = clip, .blendMode = mode(1)}));
            ASSERT_TRUE(builder.addSolidEllipse({.paintOrdinal = 2, .bounds = bounds, .color = color,
                                                 .effectiveClip = clip, .blendMode = mode(2)}));
            ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = 3, .bounds = bounds, .color = color,
                                              .atlasUv = bounds, .effectiveClip = clip, .blendMode = mode(3)}));
            ASSERT_TRUE(builder.addImageQuad({.paintOrdinal = 4, .bounds = bounds, .color = color,
                                              .texture = texture, .effectiveClip = clip, .blendMode = mode(4)}));
            const auto view = builder.commit();
            ASSERT_TRUE(view);
            ASSERT_EQ(view->batches().size(), 4U);
            for (usize previous = 0; previous < count; ++previous)
            {
                EXPECT_NE(view->paintOrderChecksum(), checksums[previous]) << count << " vs " << previous;
            }
            checksums[count++] = view->paintOrderChecksum();
        }
    }
}

TEST(UIDisplayListTest, PrunesEmptyTransparentAndFullyClippedQuads)
{
    auto builder = createBuilder({.commandCount = 4, .clipCount = 2, .batchCount = 4});
    ASSERT_TRUE(builder.beginFrame().has_value());

    EXPECT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 0, 10},
                        .color = opaque(1, 2, 3),
                    })
                    .has_value());
    EXPECT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 10, 10},
                        .color = {},
                    })
                    .has_value());
    EXPECT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 2,
                        .bounds = {0, 0, 10, 10},
                        .color = opaque(1, 2, 3),
                        .effectiveClip = Render::UIPixelRect{0, 0, 0, 10},
                    })
                    .has_value());
    EXPECT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 3,
                        .bounds = {0, 0, 10, 10},
                        .color = opaque(1, 2, 3),
                        .effectiveClip = Render::UIPixelRect{20, 20, 5, 5},
                    })
                    .has_value());

    auto committed = builder.commit();
    ASSERT_TRUE(committed.has_value());
    EXPECT_TRUE(committed->empty());
    EXPECT_TRUE(committed->clips().empty());
    EXPECT_TRUE(committed->batches().empty());
    EXPECT_EQ(committed->statistics().prunedEmptyBoundsCount, 1U);
    EXPECT_EQ(committed->statistics().prunedTransparentCount, 1U);
    EXPECT_EQ(committed->statistics().prunedEmptyClipCount, 1U);
    EXPECT_EQ(committed->statistics().prunedOutsideClipCount, 1U);
}

TEST(UIDisplayListTest, InternsClipsByFirstSeenValueAndBatchesOnlyAdjacentCompatibleCommands)
{
    auto builder = createBuilder({.commandCount = 8, .clipCount = 4, .batchCount = 8});
    ASSERT_TRUE(builder.beginFrame().has_value());

    constexpr Render::UIPixelRect firstClip{0, 0, 100, 100};
    constexpr Render::UIPixelRect secondClip{10, 10, 80, 80};
    const std::array<Render::UISolidQuadInput, 5> inputs{{
        {.paintOrdinal = 2, .bounds = {0, 0, 10, 10}, .color = opaque(10, 20, 30), .effectiveClip = firstClip},
        {.paintOrdinal = 4, .bounds = {10, 0, 10, 10}, .color = opaque(20, 30, 40), .effectiveClip = firstClip},
        {.paintOrdinal = 7, .bounds = {20, 0, 10, 10}, .color = opaque(30, 40, 50)},
        {.paintOrdinal = 8, .bounds = {30, 10, 10, 10}, .color = opaque(40, 50, 60), .effectiveClip = secondClip},
        {.paintOrdinal = 11, .bounds = {40, 0, 10, 10}, .color = opaque(50, 60, 70), .effectiveClip = firstClip},
    }};
    for (const auto& input : inputs)
    {
        ASSERT_TRUE(builder.addSolidQuad(input).has_value());
    }

    auto committed = builder.commit();
    ASSERT_TRUE(committed.has_value());
    ASSERT_EQ(committed->commands().size(), 5U);
    ASSERT_EQ(committed->clips().size(), 2U);
    EXPECT_EQ(committed->clips()[0], firstClip);
    EXPECT_EQ(committed->clips()[1], secondClip);

    const auto firstClipId = committed->commands()[0].clip;
    const auto secondClipId = committed->commands()[3].clip;
    EXPECT_TRUE(firstClipId.hasClip());
    EXPECT_TRUE(secondClipId.hasClip());
    EXPECT_NE(firstClipId, secondClipId);
    EXPECT_EQ(committed->commands()[1].clip, firstClipId);
    EXPECT_FALSE(committed->commands()[2].clip.hasClip());
    EXPECT_EQ(committed->commands()[4].clip, firstClipId);
    EXPECT_EQ(committed->commands()[0].paintOrdinal, 2U);
    EXPECT_EQ(committed->commands()[1].paintOrdinal, 4U);
    EXPECT_EQ(committed->commands()[2].paintOrdinal, 7U);
    EXPECT_EQ(committed->commands()[3].paintOrdinal, 8U);
    EXPECT_EQ(committed->commands()[4].paintOrdinal, 11U);
    ASSERT_NE(committed->resolveClip(firstClipId), nullptr);
    ASSERT_NE(committed->resolveClip(secondClipId), nullptr);
    EXPECT_EQ(*committed->resolveClip(firstClipId), firstClip);
    EXPECT_EQ(*committed->resolveClip(secondClipId), secondClip);
    EXPECT_EQ(committed->resolveClip({}), nullptr);

    ASSERT_EQ(committed->batches().size(), 4U);
    EXPECT_EQ(committed->batches()[0].firstCommand, 0U);
    EXPECT_EQ(committed->batches()[0].commandCount, 2U);
    EXPECT_EQ(committed->batches()[0].clip, firstClipId);
    EXPECT_EQ(committed->batches()[1].firstCommand, 2U);
    EXPECT_EQ(committed->batches()[1].commandCount, 1U);
    EXPECT_FALSE(committed->batches()[1].clip.hasClip());
    EXPECT_EQ(committed->batches()[2].clip, secondClipId);
    EXPECT_EQ(committed->batches()[3].clip, firstClipId);

    const u64 firstChecksum = committed->paintOrderChecksum();
    EXPECT_NE(firstChecksum, 0U);
    ASSERT_TRUE(builder.beginFrame().has_value());
    for (const auto& input : inputs)
    {
        ASSERT_TRUE(builder.addSolidQuad(input).has_value());
    }
    auto repeated = builder.commit();
    ASSERT_TRUE(repeated.has_value());
    EXPECT_EQ(repeated->paintOrderChecksum(), firstChecksum);

    auto changedClipInputs = inputs;
    constexpr Render::UIPixelRect changedFirstClip{0, 0, 99, 100};
    changedClipInputs[0].effectiveClip = changedFirstClip;
    changedClipInputs[1].effectiveClip = changedFirstClip;
    changedClipInputs[4].effectiveClip = changedFirstClip;
    ASSERT_TRUE(builder.beginFrame().has_value());
    for (const auto& input : changedClipInputs)
    {
        ASSERT_TRUE(builder.addSolidQuad(input).has_value());
    }
    auto changedClip = builder.commit();
    ASSERT_TRUE(changedClip.has_value());
    EXPECT_NE(changedClip->paintOrderChecksum(), firstChecksum);
}

TEST(UIDisplayListTest, ReusesANonLastClipAcrossDrawKindsAfterAnUnclippedBatchAtCapacity)
{
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1));
    const auto texture = internTexture(packet, 71);
    auto builder = createBuilder({.commandCount = 9, .clipCount = 3, .batchCount = 8});
    constexpr Render::UIPixelRect bounds{0, 0, 12, 12};
    constexpr auto color = opaque(10, 20, 30);
    constexpr std::array clips{Render::UIPixelRect{0, 0, 8, 8}, Render::UIPixelRect{0, 0, 8, 9},
                               Render::UIPixelRect{0, 0, 8, 10}};
    ASSERT_TRUE(builder.beginFrame());
    for (u32 index = 0; index < clips.size(); ++index)
    {
        ASSERT_TRUE(builder.addSolidQuad({.paintOrdinal = index, .bounds = bounds, .color = color,
                                          .effectiveClip = clips[index]}));
    }
    ASSERT_TRUE(builder.addSolidQuad({.paintOrdinal = 3, .bounds = bounds, .color = color}));
    for (u32 ordinal : {4U, 5U})
    {
        ASSERT_TRUE(builder.addGlyphQuad({.paintOrdinal = ordinal, .bounds = bounds, .color = color,
                                          .atlasUv = bounds, .effectiveClip = clips[1]}));
    }
    ASSERT_TRUE(builder.addImageQuad({.paintOrdinal = 6, .bounds = bounds, .color = color,
                                      .texture = texture, .effectiveClip = clips[1]}));
    ASSERT_TRUE(builder.addSolidEllipse({.paintOrdinal = 7, .bounds = bounds, .color = color,
                                         .effectiveClip = clips[1]}));
    ASSERT_TRUE(builder.addSolidEllipse({.paintOrdinal = 8, .bounds = bounds, .color = color,
                                         .effectiveClip = clips[2]}));

    const auto view = builder.commit();
    ASSERT_TRUE(view);
    ASSERT_EQ(view->clips().size(), clips.size());
    ASSERT_EQ(view->commands().size(), 9U);
    ASSERT_EQ(view->batches().size(), 8U);
    EXPECT_FALSE(view->batches()[3].clip.hasClip());
    EXPECT_EQ(view->batches()[4].commandCount, 2U);
    for (u32 index = 4; index <= 7; ++index)
    {
        EXPECT_EQ(view->commands()[index].clip, view->commands()[1].clip);
        EXPECT_EQ(view->resolveClip(view->commands()[index].clip), &view->clips()[1]);
    }
    EXPECT_EQ(view->batches().back().clip, view->commands()[2].clip);
    EXPECT_EQ(view->resolveClip(view->batches().back().clip), &view->clips()[2]);
}

TEST(UIDisplayListTest, PreservesFirstSeenClipIdsAcrossIndexGrowthCollisionsAndFrameReuse)
{
    TrackingMemoryResource storage;
    auto builder = createBuilder({.commandCount = 258, .clipCount = 129, .batchCount = 258}, storage);
    ASSERT_EQ(storage.allocationCount, 3U);
    storage.rejectAllocations = true;
    constexpr Render::UIPixelRect bounds{0, 0, 8, 8};
    constexpr auto color = opaque(10, 20, 30);
    // Non-power-of-two counts force collisions. Change the keys on each
    // frame and cross each growth boundary in both directions.
    for (u32 count : {129U, 31U, 32U, 33U, 63U, 64U, 65U, 127U, 128U})
    {
        SCOPED_TRACE(count);
        const auto clipAt = [count](u32 i) {
            return Render::UIPixelRect{-static_cast<i32>(i * 32U), -1, 8192U, count};
        };
        ASSERT_TRUE(builder.beginFrame());
        for (u32 i = 0; i < count; ++i)
        {
            ASSERT_TRUE(builder.addSolidQuad({.paintOrdinal = i, .bounds = bounds, .color = color,
                                              .effectiveClip = clipAt(i)}));
        }
        for (u32 i = 0; i < count; ++i)
        {
            ASSERT_TRUE(builder.addSolidEllipse({.paintOrdinal = count + i, .bounds = bounds, .color = color,
                                                 .effectiveClip = clipAt(i)}));
        }
        const auto view = builder.commit();
        ASSERT_TRUE(view);
        ASSERT_EQ(view->clips().size(), count);
        ASSERT_EQ(view->commands().size(), count * 2U);
        ASSERT_EQ(view->batches().size(), count * 2U);
        for (u32 i = 0; i < count; ++i)
        {
            EXPECT_EQ(view->clips()[i], clipAt(i));
            EXPECT_EQ(view->resolveClip(view->commands()[i].clip), &view->clips()[i]);
            EXPECT_EQ(view->commands()[count + i].clip, view->commands()[i].clip);
            EXPECT_EQ(view->batches()[count + i].clip, view->commands()[i].clip);
        }
    }
    EXPECT_EQ(storage.allocationCount, 3U);
}

TEST(UIDisplayListTest, RebuildsClipIndexAfterCapacityRollbackAndMoveDuringBuild)
{
    auto original = createBuilder({.commandCount = 34, .clipCount = 33, .batchCount = 34});
    const auto quad = [](u32 ordinal, u32 width) {
        return Render::UISolidQuadInput{.paintOrdinal = ordinal, .bounds = {0, 0, 8, 8},
                                        .color = opaque(10, 20, 30),
                                        .effectiveClip = Render::UIPixelRect{0, 0, width, 8}};
    };
    ASSERT_TRUE(original.beginFrame());
    for (u32 i = 0; i < 33; ++i)
    {
        ASSERT_TRUE(original.addSolidQuad(quad(i, i + 1U)));
    }
    auto builder = std::move(original);
    const auto overflow = builder.addSolidQuad(quad(33, 34));
    ASSERT_FALSE(overflow);
    EXPECT_EQ(overflow.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    ASSERT_FALSE(builder.commit());
    EXPECT_TRUE(builder.publishedView().empty());

    ASSERT_TRUE(builder.beginFrame());
    for (u32 i = 0; i < 33; ++i)
    {
        ASSERT_TRUE(builder.addSolidQuad(quad(i, 33U - i)));
    }
    ASSERT_TRUE(builder.addSolidQuad(quad(33, 33)));
    const auto view = builder.commit();
    ASSERT_TRUE(view);
    ASSERT_EQ(view->clips().size(), 33U);
    ASSERT_EQ(view->commands().size(), 34U);
    EXPECT_EQ(view->clips().front().width, 33U);
    EXPECT_EQ(view->resolveClip(view->commands().back().clip), &view->clips().front());
}

TEST(UIDisplayListTest, CapacityFailureRollsBackTheWholeUnpublishedBuild)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 2});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 10, 10},
                        .color = opaque(1, 2, 3),
                        .effectiveClip = Render::UIPixelRect{0, 0, 10, 10},
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 1,
                        .bounds = {10, 0, 10, 10},
                        .color = opaque(2, 3, 4),
                    })
                    .has_value());

    auto exceeded = builder.addSolidQuad({
        .paintOrdinal = 2,
        .bounds = {20, 0, 10, 10},
        .color = opaque(3, 4, 5),
    });
    ASSERT_FALSE(exceeded.has_value());
    EXPECT_EQ(exceeded.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());

    auto commit = builder.commit();
    ASSERT_FALSE(commit.has_value());
    EXPECT_EQ(commit.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 1U);
    EXPECT_EQ(builder.statistics().capacityFailureCount, 1U);

    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto recovered = builder.commit();
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered->commands().size(), 1U);
}

TEST(UIDisplayListTest, BatchAndClipCapacityArePreflightedBeforeMutation)
{
    auto batchLimited = createBuilder({.commandCount = 3, .clipCount = 1, .batchCount = 1});
    ASSERT_TRUE(batchLimited.beginFrame().has_value());
    ASSERT_TRUE(batchLimited
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 10, 10},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto batchFailure = batchLimited.addSolidQuad({
        .paintOrdinal = 1,
        .bounds = {10, 0, 10, 10},
        .color = opaque(2, 2, 2),
        .effectiveClip = Render::UIPixelRect{10, 0, 10, 10},
    });
    ASSERT_FALSE(batchFailure.has_value());
    EXPECT_EQ(batchFailure.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_FALSE(batchLimited.commit().has_value());

    auto clipLimited = createBuilder({.commandCount = 3, .clipCount = 1, .batchCount = 3});
    ASSERT_TRUE(clipLimited.beginFrame().has_value());
    ASSERT_TRUE(clipLimited
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 10, 10},
                        .color = opaque(1, 1, 1),
                        .effectiveClip = Render::UIPixelRect{0, 0, 10, 10},
                    })
                    .has_value());
    auto clipFailure = clipLimited.addSolidQuad({
        .paintOrdinal = 1,
        .bounds = {10, 0, 10, 10},
        .color = opaque(2, 2, 2),
        .effectiveClip = Render::UIPixelRect{10, 0, 10, 10},
    });
    ASSERT_FALSE(clipFailure.has_value());
    EXPECT_EQ(clipFailure.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_FALSE(clipLimited.commit().has_value());
}

TEST(UIDisplayListTest, InvalidPremultipliedColorFailsAndRollsBackTheBuild)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 2});
    ASSERT_TRUE(builder.beginFrame().has_value());
    auto invalid = builder.addSolidQuad({
        .paintOrdinal = 0,
        .bounds = {0, 0, 10, 10},
        .color = {.red = 2, .green = 0, .blue = 0, .alpha = 1},
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidPremultipliedColor);
    auto commit = builder.commit();
    ASSERT_FALSE(commit.has_value());
    EXPECT_EQ(commit.error().code, Render::RenderErrorCode::InvalidPremultipliedColor);
    EXPECT_EQ(builder.statistics().invalidInputFailureCount, 1U);
}

TEST(UIDisplayListTest, SolidQuadCornerRadiiAreValidatedStoredAndChecksummed)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 20, 10},
                        .color = opaque(10, 20, 30),
                        .cornerRadii = {
                            .topLeft = 4.0F,
                            .topRight = 3.0F,
                            .bottomRight = 2.0F,
                            .bottomLeft = 1.0F,
                        },
                    })
                    .has_value());
    auto rounded = builder.commit();
    ASSERT_TRUE(rounded.has_value());
    ASSERT_EQ(rounded->commands().size(), 1U);
    EXPECT_EQ(rounded->commands().front().cornerRadii,
              (Render::UIPixelCornerRadii{
                  .topLeft = 4.0F,
                  .topRight = 3.0F,
                  .bottomRight = 2.0F,
                  .bottomLeft = 1.0F,
              }));
    const u64 roundedChecksum = rounded->paintOrderChecksum();

    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 20, 10},
                        .color = opaque(10, 20, 30),
                        .cornerRadii = {
                            .topLeft = 1.0F,
                            .topRight = 2.0F,
                            .bottomRight = 3.0F,
                            .bottomLeft = 4.0F,
                        },
                    })
                    .has_value());
    auto reordered = builder.commit();
    ASSERT_TRUE(reordered.has_value());
    EXPECT_NE(reordered->paintOrderChecksum(), roundedChecksum);

    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 20, 10},
                        .color = opaque(10, 20, 30),
                    })
                    .has_value());
    auto square = builder.commit();
    ASSERT_TRUE(square.has_value());
    EXPECT_NE(square->paintOrderChecksum(), roundedChecksum);

    ASSERT_TRUE(builder.beginFrame().has_value());
    auto oversized = builder.addSolidQuad({
        .paintOrdinal = 0,
        .bounds = {0, 0, 20, 10},
        .color = opaque(10, 20, 30),
        .cornerRadii = {.bottomRight = 5.5F},
    });
    ASSERT_FALSE(oversized.has_value());
    EXPECT_EQ(oversized.error().code, Render::RenderErrorCode::InvalidDrawCommand);
    EXPECT_FALSE(builder.commit().has_value());
}

TEST(UIDisplayListTest, SolidEllipseStoresFillAndStrokeInOneBatchAndChecksumsStrokeWidth)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 1, .batchCount = 1});
    constexpr Render::UIPixelRect Clip{0, 0, 40, 20};
    constexpr std::array<Render::UISolidEllipseInput, 2> Ellipses{{
        {
            .paintOrdinal = 2,
            .bounds = {0, 0, 20, 10},
            .color = opaque(10, 20, 30),
            .effectiveClip = Clip,
        },
        {
            .paintOrdinal = 5,
            .bounds = {20, 0, 20, 10},
            .color = opaque(30, 20, 10),
            .strokeWidth = 2.5F,
            .effectiveClip = Clip,
        },
    }};

    ASSERT_TRUE(builder.beginFrame().has_value());
    for (const Render::UISolidEllipseInput& ellipse : Ellipses)
    {
        ASSERT_TRUE(builder.addSolidEllipse(ellipse).has_value());
    }
    auto committed = builder.commit();
    ASSERT_TRUE(committed.has_value());
    ASSERT_EQ(committed->commands().size(), 2U);
    EXPECT_EQ(committed->commands()[0].kind, Render::UIDrawCommandKind::SolidEllipse);
    EXPECT_FLOAT_EQ(committed->commands()[0].strokeWidth, 0.0F);
    EXPECT_EQ(committed->commands()[1].kind, Render::UIDrawCommandKind::SolidEllipse);
    EXPECT_FLOAT_EQ(committed->commands()[1].strokeWidth, 2.5F);
    ASSERT_EQ(committed->batches().size(), 1U);
    EXPECT_EQ(committed->batches().front().kind, Render::UIDrawCommandKind::SolidEllipse);
    EXPECT_EQ(committed->batches().front().commandCount, 2U);
    EXPECT_EQ(committed->statistics().solidQuadCommandCount, 0U);
    EXPECT_EQ(committed->statistics().solidEllipseCommandCount, 2U);
    const u64 strokedChecksum = committed->paintOrderChecksum();
    EXPECT_NE(strokedChecksum, 0U);

    auto changedStroke = Ellipses;
    changedStroke[1].strokeWidth = 1.5F;
    ASSERT_TRUE(builder.beginFrame().has_value());
    for (const Render::UISolidEllipseInput& ellipse : changedStroke)
    {
        ASSERT_TRUE(builder.addSolidEllipse(ellipse).has_value());
    }
    auto changed = builder.commit();
    ASSERT_TRUE(changed.has_value());
    EXPECT_NE(changed->paintOrderChecksum(), strokedChecksum);
}

TEST(UIDisplayListTest, SolidEllipseRejectsInvalidStrokeWidths)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    constexpr auto Valid = Render::UISolidEllipseInput{
        .paintOrdinal = 1,
        .bounds = {0, 0, 20, 10},
        .color = opaque(10, 20, 30),
    };
    const std::array invalidStrokeWidths{
        -1.0F,
        5.5F,
        (std::numeric_limits<float>::quiet_NaN)(),
    };

    for (float strokeWidth : invalidStrokeWidths)
    {
        ASSERT_TRUE(builder.beginFrame().has_value());
        auto input = Valid;
        input.strokeWidth = strokeWidth;
        auto rejected = builder.addSolidEllipse(input);
        ASSERT_FALSE(rejected.has_value());
        EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidDrawCommand);
        EXPECT_FALSE(builder.commit().has_value());
    }
    EXPECT_EQ(builder.statistics().invalidInputFailureCount, invalidStrokeWidths.size());
}

TEST(UIDisplayListTest, PerformsNoFurtherPmrAllocationsAfterCreate)
{
    TrackingMemoryResource storage;
    {
        auto builder = createBuilder({.commandCount = 8, .clipCount = 4, .batchCount = 8}, storage);
        const usize createAllocationCount = storage.allocationCount;
        EXPECT_EQ(createAllocationCount, 3U);

        for (u32 frame = 0; frame < 300; ++frame)
        {
            ASSERT_TRUE(builder.beginFrame().has_value());
            for (u32 command = 0; command < 8; ++command)
            {
                ASSERT_TRUE(builder
                                .addSolidQuad({
                                    .paintOrdinal = command,
                                    .bounds = {static_cast<i32>(command), 0, 1, 1},
                                    .color = opaque(1, 2, 3),
                                    .effectiveClip = Render::UIPixelRect{0, 0, 8, 1},
                                })
                                .has_value());
            }
            auto committed = builder.commit();
            ASSERT_TRUE(committed.has_value());
            EXPECT_EQ(committed->commands().size(), 8U);
            EXPECT_EQ(committed->batches().size(), 1U);
        }
        EXPECT_EQ(storage.allocationCount, createAllocationCount);
    }
    EXPECT_EQ(storage.allocationCount, storage.deallocationCount);
}

TEST(UIDisplayListTest, EnforcesExplicitBuildTransactionState)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    auto withoutBegin = builder.addSolidQuad({.paintOrdinal = 0, .bounds = {0, 0, 1, 1}, .color = opaque(1, 1, 1)});
    ASSERT_FALSE(withoutBegin.has_value());
    EXPECT_EQ(withoutBegin.error().code, Render::RenderErrorCode::DisplayListBuildNotOpen);
    EXPECT_FALSE(builder.commit().has_value());

    ASSERT_TRUE(builder.beginFrame().has_value());
    auto duplicateBegin = builder.beginFrame();
    ASSERT_FALSE(duplicateBegin.has_value());
    EXPECT_EQ(duplicateBegin.error().code, Render::RenderErrorCode::DisplayListBuildAlreadyOpen);
    builder.rollback();
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_EQ(builder.statistics().rolledBackBuildCount, 1U);
}

TEST(UIDisplayListTest, MoveTransfersEveryFixedStorageBlockExactlyOnce)
{
    TrackingMemoryResource storage;
    {
        auto result =
            Render::UIDisplayListBuilder::Create({.commandCount = 2, .clipCount = 1, .batchCount = 2}, storage);
        ASSERT_TRUE(result.has_value());
        Render::UIDisplayListBuilder first = std::move(*result);
        Render::UIDisplayListBuilder second = std::move(first);
        ASSERT_TRUE(second.beginFrame().has_value());
        ASSERT_TRUE(second
                        .addSolidQuad({
                            .paintOrdinal = 0,
                            .bounds = {0, 0, 1, 1},
                            .color = opaque(1, 1, 1),
                            .effectiveClip = Render::UIPixelRect{0, 0, 1, 1},
                        })
                        .has_value());
        ASSERT_TRUE(second.commit().has_value());
        EXPECT_EQ(storage.allocationCount, 3U);
        EXPECT_EQ(storage.deallocationCount, 0U);
    }
    EXPECT_EQ(storage.allocationCount, 3U);
    EXPECT_EQ(storage.deallocationCount, 3U);
}

TEST(UIDisplayListTest, RejectsDuplicateOrDecreasingPaintOrdinals)
{
    auto builder = createBuilder({.commandCount = 3, .clipCount = 0, .batchCount = 1});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 5,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto duplicate = builder.addSolidQuad({
        .paintOrdinal = 5,
        .bounds = {1, 0, 1, 1},
        .color = opaque(1, 1, 1),
    });
    ASSERT_FALSE(duplicate.has_value());
    EXPECT_EQ(duplicate.error().code, Render::RenderErrorCode::InvalidDrawCommand);
    auto duplicateCommit = builder.commit();
    ASSERT_FALSE(duplicateCommit.has_value());
    EXPECT_EQ(duplicateCommit.error().code, Render::RenderErrorCode::InvalidDrawCommand);

    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 5,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto decreasing = builder.addSolidQuad({
        .paintOrdinal = 4,
        .bounds = {1, 0, 1, 1},
        .color = opaque(1, 1, 1),
    });
    ASSERT_FALSE(decreasing.has_value());
    EXPECT_EQ(decreasing.error().code, Render::RenderErrorCode::InvalidDrawCommand);
    EXPECT_FALSE(builder.commit().has_value());
}

TEST(UIDisplayListTest, BeginningAReplacementBuildInvalidatesThePreviousSingleBufferView)
{
    auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 0,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto first = builder.commit();
    ASSERT_TRUE(first.has_value());
    ASSERT_EQ(first->commands().size(), 1U);

    ASSERT_TRUE(builder.beginFrame().has_value());
    EXPECT_TRUE(builder.publishedView().empty());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 2,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto overflow = builder.addSolidQuad({
        .paintOrdinal = 3,
        .bounds = {1, 0, 1, 1},
        .color = opaque(1, 1, 1),
    });
    ASSERT_FALSE(overflow.has_value());
    EXPECT_EQ(overflow.error().code, Render::RenderErrorCode::DisplayListCapacityExceeded);
    EXPECT_TRUE(builder.publishedView().empty());
    EXPECT_FALSE(builder.commit().has_value());
    EXPECT_TRUE(builder.publishedView().empty());
}

TEST(UIDisplayListTest, AcceptsGlyphCommandsAndBatchesByClipAndAtlasPage)
{
    auto builder = createBuilder({.commandCount = 4, .clipCount = 2, .batchCount = 4});
    ASSERT_TRUE(builder.beginFrame().has_value());

    constexpr Render::UIPixelRect clip{0, 0, 100, 100};
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 8, 8},
                        .color = opaque(10, 20, 30),
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addGlyphQuad({
                        .paintOrdinal = 2,
                        .bounds = {8, 0, 8, 8},
                        .color = opaque(255, 255, 255),
                        .atlasUv = {0, 0, 4, 4},
                        .atlasPage = 0,
                        .effectiveClip = clip,
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addGlyphQuad({
                        .paintOrdinal = 3,
                        .bounds = {16, 0, 8, 8},
                        .color = opaque(255, 255, 255),
                        .atlasUv = {4, 0, 4, 4},
                        .atlasPage = 0,
                        .effectiveClip = clip,
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addGlyphQuad({
                        .paintOrdinal = 4,
                        .bounds = {24, 0, 8, 8},
                        .color = opaque(255, 255, 255),
                        .atlasUv = {0, 4, 4, 4},
                        .atlasPage = 1,
                        .effectiveClip = clip,
                    })
                    .has_value());

    auto committed = builder.commit();
    ASSERT_TRUE(committed.has_value());
    ASSERT_EQ(committed->commands().size(), 4U);
    EXPECT_EQ(committed->commands()[0].kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(committed->commands()[1].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(committed->commands()[1].atlasUv, (Render::UIPixelRect{0, 0, 4, 4}));
    EXPECT_EQ(committed->commands()[1].atlasPage, 0U);
    EXPECT_EQ(committed->commands()[3].atlasPage, 1U);
    EXPECT_EQ(committed->statistics().solidQuadCommandCount, 1U);
    EXPECT_EQ(committed->statistics().glyphCommandCount, 3U);

    // Solid | Glyph page0 (2 cmds, same clip) | Glyph page1
    ASSERT_EQ(committed->batches().size(), 3U);
    EXPECT_EQ(committed->batches()[0].kind, Render::UIDrawCommandKind::SolidQuad);
    EXPECT_EQ(committed->batches()[0].commandCount, 1U);
    EXPECT_EQ(committed->batches()[1].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(committed->batches()[1].commandCount, 2U);
    EXPECT_EQ(committed->batches()[1].atlasPage, 0U);
    EXPECT_EQ(committed->batches()[2].kind, Render::UIDrawCommandKind::Glyph);
    EXPECT_EQ(committed->batches()[2].commandCount, 1U);
    EXPECT_EQ(committed->batches()[2].atlasPage, 1U);
}

TEST(UIDisplayListTest, GlyphRequiresAtlasUvForNonEmptyBoundsAndSharesOrdinalStream)
{
    auto builder = createBuilder({.commandCount = 2, .clipCount = 0, .batchCount = 2});
    ASSERT_TRUE(builder.beginFrame().has_value());
    auto missingUv = builder.addGlyphQuad({
        .paintOrdinal = 1,
        .bounds = {0, 0, 4, 4},
        .color = opaque(1, 1, 1),
        .atlasUv = {},
        .atlasPage = 0,
    });
    ASSERT_FALSE(missingUv.has_value());
    EXPECT_EQ(missingUv.error().code, Render::RenderErrorCode::InvalidDrawCommand);
    EXPECT_FALSE(builder.commit().has_value());

    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addSolidQuad({
                        .paintOrdinal = 5,
                        .bounds = {0, 0, 1, 1},
                        .color = opaque(1, 1, 1),
                    })
                    .has_value());
    auto nonIncreasing = builder.addGlyphQuad({
        .paintOrdinal = 5,
        .bounds = {1, 0, 1, 1},
        .color = opaque(1, 1, 1),
        .atlasUv = {0, 0, 1, 1},
    });
    ASSERT_FALSE(nonIncreasing.has_value());
    EXPECT_EQ(nonIncreasing.error().code, Render::RenderErrorCode::InvalidDrawCommand);
}

TEST(UIDisplayListTest, ImageQuadsBatchByPacketLocalTextureAndSamplingWithoutChecksumBindingIdentity)
{
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const Render::FrameResourceRef texture = internTexture(packet, 71);
    ASSERT_TRUE(texture.hasValue());

    auto builder = createBuilder({.commandCount = 3, .clipCount = 0, .batchCount = 3});
    ASSERT_TRUE(builder.beginFrame().has_value());
    ASSERT_TRUE(builder
                    .addImageQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 8, 4},
                        .color = opaque(255, 255, 255),
                        .texture = texture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F},
                        .sampling = Render::UITextureSampling::Nearest,
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addImageQuad({
                        .paintOrdinal = 2,
                        .bounds = {8, 0, 8, 4},
                        .color = opaque(255, 255, 255),
                        .texture = texture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F},
                        .sampling = Render::UITextureSampling::Nearest,
                    })
                    .has_value());
    ASSERT_TRUE(builder
                    .addImageQuad({
                        .paintOrdinal = 3,
                        .bounds = {16, 0, 8, 4},
                        .color = opaque(255, 255, 255),
                        .texture = texture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F},
                        .sampling = Render::UITextureSampling::Linear,
                    })
                    .has_value());
    auto displayList = builder.commit();
    ASSERT_TRUE(displayList.has_value());
    EXPECT_EQ(displayList->statistics().imageQuadCommandCount, 3U);
    ASSERT_EQ(displayList->batches().size(), 2U);
    EXPECT_EQ(displayList->batches()[0].kind, Render::UIDrawCommandKind::ImageQuad);
    EXPECT_EQ(displayList->batches()[0].texture, texture);
    EXPECT_EQ(displayList->batches()[0].sampling, Render::UITextureSampling::Nearest);
    EXPECT_EQ(displayList->batches()[0].commandCount, 2U);
    EXPECT_EQ(displayList->batches()[1].sampling, Render::UITextureSampling::Linear);
    EXPECT_EQ(displayList->commands()[0].uv,
              (Render::UINormalizedUvRect{.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F}));

    Render::RenderFramePacket otherPacket;
    ASSERT_TRUE(otherPacket.beginFrame(1).has_value());
    const Render::FrameResourceRef otherTexture = internTexture(otherPacket, 72);
    ASSERT_TRUE(otherTexture.hasValue());
    auto checksumBuilder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    ASSERT_TRUE(checksumBuilder.beginFrame().has_value());
    ASSERT_TRUE(checksumBuilder
                    .addImageQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 8, 4},
                        .color = opaque(255, 255, 255),
                        .texture = otherTexture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F},
                        .sampling = Render::UITextureSampling::Nearest,
                    })
                    .has_value());
    auto checksumList = checksumBuilder.commit();
    ASSERT_TRUE(checksumList.has_value());

    auto firstOnlyBuilder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
    ASSERT_TRUE(firstOnlyBuilder.beginFrame().has_value());
    ASSERT_TRUE(firstOnlyBuilder
                    .addImageQuad({
                        .paintOrdinal = 1,
                        .bounds = {0, 0, 8, 4},
                        .color = opaque(255, 255, 255),
                        .texture = texture,
                        .resourceOrdinal = 0,
                        .uv = {.u0 = 0.125F, .v0 = 0.25F, .u1 = 0.5F, .v1 = 0.75F},
                        .sampling = Render::UITextureSampling::Nearest,
                    })
                    .has_value());
    auto firstOnlyList = firstOnlyBuilder.commit();
    ASSERT_TRUE(firstOnlyList.has_value());
    EXPECT_NE(otherTexture, texture);
    EXPECT_EQ(checksumList->paintOrderChecksum(), firstOnlyList->paintOrderChecksum());
}

TEST(UIDisplayListTest, ImageQuadRejectsInvalidPacketResourceUvAndSampling)
{
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(1).has_value());
    const Render::FrameResourceRef texture = internTexture(packet, 73);
    ASSERT_TRUE(texture.hasValue());

    const auto expectRejected = [&](Render::UIImageQuadInput input) {
        auto builder = createBuilder({.commandCount = 1, .clipCount = 0, .batchCount = 1});
        ASSERT_TRUE(builder.beginFrame().has_value());
        auto status = builder.addImageQuad(input);
        ASSERT_FALSE(status.has_value());
        EXPECT_EQ(status.error().code, Render::RenderErrorCode::InvalidDrawCommand);
        EXPECT_FALSE(builder.commit().has_value());
        EXPECT_TRUE(builder.publishedView().empty());
    };

    const Render::UIImageQuadInput valid{
        .paintOrdinal = 1,
        .bounds = {0, 0, 8, 4},
        .color = opaque(255, 255, 255),
        .texture = texture,
        .resourceOrdinal = 0,
        .uv = {.u0 = 0.0F, .v0 = 0.0F, .u1 = 1.0F, .v1 = 1.0F},
        .sampling = Render::UITextureSampling::Linear,
    };

    auto missingTexture = valid;
    missingTexture.texture = {};
    expectRejected(missingTexture);
    auto invalidUv = valid;
    invalidUv.uv.u1 = 1.5F;
    expectRejected(invalidUv);
    auto invalidSampling = valid;
    invalidSampling.sampling = static_cast<Render::UITextureSampling>(0xFFU);
    expectRejected(invalidSampling);
}

} // namespace Tina::Tests
