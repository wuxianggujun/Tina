#pragma once

#include "core/hash/ContentHashStream.hpp"
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AudioClipPayload.hpp>

namespace Tina::Asset::Detail {

// Only the synchronous sample scan borrows the import checkpoint.
[[nodiscard]] Core::Result<AssetFormat::AudioClipPayloadView> parseAudioClipFromCooked(
    const CookedAssetFile& file, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::Asset::Detail
