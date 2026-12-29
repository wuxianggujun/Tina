#pragma once

#include "core/hash/ContentHashStream.hpp"
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>

namespace Tina::Asset::Detail {

// The checkpoint is borrowed only for the synchronous geometry scan.
[[nodiscard]] Core::Result<AssetFormat::StaticMeshPayloadView> parseStaticMeshFromCooked(
    const CookedAssetFile& file, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::Asset::Detail
