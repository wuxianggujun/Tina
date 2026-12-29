#pragma once

#include <tina/audio/AudioDecode.hpp>
#include <tina/core/base/MoveOnlyFunction.hpp>

namespace Tina::Audio::Detail {

struct DecodedPcmInfo final {
    Core::u32 channels;
    Core::u32 sampleRate;
    Core::u64 frameCount;
};

// Synchronous, finite interleaved samples. The span expires on return. The second
// argument is the bounded total capacity in samples, including earlier blocks.
// Discard all appended data on failure, including a final frame count mismatch.
using PcmBlockSink = Core::MoveOnlyFunction<Core::Status(std::span<const float>, Core::usize)>;

[[nodiscard]] Core::Result<DecodedPcmInfo> decodePcmBlocks(
    std::span<const std::byte> encoded, AudioDecodeConfig config, PcmBlockSink append) noexcept;

} // namespace Tina::Audio::Detail
