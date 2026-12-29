#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetTypedViews.hpp>
#include <tina/asset/CatalogChangePlan.hpp>
#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/CatalogPackage.hpp>
#include <tina/asset/CatalogPackageChangeDetector.hpp>
#include <tina/asset/CatalogPackageLoad.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AssetFormatErrors.hpp>
#include <tina/asset_format/EnvironmentMapPayload.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>
#include <tina/core/id/AssetId.hpp>
#include <tina/core/io/WriteFile.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory_resource>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace Tina::Asset {
namespace {

[[nodiscard]] Core::AssetId::Bytes idBytes(Core::u8 seed)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(seed);
    bytes[15] = static_cast<std::byte>(seed ^ 0x5AU);
    return bytes;
}

[[nodiscard]] std::string toUtf8(const std::filesystem::path& path)
{
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

[[nodiscard]] CatalogCookRequest makeTextureMaterialRequest(std::byte textureValue = std::byte{'t'})
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(2U));
    CatalogCookRequest request{.targetPlatform = AssetFormat::TargetPlatform::WindowsX64};
    request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::Texture2D,
        .assetId = textureId,
        .payload = {textureValue, std::byte{'e'}, std::byte{'x'}},
    });
    request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::Material,
        .assetId = materialId,
        .payload = {std::byte{'m'}, std::byte{'a'}, std::byte{'t'}},
        .dependencies =
            {
                AssetFormat::CookedAssetWriteDependency{
                    .assetId = textureId,
                    .expectedKind = AssetFormat::AssetKind::Texture2D,
                    .flags = AssetFormat::DependencyFlags::Required,
                },
            },
    });
    return request;
}

[[nodiscard]] CatalogPackageStageConfig makeStageConfig(std::pmr::memory_resource& memory,
                                                        bool verifyTypedPayload = false)
{
    return CatalogPackageStageConfig{
        .validation =
            CatalogPackageOpenConfig{
                .manifest =
                    CatalogFileLoadConfig{
                        .catalog =
                            CatalogConfig{
                                .maxEntries = 8U,
                                .maxDependencies = 8U,
                                .maxDependenciesPerAsset = 4U,
                                .memoryResource = &memory,
                            },
                    },
                .validation =
                    CatalogPackageValidationConfig{
                        .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                        .verifyTypedPayload = verifyTypedPayload,
                    },
            },
    };
}

void removeDirectory(const std::filesystem::path& path)
{
    std::error_code errorCode;
    std::filesystem::remove_all(path, errorCode);
}

[[nodiscard]] std::vector<std::byte> makeMonoPcm16Wav()
{
    constexpr Core::u32 SampleRate = 8000U;
    constexpr Core::u16 Channels = 1U;
    constexpr Core::u16 BitsPerSample = 16U;
    constexpr std::array<Core::i16, 8> Samples{0, 8000, 16000, 8000, 0, -8000, -16000, -8000};
    constexpr Core::u32 DataBytes = static_cast<Core::u32>(Samples.size() * sizeof(Core::i16));
    constexpr Core::u32 FormatChunkBytes = 16U;
    constexpr Core::u32 RiffBytes = 4U + (8U + FormatChunkBytes) + (8U + DataBytes);

    std::vector<std::byte> wav;
    wav.reserve(44U + DataBytes);
    const auto appendText = [&](std::string_view text) {
        const auto bytes = std::as_bytes(std::span(text.data(), text.size()));
        wav.insert(wav.end(), bytes.begin(), bytes.end());
    };
    const auto appendU16 = [&](Core::u16 value) {
        wav.push_back(static_cast<std::byte>(value & 0xFFU));
        wav.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    };
    const auto appendU32 = [&](Core::u32 value) {
        for (Core::u32 shift = 0U; shift < 32U; shift += 8U)
        {
            wav.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
        }
    };

    appendText("RIFF");
    appendU32(RiffBytes);
    appendText("WAVE");
    appendText("fmt ");
    appendU32(FormatChunkBytes);
    appendU16(1U);
    appendU16(Channels);
    appendU32(SampleRate);
    appendU32(SampleRate * Channels * (BitsPerSample / 8U));
    appendU16(static_cast<Core::u16>(Channels * (BitsPerSample / 8U)));
    appendU16(BitsPerSample);
    appendText("data");
    appendU32(DataBytes);
    for (const auto sample : Samples)
    {
        appendU16(static_cast<Core::u16>(sample));
    }
    return wav;
}

[[nodiscard]] constexpr std::array<std::byte, 16>
catalogRecipeSettingsBytes(AssetFormat::TargetPlatform targetPlatform) noexcept
{
    return {
        std::byte{'T'}, std::byte{'I'}, std::byte{'N'}, std::byte{'A'},
        std::byte{'R'}, std::byte{'S'}, std::byte{'E'}, std::byte{'T'},
        std::byte{1}, std::byte{0},
        static_cast<std::byte>(static_cast<Core::u16>(targetPlatform) & 0xFFU),
        static_cast<std::byte>((static_cast<Core::u16>(targetPlatform) >> 8U) & 0xFFU),
        std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0},
    };
}

[[nodiscard]] const SourceImportCapturedSource*
findCapturedSource(const SourceImportCandidate& candidate, std::string_view path) noexcept
{
    const auto found = std::find_if(candidate.sources.begin(), candidate.sources.end(),
                                    [path](const SourceImportCapturedSource& source) {
                                        return source.path == path;
                                    });
    return found == candidate.sources.end() ? nullptr : &*found;
}

TEST(CatalogCookTests, CookAndPublishFromRequest)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(2U));
    CatalogCookRequest request{.targetPlatform = AssetFormat::TargetPlatform::WindowsX64};
    request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::Texture2D,
        .assetId = textureId,
        .payload = {std::byte{'t'}, std::byte{'e'}, std::byte{'x'}},
    });
    request.assets.push_back(CatalogCookAssetSpec{
        .assetKind = AssetFormat::AssetKind::Material,
        .assetId = materialId,
        .payload = {std::byte{'m'}, std::byte{'a'}, std::byte{'t'}},
        .dependencies =
            {
                AssetFormat::CookedAssetWriteDependency{
                    .assetId = textureId,
                    .expectedKind = AssetFormat::AssetKind::Texture2D,
                    .flags = AssetFormat::DependencyFlags::Required,
                },
            },
    });

    const auto root = std::filesystem::temp_directory_path() / "tina_catalog_cook_req";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 2U);
    EXPECT_EQ(catalog->dependencyCount(), 1U);
    std::filesystem::remove_all(root, ec);
}

TEST(CatalogCookTests, InvalidDependencyGraphCannotReplacePublishedPackage)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto root = std::filesystem::temp_directory_path() / "tina_catalog_keep_valid_publish";
    removeDirectory(root);
    const auto path = toUtf8(root);
    ASSERT_TRUE(cookAndPublishCatalogPackage(path, makeTextureMaterialRequest()));
    const auto before = captureCatalogPackageRevision(path);
    ASSERT_TRUE(before);

    auto missing = makeTextureMaterialRequest();
    missing.assets.erase(missing.assets.begin());
    auto rejected = cookAndPublishCatalogPackage(path, missing);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, AssetFormat::AssetFormatErrorCode::MissingDependency);
    auto cycle = makeTextureMaterialRequest();
    cycle.assets.front().dependencies.push_back({.assetId = cycle.assets.back().assetId,
                                                .expectedKind = AssetFormat::AssetKind::Material});
    rejected = cookAndPublishCatalogPackage(path, cycle);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, AssetErrorCode::DependencyCycle);
    auto mismatch = makeTextureMaterialRequest();
    mismatch.assets.back().dependencies.front().expectedKind = AssetFormat::AssetKind::Sprite;
    EXPECT_FALSE(cookAndPublishCatalogPackage(path, mismatch));
    const auto after = captureCatalogPackageRevision(path);
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, *before);
    {
        auto config = makeStageConfig(memory).validation;
        config.objectValidation = CatalogObjectValidation::OnOpen;
        config.validation.verifyContent = true;
        auto retained = openCatalogPackage(path, config);
        ASSERT_TRUE(retained);
        EXPECT_EQ(retained->entryCount(), 2U);
        EXPECT_EQ(retained->dependencyCount(), 1U);
    }
    removeDirectory(root);
}

TEST(CatalogCookTests, ManifestOnlyCookMatchesPublishedBytesForUnsortedInputs)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto request = makeTextureMaterialRequest();
    request.targetPlatform = AssetFormat::TargetPlatform::LinuxX64;
    std::ranges::reverse(request.assets);
    auto summary = cookCatalogPackage(request);
    ASSERT_TRUE(summary) << summary.error().message;
    EXPECT_EQ(summary->entryCount, 2U);
    EXPECT_EQ(summary->dependencyCount, 1U);
    const auto root = std::filesystem::temp_directory_path() / "tina_cook_manifest_matches_publish";
    removeDirectory(root);
    {
        auto staged = cookAndStageCatalogPackage(toUtf8(root), request, makeStageConfig(memory));
        ASSERT_TRUE(staged) << staged.error().message;
        auto manifest = staged->packageReader().viewFile(CatalogManifestVirtualPath,
                                                         AssetFormat::Wire::MaxManifestFileBytes);
        ASSERT_TRUE(manifest);
        EXPECT_TRUE(std::ranges::equal(summary->manifestBytes, manifest->bytes()));
    }
    removeDirectory(root);
    request.assets.front().payload.clear();
    EXPECT_FALSE(cookCatalogPackage(request));
    EXPECT_FALSE(cookAndPublishCatalogPackage(toUtf8(root), request));
    EXPECT_FALSE(std::filesystem::exists(root));
}

TEST(CatalogCookTests, FullAndIncrementalStagesMatchStandaloneObjectsAndPreserveRequests)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto root = std::filesystem::temp_directory_path() / "tina_catalog_split_objects";
    removeDirectory(root);
    ASSERT_TRUE(std::filesystem::create_directories(root));
    const auto config = makeStageConfig(memory);
    auto request = makeTextureMaterialRequest();
    request.assets.back().payload.resize(1024U * 1024U + 11U, std::byte{0x62});
    std::ranges::reverse(request.assets);
    const auto original = request;
    const auto checkObject = [&](const CatalogSnapshot& catalog, const CatalogCookAssetSpec& expected,
                                 const CatalogCookAssetSpec& source) {
        auto bytes = AssetFormat::writeCookedAssetBytes({
            .assetKind = expected.assetKind, .assetTypeVersion = expected.assetTypeVersion,
            .targetPlatform = original.targetPlatform, .assetId = expected.assetId,
            .dependencies = expected.dependencies, .payload = expected.payload});
        ASSERT_TRUE(bytes);
        auto file = loadCookedAssetFromCatalog(catalog, expected.assetId, config.validation.validation.file);
        ASSERT_TRUE(file) << file.error().message;
        EXPECT_TRUE(std::ranges::equal(file->bytes(), *bytes));
        EXPECT_EQ(source.payload, expected.payload);
        EXPECT_EQ(source.assetId, expected.assetId);
        EXPECT_EQ(source.dependencies.size(), expected.dependencies.size());
    };
    {
        const auto baselineRoot = toUtf8(root / "baseline");
        auto baseline = cookAndStageCatalogPackage(baselineRoot, request, config);
        ASSERT_TRUE(baseline) << baseline.error().message;
        ASSERT_EQ(request.assets.size(), 2U);
        checkObject(*baseline, original.assets[0], request.assets[0]);
        checkObject(*baseline, original.assets[1], request.assets[1]);

        auto dirty = request;
        dirty.assets.pop_back();
        dirty.assets.front().payload.back() = std::byte{0x37};
        const auto changed = dirty.assets.front();
        const std::array retained{original.assets[1].assetId};
        auto staged = cookAndStageIncrementalCatalogPackage(toUtf8(root / "next"), baselineRoot,
                                                           *baseline, retained, dirty, config);
        ASSERT_TRUE(staged) << staged.error().message;
        ASSERT_EQ(dirty.assets.size(), 1U);
        checkObject(*staged, changed, dirty.assets.front());
        checkObject(*staged, original.assets[1], request.assets[1]);
        checkObject(*baseline, original.assets[0], request.assets[0]);
    }
    removeDirectory(root);
}

