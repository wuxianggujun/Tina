#include <tina/asset/AssetErrors.hpp>
#include <tina/asset/AssetGpuUpload.hpp>
#include <tina/asset/AssetStore.hpp>
#include <tina/render/UploadTicket.hpp>

#include "support/CatalogPackageTestSupport.hpp"

#include <gtest/gtest.h>

#include <array>
#include <utility>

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
        std::filesystem::temp_directory_path() / ("tina_gpu_upload_" + std::to_string(seed) + ".tasset");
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

TEST(AssetGpuUploadTests, ReadyCpuToReadyGpuViaNullLedger)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 4, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());
    auto ledger =
        Render::NullUploadLedger::Create(Render::UploadLedgerConfig{.capacity = 4, .memoryResource = &resource});
    ASSERT_TRUE(ledger.has_value());

    auto handle = store->publish(loadOneCooked(resource, 1U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(handle.has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::ReadyCpu);
    EXPECT_FALSE(store->isGpuReady(*handle));

    AssetGpuUploadCoordinator coordinator(*store, *ledger, AssetGpuUploadConfig{.submitBudget = 8, .pollBudget = 8});
    ASSERT_TRUE(coordinator.track(*handle).has_value());

    auto stats = coordinator.pumpUploads();
    ASSERT_TRUE(stats.has_value()) << stats.error().message;
    EXPECT_EQ(stats->submitted, 1U);
    EXPECT_EQ(stats->becameGpuReady, 1U);
    EXPECT_EQ(store->state(*handle), AssetLogicalState::ReadyGpu);
    EXPECT_TRUE(store->isGpuReady(*handle));
    EXPECT_NE(store->tryGet(*handle), nullptr);
    EXPECT_EQ(ledger->liveCount(), 0U); // retired on Ready
}

TEST(AssetGpuUploadTests, RespectsPerPumpByteBudgetAndAllowsOneOversizedHead)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create({.initialAssetReserve = 2, .memoryResource = &resource});
    auto ledger = Render::NullUploadLedger::Create({.capacity = 2, .memoryResource = &resource});
    ASSERT_TRUE(store && ledger);
    auto first = store->publish(loadOneCooked(resource, 22U, AssetFormat::AssetKind::Texture2D));
    auto second = store->publish(loadOneCooked(resource, 23U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(first && second);
    const auto bytes = store->tryGet(*first)->bytes().size();
    ASSERT_GT(bytes, 1U);

    AssetGpuUploadCoordinator uploads(*store, *ledger,
        {.submitBudget = 0, .pollBudget = 0, .retireOnGpuReady = true, .submitBytesPerPump = bytes - 1U});
    ASSERT_TRUE(uploads.track(*first));
    ASSERT_TRUE(uploads.track(*second));
    auto onlyHead = uploads.pumpUploads();
    ASSERT_TRUE(onlyHead);
    EXPECT_EQ(onlyHead->submitted, 1U);
    EXPECT_EQ(onlyHead->submittedBytes, bytes);
    EXPECT_EQ(onlyHead->backpressure, 1U);
    EXPECT_TRUE(store->isGpuReady(*first));
    EXPECT_EQ(store->state(*second), AssetLogicalState::ReadyCpu);

    auto oversizedHead = uploads.pumpUploads();
    ASSERT_TRUE(oversizedHead);
    EXPECT_EQ(oversizedHead->submitted, 1U);
    EXPECT_EQ(oversizedHead->submittedBytes, bytes);
    EXPECT_EQ(oversizedHead->backpressure, 0U);
    EXPECT_TRUE(store->isGpuReady(*second));
}

TEST(AssetGpuUploadTests, GrowsAfterCreationWhilePreservingLedgerBackpressure)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create({.initialAssetReserve = 0, .memoryResource = &resource});
    ASSERT_TRUE(store);
    auto ledger = Render::NullUploadLedger::Create({.capacity = 2, .memoryResource = &resource});
    ASSERT_TRUE(ledger);
    AssetGpuUploadCoordinator coordinator(*store, *ledger, {.submitBudget = 0, .pollBudget = 0});

    std::array<AssetHandle, 3> handles{};
    for (Core::usize index = 0; index < handles.size(); ++index)
    {
        auto handle = store->publish(loadOneCooked(
            resource, static_cast<Core::u8>(index + 1U), AssetFormat::AssetKind::Texture2D));
        ASSERT_TRUE(handle);
        handles[index] = *handle;
        ASSERT_TRUE(coordinator.track(*handle));
    }
    ASSERT_TRUE(coordinator.track(handles.front()));
    EXPECT_EQ(coordinator.trackedCount(), handles.size());

    auto first = coordinator.pumpUploads();
    ASSERT_TRUE(first);
    EXPECT_EQ(first->submitted, 2U);
    EXPECT_EQ(first->becameGpuReady, 2U);
    EXPECT_EQ(first->backpressure, 1U);
    EXPECT_EQ(first->readyCpuRemaining, 1U);
    EXPECT_EQ(store->state(handles.back()), AssetLogicalState::ReadyCpu);
    EXPECT_EQ(ledger->liveCount(), 0U);

    auto second = coordinator.pumpUploads();
    ASSERT_TRUE(second);
    EXPECT_EQ(second->submitted, 1U);
    EXPECT_EQ(second->becameGpuReady, 1U);
    EXPECT_EQ(second->backpressure, 0U);
    EXPECT_EQ(coordinator.trackedCount(), 0U);
    EXPECT_TRUE(store->isGpuReady(handles.back()));
    EXPECT_EQ(ledger->liveCount(), 0U);
}

TEST(AssetGpuUploadTests, SmallPollBudgetAdvancesPastRetainedReadyTickets)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.memoryResource = &memory});
    auto ledger = Render::NullUploadLedger::Create({.capacity = 4, .memoryResource = &memory});
    ASSERT_TRUE(store && ledger);
    AssetGpuUploadCoordinator uploads(*store, *ledger, {.pollBudget = 1, .retireOnGpuReady = false});
    std::array<AssetHandle, 3> handles{};
    Core::u8 seed = 40U;
    for (auto& handle : handles)
    {
        auto next = store->publish(loadOneCooked(memory, seed++, AssetFormat::AssetKind::Texture2D));
        ASSERT_TRUE(next);
        handle = *next;
        ASSERT_TRUE(uploads.track(handle));
    }
    for (const auto handle : handles)
    {
        auto stats = uploads.pumpUploads();
        ASSERT_TRUE(stats);
        EXPECT_EQ(stats->becameGpuReady, 1U);
        EXPECT_TRUE(store->isGpuReady(handle));
    }
    EXPECT_EQ(store->uploadQueuedCount(), 0U);
    EXPECT_EQ(ledger->readyCount(), 3U);
    const auto ticket = uploads.pendingTicket(handles[0]);
    ASSERT_TRUE(ticket);
    ASSERT_TRUE(ledger->retire(*ticket));
    auto cleanup = uploads.pumpUploads();
    ASSERT_TRUE(cleanup);
    EXPECT_EQ(cleanup->failed, 0U);
    EXPECT_EQ(uploads.pendingUploadCount(), 2U);
    ASSERT_TRUE(uploads.cancelUpload(handles[1]));
    ASSERT_TRUE(uploads.cancelUpload(handles[2]));
    EXPECT_EQ(ledger->stagingBytes(), 0U);
}

