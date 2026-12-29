#include "AnimationClip3DPayloadWriter.hpp"
#include "AnimationClip3DVerification.hpp"
#include <tina/core/base/Types.hpp>

#include <tina/asset_format/AssetFormatErrors.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <new>
#include <string_view>
#include <utility>

namespace Tina::AssetFormat {
namespace {

using Core::u16;
using Core::u32;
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
    for (usize index = 0; index < sizeof(u32); ++index)
    {
        value |= static_cast<u32>(readU8(bytes, offset + index)) << (index * 8U);
    }
    return value;
}

[[nodiscard]] float readF32(std::span<const std::byte> bytes, usize offset) noexcept
{
    return std::bit_cast<float>(readU32(bytes, offset));
}

void writeU8(std::vector<std::byte>& bytes, usize offset, u8 value) noexcept
{
    bytes[offset] = static_cast<std::byte>(value);
}

void writeU16(std::vector<std::byte>& bytes, usize offset, u16 value) noexcept
{
    writeU8(bytes, offset, static_cast<u8>(value & 0xFFU));
    writeU8(bytes, offset + 1U, static_cast<u8>((value >> 8U) & 0xFFU));
}

void writeU32(std::vector<std::byte>& bytes, usize offset, u32 value) noexcept
{
    for (usize index = 0; index < sizeof(u32); ++index)
    {
        writeU8(bytes, offset + index, static_cast<u8>((value >> (index * 8U)) & 0xFFU));
    }
}

void writeF32(std::vector<std::byte>& bytes, usize offset, float value) noexcept
{
    writeU32(bytes, offset, std::bit_cast<u32>(value));
}

// Each validated track contributes at most 16 KiB of times and 64 KiB of values.
void appendTrackFloats(std::vector<std::byte>& bytes, std::span<const float> values)
{
    if constexpr (std::endian::native == std::endian::little)
    {
        const auto raw = std::as_bytes(values);
        bytes.insert(bytes.end(), raw.data(), raw.data() + raw.size());
    }
    else
    {
        auto offset = bytes.size();
        bytes.resize(offset + values.size_bytes());
        for (const float value : values)
        {
            writeF32(bytes, offset, value);
            offset += sizeof(float);
        }
    }
}

[[nodiscard]] constexpr bool isKnownPlaybackMode(AnimationClip3DPlaybackMode mode) noexcept
{
    return mode >= AnimationClip3DPlaybackMode::Once && mode <= AnimationClip3DPlaybackMode::PingPong;
}

[[nodiscard]] constexpr bool isKnownChannel(AnimationChannel channel) noexcept
{
    return channel >= AnimationChannel::Translation && channel <= AnimationChannel::Scale;
}

[[nodiscard]] constexpr bool isKnownInterpolation(AnimationInterpolation interpolation) noexcept
{
    return interpolation == AnimationInterpolation::Linear || interpolation == AnimationInterpolation::Step;
}

[[nodiscard]] constexpr u32 trackSortKey(u16 jointIndex, AnimationChannel channel) noexcept
{
    return (static_cast<u32>(jointIndex) << 8U) | static_cast<u8>(channel);
}

[[nodiscard]] Core::Status validateValues(AnimationChannel channel, std::span<const float> values) noexcept
{
    for (const float value : values)
    {
        if (!std::isfinite(value))
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "animation track values must be finite");
        }
    }
    if (channel == AnimationChannel::Rotation)
    {
        for (usize offset = 0; offset < values.size(); offset += 4U)
        {
            const float lengthSquared = values[offset + 0U] * values[offset + 0U] +
                                        values[offset + 1U] * values[offset + 1U] +
                                        values[offset + 2U] * values[offset + 2U] +
                                        values[offset + 3U] * values[offset + 3U];
            if (!std::isfinite(lengthSquared) || !(lengthSquared > 1.0e-12F))
            {
                return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                     "animation rotation keys must be normalizable");
            }
        }
    }
    return Core::success();
}