TEST(CatalogCookTests, StagesIntoFreshRootAndReturnsValidatedCatalog)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_stage_fresh";
    removeDirectory(stageRoot);

    auto staged = cookAndStageCatalogPackage(toUtf8(stageRoot), makeTextureMaterialRequest(),
                                             makeStageConfig(memory));
    ASSERT_TRUE(staged.has_value()) << staged.error().message;
    EXPECT_EQ(staged->entryCount(), 2U);
    EXPECT_EQ(staged->dependencyCount(), 1U);
    EXPECT_TRUE(std::filesystem::is_regular_file(stageRoot / "catalog.pck"));

    removeDirectory(stageRoot);
}

TEST(CatalogCookTests, StageRejectsExistingRootWithoutChangingItsContents)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_stage_existing";
    removeDirectory(stageRoot);
    ASSERT_TRUE(std::filesystem::create_directory(stageRoot));
    const auto marker = stageRoot / "owner.marker";
    const std::array markerBytes{std::byte{0x42}};
    ASSERT_TRUE(Core::writeFile(toUtf8(marker), markerBytes).has_value());

    auto staged = cookAndStageCatalogPackage(toUtf8(stageRoot), makeTextureMaterialRequest(),
                                             makeStageConfig(memory));
    ASSERT_FALSE(staged.has_value());
    EXPECT_EQ(staged.error().code, Core::CoreErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::is_regular_file(marker));
    EXPECT_FALSE(std::filesystem::exists(stageRoot / "catalog.pck"));

    removeDirectory(stageRoot);
}

TEST(CatalogCookTests, StageValidationFailureLeavesOnlyPrivateStagingData)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_stage_invalid_typed";
    removeDirectory(stageRoot);

    auto staged = cookAndStageCatalogPackage(toUtf8(stageRoot), makeTextureMaterialRequest(),
                                             makeStageConfig(memory, true));
    ASSERT_FALSE(staged.has_value());
    EXPECT_TRUE(std::filesystem::is_regular_file(stageRoot / "catalog.pck"));

    removeDirectory(stageRoot);
}

TEST(CatalogCookTests, StagedCatalogsFeedDeterministicChangePlanning)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_stage_plan_baseline";
    const auto changedRoot = std::filesystem::temp_directory_path() / "tina_catalog_stage_plan_changed";
    removeDirectory(baselineRoot);
    removeDirectory(changedRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    auto changed = cookAndStageCatalogPackage(toUtf8(changedRoot), makeTextureMaterialRequest(std::byte{'u'}),
                                              makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;
    ASSERT_TRUE(changed.has_value()) << changed.error().message;

    auto plan = planCatalogChanges(*baseline, *changed,
                                   CatalogChangePlanConfig{.memoryResource = &memory, .maxChanges = 2U});
    ASSERT_TRUE(plan.has_value()) << plan.error().message;
    ASSERT_EQ(plan->changes.size(), 2U);
    EXPECT_EQ(plan->modifiedCount, 1U);
    EXPECT_EQ(plan->affectedCount, 1U);
    EXPECT_EQ(plan->changes[0].assetId, *Core::AssetId::fromBytes(idBytes(1U)));
    EXPECT_EQ(plan->changes[0].kind, CatalogChangeKind::Modified);
    EXPECT_EQ(plan->changes[1].assetId, *Core::AssetId::fromBytes(idBytes(2U)));
    EXPECT_EQ(plan->changes[1].kind, CatalogChangeKind::Affected);

    removeDirectory(baselineRoot);
    removeDirectory(changedRoot);
}

TEST(CatalogCookTests, IncrementalStageCopiesCleanBytesAndCooksDirtyAssets)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_baseline";
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_stage";
    removeDirectory(baselineRoot);
    removeDirectory(stageRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;

    auto dirtyRequest = makeTextureMaterialRequest();
    dirtyRequest.assets.erase(dirtyRequest.assets.begin());
    dirtyRequest.assets.front().payload = {std::byte{'n'}, std::byte{'e'}, std::byte{'w'}};
    const std::array cleanAssetIds{textureId};
    auto staged = cookAndStageIncrementalCatalogPackage(
        toUtf8(stageRoot), toUtf8(baselineRoot), *baseline, cleanAssetIds, dirtyRequest,
        makeStageConfig(memory));
    ASSERT_TRUE(staged.has_value()) << staged.error().message;
    EXPECT_EQ(staged->entryCount(), 2U);
    EXPECT_EQ(staged->dependencyCount(), 1U);

    auto loadConfig = makeStageConfig(memory).validation.validation.file;
    auto baselineTexture = loadCookedAssetFromCatalog(*baseline, textureId,
                                                       loadConfig);
    auto stagedTexture = loadCookedAssetFromCatalog(*staged, textureId, loadConfig);
    ASSERT_TRUE(baselineTexture.has_value()) << baselineTexture.error().message;
    ASSERT_TRUE(stagedTexture.has_value()) << stagedTexture.error().message;
    ASSERT_EQ(baselineTexture->bytes().size(), stagedTexture->bytes().size());
    EXPECT_TRUE(std::equal(baselineTexture->bytes().begin(), baselineTexture->bytes().end(),
                           stagedTexture->bytes().begin()));

    auto stagedMaterial = loadCookedAssetFromCatalog(*staged, materialId, loadConfig);
    ASSERT_TRUE(stagedMaterial.has_value()) << stagedMaterial.error().message;
    ASSERT_EQ(stagedMaterial->payload().size(), 3U);
    EXPECT_EQ(stagedMaterial->payload()[0], std::byte{'n'});

    removeDirectory(baselineRoot);
    removeDirectory(stageRoot);
}

TEST(CatalogCookTests, IncrementalStageRejectsCleanDirtyAssetIdCollisionBeforeCreatingRoot)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_dup_base";
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_dup_stage";
    removeDirectory(baselineRoot);
    removeDirectory(stageRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;
    const std::array cleanAssetIds{textureId};

    auto staged = cookAndStageIncrementalCatalogPackage(
        toUtf8(stageRoot), toUtf8(baselineRoot), *baseline, cleanAssetIds,
        makeTextureMaterialRequest(std::byte{'u'}), makeStageConfig(memory));
    ASSERT_FALSE(staged.has_value());
    EXPECT_EQ(staged.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_FALSE(std::filesystem::exists(stageRoot));

    removeDirectory(baselineRoot);
}

TEST(CatalogCookTests, IncrementalStageRejectsBaselinePlatformMismatchBeforeCreatingRoot)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_platform_base";
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_platform_stage";
    removeDirectory(baselineRoot);
    removeDirectory(stageRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;
    auto dirtyRequest = makeTextureMaterialRequest();
    dirtyRequest.assets.erase(dirtyRequest.assets.begin());
    dirtyRequest.targetPlatform = AssetFormat::TargetPlatform::LinuxX64;
    const std::array cleanAssetIds{textureId};

    auto staged = cookAndStageIncrementalCatalogPackage(
        toUtf8(stageRoot), toUtf8(baselineRoot), *baseline, cleanAssetIds, dirtyRequest,
        makeStageConfig(memory));
    ASSERT_FALSE(staged.has_value());
    EXPECT_EQ(staged.error().code, AssetErrorCode::CatalogEntryMismatch);
    EXPECT_FALSE(std::filesystem::exists(stageRoot));

    removeDirectory(baselineRoot);
}

TEST(CatalogCookTests, IncrementalStageRejectsStageInsideBaselinePackage)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_nested_base";
    const auto stageRoot = baselineRoot / "candidate";
    removeDirectory(baselineRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;
    auto dirtyRequest = makeTextureMaterialRequest();
    dirtyRequest.assets.erase(dirtyRequest.assets.begin());
    const std::array cleanAssetIds{textureId};

    auto staged = cookAndStageIncrementalCatalogPackage(
        toUtf8(stageRoot), toUtf8(baselineRoot), *baseline, cleanAssetIds, dirtyRequest,
        makeStageConfig(memory));
    ASSERT_FALSE(staged.has_value());
    EXPECT_EQ(staged.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_FALSE(std::filesystem::exists(stageRoot));

    removeDirectory(baselineRoot);
}

TEST(CatalogCookTests, IncrementalStageRejectsMissingDependencyBeforeCreatingRoot)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto missingId = *Core::AssetId::fromBytes(idBytes(9U));
    const auto baselineRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_dep_base";
    const auto stageRoot = std::filesystem::temp_directory_path() / "tina_catalog_incremental_dep_stage";
    removeDirectory(baselineRoot);
    removeDirectory(stageRoot);

    auto baseline = cookAndStageCatalogPackage(toUtf8(baselineRoot), makeTextureMaterialRequest(),
                                               makeStageConfig(memory));
    ASSERT_TRUE(baseline.has_value()) << baseline.error().message;
    auto dirtyRequest = makeTextureMaterialRequest();
    dirtyRequest.assets.erase(dirtyRequest.assets.begin());
    dirtyRequest.assets.front().dependencies.front().assetId = missingId;
    const std::array cleanAssetIds{textureId};

    auto staged = cookAndStageIncrementalCatalogPackage(
        toUtf8(stageRoot), toUtf8(baselineRoot), *baseline, cleanAssetIds, dirtyRequest,
        makeStageConfig(memory));
    ASSERT_FALSE(staged.has_value());
    EXPECT_EQ(staged.error().code, AssetFormat::AssetFormatErrorCode::MissingDependency);
    EXPECT_FALSE(std::filesystem::exists(stageRoot));

    removeDirectory(baselineRoot);
}

TEST(CatalogCookTests, InlineTexture2dAndSpriteRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto spriteId = *Core::AssetId::fromBytes(idBytes(3U));
    const auto texHex = textureId.canonicalText();
    const auto spriteHex = spriteId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "texture2d ";
    recipe.append(texHex.data(), texHex.size());
    recipe += " 1 1 FF0000FF\n";
    recipe += "sprite ";
    recipe.append(spriteHex.data(), spriteHex.size());
    recipe += " ";
    recipe.append(texHex.data(), texHex.size());
    recipe += " 0 0 1 1 0.5 0.5 16\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    EXPECT_EQ(request->assets.size(), 2U);

    const auto root = std::filesystem::temp_directory_path() / "tina_inline_recipe";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 2U);
    EXPECT_EQ(catalog->dependencyCount(), 1U);
    std::filesystem::remove_all(root, ec);
}

TEST(CatalogCookTests, InlineSpriteAnimationRecipesCookAndLoadThreeClips)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto spriteA = *Core::AssetId::fromBytes(idBytes(2U));
    const auto spriteB = *Core::AssetId::fromBytes(idBytes(3U));
    const auto spriteC = *Core::AssetId::fromBytes(idBytes(4U));
    const auto onceClipId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto loopClipId = *Core::AssetId::fromBytes(idBytes(6U));
    const auto pingPongClipId = *Core::AssetId::fromBytes(idBytes(7U));

    std::string recipe = "platform WindowsX64\n";
    const auto appendId = [&recipe](Core::AssetId id) {
        const auto text = id.canonicalText();
        recipe.append(text.data(), text.size());
    };
    recipe += "texture2d ";
    appendId(textureId);
    recipe += " 1 1 FFFFFFFF\n";
    for (const auto spriteId : std::array{spriteA, spriteB, spriteC})
    {
        recipe += "sprite ";
        appendId(spriteId);
        recipe += " ";
        appendId(textureId);
        recipe += "\n";
    }
    recipe += "spriteanim ";
    appendId(onceClipId);
    recipe += " Once ";
    appendId(spriteC);
    recipe += ":0.12\n";
    recipe += "spriteanim ";
    appendId(loopClipId);
    recipe += " Loop ";
    appendId(spriteA);
    recipe += ":0.20 ";
    appendId(spriteA);
    recipe += ":0.15\n";
    recipe += "spriteanim ";
    appendId(pingPongClipId);
    recipe += " PingPong ";
    appendId(spriteB);
    recipe += ":0.08 ";
    appendId(spriteA);
    recipe += ":0.09 ";
    appendId(spriteB);
    recipe += ":0.10\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 7U);
    const auto pingSpec = std::find_if(
        request->assets.begin(), request->assets.end(),
        [pingPongClipId](const CatalogCookAssetSpec& asset) { return asset.assetId == pingPongClipId; });
    ASSERT_NE(pingSpec, request->assets.end());
    EXPECT_EQ(pingSpec->assetKind, AssetFormat::AssetKind::SpriteAnimationClip);
    ASSERT_EQ(pingSpec->dependencies.size(), 2U);
    EXPECT_EQ(pingSpec->dependencies[0].assetId, spriteA);
    EXPECT_EQ(pingSpec->dependencies[1].assetId, spriteB);
    auto pingPayload = AssetFormat::parseSpriteAnimationClipPayload(pingSpec->payload);
    ASSERT_TRUE(pingPayload.has_value()) << pingPayload.error().message;
    EXPECT_EQ(pingPayload->playbackMode, AssetFormat::SpriteAnimationPlaybackMode::PingPong);
    ASSERT_TRUE(pingPayload->frame(0U).has_value());
    ASSERT_TRUE(pingPayload->frame(1U).has_value());
    EXPECT_EQ(pingPayload->frame(0U)->spriteDependencyIndex, 1U);
    EXPECT_EQ(pingPayload->frame(1U)->spriteDependencyIndex, 0U);

    const auto root = std::filesystem::temp_directory_path() / "tina_inline_sprite_animation";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 16,
                        .maxDependencies = 32,
                        .maxDependenciesPerAsset = 8,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 7U);
    EXPECT_EQ(catalog->dependencyCount(), 7U);

    auto loaded = loadCookedAssetsFromPackage(
        toUtf8(root), std::array{onceClipId, loopClipId, pingPongClipId}, openConfig,
        CookedAssetBatchLoadConfig{
            .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
            .memoryResource = &memory,
        });
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    ASSERT_EQ(loaded->assets.size(), 7U);
    const CookedAssetFile* pingFile = nullptr;
    for (const auto& asset : loaded->assets)
    {
        if (asset.header().assetId == pingPongClipId)
        {
            pingFile = &asset;
            break;
        }
    }
    ASSERT_NE(pingFile, nullptr);
    auto pingClip = parseSpriteAnimationClipFromCooked(*pingFile);
    ASSERT_TRUE(pingClip.has_value()) << pingClip.error().message;
    const auto firstFrame = pingClip->frame(0U);
    ASSERT_TRUE(firstFrame.has_value());
    const auto firstSprite = pingFile->dependency(firstFrame->spriteDependencyIndex);
    ASSERT_TRUE(firstSprite.has_value());
    EXPECT_EQ(firstSprite->assetId, spriteB);

    std::filesystem::remove_all(root, ec);
}

