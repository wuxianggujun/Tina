#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetSystem.hpp>
#include <tina/asset/CatalogPackage.hpp>

#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <exception>

namespace Tina::Asset {
namespace {

using TestSupport::TrackingMemoryResource;
using TestSupport::removePackage;
using TestSupport::toUtf8;
using TestSupport::writeTextureMaterialPackage;

[[nodiscard]] CatalogSnapshot openPackageCatalog(TrackingMemoryResource& resource,
                                                 const TestSupport::TextureMaterialPackage& package)
{
    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &resource,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnOpen,
        .validation =
            CatalogPackageValidationConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .verifyContent = true,
            },
    };
    auto catalog = openCatalogPackage(toUtf8(package.root), openConfig);
    EXPECT_TRUE(catalog.has_value()) << (catalog ? "" : catalog.error().message);
    return catalog ? std::move(*catalog) : CatalogSnapshot{};
}

TEST(AssetSystemTests, ZeroReserveGrowsDuringBindLoadDedupeAcquireAndUnload)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_ok");

    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 0,
        .memoryResource = &resource,
        .batch =
            CookedAssetBatchLoadConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .memoryResource = &resource,
            },
    });
    ASSERT_TRUE(system.has_value()) << system.error().message;
    EXPECT_EQ(system->store().reservedAssetSlots(), 0U);

    auto catalog = openPackageCatalog(resource, package);
    ASSERT_TRUE(catalog);
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(catalog)).has_value());
    EXPECT_TRUE(system->hasCatalog());

    auto first = system->load(std::array{package.materialId});
    ASSERT_TRUE(first.has_value()) << first.error().message;
    ASSERT_EQ(first->size(), 1U);
    EXPECT_EQ(system->store().activeCount(), 2U); // texture + material
    EXPECT_GE(system->store().reservedAssetSlots(), 2U);

    auto second = system->load(std::array{package.materialId});
    ASSERT_TRUE(second.has_value());
    ASSERT_EQ(second->size(), 1U);
    EXPECT_EQ((*first)[0], (*second)[0]);
    EXPECT_EQ(system->store().activeCount(), 2U);

    auto lease = system->acquire((*first)[0]);
    ASSERT_TRUE(lease.has_value());
    ASSERT_NE(lease->get(), nullptr);
    EXPECT_EQ(lease->assetId(), package.materialId);

    lease = AssetLease{};
    ASSERT_TRUE(system->unload((*first)[0]).has_value());
    EXPECT_EQ(system->find(package.materialId), std::nullopt);
    EXPECT_EQ(system->tryGet((*first)[0]), nullptr);
    // Texture remains published.
    EXPECT_TRUE(system->find(package.textureId).has_value());

    removePackage(package);
}

TEST(AssetSystemTests, BlockingLoadDoesNotReplaceAQueuedDependency)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_queued_dependency");
    auto system = AssetSystem::Create({.memoryResource = &resource});
    ASSERT_TRUE(system);
    auto catalog = openPackageCatalog(resource, package);
    ASSERT_TRUE(catalog);
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(catalog)));
    auto queued = system->requestOne(package.textureId);
    ASSERT_TRUE(queued);
    const auto blocked = system->loadOne(package.materialId);
    ASSERT_FALSE(blocked);
    EXPECT_EQ(blocked.error().code, AssetErrorCode::AssetNotReady);
    EXPECT_EQ(system->find(package.textureId), *queued);
    EXPECT_FALSE(system->find(package.materialId));
    ASSERT_TRUE(system->pump());
    ASSERT_TRUE(system->loadOne(package.materialId));
    EXPECT_EQ(system->find(package.textureId), *queued);
    EXPECT_EQ(system->store().activeCount(), 2U);
    removePackage(package);
}

TEST(AssetSystemTests, LoadAllAndBudgetGate)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_budget");

    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 8,
        .memoryResource = &resource,
        .batch =
            CookedAssetBatchLoadConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .memoryResource = &resource,
                .maxTotalCookedFileBytes = 1,
            },
    });
    ASSERT_TRUE(system.has_value());
    auto catalog = openPackageCatalog(resource, package);
    ASSERT_TRUE(catalog);
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(catalog)).has_value());

    auto failed = system->load({});
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(failed.error().code, Core::CoreErrorCode::CapacityExceeded);
    EXPECT_EQ(system->store().activeCount(), 0U);

    // Raise budget and succeed.
    auto okSystem = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 8,
        .memoryResource = &resource,
        .batch =
            CookedAssetBatchLoadConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .memoryResource = &resource,
                .maxTotalCookedFileBytes = 1024ULL * 1024ULL,
            },
    });
    ASSERT_TRUE(okSystem.has_value());
    auto catalog2 = openPackageCatalog(resource, package);
    ASSERT_TRUE(catalog2);
    ASSERT_TRUE(okSystem->bindCatalog(toUtf8(package.root), std::move(catalog2)).has_value());
    auto all = okSystem->load({});
    ASSERT_TRUE(all.has_value()) << all.error().message;
    EXPECT_EQ(all->size(), 2U);
    EXPECT_EQ(okSystem->store().activeCount(), 2U);

    removePackage(package);
}