TEST(AssetGpuUploadTests, StaleQueuedTicketCanFailAndRetryWithoutTouchingReusedSlot)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.memoryResource = &memory});
    auto ledger = Render::NullUploadLedger::Create({.capacity = 2, .memoryResource = &memory});
    ASSERT_TRUE(store && ledger);
    auto a = store->publish(loadOneCooked(memory, 50U, AssetFormat::AssetKind::Texture2D));
    auto b = store->publish(loadOneCooked(memory, 51U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(a && b);
    AssetGpuUploadCoordinator uploads(*store, *ledger, {.pollBudget = 1});
    ASSERT_TRUE(uploads.track(*a));
    ASSERT_TRUE(uploads.track(*b));
    ASSERT_TRUE(uploads.pumpUploads());
    ASSERT_EQ(store->uploadQueuedCount(), 1U);
    const auto ticket = uploads.pendingTicket(*b);
    ASSERT_TRUE(ticket);
    ASSERT_TRUE(ledger->poll(*ticket));
    ASSERT_TRUE(ledger->retire(*ticket));
    constexpr std::array<std::byte, 1> external{};
    auto unrelated = ledger->submit({.bytes = external});
    ASSERT_TRUE(unrelated);
    EXPECT_EQ(unrelated->index(), ticket->index());
    auto failed = uploads.pumpUploads();
    ASSERT_TRUE(failed);
    EXPECT_EQ(failed->failed, 1U);
    EXPECT_EQ(store->state(*b), AssetLogicalState::Failed);
    EXPECT_EQ(store->uploadQueuedCount(), 0U);
    ASSERT_TRUE(uploads.retryUpload(*b));
    auto retry = uploads.pumpUploads();
    ASSERT_TRUE(retry);
    EXPECT_EQ(retry->retried, 1U);
    EXPECT_TRUE(store->isGpuReady(*b));
    EXPECT_EQ(ledger->state(*unrelated), Render::UploadTicketState::Pending);
}

TEST(AssetGpuUploadTests, TeardownRollsBackOnlyOwnedSubmissions)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.memoryResource = &memory});
    auto ledger = Render::NullUploadLedger::Create({.capacity = 3, .memoryResource = &memory});
    ASSERT_TRUE(store && ledger);
    constexpr std::array<std::byte, 2> payload{};
    auto external = ledger->submit({.bytes = payload});
    auto a = store->publish(loadOneCooked(memory, 61U, AssetFormat::AssetKind::Texture2D));
    auto b = store->publish(loadOneCooked(memory, 62U, AssetFormat::AssetKind::Texture2D));
    ASSERT_TRUE(external && a && b);
    {
        AssetGpuUploadCoordinator uploads(*store, *ledger, {.pollBudget = 1, .retireOnGpuReady = false});
        ASSERT_TRUE(uploads.track(*a));
        ASSERT_TRUE(uploads.track(*b));
        ASSERT_TRUE(uploads.pumpUploads());
        ASSERT_EQ(ledger->liveCount(), 3U);
    }
    EXPECT_EQ(ledger->liveCount(), 1U);
    EXPECT_EQ(ledger->state(*external), Render::UploadTicketState::Pending);
    EXPECT_EQ(ledger->stagingBytes(), payload.size());
    EXPECT_EQ(store->state(*b), AssetLogicalState::ReadyCpu);
    EXPECT_TRUE(store->isGpuReady(*a));
    EXPECT_EQ(store->uploadQueuedCount(), 0U);
}

