#include <tina/audio/AudioEncode.hpp>
#include <tina/audio/AudioErrors.hpp>

#include "../../src/audio/encode/OpusOggEncode.hpp"
#include "support/AudioFixtures.hpp"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Tina::Audio {
namespace {

TEST(AudioEncodeTests, CancelledStreamDoesNotConsumePcmOrReportEof)
{
    const auto source = Tests::readAudioFixture("tone.wav");
    auto decoder = AudioDecoder::open(source, {.outputSampleRate = 48000});
    ASSERT_TRUE(decoder) << decoder.error().message;
    Core::CancellationSignal stop;
    stop.requestCancellation();
    auto cancelled = Detail::encodeOpusStream(*decoder, {}, Core::CancellationToken{stop});
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().code, Detail::EncodeCancelled);
    EXPECT_EQ(decoder->cursorFrame(), 0U);

    auto retry = encodeOpusOggFromDecoder(*decoder);
    ASSERT_TRUE(retry) << retry.error().message;
    EXPECT_EQ(decoder->cursorFrame(), decoder->frameCount());
}

TEST(AudioEncodeTests, WavFixtureTranscodesToSeekableOpus)
{
    const auto source = Tests::readAudioFixture("tone.wav");
    auto decoder = AudioDecoder::open(source, AudioDecodeConfig{.outputSampleRate = 48000});
    ASSERT_TRUE(decoder) << decoder.error().message;
    const auto channels = decoder->channels();
    auto opus = encodeOpusOggFromDecoder(*decoder);
    ASSERT_TRUE(opus) << opus.error().message;
    EXPECT_GE(opus->size(), 64U);
    auto cooked = AudioDecoder::open(*opus);
    ASSERT_TRUE(cooked) << cooked.error().message;
    EXPECT_EQ(cooked->codec(), AudioSourceCodec::Opus);
    EXPECT_EQ(cooked->channels(), channels);
    EXPECT_EQ(cooked->sampleRate(), 48000U);
    EXPECT_EQ(cooked->frameCount(), decoder->cursorFrame());
    std::vector<float> first(channels);
    auto frames = cooked->readPcm(first);
    ASSERT_TRUE(frames);
    ASSERT_EQ(*frames, 1U);
    EXPECT_TRUE(std::isfinite(first[0]));
    ASSERT_TRUE(cooked->seekFrame(0));
    std::vector<float> again(channels);
    auto replay = cooked->readPcm(again);
    ASSERT_TRUE(replay);
    ASSERT_EQ(*replay, 1U);
    EXPECT_EQ(first[0], again[0]);
}

TEST(AudioEncodeTests, OpusTrimsOnlyPaddingAcrossPacketBoundaries)
{
    // A 20 ms packet holds 960 frames. With the current encoder delay of 312,
    // 648 source frames exactly fill the first packet including the delay.
    for (const auto channels : {1U, 2U})
    {
        SCOPED_TRACE(channels);
        for (const auto frames : {1U, 647U, 648U, 649U, 959U, 960U, 961U, 1920U, 2112U})
        {
            SCOPED_TRACE(frames);
            const std::vector<float> pcm(frames * channels, 0.0F);
            auto opus = encodeOpusOgg(pcm, channels, 48000);
            ASSERT_TRUE(opus) << opus.error().message;
            auto decoded = decodeAudioMemory(*opus);
            ASSERT_TRUE(decoded) << decoded.error().message;
            EXPECT_EQ(decoded->frameCount(), frames);
            EXPECT_EQ(decoded->channels(), channels);

            auto stream = AudioDecoder::open(*opus);
            ASSERT_TRUE(stream) << stream.error().message;
            EXPECT_EQ(stream->frameCount(), frames);
            ASSERT_TRUE(stream->seekFrame(frames - 1U));
            std::array<float, 4> tail{};
            auto last = stream->readPcm(tail);
            ASSERT_TRUE(last) << last.error().message;
            EXPECT_EQ(*last, 1U);
            auto eof = stream->readPcm(tail);
            ASSERT_TRUE(eof) << eof.error().message;
            EXPECT_EQ(*eof, 0U);
        }
    }
}

TEST(AudioEncodeTests, FlushesSignalInTheLastPacketAfterSeekingSource)
{
    // All signal is within the encoder delay. A duration-only fix that pads
    // decoded output with silence would lose it.
    std::vector<float> pcm(2000, 0.0F);
    pcm[pcm.size() - 64] = 0.8F;
    const auto wav = Tests::makePcmWav(pcm, 1, 16, false, 48000);
    auto source = AudioDecoder::open(wav);
    ASSERT_TRUE(source) << source.error().message;
    ASSERT_TRUE(source->seekFrame(80));
    auto opus = encodeOpusOggFromDecoder(*source);
    ASSERT_TRUE(opus) << opus.error().message;
    auto decoded = decodeAudioMemory(*opus);
    ASSERT_TRUE(decoded) << decoded.error().message;
    ASSERT_EQ(decoded->frameCount(), 1920U);
    const auto tail = decoded->interleavedPcm().last(128);
    EXPECT_TRUE(std::any_of(tail.begin(), tail.end(), [](float sample) { return std::abs(sample) > 0.05F; }));
}

} // namespace
} // namespace Tina::Audio