TEST(AssetSystemTests, FailureRollsBackOnlyThisCall)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_partial", false);

    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 8,
        .memoryResource = &resource,
        .batch =
            CookedAssetBatchLoadConfig{
                .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
                .memoryResource = &resource,
            },
    });
    ASSERT_TRUE(system.has_value());
    // Incomplete package: open without validate so bind can succeed; load material then fails.
    CatalogPackageOpenConfig openConfig{
        .manifest =
            CatalogFileLoadConfig{
                .catalog =
                    CatalogConfig{
                        .maxEntries = 8,
                        .maxDependencies = 8,
                        .maxDependenciesPerAsset = 4,
                        .memoryResource = &resource,
                    },
            },
        .objectValidation = Tina::Asset::CatalogObjectValidation::OnDemand,
    };
    auto opened = openCatalogPackage(toUtf8(package.root), openConfig);
    ASSERT_TRUE(opened.has_value()) << opened.error().message;
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(*opened)).has_value());

    // Preload texture alone.
    auto textureOnly = system->loadOne(package.textureId);
    ASSERT_TRUE(textureOnly.has_value()) << textureOnly.error().message;
    EXPECT_EQ(system->store().activeCount(), 1U);

    // Loading material pulls texture (cached) then missing material file → fail and must not
    // unload pre-existing texture.
    auto failed = system->load(std::array{package.materialId});
    ASSERT_FALSE(failed.has_value());
    EXPECT_EQ(system->store().activeCount(), 1U);
    EXPECT_TRUE(system->find(package.textureId).has_value());

    removePackage(package);
}

TEST(AssetSystemTests, ActiveLeaseAndResidentIndexSurviveMove)
{
    TrackingMemoryResource resource;
    const auto package = writeTextureMaterialPackage("tina_asset_system_move_lease");
    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 8,
        .memoryResource = &resource,
        .batch = CookedAssetBatchLoadConfig{
            .file = CookedAssetFileLoadConfig{.memoryResource = &resource},
            .memoryResource = &resource,
        },
    });
    ASSERT_TRUE(system.has_value());
    auto catalog = openPackageCatalog(resource, package);
    ASSERT_TRUE(catalog);
    ASSERT_TRUE(system->bindCatalog(toUtf8(package.root), std::move(catalog)).has_value());
    auto handle = system->loadOne(package.materialId);
    ASSERT_TRUE(handle.has_value());
    auto leaseResult = system->acquire(*handle);
    ASSERT_TRUE(leaseResult.has_value());
    AssetLease lease = std::move(*leaseResult);
    const CookedAssetFile* payload = lease.get();
    ASSERT_NE(payload, nullptr);
    EXPECT_TRUE(system->canMove());

    AssetSystem moved{std::move(*system)};
    EXPECT_FALSE(system->canMove());
    EXPECT_EQ(system->tryGet(*handle), nullptr);
    EXPECT_EQ(moved.find(package.materialId), handle);
    EXPECT_EQ(moved.tryGet(*handle), payload);
    EXPECT_EQ(lease.get(), payload);

    ASSERT_TRUE(moved.unload(*handle).has_value());
    EXPECT_EQ(moved.state(*handle), AssetLogicalState::UnloadPending);
    lease = {};
    EXPECT_EQ(moved.state(*handle), AssetLogicalState::Unloaded);
    removePackage(package);
}

TEST(AssetSystemTests, RequestBackpressureRequiresBudgetIndependentOfInitialReserve)
{
    TrackingMemoryResource resource;
    for (Core::usize initialReserve : {0U, 128U})
    {
        auto unboundedQueue = AssetSystem::Create({
            .initialAssetReserve = initialReserve,
            .memoryResource = &resource,
            .queueBudgetBytes = 0,
            .maxPendingRequests = 0,
        });
        ASSERT_FALSE(unboundedQueue);
        EXPECT_EQ(unboundedQueue.error().code, AssetErrorCode::InvalidCatalogConfig);
    }

    auto countBudget = AssetSystem::Create({
        .initialAssetReserve = 0,
        .memoryResource = &resource,
        .queueBudgetBytes = 0,
        .maxPendingRequests = 1,
    });
    ASSERT_TRUE(countBudget) << countBudget.error().message;
    auto byteBudget = AssetSystem::Create({.initialAssetReserve = 0, .memoryResource = &resource});
    ASSERT_TRUE(byteBudget) << byteBudget.error().message;
}

TEST(AssetSystemTests, StableBorrowPinsFacadeAddressUntilReleased)
{
    TrackingMemoryResource resource;
    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 2,
        .memoryResource = &resource,
    });
    ASSERT_TRUE(system.has_value());
    EXPECT_TRUE(system->canMove());

    {
        auto borrowResult = system->acquireStableBorrow();
        ASSERT_TRUE(borrowResult.has_value());
        AssetSystemBorrow borrow = std::move(*borrowResult);
        EXPECT_FALSE(system->canMove());
        AssetSystemBorrow transferred = std::move(borrow);
        EXPECT_FALSE(static_cast<bool>(borrow));
        EXPECT_TRUE(static_cast<bool>(transferred));
        EXPECT_FALSE(system->canMove());
    }

    EXPECT_TRUE(system->canMove());
}

void moveAssetSystemWithStableBorrow()
{
    TrackingMemoryResource resource;
    auto system = AssetSystem::Create(AssetSystemConfig{
        .initialAssetReserve = 2,
        .memoryResource = &resource,
    });
    if (!system)
    {
        std::terminate();
    }
    auto borrow = system->acquireStableBorrow();
    if (!borrow)
    {
        std::terminate();
    }
    AssetSystem moved{std::move(*system)};
    static_cast<void>(moved);
}

TEST(AssetSystemDeathTest, StableBorrowRejectsFacadeMove)
{
    EXPECT_DEATH(moveAssetSystemWithStableBorrow(), "");
}

} // namespace
} // namespace Tina::Asset
