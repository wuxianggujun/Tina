#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/AudioClipPayload.hpp>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Result<AudioClipPayloadView> parseAudioClipPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::AssetFormat::Detail
