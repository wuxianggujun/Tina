#pragma once

#include <tina/audio/AudioEncode.hpp>
#include <tina/core/base/CancellationSignal.hpp>

namespace Tina::Audio::Detail {

// Cooker-only. The caller owns the signal for the entire synchronous encode.
// On cancellation the partial Ogg stream is discarded and the decoder may be
// partway through the input. The caller maps this to its own operation error.
inline constexpr Core::ErrorCode EncodeCancelled{Core::ErrorDomain::Audio, 14};

[[nodiscard]] Core::Result<std::vector<std::byte>> encodeOpusStream(
    AudioDecoder& decoder, OpusEncodeConfig config, Core::CancellationToken cancellation) noexcept;

} // namespace Tina::Audio::Detail
