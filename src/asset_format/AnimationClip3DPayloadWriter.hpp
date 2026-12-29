#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/AnimationClip3DPayload.hpp>

namespace Tina::AssetFormat::Detail {

// The importer lends its checkpoint for this synchronous write only.
[[nodiscard]] Core::Result<std::vector<std::byte>> writeAnimationClip3DPayloadBytes(
    const AnimationClip3DPayloadDesc& desc, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::AssetFormat::Detail
