#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/AssetFormat.hpp>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Status verifyCookedAssetContentHash(
    const CookedAssetView& asset, Core::Detail::HashCheckpoint* checkpoint);

} // namespace Tina::AssetFormat::Detail
