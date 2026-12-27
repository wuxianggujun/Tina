#include "EditorWorkspaceState.hpp"

#include <tina/asset/CatalogCook.hpp>
#include <tina/asset_format/Prefab2DPayload.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/editor/EditorErrors.hpp>
#include <tina/editor/EditorSceneOperations.hpp>

#include <array>
#include <filesystem>
#include <memory_resource>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {

auto EditorWorkspaceState::prefab2DEditingContext() const noexcept -> bool
{
    const auto* tab = documentTabs_.activeTab();
    return tab != nullptr &&
           tab->key.kind == Tina::Editor::EditorDocumentKind::World2D &&
           tab->key.assetId;
}

auto EditorWorkspaceState::allocateUnusedCatalogAssetId(u8 marker) const
    -> Tina::Core::Result<Tina::Core::AssetId>
{
    if (!assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Prefab2D allocation requires an open Editor Catalog");
    }
    const Tina::Asset::CatalogSnapshot& catalog = *assetResources_.system->catalog();
    for (u32 serial = 1U; serial < 0x10000U; ++serial) {
        Tina::Core::AssetId::Bytes bytes{};
        bytes[0] = static_cast<std::byte>(marker);
        bytes[1] = static_cast<std::byte>(serial & 0xFFU);
        bytes[2] = static_cast<std::byte>((serial >> 8U) & 0xFFU);
        const auto id = Tina::Core::AssetId::fromBytes(bytes);
        if (!id) {
            continue;
        }
        if (!catalog.find(*id).has_value()) {
            return *id;
        }
    }
    return Tina::Core::failure(
        Tina::Editor::EditorErrorCode::DocumentCapacityExceeded,
        "Editor Catalog has no free Prefab2D identity in the authoring range");
}

auto EditorWorkspaceState::publishPrefab2DToCatalog(
    Tina::Core::AssetId assetId,
    std::span<const Tina::AssetFormat::World2DEntityDesc> entities)
    -> Tina::Core::Status
{
    if (!assetResources_.system.has_value() ||
        assetResources_.system->catalog() == nullptr) {
        return Tina::Core::failure(
            Tina::Core::CoreErrorCode::Internal,
            "Prefab2D publication requires an open Editor Catalog");
    }
    if (publishedProjectCatalog_ || catalogRefreshPublished_) {
        return Tina::Core::failure(Tina::Asset::AssetErrorCode::CatalogReloadBusy,
                                   "Finish adopting the live Catalog before publishing a Prefab");
    }
    auto payload = Tina::AssetFormat::writePrefab2DPayloadBytes(entities);
    if (!payload) {
        return Tina::Core::failure(std::move(payload.error()));
    }
    auto dependencies = Tina::AssetFormat::collectPrefab2DDependencies(entities);
    if (!dependencies) {
        return Tina::Core::failure(std::move(dependencies.error()));
    }

    const Tina::Asset::CatalogSnapshot& baseline = *assetResources_.system->catalog();
    std::vector<Tina::Core::AssetId> cleanAssetIds;
    try {
        cleanAssetIds.reserve(baseline.entryCount());
        for (u32 index = 0; index < baseline.entryCount(); ++index) {
            const auto entry = baseline.entry(index);
            if (!entry) {
                return Tina::Core::failure(
                    Tina::Core::CoreErrorCode::Internal,
                    "Prefab2D Catalog baseline entry disappeared");
            }
            if (entry->assetId != assetId) {
                cleanAssetIds.push_back(entry->assetId);
            }
        }
    } catch (const std::bad_alloc&) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                                   "Prefab2D Catalog baseline allocation failed");
    }

    Tina::Asset::CatalogCookRequest dirtyRequest{
        .targetPlatform = editorTargetPlatform(),
    };
    dirtyRequest.assets.push_back(Tina::Asset::CatalogCookAssetSpec{
        .assetKind = Tina::AssetFormat::AssetKind::Prefab2D,
        .assetId = assetId,
        .assetTypeVersion = Tina::AssetFormat::Prefab2DWire::SchemaVersion,
        .payload = std::move(*payload),
        .dependencies = std::move(*dependencies),
    });

    auto stageParent = activeProjectWorkspace_.has_value()
        ? createAuthoringStageRoot(*activeProjectWorkspace_)
        : createUniqueEditorTempDirectory();
    if (!stageParent) {
        return Tina::Core::failure(std::move(stageParent.error()));
    }
    auto cleanupStage = Tina::Core::makeScopeExit([&stageParent]() noexcept {
        Tina::EditorApp::Detail::removeRetiredCatalogStage(*stageParent, false);
    });
    const std::filesystem::path catalogPath = *stageParent / "catalog";
    std::string catalogRootUtf8 = pathToUtf8(catalogPath);
    std::pmr::unsynchronized_pool_resource operationMemory{};
    Tina::Asset::CatalogPackageStageConfig stageConfig =
        Tina::EditorApp::Detail::makeEditorSourceImportStageConfig(operationMemory);
    auto staged = Tina::Asset::cookAndStageIncrementalCatalogPackage(
        catalogRootUtf8, assetResources_.catalogRootUtf8, baseline, cleanAssetIds,
        dirtyRequest, stageConfig);
    if (!staged) {
        return Tina::Core::failure(std::move(staged.error()));
    }

    cleanupStage.release();
    return commitAuthoringCatalog(*stageParent, std::move(catalogRootUtf8), std::move(*staged));
}

} // namespace Tina::EditorApp::WorkspaceInternal
