#include <tina/asset_format/AudioClipPayload.hpp>
#include <tina/core/base/Types.hpp>

#include <tina/asset_format/AssetFormatErrors.hpp>

#include "AudioClipPayloadWriter.hpp"
#include "AudioClipVerification.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

#if defined(__SSE2__) || (defined(_M_X64) && !defined(_M_ARM64EC))
#include <emmintrin.h>
#endif

namespace Tina::AssetFormat {
namespace {

using Core::u16;
using Core::u32;
using Core::u64;
using Core::u8;
using Core::usize;

[[nodiscard]] u8 readU8(std::span<const std::byte> bytes, usize offset) noexcept
{
    return std::to_integer<u8>(bytes[offset]);
}

[[nodiscard]] u16 readU16(std::span<const std::byte> bytes, usize offset) noexcept
{
    return static_cast<u16>(readU8(bytes, offset)) |
           static_cast<u16>(static_cast<u16>(readU8(bytes, offset + 1U)) << 8U);
}

[[nodiscard]] u32 readU32(std::span<const std::byte> bytes, usize offset) noexcept
{
    u32 value = 0;
    for (usize index = 0; index < 4U; ++index)
    {
        value |= static_cast<u32>(readU8(bytes, offset + index)) << (index * 8U);
    }
    return value;
}

void writeU8(std::vector<std::byte>& bytes, usize offset, u8 value)
{
    bytes.at(offset) = static_cast<std::byte>(value);
}

void writeU16(std::vector<std::byte>& bytes, usize offset, u16 value)
{
    writeU8(bytes, offset, static_cast<u8>(value & 0xFFU));
    writeU8(bytes, offset + 1U, static_cast<u8>((value >> 8U) & 0xFFU));
}

void writeU32(std::vector<std::byte>& bytes, usize offset, u32 value)
{
    for (usize index = 0; index < 4U; ++index)
    {
        writeU8(bytes, offset + index, static_cast<u8>((value >> (index * 8U)) & 0xFFU));
    }
}

[[nodiscard]] bool checkedMultiply(u32 a, u32 b, u32& out) noexcept
{
    const auto wide = static_cast<u64>(a) * static_cast<u64>(b);
    if (wide > (std::numeric_limits<u32>::max)())
    {
        return false;
    }
    out = static_cast<u32>(wide);
    return true;
}

[[nodiscard]] Core::Status validateClipGeometry(u16 channels, u32 sampleRate, u32 frameCount) noexcept
{
    if (channels == 0 || channels > AudioClipWire::MaxChannels)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip channels out of range");
    }
    if (sampleRate < AudioClipWire::MinSampleRate || sampleRate > AudioClipWire::MaxSampleRate)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip sampleRate out of range");
    }
    if (frameCount == 0 || frameCount > AudioClipWire::MaxFrameCount)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip frameCount out of range");
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateStorageCodec(AudioClipStorage storage, AudioClipCodec codec,
                                                u32 encodedBytes) noexcept
{
    if (storage == AudioClipStorage::MemoryPcm)
    {
        if (codec != AudioClipCodec::PcmF32 || encodedBytes != 0)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "MemoryPcm audio clips must use PcmF32 and encodedBytes=0");
        }
        return Core::success();
    }
    if (storage != AudioClipStorage::EncodedStream)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue, "unsupported audio clip storage");
    }
    if (codec != AudioClipCodec::Opus || encodedBytes == 0)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "EncodedStream audio clips must carry an Ogg Opus payload");
    }
    return Core::success();
}

[[nodiscard]] Core::Result<u32> memoryPcmBytes(u16 channels, u32 frameCount)
{
    u32 sampleCount = 0;
    u32 pcmBytes = 0;
    if (!checkedMultiply(frameCount, channels, sampleCount))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "audio clip sample count overflow");
    }
    if (!checkedMultiply(sampleCount, static_cast<u32>(sizeof(float)), pcmBytes))
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "audio clip pcm byte size overflow");
    }
    if (static_cast<u64>(pcmBytes) > AudioClipWire::MaxMemoryPcmBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "MemoryPcm audio clip exceeds the 16 MiB decoded budget");
    }
    return pcmBytes;
}

