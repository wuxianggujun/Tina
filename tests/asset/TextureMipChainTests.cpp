#include <tina/asset/TextureMipChain.hpp>
#include <tina/core/base/Types.hpp>

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include "../../src/asset/TextureImport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace {

using namespace Tina;
using Asset::buildTexture2DMipChainRgba8;
using AssetFormat::Texture2DColorSpace;

[[nodiscard]] std::vector<std::byte> solidRgba8(Core::u16 width, Core::u16 height, Core::u8 red,
                                               Core::u8 green, Core::u8 blue, Core::u8 alpha)
{
    std::vector<std::byte> pixels(static_cast<Tina::Core::usize>(width) * height * 4U);
    for (Tina::Core::usize index = 0; index < pixels.size(); index += 4U)
    {
        pixels[index] = static_cast<std::byte>(red);
        pixels[index + 1U] = static_cast<std::byte>(green);
        pixels[index + 2U] = static_cast<std::byte>(blue);
        pixels[index + 3U] = static_cast<std::byte>(alpha);
    }
    return pixels;
}

[[nodiscard]] Core::u8 channelAt(const Asset::Texture2DMipChainRgba8& chain, Core::u8 level,
                                 Tina::Core::usize pixelIndex, Tina::Core::usize channel)
{
    const auto& descriptor = chain.levels[level];
    return static_cast<Core::u8>(
        chain.bytes[descriptor.byteOffset + pixelIndex * 4U + channel]);
}

