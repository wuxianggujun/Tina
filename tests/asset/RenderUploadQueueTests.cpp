#include <tina/asset/RenderUploadQueue.hpp>
#include <tina/asset/Sprite2DBindingRegistry.hpp>
#include <tina/asset/Mesh3DBindingRegistry.hpp>
#include <tina/asset/ShaderBindingRegistry.hpp>
#include <tina/asset/AssetErrors.hpp>
#include <tina/asset_format/Texture2DPayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>
#include <tina/asset_format/ShaderPayload.hpp>
#include <tina/render/null/NullRenderDeviceFactory.hpp>
#include "support/CatalogPackageTestSupport.hpp"

#include <thread>

namespace Tina::Asset { namespace {

AssetHandle texture(AssetSystem& assets, std::pmr::memory_resource& memory, Core::u8 seed)
{
    const std::array pixels{std::byte{seed}, std::byte{2}, std::byte{3}, std::byte{255}};
    auto cooked = AssetFormat::writeCookedTexture2DAssetRgba8(TestSupport::assetId(seed), 1, 1, pixels);
    if (!cooked) { ADD_FAILURE(); return {}; }
    auto file = makeCookedAssetFileFromBytes(std::pmr::vector<std::byte>(cooked->begin(), cooked->end(), &memory),
        {.memoryResource = &memory});
    if (!file) { ADD_FAILURE(); return {}; }
    auto handle = assets.publishCooked(std::move(*file));
    if (!handle) { ADD_FAILURE(); return {}; }
    return *handle;
}

class FaultDevice final : public Render::IRenderDevice {
public:
    std::unique_ptr<Render::IRenderDevice> backend = std::move(*Render::createNullRenderDevice({}));
    bool rejectUpload = false, throwUpload = false, rejectBinding = false, rejectRetirement = false;
    Core::Result<Render::RenderFrameSubmission> submitFrame(const Render::RenderFrame& frame) override { return backend->submitFrame(frame); }
    Core::Status present() override { return backend->present(); }
    Render::RenderStatistics statistics() const noexcept override { return backend->statistics(); }
    void shutdown() noexcept override { backend->shutdown(); }
    Core::Result<Render::GpuTextureId> createTexture2D(const Render::Texture2DUploadDesc& desc) override {
        if (throwUpload) throw 1;
        if (rejectUpload) return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported);
        return backend->createTexture2D(desc);
    }
    Core::Status validateTexture2D(Render::GpuTextureId id) const noexcept override { return backend->validateTexture2D(id); }
    Core::Status setTexture2DBinding(Core::u32 key, Render::GpuTextureId id) noexcept override {
        if (rejectBinding) return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported);
        return backend->setTexture2DBinding(key, id);
    }
    Core::Status retireTexture2D(Render::GpuTextureId id, Render::FramePin& pin) noexcept override {
        if (rejectRetirement) return Core::failure(Render::RenderErrorCode::TextureUploadUnsupported);
        return backend->retireTexture2D(id, pin);
    }
};

TEST(RenderUploadQueue, PrioritiesBudgetsPublicationAndLeaseRetirementUseRealDevice)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assets = AssetSystem::Create({.memoryResource = &memory}); ASSERT_TRUE(assets);
    auto device = Render::createNullRenderDevice({}); ASSERT_TRUE(device);
    const auto first = texture(*assets, memory, 11), second = texture(*assets, memory, 12);
    auto registry = Sprite2DBindingRegistry::Create(*assets, **device); ASSERT_TRUE(registry);
    auto queue = RenderUploadQueue::Create(*assets, **device); ASSERT_TRUE(queue);
    ASSERT_TRUE(queue->queue(1, first)); ASSERT_TRUE(queue->queue(2, second, 100));
    EXPECT_FALSE(queue->queue(1, first));
    auto stats = queue->pump({.uploads = 1, .cookedBytes = 1}); ASSERT_TRUE(stats);
    EXPECT_EQ(stats->uploaded, 1U); EXPECT_EQ(stats->oversized, 1U); EXPECT_EQ(stats->pending, 1U);
    EXPECT_EQ(queue->status(2)->phase, RenderUploadPhase::Uploaded);
    EXPECT_EQ(queue->status(1)->phase, RenderUploadPhase::Pending);
    EXPECT_EQ(assets->store().leaseCount(second), 1U);
    ASSERT_TRUE(queue->publishSpriteTexture(2, *registry));
    EXPECT_FALSE(queue->status(2)); EXPECT_EQ(registry->bindingCount(), 1U);
    ASSERT_TRUE(queue->pump()); ASSERT_TRUE(queue->release(1));
    ASSERT_TRUE(registry->retireAllTextureBindings());
    ASSERT_TRUE(assets->drainGpuRetirements());
    EXPECT_EQ((*device)->statistics().liveResources, 0U);
    EXPECT_EQ(assets->store().leaseCount(first), 0U); EXPECT_EQ(assets->store().leaseCount(second), 0U);
    ASSERT_TRUE(queue->shutdown());
    EXPECT_FALSE(queue->queue(3, first));
}

