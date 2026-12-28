#pragma once

#include "core/io/AtomicWrite.hpp"
#include <tina/asset/CatalogPackagePublish.hpp>

namespace Tina::Asset::Detail {

[[nodiscard]] Core::Status publishCatalogPackage(std::string_view catalogRootUtf8,
                                                 std::string_view packageRelativePath,
                                                 std::span<const std::byte> manifestBytes,
                                                 std::span<const CatalogPackageObjectBlob> objects,
                                                 CatalogPackagePublishConfig config,
                                                 Core::Detail::AtomicWriteCheckpoint checkpoint);

} // namespace Tina::Asset::Detail
