#pragma once

#include "core/hash/ContentHashStream.hpp"
#include <tina/asset/CookedAssetFile.hpp>

namespace Tina::Asset::Detail {

struct CookedAssetLoader final {
    [[nodiscard]] static Core::Result<CookedAssetFile> fromPackageView(Core::PackageFileView bytes,
        CookedAssetFileLoadConfig config, Core::Detail::HashCheckpoint* checkpoint);

    [[nodiscard]] static Core::Result<CookedAssetFile> fromCatalog(const CatalogSnapshot& catalog,
        Core::AssetId assetId, CookedAssetFileLoadConfig config, Core::Detail::HashCheckpoint* checkpoint);
};

} // namespace Tina::Asset::Detail