TEST(RenderUploadQueue, UploadBindingAndRetirementFailuresPreserveRetryOwners)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assets = AssetSystem::Create({.memoryResource = &memory}); ASSERT_TRUE(assets);
    FaultDevice device;
    const auto image = texture(*assets, memory, 13);
    auto registry = Sprite2DBindingRegistry::Create(*assets, device); ASSERT_TRUE(registry);
    auto queue = RenderUploadQueue::Create(*assets, device); ASSERT_TRUE(queue);
    ASSERT_TRUE(queue->queue(1, image));
    device.rejectUpload = true;
    auto stats = queue->pump(); ASSERT_TRUE(stats); EXPECT_EQ(stats->failed, 1U);
    EXPECT_EQ(queue->status(1)->phase, RenderUploadPhase::Failed);
    EXPECT_EQ(assets->store().leaseCount(image), 1U);
    device.throwUpload = true; ASSERT_TRUE(queue->retry(1));
    stats = queue->pump(); ASSERT_TRUE(stats); EXPECT_EQ(stats->failed, 1U);
    EXPECT_EQ(queue->status(1)->error, AssetErrorCode::AssetUploadFailed);
    device.throwUpload = false;
    device.rejectUpload = false; ASSERT_TRUE(queue->retry(1)); ASSERT_TRUE(queue->pump());
    device.rejectBinding = true; EXPECT_FALSE(queue->publishSpriteTexture(1, *registry));
    EXPECT_EQ(queue->status(1)->phase, RenderUploadPhase::Uploaded);
    EXPECT_EQ(registry->bindingCount(), 0U); EXPECT_EQ(device.statistics().liveResources, 1U);
    device.rejectBinding = false; ASSERT_TRUE(queue->publishSpriteTexture(1, *registry));
    ASSERT_TRUE(registry->retireAllTextureBindings());
    ASSERT_TRUE(queue->queue(2, image)); ASSERT_TRUE(queue->pump());
    device.rejectRetirement = true; EXPECT_FALSE(queue->shutdown());
    EXPECT_EQ(queue->status(2)->phase, RenderUploadPhase::Uploaded);
    EXPECT_EQ(assets->store().leaseCount(image), 1U);
    device.rejectRetirement = false; ASSERT_TRUE(queue->shutdown());
    ASSERT_TRUE(assets->drainGpuRetirements()); EXPECT_EQ(device.statistics().liveResources, 0U);
}

