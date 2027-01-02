#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/audio/AudioClipView.hpp>
#include <tina/core/id/AssetId.hpp>

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

namespace Tina::AssetFormat {
namespace {

[[nodiscard]] Core::AssetId::Bytes idBytes(Core::u8 seed)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(seed);
    bytes[15] = static_cast<std::byte>(seed ^ 0x5AU);
    return bytes;
}

TEST(AudioClipPayloadTests, WriteParseRoundTrip)
{
    const std::array<float, 8> pcm{0.0F, 0.25F, 0.5F, 0.25F, 0.0F, -0.25F, -0.5F, -0.25F};
    auto written = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 1,
        .sampleRate = 8000,
        .frameCount = 8,
        .interleavedPcm = pcm,
    });
    ASSERT_TRUE(written.has_value()) << (written ? "" : written.error().message);
    ASSERT_EQ(written->size(), AudioClipWire::HeaderBytes + pcm.size() * sizeof(float));

    auto view = parseAudioClipPayload(*written);
    ASSERT_TRUE(view.has_value()) << (view ? "" : view.error().message);
    EXPECT_EQ(view->schemaVersion, AudioClipWire::SchemaVersion);
    EXPECT_EQ(view->channels, 1U);
    EXPECT_EQ(view->sampleRate, 8000U);
    EXPECT_EQ(view->frameCount, 8U);
    ASSERT_EQ(view->interleavedPcm.size(), pcm.size());
    for (Tina::Core::usize i = 0; i < pcm.size(); ++i)
    {
        EXPECT_FLOAT_EQ(view->interleavedPcm[i], pcm[i]);
    }
}

TEST(AudioClipPayloadTests, StereoRoundTrip)
{
    const std::array<float, 6> pcm{0.1F, -0.1F, 0.2F, -0.2F, 0.3F, -0.3F};
    auto written = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 2,
        .sampleRate = 48000,
        .frameCount = 3,
        .interleavedPcm = pcm,
    });
    ASSERT_TRUE(written.has_value()) << (written ? "" : written.error().message);
    auto view = parseAudioClipPayload(*written);
    ASSERT_TRUE(view.has_value()) << (view ? "" : view.error().message);
    EXPECT_EQ(view->channels, 2U);
    EXPECT_EQ(view->frameCount, 3U);
    EXPECT_EQ(view->interleavedPcm.size(), 6U);
}

TEST(AudioClipPayloadTests, PreservesFinitePcmBitPatternsIncludingSubnormalsAndSignedZero)
{
    constexpr std::array<Core::u32, 15> bits{
        0x00000000U, 0x80000000U, 0x00000001U, 0x80000001U,
        0x007FFFFFU, 0x807FFFFFU, 0x00800000U, 0x80800000U,
        0x7F7FFFFFU, 0xFF7FFFFFU, 0x3F800000U, 0xBF800000U,
        0x7F7FFFFFU, 0xFF7FFFFFU, 0x80000001U};
    const auto pcm = std::bit_cast<std::array<float, bits.size()>>(bits);
    auto written = writeAudioClipPayloadBytes({
        .frameCount = static_cast<Core::u32>(pcm.size()), .interleavedPcm = pcm});
    ASSERT_TRUE(written);
    auto view = parseAudioClipPayload(*written);
    ASSERT_TRUE(view);
    ASSERT_EQ(view->interleavedPcm.size(), pcm.size());
    for (Core::usize i = 0; i < bits.size(); ++i)
    {
        EXPECT_EQ(std::bit_cast<Core::u32>(view->interleavedPcm[i]), bits[i]);
    }
}

TEST(AudioClipPayloadTests, RejectsInfinityAndNaNInEveryPcmLaneAndTailOnWriteAndRead)
{
    // Two AVX2 batches (four 128-bit batches) and a tail, with only float alignment.
    alignas(32) std::array<float, 20> storage{};
    auto pcm = std::span{storage}.subspan(1);
    const AudioClipPayloadDesc desc{.frameCount = static_cast<Core::u32>(pcm.size()), .interleavedPcm = pcm};
    const auto valid = writeAudioClipPayloadBytes(desc);
    ASSERT_TRUE(valid);
    for (const Core::u32 bits : {0x7F800000U, 0xFF800000U, 0x7FC00000U, 0xFFC00000U, 0x7F800001U, 0xFF800001U})
    {
        SCOPED_TRACE(bits);
        for (Core::usize i = 0; i < pcm.size(); ++i)
        {
            SCOPED_TRACE(i);
            pcm[i] = std::bit_cast<float>(bits);
            auto written = writeAudioClipPayloadBytes(desc);
            ASSERT_FALSE(written);
            EXPECT_EQ(written.error().code, AssetFormatErrorCode::InvalidLayout);
            pcm[i] = 0.0F;

            auto bytes = *valid;
            std::memcpy(bytes.data() + AudioClipWire::HeaderBytes + i * sizeof(float), &bits, sizeof(bits));
            auto view = parseAudioClipPayload(bytes);
            ASSERT_FALSE(view);
            EXPECT_EQ(view.error().code, AssetFormatErrorCode::InvalidLayout);
        }
    }
}