TEST(CatalogCookTests, SpriteAnimationRecipeRejectsBadModeAndDuration)
{
    const auto spriteId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto clipId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto spriteText = spriteId.canonicalText();
    const auto clipText = clipId.canonicalText();

    std::string badMode = "spriteanim ";
    badMode.append(clipText.data(), clipText.size());
    badMode += " Bounce ";
    badMode.append(spriteText.data(), spriteText.size());
    badMode += ":0.1\n";
    EXPECT_FALSE(parseCatalogCookRecipe(badMode, ".").has_value());

    std::string badDuration = "spriteanim ";
    badDuration.append(clipText.data(), clipText.size());
    badDuration += " Once ";
    badDuration.append(spriteText.data(), spriteText.size());
    badDuration += ":0\n";
    EXPECT_FALSE(parseCatalogCookRecipe(badDuration, ".").has_value());
}

TEST(CatalogCookTests, SpriteAnimationRecipeAuthorsFrameEvents)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto spriteA = *Core::AssetId::fromBytes(idBytes(2U));
    const auto spriteB = *Core::AssetId::fromBytes(idBytes(3U));
    const auto clipId = *Core::AssetId::fromBytes(idBytes(4U));

    std::string recipe = "platform WindowsX64\n";
    const auto appendId = [&recipe](Core::AssetId id) {
        const auto text = id.canonicalText();
        recipe.append(text.data(), text.size());
    };
    recipe += "texture2d ";
    appendId(textureId);
    recipe += " 1 1 FFFFFFFF\n";
    for (const auto spriteId : std::array{spriteA, spriteB})
    {
        recipe += "sprite ";
        appendId(spriteId);
        recipe += " ";
        appendId(textureId);
        recipe += "\n";
    }
    // Frame 0 authors two events out of offset order and mixes an explicit hex
    // tag with a hashed identifier plus a percentage offset. Frame 1 has none.
    recipe += "spriteanim ";
    appendId(clipId);
    recipe += " Loop ";
    appendId(spriteA);
    recipe += ":0.10#0xDEADBEEF@0.75#FOOTSTEP@25%";
    recipe += " ";
    appendId(spriteB);
    recipe += ":0.15\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    const auto spec = std::find_if(
        request->assets.begin(), request->assets.end(),
        [clipId](const CatalogCookAssetSpec& asset) { return asset.assetId == clipId; });
    ASSERT_NE(spec, request->assets.end());

    auto payload = AssetFormat::parseSpriteAnimationClipPayload(spec->payload);
    ASSERT_TRUE(payload.has_value()) << payload.error().message;
    EXPECT_EQ(payload->totalEventCount, 2U);

    const auto frame0 = payload->frame(0U);
    ASSERT_TRUE(frame0.has_value());
    ASSERT_EQ(frame0->eventCount, 2U);
    const auto frame1 = payload->frame(1U);
    ASSERT_TRUE(frame1.has_value());
    EXPECT_EQ(frame1->eventCount, 0U);

    // Events are stored sorted by ascending offset, so the 25% marker comes
    // first even though the recipe authored the 0.75 one before it.
    const auto first = payload->event(frame0->eventStartIndex);
    ASSERT_TRUE(first.has_value());
    EXPECT_NEAR(first->normalizedOffset, 0.25F, 1.0e-4F);
    // FNV-1a 32 of "FOOTSTEP" must be a stable non-zero runtime tag.
    EXPECT_NE(first->eventTag, 0U);
    EXPECT_NE(first->eventTag, 0xDEADBEEFU);

    const auto second = payload->event(frame0->eventStartIndex + 1U);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->eventTag, 0xDEADBEEFU);
    EXPECT_NEAR(second->normalizedOffset, 0.75F, 1.0e-4F);
}

TEST(CatalogCookTests, SpriteAnimationRecipeRejectsMalformedEvents)
{
    const auto spriteId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto clipId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto spriteText = spriteId.canonicalText();
    const auto clipText = clipId.canonicalText();

    const auto recipeWithFrameSuffix = [&](std::string_view suffix) {
        std::string recipe = "spriteanim ";
        recipe.append(clipText.data(), clipText.size());
        recipe += " Loop ";
        recipe.append(spriteText.data(), spriteText.size());
        recipe += ":0.1";
        recipe.append(suffix);
        recipe += "\n";
        return recipe;
    };

    for (const std::string_view suffix : {
             "#",                  // empty event
             "#FOOTSTEP",          // missing @offset
             "#FOOTSTEP@",         // missing offset value
             "#@0.5",              // missing tag
             "#0x0@0.5",           // zero tag is reserved by the wire format
             "#FOOTSTEP@1.5",      // offset above 1
             "#FOOTSTEP@-0.1",     // offset below 0
             "#FOOTSTEP@150%",     // percentage above 100
         })
    {
        EXPECT_FALSE(parseCatalogCookRecipe(recipeWithFrameSuffix(suffix), ".").has_value())
            << "expected rejection for suffix " << suffix;
    }

    // A valid event still parses, so the rejections above are specific.
    EXPECT_TRUE(parseCatalogCookRecipe(recipeWithFrameSuffix("#FOOTSTEP@0.5"), ".").has_value());
}

