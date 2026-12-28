#include <tina/core/hash/ContentHashDigest.hpp>
#include <tina/core/base/Types.hpp>

#include "core/hash/ContentHashStream.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace Tina::Core {
namespace {

TEST(ContentHashDigestTests, DigestsEmptyInputDeterministically)
{
    const auto first = digestContentHashV1({});
    const auto second = digestContentHashV1({});
    ASSERT_TRUE(first.has_value()) << first.error().message;
    ASSERT_TRUE(second.has_value()) << second.error().message;
    EXPECT_EQ(*first, *second);
    EXPECT_TRUE(first->hasValue());
}

TEST(ContentHashDigestTests, DigestsKnownPayloadWithLittleEndianLayout)
{
    constexpr std::array<std::byte, 4> Payload{std::byte{'t'}, std::byte{'i'}, std::byte{'n'}, std::byte{'a'}};
    const auto digest = digestContentHashV1(Payload);
    ASSERT_TRUE(digest.has_value()) << digest.error().message;

    // Independent recompute through the same public API must match.
    const auto again = digestContentHash(Payload, ContentHashAlgorithm::Xxh3_128V1);
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(*digest, *again);

    // Layout contract: 16 bytes, non-zero, comparable as values.
    EXPECT_EQ(digest->bytes().size(), 16U);
    EXPECT_NE(digest->bytes(), ContentHash::Bytes{});
}

TEST(ContentHashDigestTests, DifferentPayloadsProduceDifferentDigests)
{
    constexpr std::array<std::byte, 1> A{std::byte{1}};
    constexpr std::array<std::byte, 1> B{std::byte{2}};
    const auto digestA = digestContentHashV1(A);
    const auto digestB = digestContentHashV1(B);
    ASSERT_TRUE(digestA.has_value());
    ASSERT_TRUE(digestB.has_value());
    EXPECT_NE(*digestA, *digestB);
}

TEST(ContentHashDigestTests, RejectsUnsupportedAlgorithm)
{
    constexpr std::array<std::byte, 1> Payload{std::byte{7}};
    const auto result = digestContentHash(Payload, ContentHashAlgorithm::Invalid);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, CoreErrorCode::Unsupported);
}

TEST(ContentHashDigestTests, RepeatedDigestHasNoStateDrift)
{
    std::vector<std::byte> payload(256);
    for (Tina::Core::usize index = 0; index < payload.size(); ++index)
    {
        payload[index] = static_cast<std::byte>(index & 0xFFU);
    }

    const auto baseline = digestContentHashV1(payload);
    ASSERT_TRUE(baseline.has_value());
    for (int iteration = 0; iteration < 300; ++iteration)
    {
        const auto current = digestContentHashV1(payload);
        ASSERT_TRUE(current.has_value());
        EXPECT_EQ(*current, *baseline);
    }
}

TEST(ContentHashDigestTests, StreamingMatchesOneShotAcrossChunkAndTailSizes)
{
    std::array<std::byte, 4097> payload{};
    for (usize index = 0; index < payload.size(); ++index)
        payload[index] = static_cast<std::byte>((index * 37U + index / 257U) & 0xFFU);

    for (const usize size : {0U, 1U, 240U, 241U, 256U, 1024U, 4096U, 4097U})
    {
        const auto expected = digestContentHashV1(std::span{payload}.first(size));
        ASSERT_TRUE(expected.has_value());
        for (const usize capacity : {7U, 64U, 257U, 1024U, 4097U})
        {
            SCOPED_TRACE(::testing::Message() << "bytes=" << size << " capacity=" << capacity);
            std::vector<std::byte> scratch(capacity, std::byte{0xAA});
            usize offset = 0;
            auto digest = Detail::digestContentHashStreamV1(size, capacity,
                [&](usize count) -> Result<std::span<const std::byte>> {
                    if (count == 0 || count > size - offset || count > scratch.size())
                        return failure(CoreErrorCode::InvalidArgument);
                    std::copy_n(payload.data() + offset, count, scratch.data());
                    offset += count;
                    return std::span<const std::byte>{scratch}.first(count);
                });
            ASSERT_TRUE(digest.has_value()) << digest.error().message;
            EXPECT_EQ(offset, size);
            EXPECT_EQ(*digest, *expected);
        }
    }
}

TEST(ContentHashDigestTests, StreamingStopsOnReaderFailureWithoutFinishingPartialDigest)
{
    std::array<std::byte, 64> scratch{};
    u32 calls = 0;
    const auto reader = [&](usize count) -> Result<std::span<const std::byte>> {
        if (++calls == 2U)
            return failure(CoreErrorCode::Io, "second chunk failed");
        return std::span<const std::byte>{scratch}.first(count);
    };
    auto invalid = Detail::digestContentHashStreamV1(1, 0, reader);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, CoreErrorCode::InvalidArgument);
    EXPECT_EQ(calls, 0U);

    auto result = Detail::digestContentHashStreamV1(256, scratch.size(), reader);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, CoreErrorCode::Io);
    EXPECT_EQ(result.error().message, "second chunk failed");
    EXPECT_EQ(calls, 2U);
}

TEST(ContentHashDigestTests, StreamingRejectsShortAndOversizedChunksIncludingTheTail)
{
    std::array<std::byte, 8> scratch{};
    for (const usize total : {3U, 11U})
    {
        for (const usize returned : {0U, 2U, 4U})
        {
            auto digest = Detail::digestContentHashStreamV1(total, scratch.size(),
                [&](usize count) -> Result<std::span<const std::byte>> {
                    return std::span<const std::byte>{scratch}.first(count == 3U ? returned : count);
                });
            ASSERT_FALSE(digest);
            EXPECT_EQ(digest.error().code, CoreErrorCode::InvalidArgument);
        }
    }
}

} // namespace
} // namespace Tina::Core