struct ClipCounts final {
    u16 trackCount = 0;
    u32 totalKeyframeCount = 0;
    u32 totalValueFloatCount = 0;
};

[[nodiscard]] Core::Status validateHeader(AnimationClip3DPlaybackMode playbackMode, u16 jointCount,
                                          const ClipCounts& counts, float durationSeconds) noexcept
{
    if (!isKnownPlaybackMode(playbackMode))
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedValue,
                             "unsupported 3D animation playback mode");
    }
    if (jointCount == 0U || jointCount > AnimationClip3DWire::MaxJointCount ||
        counts.trackCount == 0U || counts.trackCount > AnimationClip3DWire::MaxTracks ||
        counts.totalKeyframeCount == 0U ||
        counts.totalKeyframeCount > AnimationClip3DWire::MaxTotalKeyframes ||
        counts.totalValueFloatCount == 0U ||
        counts.totalValueFloatCount > AnimationClip3DWire::MaxTotalValueFloats)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                             "3D animation counts exceed schema limits");
    }
    if (!std::isfinite(durationSeconds) || !(durationSeconds > 0.0F) ||
        durationSeconds > AnimationClip3DWire::MaxDurationSeconds)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation duration must be positive, finite and bounded");
    }
    return Core::success();
}

} // namespace

std::optional<AnimationTrackPayloadView> AnimationClip3DPayloadView::track(Core::u16 index) const noexcept
{
    if (index >= trackCount)
    {
        return std::nullopt;
    }
    const usize offset = static_cast<usize>(index) * AnimationClip3DWire::TrackBytes;
    if (offset + AnimationClip3DWire::TrackBytes > tracksBytes.size())
    {
        return std::nullopt;
    }
    return AnimationTrackPayloadView{
        .jointIndex = readU16(tracksBytes, offset + 0U),
        .channel = static_cast<AnimationChannel>(readU8(tracksBytes, offset + 2U)),
        .interpolation = static_cast<AnimationInterpolation>(readU8(tracksBytes, offset + 3U)),
        .keyCount = readU16(tracksBytes, offset + 4U),
        .keyStartIndex = readU32(tracksBytes, offset + 8U),
        .valueStartIndex = readU32(tracksBytes, offset + 12U),
    };
}

std::span<const float> AnimationClip3DPayloadView::trackTimes(Core::u16 index) const noexcept
{
    const auto trackView = track(index);
    if (!trackView || trackView->keyStartIndex > times.size() ||
        trackView->keyCount > times.size() - trackView->keyStartIndex)
    {
        return {};
    }
    return times.subspan(trackView->keyStartIndex, trackView->keyCount);
}

std::span<const float> AnimationClip3DPayloadView::trackValues(Core::u16 index) const noexcept
{
    const auto trackView = track(index);
    if (!trackView)
    {
        return {};
    }
    const usize valueCount = static_cast<usize>(trackView->keyCount) *
                             animationChannelComponentCount(trackView->channel);
    if (trackView->valueStartIndex > values.size() ||
        valueCount > values.size() - trackView->valueStartIndex)
    {
        return {};
    }
    return values.subspan(trackView->valueStartIndex, valueCount);
}

Core::Result<std::vector<std::byte>>
writeAnimationClip3DPayloadBytes(const AnimationClip3DPayloadDesc& desc)
{
    return Detail::writeAnimationClip3DPayloadBytes(desc, nullptr);
}

