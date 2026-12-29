#pragma once

#include <tina/asset_format/AudioClipPayload.hpp>

namespace Tina::AssetFormat::Detail {

// Only for finite float blocks copied verbatim from the decoder after a reserved
// AudioClip header. Check the completed layout before filling in the header.
[[nodiscard]] Core::Status finishDecodedPcmPayload(std::vector<std::byte>& bytes,
                                                  Core::u16 channels, Core::u32 sampleRate,
                                                  Core::u32 frameCount);

} // namespace Tina::AssetFormat::Detail
