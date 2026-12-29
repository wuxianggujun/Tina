#pragma once

#include <tina/asset_format/AssetFormat.hpp>

namespace Tina::AssetFormat::Detail {

// Validates and plans the complete object, but emits only the header, dependencies
// and zero padding. The caller must append the unchanged desc.payload verbatim.
[[nodiscard]] Core::Result<std::vector<std::byte>> writeCookedAssetPrefix(
    const CookedAssetWriteDesc& desc, CookedAssetHeader& writtenHeader);

} // namespace Tina::AssetFormat::Detail
