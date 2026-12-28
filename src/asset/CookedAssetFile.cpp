#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset/AssetErrors.hpp>
#include <tina/core/trace/Trace.hpp>

#include "CookedAssetLoader.hpp"
#include "asset_format/CookedAssetVerification.hpp"
#include "core/io/PackageFileAccess.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace Tina::Asset {
namespace {

Core::Result<AssetFormat::CookedAssetView> parseFile(std::span<const std::byte> bytes,
                                                    CookedAssetFileLoadConfig config,
                                                    Core::Detail::HashCheckpoint* checkpoint)
{
    TINA_TRACE_ZONE("Asset.ParseAndVerifyCooked");
    if (config.maxFileBytes == 0 || config.maxFileBytes > AssetFormat::Wire::MaxCookedFileBytes)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid cooked asset byte budget");
    if (bytes.size() > config.maxFileBytes)
        return Core::failure(Core::CoreErrorCode::CapacityExceeded, "cooked asset exceeds configured byte budget");
    auto view = AssetFormat::parseCookedAssetView(bytes, config.assetLimits);
    if (!view) return Core::failure(std::move(view.error()).withContext("CookedAssetFile", "parse"));
    if (config.verifyContentHash)
    {
        auto status = AssetFormat::Detail::verifyCookedAssetContentHash(*view, checkpoint);
        if (!status) return Core::failure(std::move(status.error()).withContext("CookedAssetFile", "verify"));
    }
    return *view;
}

} // namespace

Core::Status CookedAssetFile::validateCatalogEntry(const CatalogSnapshot& catalog, Core::u32 entryIndex) const
{
    const auto entry = catalog.entry(entryIndex);
    const auto& h = header();
    if (!*this || !entry || h.assetId != entry->assetId || h.assetKind != entry->assetKind ||
        h.assetTypeVersion != entry->assetTypeVersion || h.contentHash != entry->contentHash ||
        h.fileBytes != entry->cookedFileBytes || h.targetPlatform != catalog.targetPlatform() ||
        h.dependencyCount != entry->dependencyCount)
    {
        return Core::failure(AssetErrorCode::CatalogEntryMismatch, "cooked header does not match the Catalog");
    }
    for (Core::u32 i = 0; i < h.dependencyCount; ++i)
    {
        const auto expected = catalog.dependency(entryIndex, i);
        const auto actual = dependency(i);
        if (!expected || !actual || expected->assetId != actual->assetId ||
            expected->expectedKind != actual->expectedKind || expected->flags != actual->flags)
        {
            return Core::failure(AssetErrorCode::CatalogEntryMismatch, "cooked dependencies do not match the Catalog");
        }
    }
    return Core::success();
}

CookedAssetFile::CookedAssetFile(std::pmr::vector<std::byte> bytes, AssetFormat::CookedAssetView view) noexcept
    : m_bytes(std::move(bytes)), m_view(view) {}

CookedAssetFile::CookedAssetFile(Core::PackageFileView bytes, AssetFormat::CookedAssetView view) noexcept
    : m_packageView(std::move(bytes)), m_view(view) {}

CookedAssetFile::~CookedAssetFile() noexcept = default;

CookedAssetFile::CookedAssetFile(CookedAssetFile&& other) noexcept
    : m_bytes(std::move(other.m_bytes)), m_packageView(std::move(other.m_packageView)),
      m_view(std::exchange(other.m_view, {})) {}

CookedAssetFile& CookedAssetFile::operator=(CookedAssetFile&& other) noexcept
{
    if (this != &other)
    {
        // PMR move assignment may allocate when resources differ. Reconstruct instead so the
        // owner and allocator transfer together, preserving noexcept and the cached view.
        std::destroy_at(this);
        std::construct_at(this, std::move(other));
    }
    return *this;
}

