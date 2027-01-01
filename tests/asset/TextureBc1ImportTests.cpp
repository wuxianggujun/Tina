#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/MediaCook.hpp>
#include <tina/asset/SourceImportProbe.hpp>
#include <tina/asset/TextureMipChain.hpp>

#include "../../src/asset/TextureImport.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace Tina::Asset {
namespace {
using namespace AssetFormat;

std::vector<std::byte> opaquePixels(Core::u16 width, Core::u16 height)
{
    std::vector<std::byte> pixels(static_cast<Core::usize>(width) * height * 4U, std::byte{255});
    return pixels;
}

Core::u32 readWord(std::span<const std::byte> bytes)
{
    Core::u32 value = 0;
    for (Core::u32 index = 0; index < 4; ++index)
        value |= static_cast<Core::u32>(bytes[index]) << (8U * index);
    return value;
}

TEST(TextureBc1ImportTests, OrdersColorEndpointsForFourColorModeAndClampsPartialBlocks)
{
    // Blue has the widest extent, although red has the greater RGB565 value.
    // The two middle colors exercise BC1's four-color interpolation mode.
    constexpr std::array<std::array<Core::u8, 4>, 4> colors{{
        {247, 0, 0, 255}, {0, 0, 255, 255}, {164, 0, 85, 255}, {82, 0, 170, 255}}};
    auto pixels = opaquePixels(5, 3);
    for (Core::usize index = 0; index < 15; ++index)
        for (Core::usize channel = 0; channel < 4; ++channel)
            pixels[index * 4U + channel] = static_cast<std::byte>(colors[index % 5U % 4U][channel]);

    const auto original = pixels;
    const TextureImportSettings settings{.mipmaps = false, .compression = TextureImportCompression::Bc1};
    auto payload = Detail::encodeImportedTexture(5, 3, pixels, settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = parseTexture2DPayload(*payload);
    ASSERT_TRUE(view) << view.error().message;
    EXPECT_EQ(view->pixelFormat, Texture2DPixelFormat::Bc1Rgba);
    EXPECT_EQ(view->colorSpace, settings.colorSpace);
    ASSERT_EQ(view->basePixels().size(), 16U);
    // c0 = red 0xf000, c1 = blue 0x001f. Every row selects 0,1,2,3.
    EXPECT_EQ(readWord(view->basePixels()), 0x001FF000U);
    EXPECT_EQ(readWord(view->basePixels().subspan(4)), 0xE4E4E4E4U);
    // The one-pixel final block repeats red in both padded columns and rows.
    EXPECT_EQ(readWord(view->basePixels().subspan(8)), 0xF000F000U);
    EXPECT_EQ(readWord(view->basePixels().subspan(12)), 0U);
    EXPECT_EQ(pixels, original);
}

TEST(TextureBc1ImportTests, ConstantBlackKeepsOpaqueSelectorZeroWithEqualEndpoints)
{
    std::array<std::byte, 4> black{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}};
    const TextureImportSettings settings{.compression = TextureImportCompression::Bc1};
    auto payload = Detail::encodeImportedTexture(1, 1, black, settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = parseTexture2DPayload(*payload);
    ASSERT_TRUE(view);
    EXPECT_EQ(view->levelCount, 1U);
    EXPECT_EQ(view->sampler.mipFilter, Texture2DMipFilterMode::None);
    ASSERT_EQ(view->basePixels().size(), 8U);
    EXPECT_EQ(readWord(view->basePixels()), 0U);
    // In BC1 three-color mode selector 3 is transparent. Selector 0 is opaque.
    EXPECT_EQ(readWord(view->basePixels().subspan(4)), 0U);
}

TEST(TextureBc1ImportTests, EveryOddSizedMipMatchesItsIndependentEncoding)
{
    auto pixels = opaquePixels(17, 9);
    for (Core::usize offset = 0; offset < pixels.size(); offset += 4) {
        pixels[offset] = static_cast<std::byte>(offset % 256U);
        pixels[offset + 1] = static_cast<std::byte>((offset * 7U) % 256U);
    }
    TextureImportSettings settings{.colorSpace = Texture2DColorSpace::Linear,
        .filter = Texture2DFilterMode::Anisotropic, .wrap = Texture2DWrapMode::Repeat,
        .compression = TextureImportCompression::Bc1};
    auto owned = buildTexture2DMipChainRgba8(17, 9, pixels, settings.colorSpace);
    ASSERT_TRUE(owned) << owned.error().message;
    auto payload = Detail::encodeImportedTexture(17, 9, pixels, settings, {});
    ASSERT_TRUE(payload) << payload.error().message;
    auto view = parseTexture2DPayload(*payload);
    ASSERT_TRUE(view);
    ASSERT_EQ(view->levelCount, owned->levelCount);
    EXPECT_EQ(view->sampler.minFilter, settings.filter);
    EXPECT_EQ(view->sampler.wrapU, settings.wrap);
    EXPECT_EQ(view->sampler.mipFilter, Texture2DMipFilterMode::Linear);
    Detail::TextureLevels descriptors{};
    const auto levels = owned->fillLevelDescs(descriptors);
    settings.mipmaps = false;
    for (Core::usize index = 0; index < levels.size(); ++index) {
        const auto& level = levels[index];
        auto single = Detail::encodeImportedTexture(level.width, level.height, level.bytes, settings, {});
        ASSERT_TRUE(single) << single.error().message;
        auto reference = parseTexture2DPayload(*single);
        ASSERT_TRUE(reference);
        EXPECT_TRUE(std::ranges::equal(view->levels()[index].bytes, reference->basePixels())) << index;
        EXPECT_EQ(view->levels()[index].bytes.size(),
                  static_cast<Core::usize>((level.width + 3U) / 4U) * ((level.height + 3U) / 4U) * 8U);
    }
}

TEST(TextureBc1ImportTests, RejectsTranslucentAndHiddenPixelsBeforeProducingPayload)
{
    for (const bool mipmaps : {false, true}) {
        for (const auto alpha : {std::byte{0}, std::byte{254}}) {
            auto pixels = opaquePixels(5, 3);
            pixels.back() = alpha;
            const auto original = pixels;
            const TextureImportSettings settings{.mipmaps = mipmaps, .compression = TextureImportCompression::Bc1};
            auto result = Detail::encodeImportedTexture(5, 3, pixels, settings, {});
            ASSERT_FALSE(result);
            EXPECT_EQ(result.error().code, AssetErrorCode::InvalidCatalogConfig);
            EXPECT_NE(result.error().message.find("fully opaque"), std::string_view::npos);
            EXPECT_EQ(result.error().context.back().detail, "compressBc1");
            EXPECT_EQ(pixels, original);
        }
    }
}

TEST(TextureBc1ImportTests, RejectsTruncatedInputAndHonorsPreexistingCancellation)
{
    const auto pixels = opaquePixels(5, 3);
    for (const bool mipmaps : {false, true}) {
        const TextureImportSettings settings{.mipmaps = mipmaps, .compression = TextureImportCompression::Bc1};
        EXPECT_FALSE(Detail::encodeImportedTexture(5, 3, std::span{pixels}.first(pixels.size() - 1U), settings, {}));
        Core::CancellationSignal stop;
        stop.requestCancellation();
        auto result = Detail::encodeImportedTexture(5, 3, pixels, settings, Core::CancellationToken{stop});
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, AssetErrorCode::SourceImportCancelled);
    }
}

TEST(TextureBc1ImportTests, CompressionChangesContractButPreservesSourceIdentity)
{
    const auto original = currentTextureSourceImportContract("textures/terrain.png");
    ASSERT_TRUE(original);
    TextureImportSettings settings{.compression = TextureImportCompression::Bc1};
    const auto bc1 = currentTextureSourceImportContract("textures/terrain.png", {}, settings);
    ASSERT_TRUE(bc1) << bc1.error().message;
    for (const auto compression : {TextureImportCompression::Rgba8, TextureImportCompression::Bc3,
                                   TextureImportCompression::Automatic}) {
        settings.compression = compression;
        const auto other = currentTextureSourceImportContract("textures/terrain.png", {}, settings);
        ASSERT_TRUE(other);
        EXPECT_EQ(other->unitId, bc1->unitId);
        EXPECT_NE(other->settingsHash, bc1->settingsHash);
    }
    settings.compression = static_cast<TextureImportCompression>(255);
    EXPECT_FALSE(currentTextureSourceImportContract("textures/terrain.png", {}, settings));
}
} // namespace
} // namespace Tina::Asset
