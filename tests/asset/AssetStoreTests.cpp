#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetStore.hpp>
#include <tina/asset/CookedAssetFile.hpp>
#include <tina/asset_format/AssetFormat.hpp>

#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <exception>
#include <utility>
#include <thread>

namespace Tina::Asset {
namespace {

using TestSupport::TrackingMemoryResource;
using TestSupport::makeCookedAsset;
using TestSupport::writeBytes;
using TestSupport::toUtf8;
using TestSupport::assetId;

[[nodiscard]] CookedAssetFile loadOneCooked(std::pmr::memory_resource& resource, Core::u8 seed,
                                            AssetFormat::AssetKind kind)
{
    const auto bytes = makeCookedAsset(seed, kind);
    const auto path =
        std::filesystem::temp_directory_path() / ("tina_asset_store_" + std::to_string(seed) + ".tasset");
    writeBytes(path, bytes);
    CookedAssetFileLoadConfig config{.memoryResource = &resource};
    auto loaded = loadCookedAssetFile(toUtf8(path), config);
    EXPECT_TRUE(loaded.has_value()) << (loaded ? "" : loaded.error().message);
    std::error_code errorCode;
    std::filesystem::remove(path, errorCode);
    if (!loaded)
    {
        return {};
    }
    return std::move(*loaded);
}

TEST(AssetStoreTests, PublishAcquireTryGetAndUnloadWithoutLeases)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 4, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value()) << store.error().message;

    auto published = store->publish(loadOneCooked(resource, 1U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(published.has_value()) << published.error().message;
    EXPECT_TRUE(*published);
    EXPECT_EQ(store->activeCount(), 1U);

    const auto* weak = store->tryGet(*published);
    ASSERT_NE(weak, nullptr);
    EXPECT_EQ(weak->header().assetId, assetId(1U));

    auto lease = store->acquire(*published);
    ASSERT_TRUE(lease.has_value()) << lease.error().message;
    EXPECT_EQ(store->leaseCount(*published), 1U);
    ASSERT_NE(lease->get(), nullptr);
    EXPECT_EQ(lease->assetId(), assetId(1U));

    lease = AssetLease{};
    EXPECT_EQ(store->leaseCount(*published), 0U);
    EXPECT_NE(store->tryGet(*published), nullptr);

    ASSERT_TRUE(store->unload(*published).has_value());
    EXPECT_EQ(store->tryGet(*published), nullptr);
    EXPECT_EQ(store->state(*published), AssetLogicalState::Unloaded);
    EXPECT_EQ(store->activeCount(), 0U);
}

TEST(AssetStoreTests, UnloadDefersUntilLastLeaseReleased)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 2, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());

    auto handle = store->publish(loadOneCooked(resource, 2U, AssetFormat::AssetKind::Material));
    ASSERT_TRUE(handle.has_value());

    auto leaseA = store->acquire(*handle);
    auto leaseB = store->acquire(*handle);
    ASSERT_TRUE(leaseA.has_value());
    ASSERT_TRUE(leaseB.has_value());
    EXPECT_EQ(store->leaseCount(*handle), 2U);

    ASSERT_TRUE(store->unload(*handle).has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::UnloadPending);
    EXPECT_NE(store->tryGet(*handle), nullptr);
    auto rejected = store->acquire(*handle);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, AssetErrorCode::AssetNotReady);

    leaseA = AssetLease{};
    EXPECT_EQ(store->state(*handle), AssetLogicalState::UnloadPending);
    EXPECT_NE(store->tryGet(*handle), nullptr);

    leaseB = AssetLease{};
    EXPECT_EQ(store->tryGet(*handle), nullptr);
    EXPECT_EQ(store->state(*handle), AssetLogicalState::Unloaded);
    EXPECT_EQ(store->activeCount(), 0U);
}

TEST(AssetStoreTests, StaleHandleAfterUnloadAndRepublish)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 1, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());

    auto first = store->publish(loadOneCooked(resource, 3U, AssetFormat::AssetKind::Sprite));
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(store->unload(*first).has_value());

    auto second = store->publish(loadOneCooked(resource, 4U, AssetFormat::AssetKind::Font));
    ASSERT_TRUE(second.has_value());
    EXPECT_NE(*first, *second);
    EXPECT_EQ(store->tryGet(*first), nullptr);
    EXPECT_NE(store->tryGet(*second), nullptr);
    EXPECT_EQ(store->tryGet(*second)->header().assetId, assetId(4U));
}

