#pragma once

#include "core/io/AtomicWrite.hpp"
#include <tina/asset/CatalogPackagePublish.hpp>

#include <vector>

namespace Tina::Asset::Detail {

// New objects own only their wire prefix and borrow the request payload. For a
// retained object the prefix is empty and bytes borrows the whole mapped file.
struct CatalogObjectParts final {
    AssetFormat::AssetKind assetKind;
    Core::AssetId assetId;
    std::span<const std::byte> bytes;
    std::vector<std::byte> prefix{};
};

[[nodiscard]] Core::Status publishCatalogPackage(std::string_view catalogRootUtf8,
                                                 std::string_view packageRelativePath,
                                                 std::span<const std::byte> manifestBytes,
                                                 std::span<const CatalogObjectParts> objects,
                                                 CatalogPackagePublishConfig config,
                                                 Core::Detail::AtomicWriteCheckpoint checkpoint);

} // namespace Tina::Asset::Detail
