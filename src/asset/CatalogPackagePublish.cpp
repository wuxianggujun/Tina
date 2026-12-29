#include <tina/asset/CatalogPackagePublish.hpp>

#include "CatalogPackagePath.hpp"
#include "CatalogPackagePublisher.hpp"
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/AssetErrors.hpp>

#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace Tina::Asset {
namespace {

std::span<const std::byte> objectPrefix(const CatalogPackageObjectBlob&) noexcept { return {}; }
std::span<const std::byte> objectPrefix(const Detail::CatalogObjectParts& object) noexcept
{
    return object.prefix;
}

template <class Object>
Core::Status publishPackage(std::string_view catalogRootUtf8, std::string_view packageRelativePath,
                            std::span<const std::byte> manifestBytes, std::span<const Object> objects,
                            CatalogPackagePublishConfig config, Core::Detail::AtomicWriteCheckpoint checkpoint)
{
    if (manifestBytes.empty())
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "manifest bytes must be non-empty");
    try
    {
        auto path = Detail::resolveCatalogPackagePath(catalogRootUtf8, packageRelativePath);
        if (!path) return Core::failure(std::move(path.error()));
        std::vector<std::string> paths;
        std::vector<Core::Detail::PackageEntryParts> entries;
        paths.reserve(objects.size());
        entries.reserve(objects.size() + 1);
        entries.push_back({CatalogManifestVirtualPath, {}, manifestBytes});
        for (const auto& object : objects)
        {
            if (checkpoint)
            {
                if (auto status = checkpoint("artifacts"); !status) return status;
            }
            if (!object.assetId || object.bytes.empty())
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "object blob requires id and bytes");
            auto artifact = AssetFormat::makeCookedArtifactPath(object.assetKind, object.assetId);
            if (!artifact) return Core::failure(std::move(artifact.error()));
            paths.emplace_back(artifact->view());
            entries.push_back({paths.back(), objectPrefix(object), object.bytes});
        }
        return Core::Detail::writePackageParts(Core::Detail::pathToUtf8(path->fullPath), std::move(entries),
                                               config.write, std::move(checkpoint));
    }
    catch (const std::bad_alloc&) { return Core::failure(AssetErrorCode::AllocationFailed, "catalog publication metadata allocation failed"); }
    catch (const std::system_error& error) {
        return Core::failure(Core::Error{Core::CoreErrorCode::Io, "catalog publication path conversion failed"}.setNativeCode(error.code().value()));
    }
}

} // namespace

Core::Status publishCatalogPackage(std::string_view catalogRootUtf8, std::string_view packageRelativePath,
                                    std::span<const std::byte> manifestBytes,
                                    std::span<const CatalogPackageObjectBlob> objects,
                                    CatalogPackagePublishConfig config)
{
    return publishPackage(catalogRootUtf8, packageRelativePath, manifestBytes, objects, config, {});
}

Core::Status Detail::publishCatalogPackage(std::string_view catalogRootUtf8, std::string_view packageRelativePath,
                                           std::span<const std::byte> manifestBytes,
                                           std::span<const CatalogObjectParts> objects,
                                           CatalogPackagePublishConfig config,
                                           Core::Detail::AtomicWriteCheckpoint checkpoint)
{
    return publishPackage(catalogRootUtf8, packageRelativePath, manifestBytes, objects, config, std::move(checkpoint));
}

} // namespace Tina::Asset