TEST(CatalogCookTests, InlineTilesetAndTileMapRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto mapId = *Core::AssetId::fromBytes(idBytes(6U));
    const auto texHex = textureId.canonicalText();
    const auto tilesetHex = tilesetId.canonicalText();
    const auto mapHex = mapId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "texture2d ";
    recipe.append(texHex.data(), texHex.size());
    recipe += " 2 2 FFFFFFFF 000000FF FFFFFFFF 000000FF\n";
    recipe += "tileset ";
    recipe.append(tilesetHex.data(), tilesetHex.size());
    recipe += " ";
    recipe.append(texHex.data(), texHex.size());
    recipe += " 16 16\n";
    recipe += "tile 1 1 0 0 0.5 0.5\n";
    recipe += "tile 2 0 0.5 0 1 0.5\n";
    recipe += "tilemap ";
    recipe.append(mapHex.data(), mapHex.size());
    recipe += " ";
    recipe.append(tilesetHex.data(), tilesetHex.size());
    recipe += " 2 2 1.0\n";
    recipe += "tilelayer 10 1 visual\n";
    recipe += "property role render\n";
    recipe += "row 1 2\n";
    recipe += "row 2 0\n";
    recipe += "endlayer\n";
    recipe += "objectlayer 20 1 gameplay\n";
    recipe += "property domain gameplay\n";
    recipe += "point 101 1 spawn 1 1\n";
    recipe += "objectproperty 101 role player\n";
    recipe += "endlayer\n";
    recipe += "endtilemap\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    EXPECT_EQ(request->assets.size(), 4U);

    const auto root = std::filesystem::temp_directory_path() / "tina_inline_tilemap_recipe";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 16,
                        .maxDependencies = 16,
                        .maxDependenciesPerAsset = 8,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 4U);
    // Texture has 0 deps, tileset 1, tilemap 2 (Tileset + deferred chunk).
    EXPECT_EQ(catalog->dependencyCount(), 3U);

    // Load expands dependencies (Texture → Tileset → TileMap).
    auto loaded = loadCookedAssetsFromPackage(
        toUtf8(root), std::array{mapId}, openConfig,
        CookedAssetBatchLoadConfig{.file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                                   .memoryResource = &memory});
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    ASSERT_EQ(loaded->assets.size(), 3U);
    const CookedAssetFile* mapFile = nullptr;
    for (const auto& asset : loaded->assets)
    {
        if (asset.header().assetKind == AssetFormat::AssetKind::TileMap)
        {
            mapFile = &asset;
            break;
        }
    }
    ASSERT_NE(mapFile, nullptr);
    auto mapView = parseTileMapFromCooked(*mapFile);
    ASSERT_TRUE(mapView.has_value()) << mapView.error().message;
    EXPECT_EQ(mapView->widthCells, 2U);
    EXPECT_EQ(mapView->heightCells, 2U);
    ASSERT_TRUE(mapView->layerAt(0).has_value());
    ASSERT_TRUE(mapView->layerAt(1).has_value());
    EXPECT_EQ(mapView->layerAt(0)->stableLayerId, 10U);
    EXPECT_EQ(mapView->layerAt(1)->stableLayerId, 20U);
    const auto visual = mapView->findLayer(10);
    ASSERT_TRUE(visual.has_value());
    EXPECT_TRUE(visual->visible);
    ASSERT_TRUE(visual->findProperty("role").has_value());
    EXPECT_EQ(visual->findProperty("role")->value, "render");
    EXPECT_EQ(visual->chunkRefCount, 1U);
    const auto visualChunk = visual->chunkRefAt(0);
    ASSERT_TRUE(visualChunk.has_value());
    EXPECT_EQ(visualChunk->chunkX, 0U);
    EXPECT_EQ(visualChunk->chunkY, 0U);
    EXPECT_EQ(visualChunk->widthCells, 2U);
    EXPECT_EQ(visualChunk->heightCells, 2U);
    EXPECT_EQ(visualChunk->nonEmptyCount, 3U);
    const auto gameplay = mapView->findLayer(20);
    ASSERT_TRUE(gameplay.has_value());
    EXPECT_EQ(gameplay->objectCount, 1U);
    const auto spawn = gameplay->findObject(101);
    ASSERT_TRUE(spawn.has_value());
    EXPECT_TRUE(spawn->visible);
    ASSERT_TRUE(spawn->findProperty("role").has_value());
    EXPECT_EQ(spawn->findProperty("role")->value, "player");

    std::filesystem::remove_all(root, ec);
}

TEST(CatalogCookTests, TileMapChunkIdsIncludeFullParentMapIdentity)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    auto firstMapBytes = idBytes(6U);
    firstMapBytes[1] = std::byte{0x11};
    auto secondMapBytes = firstMapBytes;
    secondMapBytes[1] = std::byte{0x22};
    const auto firstMapId = *Core::AssetId::fromBytes(firstMapBytes);
    const auto secondMapId = *Core::AssetId::fromBytes(secondMapBytes);

    std::string recipe = "platform WindowsX64\ntexture2d ";
    const auto appendId = [&recipe](Core::AssetId id) {
        const auto text = id.canonicalText();
        recipe.append(text.data(), text.size());
    };
    appendId(textureId);
    recipe += " 1 1 FFFFFFFF\ntileset ";
    appendId(tilesetId);
    recipe += " ";
    appendId(textureId);
    recipe += " 16 16\ntile 1 1 0 0 1 1\n";
    for (const Core::AssetId mapId : std::array{firstMapId, secondMapId})
    {
        recipe += "tilemap ";
        appendId(mapId);
        recipe += " ";
        appendId(tilesetId);
        recipe += " 1 1 1.0\ntilelayer 10 1 visual\nrow 1\nendlayer\nendtilemap\n";
    }

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 6U);

    const auto findChunkId = [&request](Core::AssetId mapId) {
        const auto map = std::find_if(request->assets.begin(), request->assets.end(),
                                      [mapId](const CatalogCookAssetSpec& asset) { return asset.assetId == mapId; });
        EXPECT_NE(map, request->assets.end());
        if (map == request->assets.end())
        {
            return Core::AssetId{};
        }
        const auto chunk = std::find_if(
            map->dependencies.begin(), map->dependencies.end(),
            [](const AssetFormat::CookedAssetWriteDependency& dependency) {
                return dependency.expectedKind == AssetFormat::AssetKind::TileMapChunk;
            });
        EXPECT_NE(chunk, map->dependencies.end());
        return chunk == map->dependencies.end() ? Core::AssetId{} : chunk->assetId;
    };
    const Core::AssetId firstChunkId = findChunkId(firstMapId);
    const Core::AssetId secondChunkId = findChunkId(secondMapId);
    ASSERT_TRUE(firstChunkId);
    ASSERT_TRUE(secondChunkId);
    EXPECT_NE(firstChunkId, secondChunkId);

    auto cooked = cookCatalogPackage(*request);
    ASSERT_TRUE(cooked.has_value()) << cooked.error().message;
    EXPECT_EQ(cooked->entryCount, 6U);
    EXPECT_EQ(cooked->dependencyCount, 5U);
}

TEST(CatalogCookTests, TileMapChunkDependenciesAreCanonicalizedByAssetId)
{
    constexpr Core::u32 MapExtent = 64U;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto mapId = *Core::AssetId::fromBytes(idBytes(6U));

    std::string recipe = "platform WindowsX64\ntexture2d ";
    const auto appendId = [&recipe](Core::AssetId id) {
        const auto text = id.canonicalText();
        recipe.append(text.data(), text.size());
    };
    appendId(textureId);
    recipe += " 1 1 FFFFFFFF\ntileset ";
    appendId(tilesetId);
    recipe += " ";
    appendId(textureId);
    recipe += " 16 16\ntile 1 1 0 0 1 1\ntilemap ";
    appendId(mapId);
    recipe += " ";
    appendId(tilesetId);
    recipe += " 64 64 1.0\ntilelayer 10 1 visual\n";
    for (Core::u32 y = 0; y < MapExtent; ++y)
    {
        recipe += "row";
        for (Core::u32 x = 0; x < MapExtent; ++x)
        {
            recipe += " 1";
        }
        recipe += "\n";
    }
    recipe += "endlayer\nendtilemap\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 19U);
    const auto map = std::find_if(request->assets.begin(), request->assets.end(),
                                  [mapId](const CatalogCookAssetSpec& asset) { return asset.assetId == mapId; });
    ASSERT_NE(map, request->assets.end());
    ASSERT_EQ(map->dependencies.size(), 17U);
    EXPECT_TRUE(std::is_sorted(map->dependencies.begin(), map->dependencies.end(),
                               [](const AssetFormat::CookedAssetWriteDependency& left,
                                  const AssetFormat::CookedAssetWriteDependency& right) {
                                   return left.assetId < right.assetId;
                               }));

    auto cooked = cookCatalogPackage(*request);
    ASSERT_TRUE(cooked.has_value()) << cooked.error().message;
    EXPECT_EQ(cooked->entryCount, 19U);
    EXPECT_EQ(cooked->dependencyCount, 18U);
}

TEST(CatalogCookTests, TileMapChunkIdIsStableWhenEarlierChunkBecomesNonEmpty)
{
    constexpr Core::u32 MapWidth = 32U;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto mapId = *Core::AssetId::fromBytes(idBytes(6U));
    const auto makeRecipe = [=](bool includeLeadingChunk) {
        std::string recipe = "platform WindowsX64\ntexture2d ";
        const auto appendId = [&recipe](Core::AssetId id) {
            const auto text = id.canonicalText();
            recipe.append(text.data(), text.size());
        };
        appendId(textureId);
        recipe += " 1 1 FFFFFFFF\ntileset ";
        appendId(tilesetId);
        recipe += " ";
        appendId(textureId);
        recipe += " 16 16\ntile 1 1 0 0 1 1\ntilemap ";
        appendId(mapId);
        recipe += " ";
        appendId(tilesetId);
        recipe += " 32 1 1.0\ntilelayer 10 1 visual\nrow";
        for (Core::u32 x = 0; x < MapWidth; ++x)
        {
            recipe += (x == 16U || (includeLeadingChunk && x == 0U)) ? " 1" : " 0";
        }
        recipe += "\nendlayer\nendtilemap\n";
        return recipe;
    };

    auto sparseRequest = parseCatalogCookRecipe(makeRecipe(false), ".");
    auto expandedRequest = parseCatalogCookRecipe(makeRecipe(true), ".");
    ASSERT_TRUE(sparseRequest.has_value()) << sparseRequest.error().message;
    ASSERT_TRUE(expandedRequest.has_value()) << expandedRequest.error().message;

    const auto chunkIdAt = [mapId](const CatalogCookRequest& request, Core::u32 chunkX) {
        const auto mapAsset = std::find_if(request.assets.begin(), request.assets.end(),
                                           [mapId](const CatalogCookAssetSpec& asset) {
                                               return asset.assetId == mapId;
                                           });
        EXPECT_NE(mapAsset, request.assets.end());
        if (mapAsset == request.assets.end())
        {
            return Core::AssetId{};
        }
        auto root = AssetFormat::parseTileMapPayload(mapAsset->payload);
        EXPECT_TRUE(root.has_value());
        if (!root)
        {
            return Core::AssetId{};
        }
        const auto layer = root->findLayer(10U);
        EXPECT_TRUE(layer.has_value());
        if (!layer)
        {
            return Core::AssetId{};
        }
        const auto chunk = layer->findChunkRef(chunkX, 0U);
        EXPECT_TRUE(chunk.has_value());
        return chunk ? chunk->chunkAssetId : Core::AssetId{};
    };
    const Core::AssetId sparseChunkId = chunkIdAt(*sparseRequest, 1U);
    const Core::AssetId expandedChunkId = chunkIdAt(*expandedRequest, 1U);
    ASSERT_TRUE(sparseChunkId);
    ASSERT_TRUE(expandedChunkId);
    EXPECT_EQ(sparseChunkId, expandedChunkId);
}

TEST(CatalogCookTests, TileMapRecipeRejectsLegacyRowsInvalidReferencesAndUnclosedBlocks)
{
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto mapId = *Core::AssetId::fromBytes(idBytes(6U));
    const auto tilesetHex = tilesetId.canonicalText();
    const auto mapHex = mapId.canonicalText();

    std::string header = "tilemap ";
    header.append(mapHex.data(), mapHex.size());
    header += " ";
    header.append(tilesetHex.data(), tilesetHex.size());
    header += " 1 1 1.0\n";

    EXPECT_FALSE(parseCatalogCookRecipe(header + "row 1\nendtilemap\n", ".").has_value());
    EXPECT_FALSE(parseCatalogCookRecipe(header + "tilelayer 10 1 visual\nrow 1\nendtilemap\n", ".")
                     .has_value());
    EXPECT_FALSE(parseCatalogCookRecipe(header + "tilelayer 10 1 visual\nrow 1\nendlayer\n", ".")
                     .has_value());
    EXPECT_FALSE(parseCatalogCookRecipe(
                     header + "objectlayer 20 1 gameplay\nobjectproperty 999 role spawn\nendlayer\nendtilemap\n",
                     ".")
                     .has_value());
    EXPECT_FALSE(parseCatalogCookRecipe(
                     header + "objectlayer 20 1 gameplay\npoint 101 2 spawn 0 0\nendlayer\nendtilemap\n", ".")
                     .has_value());
    EXPECT_FALSE(parseCatalogCookRecipe(
                     header +
                         "tilelayer 10 1 visual\nrow 1\nendlayer\ntilelayer 10 1 collision\nrow 1\nendlayer\n"
                         "endtilemap\n",
                     ".")
                     .has_value());
}

