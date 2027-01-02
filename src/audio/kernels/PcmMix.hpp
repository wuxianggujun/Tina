#pragma once

#include <tina/core/base/Types.hpp>

namespace Tina::Audio::Detail {

// The owner resolves the kernel before a device can enter the callback. Input and
// output contain the same number of samples, mono or interleaved stereo. Pass
// unit pan factors for mono. Each span starts on a frame boundary.
using MixPcm = void (*)(float* output, const float* input, usize samples,
                        float gain, float left, float right) noexcept;
[[nodiscard]] MixPcm selectPcmMixer() noexcept;

} // namespace Tina::Audio::Detail
