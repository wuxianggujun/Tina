#include <tina/asset/AssetBundles.hpp>
#include <tina/asset/CatalogPackage.hpp>

#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <array>

namespace Tina::Asset { namespace {

using TestSupport::TrackingMemoryResource;
using TestSupport::removePackage;
using TestSupport::toUtf8;
using TestSupport::writeTextureMaterialPackage;

TEST(AssetBundles, PrioritizesAdmissionsSharesDependenciesAndTrimsReleasedCache)
{
    TrackingMemoryResource memory;
    const auto package = writeTextureMaterialPackage("tina_asset_bundles_priority");
    auto systemResult = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 8,
        .memoryResource = &memory,
        .batch = CookedAssetBatchLoadConfig{
            .file = CookedAssetFileLoadConfig{.memoryResource = &memory},
            .memoryResource = &memory,
        },
        .maxPendingRequests = 8,
        .defaultPumpBudget = 1,
    });
    ASSERT_TRUE(systemResult);
    auto system = std::move(*systemResult);
    CatalogPackageOpenConfig openConfig{
        .manifest = CatalogFileLoadConfig{.catalog = CatalogConfig{
            .maxEntries = 8, .maxDependencies = 8, .maxDependenciesPerAsset = 4, .memoryResource = &memory}},
        .objectValidation = CatalogObjectValidation::OnOpen,
        .validation = CatalogPackageValidationConfig{
            .file = CookedAssetFileLoadConfig{.memoryResource = &memory}, .verifyContent = true},
    };
    auto catalog = openCatalogPackage(toUtf8(package.root), openConfig);
    ASSERT_TRUE(catalog);
    ASSERT_TRUE(system.bindCatalog(toUtf8(package.root), std::move(*catalog)));
    auto bundlesResult = AssetBundles::Create(system);
    ASSERT_TRUE(bundlesResult);
    auto bundles = std::move(*bundlesResult);

    ASSERT_TRUE(bundles.queue(10, std::array{package.materialId}, 0));
    ASSERT_TRUE(bundles.queue(20, std::array{package.textureId}, 10));
    EXPECT_FALSE(bundles.queue(20, std::array{package.textureId}, 99));
    auto beforeAdmission = bundles.progress(10);
    ASSERT_TRUE(beforeAdmission);
    EXPECT_EQ(beforeAdmission->ready, 0U);
    EXPECT_EQ(beforeAdmission->total, 2U);

    ASSERT_TRUE(bundles.pump(0, 1));
    auto highPriority = bundles.progress(20);
    ASSERT_TRUE(highPriority);
    EXPECT_TRUE(highPriority->complete());
    const auto lowBeforeAdmission = bundles.progress(10);
    ASSERT_TRUE(lowBeforeAdmission);
    EXPECT_EQ(lowBeforeAdmission->ready, 0U);
    EXPECT_EQ(lowBeforeAdmission->total, 2U);

    ASSERT_TRUE(bundles.pump(0, 1));
    for (int attempt = 0; attempt < 8; ++attempt) {
        ASSERT_TRUE(bundles.pump(1, 0));
        const auto progress = bundles.progress(10);
        ASSERT_TRUE(progress);
        if (progress->complete()) break;
    }
    auto materialProgress = bundles.progress(10);
    ASSERT_TRUE(materialProgress);
    EXPECT_TRUE(materialProgress->complete());
    EXPECT_EQ(materialProgress->readyBytes, materialProgress->totalBytes);
    auto textureProgress = bundles.progress(20);
    ASSERT_TRUE(textureProgress);
    EXPECT_TRUE(textureProgress->complete());

    ASSERT_TRUE(bundles.release(10));
    ASSERT_TRUE(bundles.release(20));
    const auto trimmed = bundles.trim(0);
    ASSERT_TRUE(trimmed);
    EXPECT_EQ(trimmed->afterBytes, 0U);
    EXPECT_FALSE(trimmed->overBudget);

    removePackage(package);
}

} }