TEST(CatalogCookTests, InvalidTileReferenceDoesNotPublishPartialCatalog)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(5U));
    const auto mapId = *Core::AssetId::fromBytes(idBytes(6U));
    const auto textureHex = textureId.canonicalText();
    const auto tilesetHex = tilesetId.canonicalText();
    const auto mapHex = mapId.canonicalText();

    std::string recipe = "texture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 1 1 FFFFFFFF\ntileset ";
    recipe.append(tilesetHex.data(), tilesetHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 16 16\ntile 1 1 0 0 1 1\ntilemap ";
    recipe.append(mapHex.data(), mapHex.size());
    recipe += " ";
    recipe.append(tilesetHex.data(), tilesetHex.size());
    recipe += " 1 1 1.0\ntilelayer 10 1 visual\nrow 99\nendlayer\nendtilemap\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    const auto root = std::filesystem::temp_directory_path() / "tina_invalid_tilemap_no_partial_publish";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    auto published = cookAndPublishCatalogPackage(toUtf8(root), *request);
    ASSERT_FALSE(published.has_value());
    EXPECT_FALSE(std::filesystem::exists(root / "catalog.pck"));
    std::filesystem::remove_all(root, ec);
}

TEST(CatalogCookTests, RecipeFileRoundTrip)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto dir = std::filesystem::temp_directory_path()
        / std::filesystem::path{u8"tina_catalog_cook_recipe_\u76ee\u5f55"};
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const auto texPayload = dir / "tex.bin";
    const auto matPayload = dir / "mat.bin";
    const auto recipePath = dir / "pack.recipe";
    ASSERT_TRUE(Core::writeFile(toUtf8(texPayload), std::as_bytes(std::span("TEX", 3))).has_value());
    ASSERT_TRUE(Core::writeFile(toUtf8(matPayload), std::as_bytes(std::span("MAT", 3))).has_value());

    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto texHex = textureId.canonicalText();
    const auto matHex = materialId.canonicalText();
    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "asset Texture2D ";
    recipe.append(texHex.data(), texHex.size());
    recipe += " tex.bin\n";
    recipe += "asset Material ";
    recipe.append(matHex.data(), matHex.size());
    recipe += " mat.bin ";
    recipe.append(texHex.data(), texHex.size());
    recipe += ":Texture2D\n";
    ASSERT_TRUE(Core::writeFile(toUtf8(recipePath),
                                std::as_bytes(std::span(recipe.data(), recipe.size())))
                    .has_value());

    auto request = loadCatalogCookRecipeFile(toUtf8(recipePath));
    ASSERT_TRUE(request.has_value()) << request.error().message;
    EXPECT_EQ(request->assets.size(), 2U);

    const auto outRoot = dir / "out";
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(outRoot), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(outRoot), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 2U);
    EXPECT_EQ(catalog->dependencyCount(), 1U);

    std::filesystem::remove_all(dir, ec);
}

TEST(CatalogCookTests, ReadsRecipeTargetWithoutOpeningReferencedPayloads)
{
    const auto dir = std::filesystem::temp_directory_path() /
                     "tina_catalog_recipe_target_only";
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    ASSERT_TRUE(std::filesystem::create_directories(dir, error));
    const auto recipePath = dir / "pack.recipe";
    const auto textureId = Core::AssetId::fromBytes(idBytes(0xA7U))->canonicalText();
    std::string recipe = "platform LinuxX64\nasset Texture2D ";
    recipe.append(textureId.data(), textureId.size());
    recipe += " missing-payload.bin\n";
    ASSERT_TRUE(Core::writeFile(
        toUtf8(recipePath), std::as_bytes(std::span(recipe.data(), recipe.size()))));

    auto target = loadCatalogCookRecipeTargetPlatform(toUtf8(recipePath));
    ASSERT_TRUE(target) << (target ? "" : target.error().message);
    EXPECT_EQ(*target, AssetFormat::TargetPlatform::LinuxX64);
    EXPECT_FALSE(loadCatalogCookRecipeFile(toUtf8(recipePath)));

    std::filesystem::remove_all(dir, error);
}

TEST(CatalogCookTests, RecipeReadersUseTheExactFileLengthForTheLastLine)
{
    const auto dir = std::filesystem::temp_directory_path() / "tina_catalog_recipe_length";
    const auto path = toUtf8(dir / "pack.recipe");
    std::string recipe = "  # comment\r\n\ttexture2d 12345678901234567890123456789012 1 1 123456FF\r\n"
                         "  platform LinuxX64";
    const auto writeRecipe = [&] {
        return Core::writeFile(path, std::as_bytes(std::span(recipe.data(), recipe.size())));
    };
    ASSERT_TRUE(writeRecipe());
    auto target = loadCatalogCookRecipeTargetPlatform(path);
    auto request = loadCatalogCookRecipeFile(path);
    ASSERT_TRUE(target) << target.error().message;
    ASSERT_TRUE(request) << request.error().message;
    EXPECT_EQ(*target, AssetFormat::TargetPlatform::LinuxX64);
    EXPECT_EQ(request->targetPlatform, *target);
    ASSERT_EQ(request->assets.size(), 1U);

    // A C-string read would silently accept the valid prefix of this platform name.
    recipe.push_back('\0');
    recipe += "extra";
    ASSERT_TRUE(writeRecipe());
    EXPECT_FALSE(loadCatalogCookRecipeTargetPlatform(path));
    EXPECT_FALSE(loadCatalogCookRecipeFile(path));

    recipe.clear();
    ASSERT_TRUE(writeRecipe());
    EXPECT_FALSE(loadCatalogCookRecipeTargetPlatform(path));
    EXPECT_FALSE(loadCatalogCookRecipeFile(path));
    removeDirectory(dir);
}

TEST(CatalogCookSourceTests, CapturesRecipeSharedGenericPayloadAndWavWithoutDuplicateSources)
{
    const auto root = std::filesystem::temp_directory_path() / "tina_catalog_recipe_sources";
    removeDirectory(root);
    std::error_code errorCode;
    std::filesystem::create_directories(root / "payloads", errorCode);
    ASSERT_FALSE(errorCode);
    std::filesystem::create_directories(root / "audio", errorCode);
    ASSERT_FALSE(errorCode);

    const std::array binary{std::byte{0x22}, std::byte{0x33}};
    const std::array blobs{AssetFormat::ShaderBlobDesc{
        .profile = AssetFormat::ShaderBinaryProfile::Dxbc50, .bytes = binary}};
    const auto shared = AssetFormat::writeShaderPayloadBytes({
        .shaderKind = AssetFormat::ShaderKind::Sprite2D, .blobs = blobs});
    ASSERT_TRUE(shared);
    const auto& payloadBytes = *shared;
    const auto wavBytes = makeMonoPcm16Wav();
    const auto payloadPath = root / "payloads" / "shared.bin";
    const auto wavPath = root / "audio" / "click.wav";
    const auto recipePath = root / "pack.recipe";
    ASSERT_TRUE(Core::writeFile(toUtf8(payloadPath), payloadBytes).has_value());
    ASSERT_TRUE(Core::writeFile(toUtf8(wavPath), wavBytes).has_value());

    const auto shaderId = *Core::AssetId::fromBytes(idBytes(20U));
    const auto secondShaderId = *Core::AssetId::fromBytes(idBytes(21U));
    const auto audioId = *Core::AssetId::fromBytes(idBytes(22U));
    const auto shaderText = shaderId.canonicalText();
    const auto secondShaderText = secondShaderId.canonicalText();
    const auto audioText = audioId.canonicalText();
    std::string recipe = "platform WindowsX64\nasset Shader ";
    recipe.append(shaderText.data(), shaderText.size());
    recipe += " payloads/shared.bin\nasset Shader ";
    recipe.append(secondShaderText.data(), secondShaderText.size());
    recipe += " payloads/shared.bin\naudioclip ";
    recipe.append(audioText.data(), audioText.size());
    recipe += " file audio/click.wav\n";
    const auto recipeBytes = std::as_bytes(std::span(recipe.data(), recipe.size()));
    ASSERT_TRUE(Core::writeFile(toUtf8(recipePath), recipeBytes).has_value());

    auto result = loadCatalogCookRecipeSourceFile(
        toUtf8(recipePath),
        SourceImportCaptureConfig{
            .sourceRootUtf8 = toUtf8(root),
            .maxSources = 8U,
        });
    ASSERT_TRUE(result.has_value()) << result.error().message;
    ASSERT_EQ(result->request.assets.size(), 3U);
    EXPECT_EQ(result->request.assets[0].payload, payloadBytes);
    EXPECT_EQ(result->request.assets[1].payload, payloadBytes);
    EXPECT_NE(result->request.assets[0].payload.data(), result->request.assets[1].payload.data());
    EXPECT_EQ(result->sourceImports.targetPlatform, AssetFormat::TargetPlatform::WindowsX64);
    ASSERT_EQ(result->sourceImports.sources.size(), 3U);
    ASSERT_EQ(result->sourceImports.units.size(), 1U);

    const auto* recipeSource = findCapturedSource(result->sourceImports, "pack.recipe");
    const auto* payloadSource = findCapturedSource(result->sourceImports, "payloads/shared.bin");
    const auto* wavSource = findCapturedSource(result->sourceImports, "audio/click.wav");
    ASSERT_NE(recipeSource, nullptr);
    ASSERT_NE(payloadSource, nullptr);
    ASSERT_NE(wavSource, nullptr);
    const auto expectedRecipeHash = Core::digestContentHashV1(recipeBytes);
    const auto expectedPayloadHash = Core::digestContentHashV1(payloadBytes);
    const auto expectedWavHash = Core::digestContentHashV1(wavBytes);
    ASSERT_TRUE(expectedRecipeHash.has_value());
    ASSERT_TRUE(expectedPayloadHash.has_value());
    ASSERT_TRUE(expectedWavHash.has_value());
    EXPECT_EQ(recipeSource->contentHash, *expectedRecipeHash);
    EXPECT_EQ(recipeSource->fileBytes, recipeBytes.size());
    EXPECT_EQ(recipeSource->readExtent, AssetFormat::SourceImportReadExtent::WholeFile);
    EXPECT_EQ(payloadSource->contentHash, *expectedPayloadHash);
    EXPECT_EQ(payloadSource->fileBytes, payloadBytes.size());
    EXPECT_EQ(payloadSource->readExtent, AssetFormat::SourceImportReadExtent::WholeFile);
    EXPECT_EQ(wavSource->contentHash, *expectedWavHash);
    EXPECT_EQ(wavSource->fileBytes, wavBytes.size());
    EXPECT_EQ(wavSource->readExtent, AssetFormat::SourceImportReadExtent::WholeFile);

    const auto& unit = result->sourceImports.units.front();
    EXPECT_EQ(unit.importerKind, SourceImporterKind::CatalogRecipe);
    EXPECT_EQ(unit.importerVersion, 6U);
    const auto expectedUnitId = deriveSourceImportUnitId(SourceImporterKind::CatalogRecipe, "pack.recipe");
    const auto expectedSettingsHash =
        digestSourceImportSettings(catalogRecipeSettingsBytes(AssetFormat::TargetPlatform::WindowsX64));
    ASSERT_TRUE(expectedUnitId.has_value());
    ASSERT_TRUE(expectedSettingsHash.has_value());
    EXPECT_EQ(unit.unitId, *expectedUnitId);
    EXPECT_EQ(unit.settingsHash, *expectedSettingsHash);
    ASSERT_EQ(unit.inputs.size(), 3U);

    Core::u32 primaryCount = 0U;
    for (const auto& input : unit.inputs)
    {
        ASSERT_LT(input.sourceIndex, result->sourceImports.sources.size());
        if (AssetFormat::hasSourceImportInputFlag(input.flags,
                                                  AssetFormat::SourceImportInputFlags::Primary))
        {
            ++primaryCount;
            EXPECT_EQ(result->sourceImports.sources[input.sourceIndex].path, "pack.recipe");
        }
    }
    EXPECT_EQ(primaryCount, 1U);

    ASSERT_EQ(unit.outputs.size(), result->request.assets.size());
    for (const auto& asset : result->request.assets)
    {
        const auto output = std::find_if(unit.outputs.begin(), unit.outputs.end(),
                                         [&asset](const SourceImportCapturedOutput& candidate) {
                                             return candidate.assetId == asset.assetId &&
                                                    candidate.assetKind == asset.assetKind;
                                         });
        EXPECT_NE(output, unit.outputs.end());
    }

    removeDirectory(root);
}