TEST(TextureMipChainTests, BuildsCompleteChainDownToOnePixel)
{
    const auto pixels = solidRgba8(8, 4, 10, 20, 30, 255);
    auto chain = buildTexture2DMipChainRgba8(8, 4, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;

    // 8x4 halves to 4x2, 2x1, 1x1 -- the chain length is driven by the larger axis.
    ASSERT_EQ(chain->levelCount, AssetFormat::texture2DFullMipLevelCount(8, 4));
    ASSERT_EQ(chain->levelCount, 4);

    const std::array<std::pair<Core::u16, Core::u16>, 4> expected{
        {{8, 4}, {4, 2}, {2, 1}, {1, 1}}};
    Core::u32 walkingOffset = 0;
    for (Core::u8 index = 0; index < chain->levelCount; ++index)
    {
        EXPECT_EQ(chain->levels[index].width, expected[index].first) << "level " << index;
        EXPECT_EQ(chain->levels[index].height, expected[index].second) << "level " << index;
        EXPECT_EQ(chain->levels[index].byteOffset, walkingOffset) << "level " << index;
        walkingOffset += chain->levels[index].byteSize;
    }
    EXPECT_EQ(walkingOffset, chain->bytes.size());
}

TEST(TextureMipChainTests, ChainFeedsThePayloadWriterAndRoundTrips)
{
    const auto pixels = solidRgba8(4, 4, 200, 100, 50, 255);
    auto chain = buildTexture2DMipChainRgba8(4, 4, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;

    std::array<AssetFormat::Texture2DLevelDesc, AssetFormat::Texture2DWire::MaxLevelCount> storage{};
    const auto levels = chain->fillLevelDescs(storage);
    ASSERT_EQ(levels.size(), chain->levelCount);

    auto written = AssetFormat::writeTexture2DPayloadBytes(AssetFormat::Texture2DPayloadDesc{
        .pixelFormat = AssetFormat::Texture2DPixelFormat::Rgba8Unorm,
        .colorSpace = Texture2DColorSpace::Srgb,
        .sampler = {.mipFilter = AssetFormat::Texture2DMipFilterMode::Linear},
        .levels = levels,
    });
    ASSERT_TRUE(written.has_value()) << written.error().message;

    auto view = AssetFormat::parseTexture2DPayload(*written);
    ASSERT_TRUE(view.has_value()) << view.error().message;
    EXPECT_EQ(view->levelCount, chain->levelCount);
    EXPECT_EQ(view->width, 4);
    EXPECT_EQ(view->height, 4);
    EXPECT_EQ(view->levels().back().width, 1);
    EXPECT_EQ(view->levels().back().height, 1);
}

TEST(TextureMipChainTests, SynchronousCookBorrowsOnlyTheBaseAndMatchesTheOwnedChain)
{
    constexpr std::array<std::pair<Core::u16, Core::u16>, 5> sizes{
        {{1, 1}, {1, 17}, {15, 1}, {9, 7}, {16, 8}}};
    const auto check = [](Core::u16 width, Core::u16 height, Texture2DColorSpace space) {
        SCOPED_TRACE(::testing::Message() << width << "x" << height << " space=" << static_cast<int>(space));
        auto pixels = solidRgba8(width, height, 0, 0, 0, 0);
        for (Core::usize i = 0; i < pixels.size(); ++i)
            pixels[i] = static_cast<std::byte>((i * 37U + 11U) % 256U);
        const auto original = pixels;
        auto owned = buildTexture2DMipChainRgba8(width, height, pixels, space);
        ASSERT_TRUE(owned) << owned.error().message;

        Asset::Detail::TextureLevels borrowed{};
        std::vector<std::byte> tail;
        auto count = Asset::Detail::buildRgba8MipLevels({width, height, pixels}, space,
            Asset::Detail::MipBaseStorage::Borrow, tail, borrowed, {});
        ASSERT_TRUE(count) << count.error().message;
        ASSERT_EQ(*count, owned->levelCount);
        EXPECT_EQ(borrowed[0].bytes.data(), pixels.data());
        EXPECT_EQ(tail.size() + pixels.size(), owned->bytes.size());
        Core::usize offset = 0;
        for (Core::u8 level = 1; level < *count; ++level)
        {
            EXPECT_EQ(borrowed[level].bytes.data(), tail.data() + offset);
            offset += borrowed[level].bytes.size();
        }
        EXPECT_EQ(offset, tail.size());

        auto payload = Asset::writeMippedTexture2DPayloadBytesRgba8(width, height, pixels, space);
        ASSERT_TRUE(payload) << payload.error().message;
        EXPECT_EQ(pixels, original);
        pixels.front() = std::byte{0};
        auto view = AssetFormat::parseTexture2DPayload(*payload);
        ASSERT_TRUE(view) << view.error().message;
        ASSERT_EQ(view->levelCount, *count);
        EXPECT_TRUE(std::ranges::equal(view->basePixels(), original));
        Asset::Detail::TextureLevels descriptors{};
        const auto levels = owned->fillLevelDescs(descriptors);
        for (Core::u8 level = 0; level < *count; ++level)
            EXPECT_TRUE(std::ranges::equal(view->levels()[level].bytes, levels[level].bytes));
    };
    for (const auto& [width, height] : sizes)
    {
        check(width, height, Texture2DColorSpace::Linear);
        check(width, height, Texture2DColorSpace::Srgb);
    }
}

TEST(TextureMipChainTests, InitializesOnlyAcceptedMipRowsAndReusesStorageAfterCancellation)
{
    // 17x9 -> 8x4 -> 4x2 -> 2x1 -> 1x1. Check the first row, a partial
    // level, a level boundary and the very last row without using a timer.
    constexpr Core::u16 width = 17, height = 9;
    const auto pixels = solidRgba8(width, height, 10, 20, 30, 128);
    const auto space = Texture2DColorSpace::Linear;
    auto reference = buildTexture2DMipChainRgba8(width, height, pixels, space);
    ASSERT_TRUE(reference) << reference.error().message;

    for (auto mode : {Asset::Detail::MipBaseStorage::Borrow, Asset::Detail::MipBaseStorage::Copy})
    {
        const bool copy = mode == Asset::Detail::MipBaseStorage::Copy;
        SCOPED_TRACE(copy);
        const auto expected = std::span{reference->bytes}.subspan(copy ? 0 : pixels.size());
        Asset::Detail::TextureLevels levels{};
        std::vector<std::byte> storage;
        auto build = [&](Asset::Detail::TextureCheckpoint* checkpoint) {
            return Asset::Detail::buildRgba8MipLevels({width, height, pixels}, space, mode,
                                                      storage, levels, checkpoint);
        };
        constexpr std::array<std::pair<int, Core::usize>, 4> stops{{{1, 0}, {2, 32}, {5, 128}, {8, 168}}};
        for (const auto& [stop, completedBytes] : stops)
        {
            SCOPED_TRACE(stop);
            int rows = 0;
            Asset::Detail::TextureCheckpoint checkpoint = [&](std::string_view phase) -> Core::Status {
                if (phase == "textureMipRow" && ++rows == stop)
                {
                    EXPECT_GE(storage.capacity(), expected.size());
                    EXPECT_EQ(storage.size(), (copy ? pixels.size() : 0U) + completedBytes);
                    return Core::failure(Asset::AssetErrorCode::SourceImportCancelled, "cancel mip row");
                }
                return Core::success();
            };
            auto cancelled = build(&checkpoint);
            ASSERT_FALSE(cancelled);
            EXPECT_EQ(cancelled.error().code, Asset::AssetErrorCode::SourceImportCancelled);
            EXPECT_EQ(rows, stop);
        }
        auto retry = build(nullptr);
        ASSERT_TRUE(retry) << retry.error().message;
        EXPECT_EQ(*retry, reference->levelCount);
        EXPECT_TRUE(std::ranges::equal(storage, expected));
    }
}

TEST(TextureMipChainTests, CancelsAcrossOpaqueBaseChunksWithoutChangingSharedPixels)
{
    constexpr Core::u16 side = 513;
    auto pixels = solidRgba8(side, side, 10, 20, 30, 0);
    pixels.back() = std::byte{128};
    const auto original = pixels;
    auto write = [&](Asset::Detail::TextureCheckpoint* checkpoint) {
        return Asset::Detail::writeRgba8TexturePayload({side, side, pixels}, Texture2DColorSpace::Linear,
            {}, checkpoint, Asset::Detail::Rgba8Alpha::Opaque);
    };
    for (std::string_view target : {"textureBase", "textureAlpha"})
    {
        SCOPED_TRACE(target);
        int visits = 0;
        Asset::Detail::TextureCheckpoint checkpoint = [&](std::string_view phase) -> Core::Status {
            if (phase == target && ++visits == 2)
                return Core::failure(Asset::AssetErrorCode::SourceImportCancelled, "cancel second chunk");
            return Core::success();
        };
        auto cancelled = write(&checkpoint);
        ASSERT_FALSE(cancelled);
        EXPECT_EQ(cancelled.error().code, Asset::AssetErrorCode::SourceImportCancelled);
        EXPECT_EQ(visits, 2);
        EXPECT_EQ(pixels, original);
    }
    auto retry = write(nullptr);
    ASSERT_TRUE(retry) << retry.error().message;
    EXPECT_EQ(pixels, original);
    const auto opaque = solidRgba8(side, side, 10, 20, 30, 255);
    auto reference = Asset::writeMippedTexture2DPayloadBytesRgba8(side, side, opaque, Texture2DColorSpace::Linear);
    ASSERT_TRUE(reference) << reference.error().message;
    EXPECT_EQ(*retry, *reference);
}

TEST(TextureMipChainTests, Rgba8ImportMatchesSuppliedLevelsAcrossTheBaseCopyBoundary)
{
    // One full 1 MiB chunk and one short chunk, with odd edges in both axes.
    constexpr Core::u16 side = 513;
    std::vector<std::byte> pixels(side * side * 4U);
    for (Core::usize i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<std::byte>((i * 17U + i / 127U) % 256U);
    auto owned = buildTexture2DMipChainRgba8(side, side, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(owned) << owned.error().message;
    Asset::Detail::TextureLevels descriptors{};
    const auto levels = owned->fillLevelDescs(descriptors);
    using AssetFormat::Texture2DFilterMode;
    using AssetFormat::Texture2DMipFilterMode;
    using AssetFormat::Texture2DWrapMode;
    for (const bool mipmaps : {false, true})
    {
        SCOPED_TRACE(mipmaps);
        const Asset::TextureImportSettings settings{
            .filter = Texture2DFilterMode::Point, .wrap = Texture2DWrapMode::Mirror, .mipmaps = mipmaps};
        auto reference = AssetFormat::writeTexture2DPayloadBytes({
            .sampler = {settings.wrap, settings.wrap, settings.filter, settings.filter,
                        mipmaps ? Texture2DMipFilterMode::Point : Texture2DMipFilterMode::None},
            .levels = mipmaps ? levels : levels.first(1),
        });
        ASSERT_TRUE(reference) << reference.error().message;

        Core::CancellationSignal stop;
        stop.requestCancellation();
        auto cancelled = Asset::Detail::encodeImportedTexture(side, side, pixels, settings, Core::CancellationToken{stop});
        ASSERT_FALSE(cancelled);
        EXPECT_EQ(cancelled.error().code, Asset::AssetErrorCode::SourceImportCancelled);
        auto payload = Asset::Detail::encodeImportedTexture(side, side, pixels, settings, {});
        ASSERT_TRUE(payload) << payload.error().message;
        EXPECT_EQ(*payload, *reference);
    }
}

TEST(TextureMipChainTests, Bc3ImportMatchesIndependentCompressionOfEveryOwnedLevel)
{
    auto pixels = solidRgba8(17, 9, 12, 70, 201, 255);
    for (Core::usize i = 0; i < pixels.size(); i += 4)
    {
        pixels[i] = static_cast<std::byte>(i % 256U);
        pixels[i + 3U] = static_cast<std::byte>((i * 7U) % 256U);
    }
    Asset::TextureImportSettings settings{.compression = Asset::TextureImportCompression::Bc3};
    auto owned = buildTexture2DMipChainRgba8(17, 9, pixels, settings.colorSpace);
    ASSERT_TRUE(owned) << owned.error().message;
    auto payload = Asset::Detail::encodeImportedTexture(17, 9, pixels, settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = AssetFormat::parseTexture2DPayload(*payload);
    ASSERT_TRUE(view) << view.error().message;
    ASSERT_EQ(view->pixelFormat, AssetFormat::Texture2DPixelFormat::Bc3Rgba);
    ASSERT_EQ(view->levelCount, owned->levelCount);
    settings.mipmaps = false;
    Asset::Detail::TextureLevels descriptors{};
    const auto levels = owned->fillLevelDescs(descriptors);
    for (Core::usize index = 0; index < levels.size(); ++index)
    {
        const auto& level = levels[index];
        auto single = Asset::Detail::encodeImportedTexture(level.width, level.height, level.bytes, settings, {});
        ASSERT_TRUE(single) << single.error().message;
        auto reference = AssetFormat::parseTexture2DPayload(*single);
        ASSERT_TRUE(reference) << reference.error().message;
        EXPECT_TRUE(std::ranges::equal(view->levels()[index].bytes, reference->basePixels())) << index;
    }
}

TEST(TextureMipChainTests, Bc3ImportDisablesMipFilteringForOnePixel)
{
    const auto pixels = solidRgba8(1, 1, 12, 70, 201, 127);
    Asset::TextureImportSettings settings{.mipmaps = true, .compression = Asset::TextureImportCompression::Bc3};
    auto payload = Asset::Detail::encodeImportedTexture(1, 1, pixels, settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = AssetFormat::parseTexture2DPayload(*payload);
    ASSERT_TRUE(view) << view.error().message;
    EXPECT_EQ(view->levelCount, 1U);
    EXPECT_EQ(view->sampler.mipFilter, AssetFormat::Texture2DMipFilterMode::None);

    settings.mipmaps = false;
    auto single = Asset::Detail::encodeImportedTexture(1, 1, pixels, settings, {});
    ASSERT_TRUE(single) << single.error().message;
    EXPECT_EQ(*payload, *single);
}

// A solid colour must survive downsampling exactly. Averaging gamma-encoded bytes
// directly would pull a mid-grey toward black, which is the classic darkening mip.
TEST(TextureMipChainTests, SrgbDownsamplePreservesASolidMidGrey)
{
    constexpr Core::u8 MidGrey = 128;
    const auto pixels = solidRgba8(4, 4, MidGrey, MidGrey, MidGrey, 255);
    auto chain = buildTexture2DMipChainRgba8(4, 4, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;

    for (Core::u8 level = 0; level < chain->levelCount; ++level)
    {
        EXPECT_NEAR(channelAt(*chain, level, 0, 0), MidGrey, 1) << "level " << level;
        EXPECT_NEAR(channelAt(*chain, level, 0, 1), MidGrey, 1) << "level " << level;
        EXPECT_NEAR(channelAt(*chain, level, 0, 2), MidGrey, 1) << "level " << level;
        EXPECT_EQ(channelAt(*chain, level, 0, 3), 255) << "level " << level;
    }
}

// Averaging black and white in sRGB space yields ~187, not the ~128 a naive byte mean
// gives: the linear midpoint of 0 and 1 re-encodes above the halfway byte. This pins
// that the transfer function is actually applied rather than approximated away.
TEST(TextureMipChainTests, SrgbDownsampleAveragesInLinearSpace)
{
    std::vector<std::byte> pixels(2U * 1U * 4U);
    pixels[0] = std::byte{0};
    pixels[1] = std::byte{0};
    pixels[2] = std::byte{0};
    pixels[3] = std::byte{255};
    pixels[4] = std::byte{255};
    pixels[5] = std::byte{255};
    pixels[6] = std::byte{255};
    pixels[7] = std::byte{255};

    auto srgb = buildTexture2DMipChainRgba8(2, 1, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(srgb.has_value()) << srgb.error().message;
    ASSERT_EQ(srgb->levelCount, 2);
    EXPECT_NEAR(channelAt(*srgb, 1, 0, 0), 188, 2);

    // The same pixels tagged linear must average to the byte midpoint instead, so the
    // two paths cannot be silently sharing one formula.
    auto linear = buildTexture2DMipChainRgba8(2, 1, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(linear.has_value()) << linear.error().message;
    EXPECT_NEAR(channelAt(*linear, 1, 0, 0), 128, 1);
}

TEST(TextureMipChainTests, SrgbDownsampleMatchesTheTransferCurveForEveryInputByte)
{
    // Pair every input code with translucent blue. Reference the continuous
    // curve in double precision and round only after weighting by coverage.
    const auto expected = [](Core::u8 code, double otherLinear) {
        const double encoded = static_cast<double>(code) / 255.0;
        const double linear = encoded <= 0.04045 ? encoded / 12.92
                                                 : std::pow((encoded + 0.055) / 1.055, 2.4);
        const double mixed = (255.0 * linear + 64.0 * otherLinear) / (255.0 + 64.0);
        const double result = mixed <= 0.0031308 ? mixed * 12.92
                                                 : 1.055 * std::pow(mixed, 1.0 / 2.4) - 0.055;
        return static_cast<Core::u8>(std::lround(result * 255.0));
    };

    auto pixels = solidRgba8(512, 1, 0, 0, 255, 64);
    for (Core::usize i = 0; i < 256; ++i)
    {
        pixels[8 * i] = static_cast<std::byte>(i);
        pixels[8 * i + 1] = static_cast<std::byte>(255 - i);
        pixels[8 * i + 2] = static_cast<std::byte>(i);
        pixels[8 * i + 3] = std::byte{255};
    }
    auto chain = buildTexture2DMipChainRgba8(512, 1, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;
    ASSERT_EQ(chain->levels[1].width, 256);
    for (Core::usize i = 0; i < 256; ++i)
    {
        SCOPED_TRACE(i);
        const auto code = static_cast<Core::u8>(i);
        EXPECT_EQ(channelAt(*chain, 1, i, 0), expected(code, 0.0));
        EXPECT_EQ(channelAt(*chain, 1, i, 1), expected(static_cast<Core::u8>(255 - i), 0.0));
        EXPECT_EQ(channelAt(*chain, 1, i, 2), expected(code, 1.0));
        EXPECT_EQ(channelAt(*chain, 1, i, 3), 160);
    }
}

// A transparent pixel's RGB is arbitrary. A straight mean would drag that red into the
// visible half and show up as a halo around the opaque content.
TEST(TextureMipChainTests, TransparentPixelColorDoesNotBleedIntoTheAverage)
{
    std::vector<std::byte> pixels(2U * 1U * 4U);
    pixels[0] = std::byte{255}; // fully transparent red
    pixels[1] = std::byte{0};
    pixels[2] = std::byte{0};
    pixels[3] = std::byte{0};
    pixels[4] = std::byte{0}; // opaque green
    pixels[5] = std::byte{255};
    pixels[6] = std::byte{0};
    pixels[7] = std::byte{255};

    auto chain = buildTexture2DMipChainRgba8(2, 1, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;
    ASSERT_EQ(chain->levelCount, 2);

    EXPECT_EQ(channelAt(*chain, 1, 0, 0), 0);
    EXPECT_EQ(channelAt(*chain, 1, 0, 1), 255);
    EXPECT_EQ(channelAt(*chain, 1, 0, 2), 0);
    // Coverage still halves even though the colour came from one pixel only.
    EXPECT_NEAR(channelAt(*chain, 1, 0, 3), 128, 1);
}

TEST(TextureMipChainTests, FullyTransparentCoverageStaysZeroInsteadOfNaN)
{
    const auto pixels = solidRgba8(2, 2, 200, 150, 100, 0);
    auto chain = buildTexture2DMipChainRgba8(2, 2, pixels, Texture2DColorSpace::Srgb);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;

    for (Core::u8 channel = 0; channel < 4; ++channel)
    {
        EXPECT_EQ(channelAt(*chain, 1, 0, channel), 0) << "channel " << channel;
    }
}

// Halving an odd extent floors, so the trailing column belongs to no destination pixel
// under a plain 2x2 box. It must still contribute or the right edge vanishes from every
// smaller level.
TEST(TextureMipChainTests, OddExtentKeepsTheTrailingEdgeContent)
{
    std::vector<std::byte> pixels(3U * 1U * 4U);
    for (Tina::Core::usize index = 0; index < 2U; ++index)
    {
        pixels[index * 4U] = std::byte{0};
        pixels[index * 4U + 1U] = std::byte{0};
        pixels[index * 4U + 2U] = std::byte{0};
        pixels[index * 4U + 3U] = std::byte{255};
    }
    pixels[8] = std::byte{255}; // the trailing column a floored box would discard
    pixels[9] = std::byte{255};
    pixels[10] = std::byte{255};
    pixels[11] = std::byte{255};

    auto chain = buildTexture2DMipChainRgba8(3, 1, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;
    ASSERT_EQ(chain->levels[1].width, 1);
    // Three taps averaged: two black and one white.
    EXPECT_NEAR(channelAt(*chain, 1, 0, 0), 85, 1);
}

TEST(TextureMipChainTests, SinglePixelBaseYieldsOneLevel)
{
    const auto pixels = solidRgba8(1, 1, 1, 2, 3, 4);
    auto chain = buildTexture2DMipChainRgba8(1, 1, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(chain.has_value()) << chain.error().message;
    EXPECT_EQ(chain->levelCount, 1);
    EXPECT_EQ(chain->bytes.size(), 4U);
}

TEST(TextureMipChainTests, RejectsMismatchedPixelCountAndBadExtent)
{
    const auto pixels = solidRgba8(4, 4, 0, 0, 0, 255);

    auto shortPixels = buildTexture2DMipChainRgba8(
        4, 4, std::span<const std::byte>{pixels}.first(pixels.size() - 4U),
        Texture2DColorSpace::Srgb);
    ASSERT_FALSE(shortPixels.has_value());
    EXPECT_EQ(shortPixels.error().code, Asset::AssetErrorCode::InvalidCatalogConfig);

    auto zeroExtent = buildTexture2DMipChainRgba8(0, 4, pixels, Texture2DColorSpace::Srgb);
    ASSERT_FALSE(zeroExtent.has_value());
    EXPECT_EQ(zeroExtent.error().code, Asset::AssetErrorCode::InvalidCatalogConfig);

    auto badColorSpace = buildTexture2DMipChainRgba8(4, 4, pixels, Texture2DColorSpace::Invalid);
    ASSERT_FALSE(badColorSpace.has_value());
    EXPECT_EQ(badColorSpace.error().code, Asset::AssetErrorCode::InvalidCatalogConfig);
}

// The chain owns its bytes, so a move must not leave the level table pointing at the
// buffer the move took. This is why levels are stored as offsets.
TEST(TextureMipChainTests, LevelDescriptorsSurviveAMove)
{
    const auto pixels = solidRgba8(4, 4, 12, 34, 56, 255);
    auto built = buildTexture2DMipChainRgba8(4, 4, pixels, Texture2DColorSpace::Linear);
    ASSERT_TRUE(built.has_value()) << built.error().message;

    Asset::Texture2DMipChainRgba8 moved = std::move(*built);
    std::array<AssetFormat::Texture2DLevelDesc, AssetFormat::Texture2DWire::MaxLevelCount> storage{};
    const auto levels = moved.fillLevelDescs(storage);

    ASSERT_EQ(levels.size(), moved.levelCount);
    EXPECT_EQ(levels.front().bytes.data(), moved.bytes.data());
    EXPECT_EQ(static_cast<Core::u8>(levels.front().bytes[0]), 12);
    EXPECT_EQ(static_cast<Core::u8>(levels.front().bytes[1]), 34);
}

} // namespace