TEST(AssetGpuUploadTests, DrainsInOrderAcrossPartialPollCancellationAndCompaction)
{
    TrackingMemoryResource memory;
    auto store = AssetStore::Create({.memoryResource = &memory});
    auto ledger = Render::NullUploadLedger::Create({.capacity = 6U, .memoryResource = &memory});
    ASSERT_TRUE(store && ledger);
    AssetGpuUploadCoordinator uploads(*store, *ledger, {.submitBudget = 0U, .pollBudget = 1U});
    std::array<AssetHandle, 6> handles{};
    Core::u8 seed = 70U;
    for (auto& handle : handles)
    {
        auto next = store->publish(loadOneCooked(memory, seed++, AssetFormat::AssetKind::Texture2D));
        ASSERT_TRUE(next);
        handle = *next;
        ASSERT_TRUE(uploads.track(handle));
    }
    ASSERT_TRUE(uploads.pumpUploads());
    EXPECT_EQ(uploads.pendingUploadCount(), 5U);
    EXPECT_FALSE(uploads.pendingTicket(handles[0]));
    ASSERT_TRUE(uploads.cancelUpload(handles[3]));
    EXPECT_EQ(store->state(handles[3]), AssetLogicalState::ReadyCpu);
    ASSERT_TRUE(uploads.track(handles[3]));
    for (const auto i : {1U, 2U, 4U, 5U, 3U})
    {
        ASSERT_TRUE(uploads.pumpUploads());
        EXPECT_TRUE(store->isGpuReady(handles[i]));
        EXPECT_FALSE(uploads.pendingTicket(handles[i]));
        EXPECT_EQ(uploads.trackedCount(), ledger->liveCount());
    }
    EXPECT_EQ(store->uploadQueuedCount(), 0U);
    EXPECT_EQ(ledger->stagingBytes(), 0U);
}

TEST(AssetGpuUploadTests, CpuLeaseWorksDuringUploadQueued)
{
    TrackingMemoryResource resource;
    auto store = AssetStore::Create(AssetStoreConfig{.initialAssetReserve = 2, .memoryResource = &resource});
    ASSERT_TRUE(store.has_value());
    auto handle = store->publish(loadOneCooked(resource, 2U, AssetFormat::AssetKind::Material));
    ASSERT_TRUE(handle.has_value());
    ASSERT_TRUE(store->beginUpload(*handle).has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::UploadQueued);

    auto lease = store->acquire(*handle);
    ASSERT_TRUE(lease.has_value());
    EXPECT_EQ(lease->assetId(), assetId(2U));
    ASSERT_TRUE(store->completeGpu(*handle).has_value());
    EXPECT_EQ(store->state(*handle), AssetLogicalState::ReadyGpu);
}

} // namespace
} // namespace Tina::Asset
