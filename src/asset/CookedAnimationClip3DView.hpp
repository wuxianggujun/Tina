#pragma once

#include "core/hash/ContentHashStream.hpp"
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AnimationClip3DPayload.hpp>

namespace Tina::Asset::Detail {

// The synchronous scan borrows the checkpoint. Only the payload backs the returned view.
[[nodiscard]] Core::Result<AssetFormat::AnimationClip3DPayloadView> parseAnimationClip3DFromCooked(
    const CookedAssetFile& file, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::Asset::Detail
