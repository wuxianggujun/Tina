#include <tina/asset/CatalogPackageValidation.hpp>

#include "CatalogPackageValidator.hpp"
#include "CookedAnimationClip3DView.hpp"
#include "CookedAssetLoader.hpp"
#include "CookedAudioClipView.hpp"
#include "CookedMeshView.hpp"
#include "SourceImportCook.hpp"

#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetTypedViews.hpp>
#include <tina/asset/LocalizationTableLoad.hpp>
#include <tina/asset_format/AssetFormat.hpp>
#include <tina/asset_format/TileMapChunkPayload.hpp>

#include <new>
#include <utility>

namespace Tina::Asset {
namespace {

[[nodiscard]] Core::Error withEntryContext(Core::Error error, const CatalogEntry& entry,
                                           std::string_view phase)
{
    const auto assetIdText = entry.assetId.canonicalText();
    error.addContext("assetId", std::string_view(assetIdText.data(), assetIdText.size()));
    error.addContext("validateCatalogPackage", phase);
    return error;
}

} // namespace

Core::Detail::HashCheckpoint Detail::importValidationCheckpoint(Core::CancellationToken cancellation)
{
    return [cancellation](std::string_view phase) -> Core::Status {
        if (auto stopped = checkStopped(cancellation); !stopped)
            return Core::failure(std::move(stopped.error()).withContext("validateCatalogPackage", phase));
        return Core::success();
    };
}

Core::Status validateCatalogPackage(CatalogSnapshot& catalog, CatalogPackageValidationConfig config)
{
    return Detail::CatalogPackageValidator::validate(catalog, config, {});
}

Core::Status Detail::CatalogPackageValidator::validate(CatalogSnapshot& catalog,
                                                       CatalogPackageValidationConfig config,
                                                       Core::Detail::HashCheckpoint checkpoint)
{
    if (!catalog)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "catalog snapshot is empty");
    }
    if (!catalog.packageReader())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "catalog has no mounted package");
    }
    if (config.verifyContent &&
        (config.file.maxFileBytes == 0 ||
         config.file.maxFileBytes > AssetFormat::Wire::MaxCookedFileBytes))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid content verification file config");
    }
    config.file.verifyContentHash = true;
    const auto check = [&](std::string_view phase) {
        return checkpoint ? checkpoint(phase) : Core::success();
    };

    try
    {
        for (Core::u32 entryIndex = 0; entryIndex < catalog.entryCount(); ++entryIndex)
        {
            if (auto stopped = check("entry"); !stopped) return stopped;
            const auto entry = catalog.entry(entryIndex);
            if (!entry)
            {
                return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                                     "catalog entry missing during package validation");
            }

            auto objectPath = AssetFormat::makeCookedArtifactPath(entry->assetKind, entry->assetId);
            if (!objectPath)
            {
                return Core::failure(withEntryContext(std::move(objectPath.error()), *entry, "resolvePath"));
            }

            const auto size = catalog.packageReader().getFileSize(objectPath->view());
            if (!size)
            {
                return Core::failure(withEntryContext(Core::Error{Core::CoreErrorCode::NotFound,
                    "catalog object not found in package"}, *entry, "presence"));
            }
            if (*size != entry->cookedFileBytes)
            {
                return Core::failure(withEntryContext(Core::Error{AssetErrorCode::CatalogEntryMismatch,
                    "package object size does not match catalog"}, *entry, "size"));
            }

            if (!config.verifyContent)
            {
                continue;
            }

            // Full validation must not be weakened by the nested file config.
            auto asset = CookedAssetLoader::fromCatalog(catalog, entry->assetId, config.file, &checkpoint);
            if (!asset)
            {
                return Core::failure(withEntryContext(std::move(asset.error()), *entry, "content"));
            }
            if (config.verifyTypedPayload)
            {
                if (auto stopped = check("typedPayload"); !stopped) return stopped;
                if (entry->assetKind == AssetFormat::AssetKind::Shader)
                {
                    auto typed = parseShaderFromCooked(*asset);
                    if (!typed)
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedShader"));
                } else if (entry->assetKind == AssetFormat::AssetKind::Texture2D)
                {
                    auto typed = parseTexture2DFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(
                            withEntryContext(std::move(typed.error()), *entry, "typedTexture2D"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Shader)
                {
                    auto typed = parseShaderFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedShader"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::LocalizationTable)
                {
                    if (entry->assetTypeVersion != AssetFormat::LocalizationTableWire::SchemaVersion)
                    {
                        return Core::failure(withEntryContext(Core::Error{AssetErrorCode::CatalogEntryMismatch,
                            "unsupported LocalizationTable version"}, *entry, "typedLocalizationTable"));
                    }
                    auto typed = AssetFormat::parseLocalizationTablePayload(asset->payload());
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedLocalizationTable"));
                    }
                    if (!Localization::LocaleTag::parse(typed->localeTag).hasValue())
                    {
                        return Core::failure(withEntryContext(Core::Error{AssetErrorCode::InvalidCatalogConfig,
                            "unsupported localization locale tag"}, *entry, "typedLocalizationTable"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Font)
                {
                    auto typed = parseBitmapFontFromCooked(*asset);
                    if (!typed) return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedBitmapFont"));
                    Core::u64 pixelBytes = 0;
                    for (Core::usize pageIndex = 0; pageIndex < typed->textureIds.size(); ++pageIndex)
                    {
                        if (auto stopped = check("bitmapFontPage"); !stopped) return stopped;
                        auto page = CookedAssetLoader::fromCatalog(catalog, typed->textureIds[pageIndex],
                                                                   config.file, &checkpoint);
                        if (!page) return Core::failure(withEntryContext(page.error(), *entry, "bitmapFontPage"));
                        auto texture = parseTexture2DFromCooked(*page);
                        if (!texture) return Core::failure(withEntryContext(texture.error(), *entry, "bitmapFontPage"));
                        if (auto status = AssetFormat::validateBitmapFontTexturePage(typed->font.descriptor().pages[pageIndex], *texture); !status)
                            return Core::failure(withEntryContext(status.error(), *entry, "bitmapFontPage"));
                        pixelBytes += texture->levelBytes;
                        if (pixelBytes > 64ULL * 1024ULL * 1024ULL)
                            return Core::failure(withEntryContext(Core::Error{AssetErrorCode::InvalidCatalogConfig, "Bitmap font pixel budget exceeded"}, *entry, "bitmapFontPage"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Sprite)
                {
                    auto typed = parseSpriteFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedSprite"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::SpriteAnimationClip)
                {
                    auto typed = parseSpriteAnimationClipFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(
                            withEntryContext(std::move(typed.error()), *entry, "typedSpriteAnimationClip"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Tileset)
                {
                    auto typed = parseTilesetFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedTileset"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::TileMap)
                {
                    auto typed = parseTileMapFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedTileMap"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::TileMapChunk)
                {
                    if (entry->assetTypeVersion != AssetFormat::TileMapChunkWire::SchemaVersion)
                    {
                        return Core::failure(withEntryContext(Core::Error{AssetErrorCode::CatalogEntryMismatch,
                            "unsupported TileMapChunk version"}, *entry, "typedTileMapChunk"));
                    }
                    auto typed = AssetFormat::parseTileMapChunkPayload(asset->payload());
                    if (!typed)
                    {
                        return Core::failure(
                            withEntryContext(std::move(typed.error()), *entry, "typedTileMapChunk"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::AudioClip)
                {
                    auto typed = Detail::parseAudioClipFromCooked(*asset, &checkpoint);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedAudioClip"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::StaticMesh)
                {
                    auto typed = Detail::parseStaticMeshFromCooked(*asset, &checkpoint);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedStaticMesh"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::SkinnedMesh)
                {
                    auto typed = Detail::parseSkinnedMeshFromCooked(*asset, &checkpoint);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedSkinnedMesh"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::AnimationClip3D)
                {
                    auto typed = Detail::parseAnimationClip3DFromCooked(*asset, &checkpoint);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry,
                                                              "typedAnimationClip3D"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Material)
                {
                    auto typed = parseMaterialFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedMaterial"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::EnvironmentMap)
                {
                    auto typed = parseEnvironmentMapFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(
                            withEntryContext(std::move(typed.error()), *entry, "typedEnvironmentMap"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Prefab)
                {
                    auto typed = parsePrefabFromCooked(*asset);
                    if (!typed)
                    {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedPrefab"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::NavigationGrid2D)
                {
                    auto typed = parseNavigationGrid2DFromCooked(*asset);
                    if (!typed) {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedNavigationGrid2D"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Fx2D)
                {
                    auto typed = parseFx2DFromCooked(*asset);
                    if (!typed) {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedFx2D"));
                    }
                } else if (entry->assetKind == AssetFormat::AssetKind::Prefab2D)
                {
                    auto typed = parsePrefab2DFromCooked(*asset);
                    if (!typed) {
                        return Core::failure(withEntryContext(std::move(typed.error()), *entry, "typedPrefab2D"));
                    }
                } else
                {
                    return Core::failure(withEntryContext(Core::Error{AssetErrorCode::CatalogEntryMismatch,
                        "no typed validator for this asset kind"}, *entry, "typedPayload"));
                }
            }
        }
        // Also covers cancellation during the last object and a package with no entries.
        if (auto stopped = check("complete"); !stopped) return stopped;
    } catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed, "catalog package validation allocation failed");
    } catch (...)
    {
        return Core::failure(Core::CoreErrorCode::Internal, "catalog package validation failed unexpectedly");
    }

    // Attach the result to this immutable mapping only after the entire scan
    // succeeds. Clean incremental imports can validate an OnDemand snapshot
    // off-thread and transfer it without reopening or re-reading the package.
    if (config.verifyContent)
    {
        using Level = CatalogSnapshot::Validation;
        const auto level = config.verifyTypedPayload ? Level::Typed : Level::Content;
        if (level > catalog.m_validation) catalog.m_validation = level;
    }
    return Core::success();
}

} // namespace Tina::Asset