[[nodiscard]] bool allPcmSamplesFinite(std::span<const float> pcm) noexcept
{
    // In IEEE binary32 only NaNs and infinities have all exponent bits set.
    static_assert(sizeof(float) == sizeof(u32) && std::numeric_limits<float>::is_iec559);
    constexpr u32 exponent = 0x7F80'0000U;
    const auto* sample = pcm.data();
    auto count = pcm.size();
#if defined(__SSE2__) || (defined(_M_X64) && !defined(_M_ARM64EC))
    // PCM after the 24-byte header may be unaligned for SSE2. Read only complete groups.
    const auto mask = _mm_set1_epi32(exponent);
    for (; count >= 4; count -= 4, sample += 4)
    {
        const auto bits = _mm_castps_si128(_mm_loadu_ps(sample));
        const auto nonFinite = _mm_cmpeq_epi32(_mm_and_si128(bits, mask), mask);
        if (_mm_movemask_epi8(nonFinite) != 0) return false;
    }
#endif
    for (; count != 0; --count, ++sample)
    {
        if ((std::bit_cast<u32>(*sample) & exponent) == exponent) return false;
    }
    return true;
}

[[nodiscard]] Core::Status validatePcmSamples(std::span<const float> samples,
                                             Core::Detail::HashCheckpoint* checkpoint = nullptr)
{
    while (!samples.empty())
    {
        auto count = samples.size();
        if (checkpoint && *checkpoint)
        {
            if (auto status = (*checkpoint)("pcm"); !status) return status;
            count = (std::min)(count, Core::Detail::HashChunkBytes / sizeof(float));
        }
        if (!allPcmSamplesFinite(samples.first(count)))
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip PCM samples must be finite");
        }
        samples = samples.subspan(count);
    }
    return Core::success();
}

void writeClipHeader(std::vector<std::byte>& bytes, const AudioClipPayloadDesc& desc)
{
    writeU16(bytes, 0U, AudioClipWire::SchemaVersion);
    writeU16(bytes, 2U, desc.channels);
    writeU32(bytes, 4U, desc.sampleRate);
    writeU32(bytes, 8U, desc.frameCount);
    writeU16(bytes, 12U, static_cast<u16>(desc.storage));
    writeU16(bytes, 14U, static_cast<u16>(desc.codec));
    writeU32(bytes, 16U, static_cast<u32>(desc.encoded.size()));
    writeU32(bytes, 20U, 0U);
}

} // namespace

Core::Status Detail::finishDecodedPcmPayload(std::vector<std::byte>& bytes, u16 channels,
                                            u32 sampleRate, u32 frameCount)
{
    if (auto status = validateClipGeometry(channels, sampleRate, frameCount); !status) return status;
    auto pcmBytes = memoryPcmBytes(channels, frameCount);
    if (!pcmBytes) return Core::failure(std::move(pcmBytes.error()));
    if (bytes.size() != AudioClipWire::HeaderBytes + *pcmBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip payload size mismatch");
    }
    writeClipHeader(bytes, {.channels = channels, .sampleRate = sampleRate, .frameCount = frameCount});
    return Core::success();
}

Core::Result<std::vector<std::byte>> writeAudioClipPayloadBytes(const AudioClipPayloadDesc& desc)
{
    if (Core::Status status = validateClipGeometry(desc.channels, desc.sampleRate, desc.frameCount); !status)
    {
        return Core::failure(status.error());
    }
    const auto encodedBytes = static_cast<u32>(desc.encoded.size());
    if (desc.encoded.size() > (std::numeric_limits<u32>::max)())
    {
        return Core::failure(AssetFormatErrorCode::ArithmeticOverflow, "audio clip encoded size overflow");
    }
    if (Core::Status status = validateStorageCodec(desc.storage, desc.codec, encodedBytes); !status)
    {
        return Core::failure(status.error());
    }

    u32 payloadBytes = encodedBytes;
    if (desc.storage == AudioClipStorage::MemoryPcm)
    {
        auto pcmBytes = memoryPcmBytes(desc.channels, desc.frameCount);
        if (!pcmBytes) return Core::failure(std::move(pcmBytes.error()));
        payloadBytes = *pcmBytes;
        if (desc.interleavedPcm.size() != payloadBytes / sizeof(float) || !desc.encoded.empty())
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip pcm buffer size mismatch");
        }
        if (auto status = validatePcmSamples(desc.interleavedPcm); !status)
            return Core::failure(std::move(status.error()));
    }
    else if (!desc.interleavedPcm.empty() || desc.encoded.empty() || desc.encoded.data() == nullptr)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "EncodedStream audio clip requires encoded bytes and no PCM");
    }

    try
    {
        std::vector<std::byte> bytes(AudioClipWire::HeaderBytes + payloadBytes, std::byte{0});
        writeClipHeader(bytes, desc);
        if (payloadBytes != 0)
        {
            const void* source = desc.storage == AudioClipStorage::MemoryPcm
                                     ? static_cast<const void*>(desc.interleavedPcm.data())
                                     : static_cast<const void*>(desc.encoded.data());
            std::memcpy(bytes.data() + AudioClipWire::HeaderBytes, source, payloadBytes);
        }
        return bytes;
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "audio clip payload allocation failed");
    }
}