TEST(CatalogCookSourceTests, RejectsRecipeDependenciesOutsideExplicitSourceRoot)
{
    const auto parent = std::filesystem::temp_directory_path() / "tina_catalog_recipe_source_root";
    const auto root = parent / "root";
    const auto outsidePath = parent / "outside.bin";
    const auto recipePath = root / "pack.recipe";
    removeDirectory(parent);
    std::error_code errorCode;
    std::filesystem::create_directories(root, errorCode);
    ASSERT_FALSE(errorCode);
    constexpr std::array OutsideBytes{std::byte{'O'}, std::byte{'U'}, std::byte{'T'}};
    ASSERT_TRUE(Core::writeFile(toUtf8(outsidePath), OutsideBytes).has_value());

    const auto assetId = *Core::AssetId::fromBytes(idBytes(23U));
    const auto assetText = assetId.canonicalText();
    std::string recipe = "asset Shader ";
    recipe.append(assetText.data(), assetText.size());
    recipe += " ../outside.bin\n";
    ASSERT_TRUE(Core::writeFile(toUtf8(recipePath),
                                std::as_bytes(std::span(recipe.data(), recipe.size())))
                    .has_value());

    const auto result = loadCatalogCookRecipeSourceFile(
        toUtf8(recipePath),
        SourceImportCaptureConfig{
            .sourceRootUtf8 = toUtf8(root),
            .maxSources = 4U,
        });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, AssetErrorCode::InvalidCatalogConfig);

    removeDirectory(parent);
}

TEST(CatalogCookTests, GenericEnvironmentMapRecipeUsesCurrentPayloadVersion)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto environmentId = *Core::AssetId::fromBytes(idBytes(13U));
    const auto environmentHex = environmentId.canonicalText();
    std::vector<std::byte> diffuse(48U, std::byte{0x11});
    std::vector<std::byte> specular(48U, std::byte{0x22});
    std::vector<std::byte> brdf(4U, std::byte{0x33});
    auto payload = AssetFormat::writeEnvironmentMapPayloadBytes(AssetFormat::EnvironmentMapPayloadDesc{
        .diffuseFaceSize = 1,
        .specularFaceSize = 1,
        .specularMipCount = 1,
        .brdfWidth = 1,
        .brdfHeight = 1,
        .diffusePixels = diffuse,
        .specularPixels = specular,
        .brdfPixels = brdf,
    });
    ASSERT_TRUE(payload.has_value()) << payload.error().message;

    const auto dir = std::filesystem::temp_directory_path() / "tina_environment_map_recipe";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto payloadPath = dir / "environment.bin";
    ASSERT_TRUE(Core::writeFile(toUtf8(payloadPath), *payload).has_value());

    std::string recipe = "platform WindowsX64\nasset EnvironmentMap ";
    recipe.append(environmentHex.data(), environmentHex.size());
    recipe += " environment.bin\n";
    auto request = parseCatalogCookRecipe(recipe, toUtf8(dir));
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::EnvironmentMap);
    EXPECT_EQ(request->assets[0].assetTypeVersion, AssetFormat::EnvironmentMapWire::SchemaVersion);
    EXPECT_EQ(request->assets[0].payload, *payload);

    const auto outRoot = dir / "out";
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(outRoot), *request).has_value());
    auto catalog = openCatalogPackage(
        toUtf8(outRoot),
        CatalogPackageOpenConfig{
            .manifest =
                CatalogFileLoadConfig{
                    .catalog =
                        CatalogConfig{
                            .maxEntries = 4,
                            .maxDependencies = 4,
                            .maxDependenciesPerAsset = 4,
                            .memoryResource = &memory,
                        },
                },
            .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
            .validation =
                CatalogPackageValidationConfig{
                    .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                    .verifyContent = true,
                },
        });
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    auto asset = loadCookedAssetFromCatalog(*catalog, environmentId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    EXPECT_EQ(asset->header().assetKind, AssetFormat::AssetKind::EnvironmentMap);
    EXPECT_EQ(asset->header().assetTypeVersion, AssetFormat::EnvironmentMapWire::SchemaVersion);
    auto environment = AssetFormat::parseEnvironmentMapPayload(asset->payload());
    ASSERT_TRUE(environment.has_value()) << environment.error().message;
    EXPECT_EQ(environment->diffuseFaceSize, 1U);
    EXPECT_EQ(environment->brdfPixels.front(), std::byte{0x33});

    std::filesystem::remove_all(dir, ec);
}

// Generic shader recipes must validate both the payload and the outer asset version.
TEST(CatalogCookTests, GenericShaderRecipeUsesCurrentPayloadVersion)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto shaderId = *Core::AssetId::fromBytes(idBytes(29U));
    const auto shaderHex = shaderId.canonicalText();
    const std::array<std::byte, 8> binary{std::byte{'F'}, std::byte{'S'}, std::byte{'H'},
                                          std::byte{0x01}, std::byte{0x02}, std::byte{0x03},
                                          std::byte{0x04}, std::byte{0x05}};
    const std::array<AssetFormat::ShaderBlobDesc, 1> blobs{
        AssetFormat::ShaderBlobDesc{.profile = AssetFormat::ShaderBinaryProfile::SpirV,
                                    .bytes = binary},
    };
    auto payload = AssetFormat::writeShaderPayloadBytes(AssetFormat::ShaderPayloadDesc{
        .shaderKind = AssetFormat::ShaderKind::Sprite2D,
        .stage = AssetFormat::ShaderStage::Fragment,
        .blobs = blobs,
    });
    ASSERT_TRUE(payload.has_value()) << payload.error().message;

    const auto dir = std::filesystem::temp_directory_path() / "tina_shader_recipe";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    ASSERT_TRUE(Core::writeFile(toUtf8(dir / "sprite_fs.shaderpayload"), *payload).has_value());

    std::string recipe = "platform WindowsX64\nasset Shader ";
    recipe.append(shaderHex.data(), shaderHex.size());
    recipe += " sprite_fs.shaderpayload\n";
    auto request = parseCatalogCookRecipe(recipe, toUtf8(dir));
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::Shader);
    EXPECT_EQ(request->assets[0].assetTypeVersion, AssetFormat::ShaderWire::SchemaVersion);

    const auto rejectedRoot = dir / "rejected";
    auto invalid = *request;
    --invalid.assets.front().assetTypeVersion;
    EXPECT_FALSE(cookAndPublishCatalogPackage(toUtf8(rejectedRoot), invalid));
    invalid = *request;
    invalid.assets.front().payload[0] = static_cast<std::byte>(AssetFormat::ShaderWire::SchemaVersion - 1U);
    EXPECT_FALSE(cookAndPublishCatalogPackage(toUtf8(rejectedRoot), invalid));
    ASSERT_TRUE(Core::writeFile(toUtf8(dir / "sprite_fs.shaderpayload"), invalid.assets.front().payload));
    EXPECT_FALSE(parseCatalogCookRecipe(recipe, toUtf8(dir)));
    invalid.assets.front().payload = *payload;
    invalid.assets.front().payload.resize(AssetFormat::ShaderWire::HeaderBytes + 1U);
    EXPECT_FALSE(cookAndStageCatalogPackage(toUtf8(rejectedRoot), invalid, makeStageConfig(memory)));
    EXPECT_FALSE(std::filesystem::exists(rejectedRoot));

    const auto outRoot = dir / "out";
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(outRoot), *request).has_value());
    auto catalog = openCatalogPackage(
        toUtf8(outRoot),
        CatalogPackageOpenConfig{
            .manifest =
                CatalogFileLoadConfig{
                    .catalog =
                        CatalogConfig{
                            .maxEntries = 4,
                            .maxDependencies = 4,
                            .maxDependenciesPerAsset = 4,
                            .memoryResource = &memory,
                        },
                },
            .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
            .validation =
                CatalogPackageValidationConfig{
                    .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                    .verifyContent = true,
                    .verifyTypedPayload = true,
                },
        });
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_FALSE(cookAndStageIncrementalCatalogPackage(
        toUtf8(rejectedRoot), toUtf8(outRoot), *catalog, {}, invalid, makeStageConfig(memory)));
    EXPECT_FALSE(std::filesystem::exists(rejectedRoot));
    auto asset = loadCookedAssetFromCatalog(*catalog, shaderId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    EXPECT_EQ(asset->header().assetKind, AssetFormat::AssetKind::Shader);
    EXPECT_EQ(asset->header().assetTypeVersion, AssetFormat::ShaderWire::SchemaVersion);

    auto parsed = AssetFormat::parseShaderPayload(asset->payload());
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_EQ(parsed->shaderKind, AssetFormat::ShaderKind::Sprite2D);
    EXPECT_EQ(parsed->stage, AssetFormat::ShaderStage::Fragment);
    ASSERT_EQ(parsed->blobCount, 1U);
    EXPECT_TRUE(std::ranges::equal(parsed->blobForProfile(AssetFormat::ShaderBinaryProfile::SpirV),
                                   std::span<const std::byte>(binary)));

    std::filesystem::remove_all(dir, ec);
}