TEST(RenderUploadQueue, ByteBudgetCancellationAndOwnerThreadAreExplicit)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assets = AssetSystem::Create({.memoryResource = &memory}); ASSERT_TRUE(assets);
    auto device = Render::createNullRenderDevice({}); ASSERT_TRUE(device);
    const auto first = texture(*assets, memory, 14), second = texture(*assets, memory, 15);
    auto queue = RenderUploadQueue::Create(*assets, **device); ASSERT_TRUE(queue);
    ASSERT_TRUE(queue->queue(1, first)); ASSERT_TRUE(queue->queue(2, second));
    const auto bytes = assets->tryGet(first)->bytes().size();
    auto stats = queue->pump({.uploads = 0, .cookedBytes = bytes}); ASSERT_TRUE(stats);
    EXPECT_EQ(stats->uploaded, 1U); EXPECT_EQ(stats->pending, 1U);
    std::thread wrong([&] { EXPECT_FALSE(queue->status(1)); EXPECT_FALSE(queue->release(1)); EXPECT_FALSE(queue->pump()); });
    wrong.join();
    ASSERT_TRUE(assets->unload(second));
    stats = queue->pump(); ASSERT_TRUE(stats); EXPECT_EQ(stats->failed, 1U);
    EXPECT_EQ(queue->status(2)->phase, RenderUploadPhase::Failed);
    ASSERT_TRUE(queue->shutdown()); ASSERT_TRUE(assets->drainGpuRetirements());
}

TEST(RenderUploadQueue, MeshShaderAndMaterialTexturePublishToTheirRegistries)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assets = AssetSystem::Create({.memoryResource = &memory}); ASSERT_TRUE(assets);
    auto device = Render::createNullRenderDevice({}); ASSERT_TRUE(device);
    auto meshes = Mesh3DBindingRegistry::Create(*assets, **device); ASSERT_TRUE(meshes);
    auto shaders = ShaderBindingRegistry::Create(*assets, **device); ASSERT_TRUE(shaders);
    auto queue = RenderUploadQueue::Create(*assets, **device); ASSERT_TRUE(queue);
    std::array<AssetFormat::StaticMeshSubmeshDesc, 1> submeshes{};
    std::array<float, 24 * AssetFormat::StaticMeshWire::FloatsPerVertex> vertices{};
    std::array<Core::u32, 36> indices{};
    const auto desc = AssetFormat::makeCanonicalUnitCubeMeshDesc(submeshes, vertices, indices);
    auto meshBytes = AssetFormat::writeCookedStaticMeshAsset(TestSupport::assetId(16), desc); ASSERT_TRUE(meshBytes);
    auto meshFile = makeCookedAssetFileFromBytes(
        std::pmr::vector<std::byte>(meshBytes->begin(), meshBytes->end(), &memory), {.memoryResource = &memory});
    ASSERT_TRUE(meshFile); auto mesh = assets->publishCooked(std::move(*meshFile)); ASSERT_TRUE(mesh);
    const std::array binary{std::byte{1}, std::byte{2}};
    const std::array blobs{AssetFormat::ShaderBlobDesc{.profile = AssetFormat::ShaderBinaryProfile::SpirV, .bytes = binary}};
    auto shaderBytes = AssetFormat::writeCookedShaderAsset(TestSupport::assetId(17),
        {.shaderKind = AssetFormat::ShaderKind::Mesh3D, .blobs = blobs}); ASSERT_TRUE(shaderBytes);
    auto shaderFile = makeCookedAssetFileFromBytes(
        std::pmr::vector<std::byte>(shaderBytes->begin(), shaderBytes->end(), &memory), {.memoryResource = &memory});
    ASSERT_TRUE(shaderFile); auto shader = assets->publishCooked(std::move(*shaderFile)); ASSERT_TRUE(shader);
    const auto image = texture(*assets, memory, 18);
    ASSERT_TRUE(queue->queue(1, *mesh)); ASSERT_TRUE(queue->queue(2, *shader)); ASSERT_TRUE(queue->queue(3, image));
    auto uploaded = queue->pump(); ASSERT_TRUE(uploaded); EXPECT_EQ(uploaded->uploaded, 3U);
    ASSERT_TRUE(queue->publishMesh(1, *meshes)); ASSERT_TRUE(queue->publishShader(2, *shaders));
    ASSERT_TRUE(queue->publishMaterialTexture(3, *meshes));
    EXPECT_FALSE(queue->status(1)); EXPECT_FALSE(queue->status(2)); EXPECT_FALSE(queue->status(3));
    ASSERT_TRUE(meshes->retireAllBindings()); ASSERT_TRUE(shaders->retireAllShaderBindings());
    ASSERT_TRUE(assets->drainGpuRetirements()); EXPECT_EQ((*device)->statistics().liveResources, 0U);
}
} }