Core::Result<CookedAssetFile> makeCookedAssetFileFromBytes(std::pmr::vector<std::byte> bytes,
                                                          CookedAssetFileLoadConfig config)
{
    auto view = parseFile(bytes, config, nullptr);
    if (!view) return Core::failure(std::move(view.error()));
    return CookedAssetFile(std::move(bytes), *view);
}

Core::Result<CookedAssetFile> makeCookedAssetFileFromPackageView(Core::PackageFileView bytes,
                                                                CookedAssetFileLoadConfig config)
{
    return Detail::CookedAssetLoader::fromPackageView(std::move(bytes), config, nullptr);
}

Core::Result<CookedAssetFile> Detail::CookedAssetLoader::fromPackageView(
    Core::PackageFileView bytes, CookedAssetFileLoadConfig config, Core::Detail::HashCheckpoint* checkpoint)
{
    auto view = parseFile(bytes.bytes(), config, checkpoint);
    if (!view) return Core::failure(std::move(view.error()));
    return CookedAssetFile(std::move(bytes), *view);
}

std::span<const std::byte> CookedAssetFile::payload() const noexcept
{
    return *this ? m_view.payload() : std::span<const std::byte>{};
}

std::optional<AssetFormat::AssetDependency> CookedAssetFile::dependency(Core::u32 index) const noexcept
{
    return *this ? m_view.dependency(index) : std::nullopt;
}

Core::Result<CookedAssetFile> loadCookedAssetFile(std::string_view utf8Path, CookedAssetFileLoadConfig config)
{
    if (config.memoryResource == nullptr || config.maxFileBytes == 0 ||
        config.maxFileBytes > AssetFormat::Wire::MaxCookedFileBytes)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid standalone cooked asset load config");
    // Standalone file IO is a tooling API. Runtime catalog loads below only use package views.
    auto bytes = Core::readFile(utf8Path, Core::ReadFileConfig{
        .maxBytes = (std::min)(config.maxFileBytes, Core::MaxReadFileBytes), .memoryResource = config.memoryResource});
    if (!bytes) return Core::failure(std::move(bytes.error()).withContext("loadCookedAssetFile", "readFile"));
    return makeCookedAssetFileFromBytes(std::move(*bytes), config);
}

Core::Result<CookedAssetFile> loadCookedAssetFromCatalog(const CatalogSnapshot& catalog, Core::AssetId assetId,
                                                        CookedAssetFileLoadConfig config)
{
    return Detail::CookedAssetLoader::fromCatalog(catalog, assetId, config, nullptr);
}

Core::Result<CookedAssetFile> Detail::CookedAssetLoader::fromCatalog(const CatalogSnapshot& catalog,
    Core::AssetId assetId, CookedAssetFileLoadConfig config, Core::Detail::HashCheckpoint* checkpoint)
{
    if (!catalog || !assetId)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "catalog snapshot and asset id are required");
    const auto index = catalog.find(assetId);
    if (!index) return Core::failure(Core::CoreErrorCode::NotFound, "asset id is not present in catalog");
    if (!catalog.packageReader())
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "manifest-only catalog has no mounted package");
    const auto entry = catalog.entry(*index);
    if (!entry) return Core::failure(AssetErrorCode::InvalidCatalogConfig, "catalog entry missing after find");
    auto artifact = AssetFormat::makeCookedArtifactPath(entry->assetKind, entry->assetId);
    if (!artifact) return Core::failure(std::move(artifact.error()));
    auto bytes = Core::Detail::PackageFileAccess::viewFile(catalog.packageReader(), artifact->view(),
                                                          config.maxFileBytes, checkpoint);
    if (!bytes) return Core::failure(std::move(bytes.error()).withContext("loadCookedAssetFromCatalog", artifact->view()));
    auto asset = fromPackageView(std::move(*bytes), config, checkpoint);
    if (!asset) return Core::failure(std::move(asset.error()));
    if (auto status = asset->validateCatalogEntry(catalog, *index); !status) return Core::failure(std::move(status.error()));
    return std::move(*asset);
}

} // namespace Tina::Asset