TEST(AssetStoreTests, PublicationGrowsFromZeroWithoutMovingLeasedPayload)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 0, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());
    EXPECT_EQ(store->reservedAssetSlots(), 0U);
    auto first = store->publish(loadOneCooked(resource, 5U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(first);
    auto lease = store->acquire(*first);
    ASSERT_TRUE(lease);
    const CookedAssetFile* payload = lease->get();
    ASSERT_NE(payload, nullptr);
    const auto* bytes = payload->bytes().data();

    for (Core::u8 seed = 6U; seed < 70U; ++seed)
    {
        auto next = store->publish(loadOneCooked(resource, seed, AssetFormat::AssetKind::Material));
        ASSERT_TRUE(next) << next.error().message;
        EXPECT_EQ(store->tryGet(*first), payload);
        EXPECT_EQ(lease->get(), payload);
        EXPECT_EQ(payload->bytes().data(), bytes);
    }
    EXPECT_EQ(store->activeCount(), 65U);
    EXPECT_GE(store->reservedAssetSlots(), store->activeCount());
    EXPECT_EQ(store->leaseCount(*first), 1U);
    ASSERT_TRUE(store->unload(*first));
    EXPECT_EQ(store->state(*first), AssetLogicalState::UnloadPending);
    EXPECT_EQ(lease->get(), payload);
    lease = AssetLease{};
    EXPECT_EQ(store->state(*first), AssetLogicalState::Unloaded);
}

TEST(AssetStoreTests, LeaseRetainsStablePayloadAcrossMoveAndStoreDestruction)
{
    TrackingMemoryResource resource;
    AssetLease survivor;
    const CookedAssetFile* original = nullptr;
    {
        auto store = AssetStore::Create({.initialAssetReserve = 2, .memoryResource = &resource});
        ASSERT_TRUE(store);
        auto handle = store->publish(loadOneCooked(resource, 15U, AssetFormat::AssetKind::Texture2D));
        ASSERT_TRUE(handle);
        auto lease = store->acquire(*handle);
        ASSERT_TRUE(lease);
        survivor = std::move(*lease);
        original = survivor.get();
        AssetStore moved(std::move(*store));
        EXPECT_EQ(store->reservedAssetSlots(), 0U);
        EXPECT_EQ(moved.tryGet(*handle), original);
        EXPECT_EQ(survivor.get(), original);
        ASSERT_TRUE(moved.unload(*handle));
        EXPECT_EQ(moved.state(*handle), AssetLogicalState::UnloadPending);
    }
    ASSERT_EQ(survivor.get(), original);
    EXPECT_EQ(survivor.assetId(), assetId(15U));
    survivor = AssetLease{};
    EXPECT_FALSE(survivor);
}

TEST(AssetStoreTests, WrongKindCannotReplaceQueuedContractOrChargeResidentBytes)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.memoryResource = &memory});
    ASSERT_TRUE(store);
    auto handle = store->beginQueued(assetId(20U), AssetFormat::AssetKind::Texture2D);
    ASSERT_TRUE(handle);
    ASSERT_TRUE(store->markLoading(*handle));
    auto wrong = store->complete(*handle, loadOneCooked(memory, 20U, AssetFormat::AssetKind::Material));
    ASSERT_FALSE(wrong);
    EXPECT_EQ(wrong.error().code, AssetErrorCode::CatalogEntryMismatch);
    EXPECT_EQ(store->state(*handle), AssetLogicalState::Loading);
    EXPECT_EQ(store->residentCookedFileBytes(), 0U);
    EXPECT_EQ(store->peakResidentCookedFileBytes(), 0U);
    ASSERT_TRUE(store->complete(*handle, loadOneCooked(memory, 20U, AssetFormat::AssetKind::Texture2D)));
    EXPECT_GT(store->residentCookedFileBytes(), 0U);
    EXPECT_EQ(store->residentCookedFileBytes(), store->peakResidentCookedFileBytes());
}