Core::Result<std::vector<std::byte>> Detail::writeAnimationClip3DPayloadBytes(
    const AnimationClip3DPayloadDesc& desc, Core::Detail::HashCheckpoint* checkpoint)
{
    const auto check = [checkpoint](std::string_view phase) -> Core::Status {
        return checkpoint && *checkpoint ? (*checkpoint)(phase) : Core::success();
    };
    if (!desc.skeletonSignature) {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation requires a canonical skeleton signature");
    }
    if (desc.events.size() > AnimationClip3DWire::MaxEvents) {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                             "3D animation event count exceeds the schema limit");
    }
    for (usize index = 0; index < desc.events.size(); ++index) {
        const auto& event = desc.events[index];
        if (!std::isfinite(event.timeSeconds) || event.timeSeconds < 0.0F ||
            event.timeSeconds > desc.durationSeconds || event.eventTag == 0 ||
            (index != 0 && (event.timeSeconds < desc.events[index - 1].timeSeconds ||
             (event.timeSeconds == desc.events[index - 1].timeSeconds &&
              event.eventTag <= desc.events[index - 1].eventTag)))) {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation events must have valid tags and canonical time order");
        }
    }
    if (desc.tracks.size() > AnimationClip3DWire::MaxTracks)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                             "3D animation track count exceeds MaxTracks");
    }

    ClipCounts counts{.trackCount = static_cast<u16>(desc.tracks.size())};
    u32 previousSortKey = 0;
    bool hasPrevious = false;
    float maximumLastKeyTime = 0.0F;
    for (const AnimationTrackDesc& trackDesc : desc.tracks)
    {
        if (auto status = check("animationValidate"); !status)
            return Core::failure(std::move(status.error()));
        const u16 componentCount = animationChannelComponentCount(trackDesc.channel);
        if (trackDesc.jointIndex >= desc.jointCount || !isKnownChannel(trackDesc.channel) ||
            !isKnownInterpolation(trackDesc.interpolation))
        {
            return Core::failure(AssetFormatErrorCode::UnsupportedValue,
                                 "3D animation track target or interpolation is unsupported");
        }
        if (trackDesc.times.empty() || trackDesc.times.size() > AnimationClip3DWire::MaxKeyframesPerTrack)
        {
            return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                                 "3D animation key count exceeds per-track limits");
        }
        if (trackDesc.values.size() != trackDesc.times.size() * componentCount)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation value count does not match channel shape");
        }
        const u32 sortKey = trackSortKey(trackDesc.jointIndex, trackDesc.channel);
        if (hasPrevious && sortKey <= previousSortKey)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation tracks must be strictly ordered by joint and channel");
        }
        previousSortKey = sortKey;
        hasPrevious = true;

        float previousTime = -1.0F;
        for (const float time : trackDesc.times)
        {
            if (!std::isfinite(time) || !(time >= 0.0F) || !(time > previousTime))
            {
                return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                     "3D animation key times must be finite and strictly increasing");
            }
            previousTime = time;
        }
        maximumLastKeyTime = (std::max)(maximumLastKeyTime, trackDesc.times.back());
        if (Core::Status status = validateValues(trackDesc.channel, trackDesc.values); !status)
        {
            return Core::failure(status.error());
        }
        if (trackDesc.times.size() > AnimationClip3DWire::MaxTotalKeyframes - counts.totalKeyframeCount ||
            trackDesc.values.size() > AnimationClip3DWire::MaxTotalValueFloats - counts.totalValueFloatCount)
        {
            return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                                 "3D animation aggregate key budget exceeded");
        }
        counts.totalKeyframeCount += static_cast<u32>(trackDesc.times.size());
        counts.totalValueFloatCount += static_cast<u32>(trackDesc.values.size());
    }
    if (Core::Status status = validateHeader(desc.playbackMode, desc.jointCount, counts, desc.durationSeconds);
        !status)
    {
        return Core::failure(status.error());
    }
    if (maximumLastKeyTime != desc.durationSeconds)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation duration must equal the maximum last-key time");
    }

    const usize trackBytes = static_cast<usize>(counts.trackCount) * AnimationClip3DWire::TrackBytes;
    const usize timeBytes = static_cast<usize>(counts.totalKeyframeCount) * sizeof(float);
    const usize valueBytes = static_cast<usize>(counts.totalValueFloatCount) * sizeof(float);
    const usize totalBytes = AnimationClip3DWire::HeaderBytes + trackBytes + timeBytes + valueBytes +
                             desc.events.size() * AnimationClip3DWire::EventBytes;
    if (totalBytes > Wire::MaxPayloadBytes)
    {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                             "3D animation payload exceeds cooked payload limit");
    }

    try
    {
        if (auto status = check("animationReserve"); !status)
            return Core::failure(std::move(status.error()));
        std::vector<std::byte> bytes;
        bytes.reserve(totalBytes);
        bytes.resize(AnimationClip3DWire::HeaderBytes + trackBytes);
        writeU16(bytes, 0U, AnimationClip3DWire::SchemaVersion);
        writeU8(bytes, 2U, static_cast<u8>(desc.playbackMode));
        writeU8(bytes, 3U, 0U);
        writeU16(bytes, 4U, desc.jointCount);
        writeU16(bytes, 6U, counts.trackCount);
        writeU32(bytes, 8U, counts.totalKeyframeCount);
        writeU32(bytes, 12U, counts.totalValueFloatCount);
        writeF32(bytes, 16U, desc.durationSeconds);
        writeU32(bytes, 20U, static_cast<u32>(desc.events.size()));
        writeU32(bytes, 24U, 0U);
        writeU32(bytes, 28U, 0U);
        std::copy(desc.skeletonSignature.bytes().begin(), desc.skeletonSignature.bytes().end(), bytes.begin() + 32);

        u32 keyStart = 0;
        u32 valueStart = 0;
        // The wire layout groups all times before all values, in canonical track order.
        for (usize index = 0; index < desc.tracks.size(); ++index)
        {
            if (auto status = check("animationTimes"); !status)
                return Core::failure(std::move(status.error()));
            const AnimationTrackDesc& trackDesc = desc.tracks[index];
            const usize trackOffset = AnimationClip3DWire::HeaderBytes +
                                      index * AnimationClip3DWire::TrackBytes;
            writeU16(bytes, trackOffset + 0U, trackDesc.jointIndex);
            writeU8(bytes, trackOffset + 2U, static_cast<u8>(trackDesc.channel));
            writeU8(bytes, trackOffset + 3U, static_cast<u8>(trackDesc.interpolation));
            writeU16(bytes, trackOffset + 4U, static_cast<u16>(trackDesc.times.size()));
            writeU16(bytes, trackOffset + 6U, 0U);
            writeU32(bytes, trackOffset + 8U, keyStart);
            writeU32(bytes, trackOffset + 12U, valueStart);
            appendTrackFloats(bytes, trackDesc.times);
            keyStart += static_cast<u32>(trackDesc.times.size());
            valueStart += static_cast<u32>(trackDesc.values.size());
        }
        for (const auto& trackDesc : desc.tracks)
        {
            if (auto status = check("animationValues"); !status)
                return Core::failure(std::move(status.error()));
            appendTrackFloats(bytes, trackDesc.values);
        }
        usize eventOffset = bytes.size();
        bytes.resize(totalBytes);
        for (const auto& event : desc.events) {
            writeF32(bytes, eventOffset, event.timeSeconds);
            writeU32(bytes, eventOffset + 4U, event.eventTag);
            eventOffset += AnimationClip3DWire::EventBytes;
        }
        return bytes;
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "3D animation payload allocation failed");
    }
}