TEST(AudioClipPayloadTests, RejectsSizeMismatchAndInvalidGeometry)
{
    const std::array<float, 4> pcm{0.0F, 0.0F, 0.0F, 0.0F};
    auto mismatch = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 1,
        .sampleRate = 8000,
        .frameCount = 8,
        .interleavedPcm = pcm,
    });
    ASSERT_FALSE(mismatch.has_value());
    EXPECT_EQ(mismatch.error().code, AssetFormatErrorCode::InvalidLayout);

    auto badChannels = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 0,
        .sampleRate = 8000,
        .frameCount = 4,
        .interleavedPcm = pcm,
    });
    ASSERT_FALSE(badChannels.has_value());

    auto badRate = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 1,
        .sampleRate = 10,
        .frameCount = 4,
        .interleavedPcm = pcm,
    });
    ASSERT_FALSE(badRate.has_value());
}

TEST(AudioClipPayloadTests, CookedAudioClipRoundTrip)
{
    const auto clipId = *Core::AssetId::fromBytes(idBytes(0xA1));
    const std::array<float, 4> pcm{0.5F, 0.0F, -0.5F, 0.0F};
    auto cooked = writeCookedAudioClipAsset(clipId, AudioClipPayloadDesc{
                                                        .channels = 1,
                                                        .sampleRate = 22050,
                                                        .frameCount = 4,
                                                        .interleavedPcm = pcm,
                                                    });
    ASSERT_TRUE(cooked.has_value()) << (cooked ? "" : cooked.error().message);

    auto asset = parseCookedAssetView(*cooked);
    ASSERT_TRUE(asset.has_value()) << (asset ? "" : asset.error().message);
    EXPECT_EQ(asset->header().assetKind, AssetKind::AudioClip);
    EXPECT_EQ(asset->header().assetId, clipId);

    auto view = parseAudioClipPayload(asset->payload());
    ASSERT_TRUE(view.has_value()) << (view ? "" : view.error().message);
    EXPECT_EQ(view->sampleRate, 22050U);
    EXPECT_EQ(view->frameCount, 4U);
    EXPECT_FLOAT_EQ(view->interleavedPcm[0], 0.5F);
    ASSERT_TRUE(verifyCookedAssetContentHash(*asset).has_value());

    auto pcmView = Audio::pcmClipViewFromAudioClipPayload(*view);
    ASSERT_TRUE(pcmView.has_value()) << (pcmView ? "" : pcmView.error().message);
    EXPECT_EQ(pcmView->frameCount, 4U);
    EXPECT_EQ(pcmView->sampleRate, 22050U);
    EXPECT_EQ(pcmView->frames, view->interleavedPcm.data());
}

TEST(AudioClipPayloadTests, EncodedStreamRoundTripAndRejectsPcmView)
{
    const std::array<std::byte, 4> encoded{
        std::byte{'O'}, std::byte{'g'}, std::byte{'g'}, std::byte{'S'}};
    auto written = writeAudioClipPayloadBytes(AudioClipPayloadDesc{
        .channels = 2,
        .sampleRate = 48000,
        .frameCount = 4800,
        .storage = AudioClipStorage::EncodedStream,
        .codec = AudioClipCodec::Opus,
        .encoded = encoded,
    });
    ASSERT_TRUE(written.has_value()) << (written ? "" : written.error().message);
    ASSERT_EQ(written->size(), AudioClipWire::HeaderBytes + encoded.size());
    auto view = parseAudioClipPayload(*written);
    ASSERT_TRUE(view.has_value()) << (view ? "" : view.error().message);
    EXPECT_EQ(view->storage, AudioClipStorage::EncodedStream);
    EXPECT_EQ(view->codec, AudioClipCodec::Opus);
    ASSERT_EQ(view->encoded.size(), encoded.size());
    EXPECT_TRUE(view->interleavedPcm.empty());
    EXPECT_FALSE(Audio::pcmClipViewFromAudioClipPayload(*view));
}

TEST(AudioClipPayloadTests, RejectsSchemaV1)
{
    std::vector<std::byte> v1(AudioClipWire::HeaderBytes + sizeof(float), std::byte{0});
    v1[0] = std::byte{1};
    v1[2] = std::byte{1};
    v1[4] = std::byte{0x40};
    v1[5] = std::byte{0x1F};
    v1[8] = std::byte{1};
    auto view = parseAudioClipPayload(v1);
    ASSERT_FALSE(view.has_value());
    EXPECT_EQ(view.error().code, AssetFormatErrorCode::UnsupportedValue);
}

TEST(AudioClipPayloadTests, TruncatedPayloadFails)
{
    std::vector<std::byte> truncated(8, std::byte{0});
    auto view = parseAudioClipPayload(truncated);
    ASSERT_FALSE(view.has_value());
    EXPECT_EQ(view.error().code, AssetFormatErrorCode::InvalidLayout);
}

} // namespace
} // namespace Tina::AssetFormat