TEST(AssetStoreTests, FailedUploadWaitsForAllLeasesAndCountsEachGenerationOnce)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.initialAssetReserve = 1, .memoryResource = &memory});
    ASSERT_TRUE(store);
    auto texture = store->publish(loadOneCooked(memory, 21U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(texture);
    const auto textureBytes = store->residentCookedFileBytes();
    auto other = store->publish(loadOneCooked(memory, 22U, AssetFormat::AssetKind::Material));
    ASSERT_TRUE(other);
    const auto total = store->residentCookedFileBytes();
    auto a = store->acquire(*texture);
    auto b = store->acquire(*texture);
    ASSERT_TRUE(a && b);
    ASSERT_TRUE(store->beginUpload(*texture));
    EXPECT_EQ(store->uploadQueuedCount(), 1U);
    ASSERT_TRUE(store->failGpu(*texture));
    EXPECT_EQ(store->uploadQueuedCount(), 0U);
    EXPECT_EQ(store->residencyStats().residentFiles, 2U);
    ASSERT_TRUE(store->unload(*texture));
    EXPECT_EQ(store->state(*texture), AssetLogicalState::UnloadPending);
    const auto stats = store->residencyStats(AssetFormat::AssetKind::Texture2D);
    EXPECT_EQ(stats.residentBytes, textureBytes);
    EXPECT_EQ(stats.leasedBytes, textureBytes);
    EXPECT_EQ(stats.pendingUnloadBytes, textureBytes);
    EXPECT_EQ(stats.leasedFiles, 1U);
    EXPECT_EQ(stats.pendingUnloadFiles, 1U);
    EXPECT_EQ(store->residencyStats().residentBytes, total);
    a = AssetLease{};
    EXPECT_EQ(store->residentCookedFileBytes(), total);
    b = AssetLease{};
    EXPECT_EQ(store->residentCookedFileBytes(), total - textureBytes);
    EXPECT_EQ(store->peakResidentCookedFileBytes(), total);
    EXPECT_EQ(store->residencyStats().pendingUnloadFiles, 0U);
    EXPECT_EQ(store->residencyStats(AssetFormat::AssetKind::Texture2D).residentFiles, 0U);
}

TEST(AssetStoreTests, SurvivingLeasesDoNotRetainUnrelatedFilesOrOneAnother)
{
    TrackingMemoryResource pool, first, second, unrelated;
    AssetLease a, b;
    {
        auto store = AssetStore::Create({.initialAssetReserve = 1, .memoryResource = &pool});
        ASSERT_TRUE(store);
        auto one = store->publish(loadOneCooked(first, 23U, AssetFormat::AssetKind::Texture2D));
        auto two = store->publish(loadOneCooked(second, 24U, AssetFormat::AssetKind::Material));
        ASSERT_TRUE(one && two);
        ASSERT_TRUE(store->publish(loadOneCooked(unrelated, 25U, AssetFormat::AssetKind::Texture2D)));
        ASSERT_GT(unrelated.outstandingAllocations(), 0U);
        auto leaseA = store->acquire(*one);
        auto leaseB = store->acquire(*two);
        ASSERT_TRUE(leaseA && leaseB);
        a = std::move(*leaseA);
        b = std::move(*leaseB);
    }
    EXPECT_EQ(unrelated.outstandingAllocations(), 0U);
    EXPECT_EQ(a.assetId(), assetId(23U));
    a = AssetLease{};
    EXPECT_EQ(first.outstandingAllocations(), 0U);
    EXPECT_GT(second.outstandingAllocations(), 0U);
    EXPECT_EQ(b.assetId(), assetId(24U));
    b = AssetLease{};
    EXPECT_EQ(second.outstandingAllocations(), 0U);
    EXPECT_EQ(pool.outstandingAllocations(), 0U);
}

TEST(AssetStoreTests, WorkerQueriesDoNotAccessOwnerState)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create({.initialAssetReserve = 2, .memoryResource = &resource});
    ASSERT_TRUE(store);
    auto handle = store->publish(loadOneCooked(resource, 16U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(handle);
    auto lease = store->acquire(*handle);
    ASSERT_TRUE(lease);
    const CookedAssetFile* observed = lease->get();
    bool ownerThread = true;
    std::thread worker([&] {
        observed = lease->get();
        ownerThread = store->onOwnerThread();
        EXPECT_EQ(store->tryGet(*handle), nullptr);
    });
    worker.join();
    EXPECT_EQ(observed, nullptr);
    EXPECT_FALSE(ownerThread);
    EXPECT_NE(lease->get(), nullptr);
    EXPECT_EQ(store->leaseCount(*handle), 1U);
}

void releaseAssetLeaseOnWrongThread()
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create({.initialAssetReserve = 1, .memoryResource = &resource});
    if (!store)
    {
        std::terminate();
    }
    auto handle = store->publish(loadOneCooked(resource, 17U, AssetFormat::AssetKind::Texture2D));
    if (!handle)
    {
        std::terminate();
    }
    auto lease = store->acquire(*handle);
    if (!lease)
    {
        std::terminate();
    }
    std::thread worker([owned = std::move(*lease)]() mutable { owned = {}; });
    worker.join();
}

TEST(AssetStoreDeathTest, WrongThreadLeaseReleaseFailsBeforeTouchingOwnerStorage)
{
    EXPECT_DEATH(releaseAssetLeaseOnWrongThread(), "");
}

TEST(AssetStoreTests, QueuedLoadingCompleteAndFail)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 2, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());

    auto handle = store->beginQueued(assetId(7U), AssetFormat::AssetKind::Texture2D);
    ASSERT_TRUE(handle.has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::Queued);
    EXPECT_EQ(store->tryGet(*handle), nullptr);
    auto notReady = store->acquire(*handle);
    ASSERT_FALSE(notReady.has_value());
    EXPECT_EQ(notReady.error().code, AssetErrorCode::AssetNotReady);

    ASSERT_TRUE(store->markLoading(*handle).has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::Loading);

    ASSERT_TRUE(store->complete(*handle, loadOneCooked(resource, 7U, AssetFormat::AssetKind::Texture2D)).has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::ReadyCpu);
    EXPECT_NE(store->tryGet(*handle), nullptr);

    auto failed = store->beginQueued(assetId(8U), AssetFormat::AssetKind::Material);
    ASSERT_TRUE(failed.has_value());
    ASSERT_TRUE(store->markLoading(*failed).has_value());
    ASSERT_TRUE(store->fail(*failed).has_value());
    EXPECT_EQ(store->state(*failed), AssetLogicalState::Failed);
    auto acquireFailed = store->acquire(*failed);
    ASSERT_FALSE(acquireFailed.has_value());
    EXPECT_EQ(acquireFailed.error().code, AssetErrorCode::AssetFailed);
}

} // namespace
} // namespace Tina::Asset