Core::Result<AnimationClip3DPayloadView>
parseAnimationClip3DPayload(std::span<const std::byte> payload)
{
    return Detail::parseAnimationClip3DPayload(payload, nullptr);
}

Core::Result<AnimationClip3DPayloadView> Detail::parseAnimationClip3DPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint)
{
    if (payload.size() < AnimationClip3DWire::HeaderBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation payload shorter than header");
    }
    AnimationClip3DPayloadView view{
        .schemaVersion = readU16(payload, 0U),
        .playbackMode = static_cast<AnimationClip3DPlaybackMode>(readU8(payload, 2U)),
        .jointCount = readU16(payload, 4U),
        .trackCount = readU16(payload, 6U),
        .totalKeyframeCount = readU32(payload, 8U),
        .totalValueFloatCount = readU32(payload, 12U),
        .durationSeconds = readF32(payload, 16U),
    };
    if (view.schemaVersion != AnimationClip3DWire::SchemaVersion)
    {
        return Core::failure(AssetFormatErrorCode::UnsupportedSchema,
                             "unsupported AnimationClip3D payload schema");
    }
    if (readU8(payload, 3U) != 0U ||
        readU32(payload, 24U) != 0U || readU32(payload, 28U) != 0U)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation flags and reserved fields must be zero");
    }
    Core::ContentHash::Bytes signatureBytes{};
    std::copy_n(payload.begin() + 32, signatureBytes.size(), signatureBytes.begin());
    auto signature = Core::ContentHash::fromBytes(signatureBytes);
    if (!signature) {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation skeleton signature is missing");
    }
    view.skeletonSignature = *signature;
    view.eventCount = readU32(payload, 20U);
    if (view.eventCount > AnimationClip3DWire::MaxEvents) {
        return Core::failure(AssetFormatErrorCode::SizeLimitExceeded,
                             "3D animation event count exceeds the schema limit");
    }
    const ClipCounts counts{
        .trackCount = view.trackCount,
        .totalKeyframeCount = view.totalKeyframeCount,
        .totalValueFloatCount = view.totalValueFloatCount,
    };
    if (Core::Status status = validateHeader(view.playbackMode, view.jointCount, counts, view.durationSeconds);
        !status)
    {
        return Core::failure(status.error());
    }

    const usize trackBytes = static_cast<usize>(view.trackCount) * AnimationClip3DWire::TrackBytes;
    const usize timeBytes = static_cast<usize>(view.totalKeyframeCount) * sizeof(float);
    const usize valueBytes = static_cast<usize>(view.totalValueFloatCount) * sizeof(float);
    const usize expectedBytes = AnimationClip3DWire::HeaderBytes + trackBytes + timeBytes + valueBytes +
                                static_cast<usize>(view.eventCount) * AnimationClip3DWire::EventBytes;
    if (payload.size() != expectedBytes)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation payload size mismatch");
    }
    view.tracksBytes = payload.subspan(AnimationClip3DWire::HeaderBytes, trackBytes);
    const usize timesOffset = AnimationClip3DWire::HeaderBytes + trackBytes;
    const usize valuesOffset = timesOffset + timeBytes;
    view.eventsBytes = payload.subspan(valuesOffset + valueBytes);
    const bool cancellable = checkpoint && *checkpoint;
    std::optional<AnimationEvent3D> previousEvent;
    for (u32 index = 0; index < view.eventCount; ++index) {
        if (cancellable && index % 1024U == 0U) {
            if (auto status = (*checkpoint)("animationEvents"); !status)
                return Core::failure(std::move(status.error()));
        }
        const auto event = view.event(index);
        if (!event || !std::isfinite(event->timeSeconds) || event->timeSeconds < 0.0F ||
            event->timeSeconds > view.durationSeconds || event->eventTag == 0 ||
            (previousEvent && (event->timeSeconds < previousEvent->timeSeconds ||
             (event->timeSeconds == previousEvent->timeSeconds && event->eventTag <= previousEvent->eventTag)))) {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation event block is not canonical");
        }
        previousEvent = event;
    }
    const auto timesAddress = reinterpret_cast<Tina::Core::uintptr>(payload.data() + timesOffset);
    const auto valuesAddress = reinterpret_cast<Tina::Core::uintptr>(payload.data() + valuesOffset);
    if ((timesAddress % alignof(float)) != 0U || (valuesAddress % alignof(float)) != 0U)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation float block alignment invalid");
    }
    view.times = std::span<const float>{reinterpret_cast<const float*>(payload.data() + timesOffset),
                                        view.totalKeyframeCount};
    view.values = std::span<const float>{reinterpret_cast<const float*>(payload.data() + valuesOffset),
                                         view.totalValueFloatCount};

    u32 expectedKeyStart = 0;
    u32 expectedValueStart = 0;
    u32 previousSortKey = 0;
    bool hasPrevious = false;
    float maximumLastKeyTime = 0.0F;
    for (u16 index = 0; index < view.trackCount; ++index)
    {
        // A track bounds the entire time, value and quaternion scan to 4,096 keys.
        if (cancellable)
        {
            if (auto status = (*checkpoint)("animationTrack"); !status)
                return Core::failure(std::move(status.error()));
        }
        const usize offset = static_cast<usize>(index) * AnimationClip3DWire::TrackBytes;
        const auto trackView = view.track(index);
        if (!trackView || readU16(view.tracksBytes, offset + 6U) != 0U ||
            trackView->jointIndex >= view.jointCount || !isKnownChannel(trackView->channel) ||
            !isKnownInterpolation(trackView->interpolation))
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation track record is invalid");
        }
        if (trackView->keyCount == 0U ||
            trackView->keyCount > AnimationClip3DWire::MaxKeyframesPerTrack ||
            trackView->keyStartIndex != expectedKeyStart ||
            trackView->valueStartIndex != expectedValueStart)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation track ranges are not canonical exclusive scans");
        }
        const u32 valueCount = trackView->keyCount * animationChannelComponentCount(trackView->channel);
        if (trackView->keyCount > view.totalKeyframeCount - expectedKeyStart ||
            valueCount > view.totalValueFloatCount - expectedValueStart)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation track range exceeds payload blocks");
        }
        const u32 sortKey = trackSortKey(trackView->jointIndex, trackView->channel);
        if (hasPrevious && sortKey <= previousSortKey)
        {
            return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                 "3D animation tracks are not strictly ordered");
        }
        previousSortKey = sortKey;
        hasPrevious = true;

        // Both ranges were checked above. Reuse them without decoding the record twice more.
        const auto trackTimeValues = view.times.subspan(expectedKeyStart, trackView->keyCount);
        float previousTime = -1.0F;
        for (const float time : trackTimeValues)
        {
            if (!std::isfinite(time) || !(time >= 0.0F) || !(time > previousTime))
            {
                return Core::failure(AssetFormatErrorCode::InvalidLayout,
                                     "3D animation key times are invalid");
            }
            previousTime = time;
        }
        maximumLastKeyTime = (std::max)(maximumLastKeyTime, trackTimeValues.back());
        const auto trackValues = view.values.subspan(expectedValueStart, valueCount);
        if (Core::Status status = validateValues(trackView->channel, trackValues); !status)
        {
            return Core::failure(status.error());
        }
        expectedKeyStart += trackView->keyCount;
        expectedValueStart += valueCount;
    }
    if (expectedKeyStart != view.totalKeyframeCount || expectedValueStart != view.totalValueFloatCount ||
        maximumLastKeyTime != view.durationSeconds)
    {
        return Core::failure(AssetFormatErrorCode::InvalidLayout,
                             "3D animation blocks are not fully partitioned or duration mismatches");
    }
    return view;
}

std::optional<AnimationEvent3D> AnimationClip3DPayloadView::event(Core::u32 index) const noexcept
{
    const usize offset = static_cast<usize>(index) * AnimationClip3DWire::EventBytes;
    if (index >= eventCount || offset + AnimationClip3DWire::EventBytes > eventsBytes.size()) { return std::nullopt; }
    return AnimationEvent3D{readF32(eventsBytes, offset), readU32(eventsBytes, offset + 4U)};
}

Core::Result<std::vector<std::byte>>
writeCookedAnimationClip3DAsset(Core::AssetId assetId, const AnimationClip3DPayloadDesc& desc,
                               TargetPlatform platform)
{
    auto payload = writeAnimationClip3DPayloadBytes(desc);
    if (!payload)
    {
        return Core::failure(payload.error());
    }
    return writeCookedAssetBytes(CookedAssetWriteDesc{
        .assetKind = AssetKind::AnimationClip3D,
        .assetTypeVersion = AnimationClip3DWire::SchemaVersion,
        .targetPlatform = platform,
        .assetId = assetId,
        .payload = *payload,
        .payloadAlignment = 16,
        .computeContentHash = true,
    });
}

} // namespace Tina::AssetFormat