TEST(CatalogCookTests, InlineAudioClipSineRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto clipId = *Core::AssetId::fromBytes(idBytes(4U));
    const auto clipHex = clipId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "audioclip ";
    recipe.append(clipHex.data(), clipHex.size());
    recipe += " 48000 1 64 sine 880\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::AudioClip);
    EXPECT_EQ(request->assets[0].assetId, clipId);

    const auto root = std::filesystem::temp_directory_path() / "tina_inline_audioclip";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 1U);

    auto asset = loadCookedAssetFromCatalog(*catalog, clipId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    auto clip = parseAudioClipFromCooked(*asset);
    ASSERT_TRUE(clip.has_value()) << clip.error().message;
    EXPECT_EQ(clip->sampleRate, 48000U);
    EXPECT_EQ(clip->frameCount, 64U);
    EXPECT_EQ(clip->channels, 1U);

    std::filesystem::remove_all(root, ec);
}

// M11-A20: cook PCM16 WAV file into AudioClip payload via recipe `file` form.
TEST(CatalogCookTests, AudioClipFileWavRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto clipId = *Core::AssetId::fromBytes(idBytes(7U));
    const auto clipHex = clipId.canonicalText();

    const auto dir = std::filesystem::temp_directory_path() / "tina_audioclip_wav_src";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto wavPath = dir / "click.wav";

    const auto wav = makeMonoPcm16Wav();
    ASSERT_TRUE(Core::writeFile(toUtf8(wavPath), wav).has_value());

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "audioclip ";
    recipe.append(clipHex.data(), clipHex.size());
    recipe += " file click.wav\n";

    auto request = parseCatalogCookRecipe(recipe, toUtf8(dir));
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::AudioClip);

    const auto outRoot = dir / "pkg";
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(outRoot), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(outRoot), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;

    auto asset = loadCookedAssetFromCatalog(*catalog, clipId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    auto clip = parseAudioClipFromCooked(*asset);
    ASSERT_TRUE(clip.has_value()) << clip.error().message;
    EXPECT_EQ(clip->sampleRate, 8000U);
    EXPECT_EQ(clip->frameCount, 8U);
    EXPECT_EQ(clip->channels, 1U);
    EXPECT_NEAR(clip->interleavedPcm[1], 8000.0F / 32768.0F, 1.0e-4F);

    std::filesystem::remove_all(dir, ec);
}

// M11-E1: cook canonical unit cube StaticMesh via recipe `staticmesh <id> cube`.
TEST(CatalogCookTests, StaticMeshCubeRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto meshId = *Core::AssetId::fromBytes(idBytes(9U));
    const auto meshHex = meshId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "staticmesh ";
    recipe.append(meshHex.data(), meshHex.size());
    recipe += " cube\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::StaticMesh);
    EXPECT_EQ(request->assets[0].assetId, meshId);

    const auto root = std::filesystem::temp_directory_path() / "tina_staticmesh_cube";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 1U);

    auto asset = loadCookedAssetFromCatalog(*catalog, meshId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    auto mesh = parseStaticMeshFromCooked(*asset);
    ASSERT_TRUE(mesh.has_value()) << mesh.error().message;
    EXPECT_EQ(mesh->vertexCount, 24U);
    EXPECT_EQ(mesh->indexCount, 36U);
    EXPECT_EQ(mesh->submeshCount, 1U);

    std::filesystem::remove_all(root, ec);
}

// The optional `shader` token names the mesh's own default Mesh3D fragment stage. It has to
// cook as a real required Shader dependency, because the manifest validator resolves every
// dependency target: a payload flag alone would publish a mesh asking for a stage nothing pins.
TEST(CatalogCookTests, StaticMeshCubeRecipeCooksShaderOverrideDependency)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto meshId = *Core::AssetId::fromBytes(idBytes(30U));
    const auto shaderId = *Core::AssetId::fromBytes(idBytes(31U));
    const auto meshHex = meshId.canonicalText();
    const auto shaderHex = shaderId.canonicalText();

    const std::array<std::byte, 8> binary{std::byte{'F'},  std::byte{'S'},  std::byte{'H'},
                                          std::byte{0x01}, std::byte{0x02}, std::byte{0x03},
                                          std::byte{0x04}, std::byte{0x05}};
    const std::array<AssetFormat::ShaderBlobDesc, 1> blobs{
        AssetFormat::ShaderBlobDesc{.profile = AssetFormat::ShaderBinaryProfile::SpirV,
                                    .bytes = binary},
    };
    auto shaderPayload = AssetFormat::writeShaderPayloadBytes(AssetFormat::ShaderPayloadDesc{
        .shaderKind = AssetFormat::ShaderKind::Mesh3D,
        .stage = AssetFormat::ShaderStage::Fragment,
        .blobs = blobs,
    });
    ASSERT_TRUE(shaderPayload.has_value()) << shaderPayload.error().message;

    const auto dir = std::filesystem::temp_directory_path() / "tina_staticmesh_shader_override";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    ASSERT_TRUE(Core::writeFile(toUtf8(dir / "mesh_fs.shaderpayload"), *shaderPayload).has_value());

    std::string recipe = "platform WindowsX64\nasset Shader ";
    recipe.append(shaderHex.data(), shaderHex.size());
    recipe += " mesh_fs.shaderpayload\nstaticmesh ";
    recipe.append(meshHex.data(), meshHex.size());
    recipe += " cube shader ";
    recipe.append(shaderHex.data(), shaderHex.size());
    recipe += "\n";

    auto request = parseCatalogCookRecipe(recipe, toUtf8(dir));
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 2U);

    const auto outRoot = dir / "out";
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(outRoot), *request).has_value());
    auto catalog = openCatalogPackage(
        toUtf8(outRoot),
        CatalogPackageOpenConfig{
            .manifest =
                CatalogFileLoadConfig{
                    .catalog =
                        CatalogConfig{
                            .maxEntries = 4,
                            .maxDependencies = 4,
                            .maxDependenciesPerAsset = 4,
                            .memoryResource = &memory,
                        },
                },
            .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
            .validation =
                CatalogPackageValidationConfig{
                    .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                    .verifyContent = true,
                    .verifyTypedPayload = true,
                },
        });
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;

    auto asset = loadCookedAssetFromCatalog(*catalog, meshId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    auto mesh = parseStaticMeshFromCooked(*asset);
    ASSERT_TRUE(mesh.has_value()) << mesh.error().message;
    EXPECT_TRUE(mesh->hasShaderOverride);

    ASSERT_EQ(asset->header().dependencyCount, 1U);
    const auto dependency = asset->dependency(0);
    ASSERT_TRUE(dependency.has_value());
    EXPECT_EQ(dependency->assetId, shaderId);
    EXPECT_EQ(dependency->expectedKind, AssetFormat::AssetKind::Shader);
    EXPECT_EQ(dependency->flags, AssetFormat::DependencyFlags::Required);

    std::filesystem::remove_all(dir, ec);
}

