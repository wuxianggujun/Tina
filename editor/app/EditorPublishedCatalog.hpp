#pragma once

#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset_format/AssetFormat.hpp>

#include <array>
#include <filesystem>

namespace Tina::EditorApp::WorkspaceInternal {

// Publishing and output conflict checks must agree even before the first export.
struct PublishedCatalogTarget final {
    AssetFormat::TargetPlatform platform;
    const char* directory;

    [[nodiscard]] std::filesystem::path packagePath(const std::filesystem::path& project) const
    {
        return project / "Publish" / directory / Asset::DefaultCatalogPackageRelativePath;
    }
};

inline constexpr std::array PublishedCatalogTargets{
    PublishedCatalogTarget{AssetFormat::TargetPlatform::WindowsX64, "WindowsX64"},
    PublishedCatalogTarget{AssetFormat::TargetPlatform::LinuxX64, "LinuxX64"},
};

} // namespace Tina::EditorApp::WorkspaceInternal