Core::Result<AudioClipPayloadView> parseAudioClipPayload(std::span<const std::byte> payload)
{
    return Detail::parseAudioClipPayload(payload, nullptr);
}

Core::Result<AudioClipPayloadView> Detail::parseAudioClipPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint)
{
    if (payload.size() < AudioClipWire::HeaderBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip payload too short");
    }

    AudioClipPayloadView view{};
    view.schemaVersion = readU16(payload, 0U);
    view.channels = readU16(payload, 2U);
    view.sampleRate = readU32(payload, 4U);
    view.frameCount = readU32(payload, 8U);
    view.storage = static_cast<AudioClipStorage>(readU16(payload, 12U));
    view.codec = static_cast<AudioClipCodec>(readU16(payload, 14U));
    const u32 encodedBytes = readU32(payload, 16U);
    const u32 reserved = readU32(payload, 20U);
    if (view.schemaVersion != AudioClipWire::SchemaVersion)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue, "unsupported audio clip schema version");
    }
    if (reserved != 0)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip reserved field must be zero");
    }
    if (Core::Status status = validateClipGeometry(view.channels, view.sampleRate, view.frameCount); !status)
    {
        return Core::failure(status.error());
    }
    if (Core::Status status = validateStorageCodec(view.storage, view.codec, encodedBytes); !status)
    {
        return Core::failure(status.error());
    }

    if (view.storage == AudioClipStorage::MemoryPcm)
    {
        auto pcmBytes = memoryPcmBytes(view.channels, view.frameCount);
        if (!pcmBytes) return Core::failure(std::move(pcmBytes.error()));
        if (payload.size() != AudioClipWire::HeaderBytes + *pcmBytes)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip payload size mismatch");
        }
        const auto pcmAddress = reinterpret_cast<Tina::Core::uintptr>(
            payload.data() + AudioClipWire::HeaderBytes);
        if ((pcmAddress % alignof(float)) != 0U)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip pcm alignment invalid");
        }
        const auto* samples = reinterpret_cast<const float*>(payload.data() + AudioClipWire::HeaderBytes);
        view.interleavedPcm = std::span<const float>{samples, *pcmBytes / sizeof(float)};
        if (auto status = validatePcmSamples(view.interleavedPcm, checkpoint); !status)
            return Core::failure(std::move(status.error()));
        return view;
    }

    if (payload.size() != AudioClipWire::HeaderBytes + encodedBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout, "audio clip payload size mismatch");
    }
    view.encoded = payload.subspan(AudioClipWire::HeaderBytes, encodedBytes);
    return view;
}

Core::Result<std::vector<std::byte>> writeCookedAudioClipAsset(Core::AssetId assetId, const AudioClipPayloadDesc& desc,
                                                              TargetPlatform platform)
{
    auto payload = writeAudioClipPayloadBytes(desc);
    if (!payload)
    {
        return Core::failure(payload.error());
    }
    return writeCookedAssetBytes(CookedAssetWriteDesc{
        .assetKind = AssetKind::AudioClip,
        .assetTypeVersion = AudioClipWire::SchemaVersion,
        .targetPlatform = platform,
        .assetId = assetId,
        .payload = *payload,
        .payloadAlignment = 16,
        .computeContentHash = true,
    });
}

} // namespace Tina::AssetFormat