TEST(CatalogCookTests, StaticMeshRecipeRejectsMalformedShaderOverrideToken)
{
    const auto meshId = *Core::AssetId::fromBytes(idBytes(32U));
    const auto meshHex = meshId.canonicalText();

    const auto parse = [&](std::string_view suffix) {
        std::string recipe = "platform WindowsX64\nstaticmesh ";
        recipe.append(meshHex.data(), meshHex.size());
        recipe += " cube";
        recipe.append(suffix.data(), suffix.size());
        recipe += "\n";
        return parseCatalogCookRecipe(recipe, ".");
    };

    // A bare keyword leaves the recipe at four tokens, which is neither accepted form.
    auto missingId = parse(" shader");
    ASSERT_FALSE(missingId.has_value());
    EXPECT_EQ(missingId.error().code, AssetErrorCode::InvalidCatalogConfig);

    auto wrongKeyword = parse(" program 000102030405060708090a0b0c0d0e0f");
    ASSERT_FALSE(wrongKeyword.has_value());
    EXPECT_EQ(wrongKeyword.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_EQ(wrongKeyword.error().message, "staticmesh optional token must be: shader <shaderId>");

    auto badHex = parse(" shader notahexassetid");
    ASSERT_FALSE(badHex.has_value());
    EXPECT_EQ(badHex.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_EQ(badHex.error().message, "invalid staticmesh shader override asset id");
}

TEST(CatalogCookTests, MaterialRecipeRequiresExplicitAlphaMode)
{
    const auto materialId = *Core::AssetId::fromBytes(idBytes(10U));
    const auto materialHex = materialId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "material ";
    recipe.append(materialHex.data(), materialHex.size());
    recipe += " unlit 0.95 0.24 0.30 1.0\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_FALSE(request.has_value());
    EXPECT_EQ(request.error().code, AssetErrorCode::InvalidCatalogConfig);
    EXPECT_EQ(request.error().message, "material alpha mode must be opaque, blend, or mask");
}

TEST(CatalogCookTests, MaterialMaskRecipeCarriesAlphaCutoff)
{
    const auto materialId = *Core::AssetId::fromBytes(idBytes(11U));
    std::string recipe = "platform WindowsX64\nmaterial ";
    const auto materialText = materialId.canonicalText();
    recipe.append(materialText.data(), materialText.size());
    recipe += " unlit mask 0.8 0.7 0.6 0.9 0.35\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    auto parsed = AssetFormat::parseMaterialPayload(request->assets[0].payload);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_EQ(parsed->alphaMode, AssetFormat::MaterialAlphaMode::Mask);
    EXPECT_FLOAT_EQ(parsed->alphaCutoff, 0.35F);
}

TEST(CatalogCookTests, MaterialRecipeParsesTrailingNumericTextureIdentityBeforeFloats)
{
    constexpr std::string_view TextureText = "11111111111111111111111111111111";
    const auto textureId = Core::AssetId::parseCanonical(TextureText);
    ASSERT_TRUE(textureId);
    const auto materialText = Core::AssetId::fromBytes(idBytes(11U))->canonicalText();
    struct Case final {
        std::string_view mode;
        std::string_view numbers;
        float alpha;
        float cutoff;
    };
    const std::array cases{
        Case{"opaque", "", 1.0F, 0.5F},
        Case{"opaque", "0.9 ", 0.9F, 0.5F},
        Case{"blend", "0.9 ", 0.9F, 0.5F},
        Case{"mask", "", 1.0F, 0.5F},
        Case{"mask", "0.9 ", 0.9F, 0.5F},
        Case{"mask", "0.9 0.35 ", 0.9F, 0.35F},
        Case{"mask", "0.9 1.5 ", 0.9F, 1.5F},
    };
    for (const auto& test : cases)
    {
        SCOPED_TRACE(std::string(test.mode) + " " + std::string(test.numbers));
        std::string recipe = "platform WindowsX64\nmaterial ";
        recipe.append(materialText.data(), materialText.size());
        recipe += " unlit ";
        recipe += test.mode;
        recipe += " 0.8 0.7 0.6 ";
        recipe += test.numbers;
        recipe += TextureText;
        recipe += '\n';
        auto request = parseCatalogCookRecipe(recipe, ".");
        ASSERT_TRUE(request) << request.error().message;
        ASSERT_EQ(request->assets.size(), 1U);
        const auto& asset = request->assets[0];
        ASSERT_EQ(asset.dependencies.size(), 1U);
        EXPECT_EQ(asset.dependencies[0].assetId, *textureId);
        EXPECT_EQ(asset.dependencies[0].flags, AssetFormat::DependencyFlags::Required);
        auto parsed = AssetFormat::parseMaterialPayload(asset.payload);
        ASSERT_TRUE(parsed) << parsed.error().message;
        EXPECT_TRUE(parsed->hasBaseColorTexture);
        EXPECT_FLOAT_EQ(parsed->baseColorA, test.alpha);
        EXPECT_FLOAT_EQ(parsed->alphaCutoff, test.cutoff);
    }
}

TEST(CatalogCookTests, MaterialMaskRecipeRejectsInvalidOrMisplacedOptionalArguments)
{
    const auto materialText = Core::AssetId::fromBytes(idBytes(11U))->canonicalText();
    for (std::string_view suffix : {
             "0.9 -0.1", "0.9 nan", "0.9 inf", "0.9 1e100", "0.9 0.5 extra",
             "0.9 0.5 0.2", "11111111111111111111111111111111 0.5",
             "0.9 11111111111111111111111111111111 extra"})
    {
        SCOPED_TRACE(suffix);
        std::string recipe = "platform WindowsX64\nmaterial ";
        recipe.append(materialText.data(), materialText.size());
        recipe += " unlit mask 0.8 0.7 0.6 ";
        recipe += suffix;
        recipe += '\n';
        auto request = parseCatalogCookRecipe(recipe, ".");
        ASSERT_FALSE(request);
        EXPECT_EQ(request.error().code, AssetErrorCode::InvalidCatalogConfig);
    }
}

// M11-E4: cook UnlitBaseColor Material via an explicit opaque recipe.
TEST(CatalogCookTests, MaterialUnlitRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto materialId = *Core::AssetId::fromBytes(idBytes(10U));
    const auto materialHex = materialId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "material ";
    recipe.append(materialHex.data(), materialHex.size());
    recipe += " unlit opaque 0.95 0.24 0.30 1.0\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 1U);
    EXPECT_EQ(request->assets[0].assetKind, AssetFormat::AssetKind::Material);
    EXPECT_EQ(request->assets[0].assetId, materialId);

    const auto root = std::filesystem::temp_directory_path() / "tina_material_unlit";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;
    EXPECT_EQ(catalog->entryCount(), 1U);

    auto asset = loadCookedAssetFromCatalog(*catalog, materialId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    auto material = parseMaterialFromCooked(*asset);
    ASSERT_TRUE(material.has_value()) << material.error().message;
    EXPECT_EQ(material->model, AssetFormat::MaterialModel::UnlitBaseColor);
    EXPECT_EQ(material->schemaVersion, AssetFormat::MaterialWire::SchemaVersion);
    EXPECT_FLOAT_EQ(material->baseColorR, 0.95F);
    EXPECT_FLOAT_EQ(material->baseColorG, 0.24F);
    EXPECT_FLOAT_EQ(material->baseColorB, 0.30F);
    EXPECT_FLOAT_EQ(material->baseColorA, 1.0F);
    EXPECT_FLOAT_EQ(material->metallicFactor, 1.0F);
    EXPECT_FLOAT_EQ(material->roughnessFactor, 1.0F);
    EXPECT_FALSE(material->hasBaseColorTexture);
    EXPECT_FALSE(material->hasMetallicRoughnessTexture);
    EXPECT_FALSE(material->hasNormalTexture);

    std::filesystem::remove_all(root, ec);
}

// M11-E5: material with optional Texture2D dependency.
TEST(CatalogCookTests, MaterialUnlitWithTextureRecipe)
{
    std::pmr::unsynchronized_pool_resource memory;
    const auto textureId = *Core::AssetId::fromBytes(idBytes(11U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(12U));
    const auto textureHex = textureId.canonicalText();
    const auto materialHex = materialId.canonicalText();

    std::string recipe;
    recipe += "platform WindowsX64\n";
    recipe += "texture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 2 2 FFFFFFFF 000000FF FFFFFFFF 000000FF\n";
    recipe += "material ";
    recipe.append(materialHex.data(), materialHex.size());
    recipe += " unlit opaque 1 1 1 1 ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += "\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 2U);

    const auto root = std::filesystem::temp_directory_path() / "tina_material_tex";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(cookAndPublishCatalogPackage(toUtf8(root), *request).has_value());

    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &memory,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
                .verifyContent = true,
                .verifyTypedPayload = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(root), openConfig);
    ASSERT_TRUE(catalog.has_value()) << catalog.error().message;

    auto asset = loadCookedAssetFromCatalog(*catalog, materialId,
                                            CookedAssetFileLoadConfig{.memoryResource = &memory});
    ASSERT_TRUE(asset.has_value()) << asset.error().message;
    EXPECT_EQ(asset->header().dependencyCount, 1U);
    auto dep = asset->dependency(0);
    ASSERT_TRUE(dep.has_value());
    EXPECT_EQ(dep->assetId, textureId);

    auto material = parseMaterialFromCooked(*asset);
    ASSERT_TRUE(material.has_value()) << material.error().message;
    EXPECT_TRUE(material->hasBaseColorTexture);

    std::filesystem::remove_all(root, ec);
}

// Whether a recipe texture cooked with a mip chain, read back off the parsed payload.
[[nodiscard]] Core::Result<AssetFormat::Texture2DPayloadView>
parseRecipeTexturePayload(const CatalogCookRequest& request, Core::AssetId textureId)
{
    const auto found = std::ranges::find_if(request.assets, [textureId](const auto& asset) {
        return asset.assetId == textureId &&
               asset.assetKind == AssetFormat::AssetKind::Texture2D;
    });
    if (found == request.assets.end())
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "texture not in request");
    }
    return AssetFormat::parseTexture2DPayload(found->payload);
}

// ASSET-TEX-002: a recipe texture nothing carves is a whole image and gets a chain.
TEST(CatalogCookTests, WholeImageRecipeTextureCooksAMipChain)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto materialId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto textureHex = textureId.canonicalText();
    const auto materialHex = materialId.canonicalText();

    // 4x4 so the chain has three levels, which distinguishes a real chain from the
    // single level a 1x1 fixture would produce either way.
    std::string recipe = "platform WindowsX64\ntexture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 4 4";
    for (int index = 0; index < 16; ++index)
    {
        recipe += (index % 2 == 0) ? " FFFFFFFF" : " 000000FF";
    }
    recipe += "\nmaterial ";
    recipe.append(materialHex.data(), materialHex.size());
    recipe += " unlit opaque 1 1 1 1 ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += "\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    auto view = parseRecipeTexturePayload(*request, textureId);
    ASSERT_TRUE(view.has_value()) << view.error().message;

    EXPECT_EQ(view->levelCount, 3U);
    EXPECT_EQ(view->sampler.mipFilter, AssetFormat::Texture2DMipFilterMode::Linear);
    ASSERT_EQ(view->levels().size(), 3U);
    EXPECT_EQ(view->levels()[0].width, 4U);
    EXPECT_EQ(view->levels()[1].width, 2U);
    EXPECT_EQ(view->levels()[2].width, 1U);
}

// A gutterless atlas must stay single-level: its small levels would average across
// sprite boundaries, so the 1x1 level is every frame blended together.
TEST(CatalogCookTests, AtlasRecipeTextureStaysSingleLevel)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto spriteId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto textureHex = textureId.canonicalText();
    const auto spriteHex = spriteId.canonicalText();

    std::string recipe = "platform WindowsX64\ntexture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 4 4";
    for (int index = 0; index < 16; ++index)
    {
        recipe += (index % 2 == 0) ? " FFFFFFFF" : " 000000FF";
    }
    recipe += "\nsprite ";
    recipe.append(spriteHex.data(), spriteHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 0 0 0.5 1 0.5 0.5 16\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    auto view = parseRecipeTexturePayload(*request, textureId);
    ASSERT_TRUE(view.has_value()) << view.error().message;

    EXPECT_EQ(view->levelCount, 1U);
    EXPECT_EQ(view->sampler.mipFilter, AssetFormat::Texture2DMipFilterMode::None);
}

// The decisive case: one carving reference denies the chain even when another
// reference samples the whole image. Deriving per-reference instead of per-texture
// would mip this and blend the two halves together at minified sizes.
TEST(CatalogCookTests, OneCarvingReferenceDeniesTheMipChain)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto wholeSpriteId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto halfSpriteId = *Core::AssetId::fromBytes(idBytes(3U));
    const auto textureHex = textureId.canonicalText();
    const auto wholeHex = wholeSpriteId.canonicalText();
    const auto halfHex = halfSpriteId.canonicalText();

    std::string recipe = "platform WindowsX64\ntexture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 4 4";
    for (int index = 0; index < 16; ++index)
    {
        recipe += (index % 2 == 0) ? " FFFFFFFF" : " 000000FF";
    }
    // Declared before the texture line is referenced by the carving sprite, so this
    // also proves the decision does not depend on recipe line order.
    recipe += "\nsprite ";
    recipe.append(wholeHex.data(), wholeHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 0 0 1 1 0.5 0.5 16\nsprite ";
    recipe.append(halfHex.data(), halfHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 0 0 0.5 1 0.5 0.5 16\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    auto view = parseRecipeTexturePayload(*request, textureId);
    ASSERT_TRUE(view.has_value()) << view.error().message;

    EXPECT_EQ(view->levelCount, 1U);
}

// A tileset carves a grid out of its texture, so it denies the chain the same way a
// sub-rect sprite does even though its payload holds no UV rect of its own.
TEST(CatalogCookTests, TilesetReferenceDeniesTheMipChain)
{
    const auto textureId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto tilesetId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto textureHex = textureId.canonicalText();
    const auto tilesetHex = tilesetId.canonicalText();

    std::string recipe = "platform WindowsX64\ntexture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 4 4";
    for (int index = 0; index < 16; ++index)
    {
        recipe += (index % 2 == 0) ? " FFFFFFFF" : " 000000FF";
    }
    recipe += "\ntileset ";
    recipe.append(tilesetHex.data(), tilesetHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 2 2\ntile 1 1 0 0 0.5 0.5\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    auto view = parseRecipeTexturePayload(*request, textureId);
    ASSERT_TRUE(view.has_value()) << view.error().message;

    EXPECT_EQ(view->levelCount, 1U);
}

// Reserving the slot during parsing and filling it afterwards must not move assets:
// recipe authoring order is what makes a cooked catalog reviewable.
TEST(CatalogCookTests, DeferredTexturePayloadKeepsAuthoringOrder)
{
    const auto spriteId = *Core::AssetId::fromBytes(idBytes(1U));
    const auto textureId = *Core::AssetId::fromBytes(idBytes(2U));
    const auto spriteHex = spriteId.canonicalText();
    const auto textureHex = textureId.canonicalText();

    // Sprite first, texture second.
    std::string recipe = "platform WindowsX64\nsprite ";
    recipe.append(spriteHex.data(), spriteHex.size());
    recipe += " ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 0 0 1 1 0.5 0.5 16\ntexture2d ";
    recipe.append(textureHex.data(), textureHex.size());
    recipe += " 2 1 FFFFFFFF 000000FF\n";

    auto request = parseCatalogCookRecipe(recipe, ".");
    ASSERT_TRUE(request.has_value()) << request.error().message;
    ASSERT_EQ(request->assets.size(), 2U);
    EXPECT_EQ(request->assets[0].assetId, spriteId);
    EXPECT_EQ(request->assets[1].assetId, textureId);
    EXPECT_FALSE(request->assets[1].payload.empty());
}

} // namespace
} // namespace Tina::Asset
