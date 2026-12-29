#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/AnimationClip3DPayload.hpp>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Result<AnimationClip3DPayloadView> parseAnimationClip3DPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::AssetFormat::Detail
