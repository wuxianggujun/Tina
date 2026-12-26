#include <gtest/gtest.h>

#include <tina/render/FramePin.hpp>
#include <tina/render/RenderErrors.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/render/RenderScene.hpp>
#include <tina/render/UIDisplayList.hpp>
#include <tina/render/null/NullRenderDeviceFactory.hpp>

#include <array>
#include <limits>
#include <span>

namespace Tina::Tests {
namespace {

std::unique_ptr<Render::IRenderDevice>
createDevice(const Render::RenderDeviceCreateParams& params = Render::RenderDeviceCreateParams{})
{
    auto deviceResult = Render::createNullRenderDevice(params);
    EXPECT_TRUE(deviceResult.has_value());
    if (!deviceResult || *deviceResult == nullptr)
    {
        return nullptr;
    }
    return std::move(*deviceResult);
}

[[nodiscard]] constexpr Render::RenderSurfaceState activeSurface() noexcept
{
    return Render::RenderSurfaceState{
        .surface = {.owner = 1, .index = 0, .generation = 1},
        .framebufferExtent = {640, 480},
        .contentScale = {1.0F, 1.0F},
        .sourceMetricsRevision = 1,
        .surfaceRevision = 1,
        .availability = Render::RenderSurfaceAvailability::Active,
    };
}

[[nodiscard]] constexpr Render::RenderSurfaceState suspendedSurface() noexcept
{
    auto surface = activeSurface();
    surface.framebufferExtent = {0, 0};
    surface.availability = Render::RenderSurfaceAvailability::Suspended;
    return surface;
}

void releaseTestPin(void* userData) noexcept
{
    ++(*static_cast<u32*>(userData));
}

[[nodiscard]] Render::FrameResourceRef internResource(
    Render::RenderFramePacket& packet,
    Render::FrameResourceKind kind,
    u64 bindingKey,
    u32& releaseCount)
{
    Render::FramePin pin{
        Render::FramePinKind::Custom,
        bindingKey,
        &releaseCount,
        &releaseTestPin,
    };
    auto result = packet.intern(
        Render::FrameResourceDescriptor{
            .kind = kind,
            .deviceBindingKey = bindingKey,
        },
        std::move(pin));
    EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().message);
    return result ? *result : Render::FrameResourceRef{};
}

[[nodiscard]] Render::FrameResourceRef internTexture(
    Render::RenderFramePacket& packet, u64 bindingKey, u32& releaseCount)
{
    return internResource(
        packet, Render::FrameResourceKind::Texture2D, bindingKey, releaseCount);
}

[[nodiscard]] Core::Result<Render::RenderSceneView> twoSpriteScene(
    Render::RenderSceneBuilder& builder,
    Render::FrameResourceRef firstTexture,
    Render::FrameResourceRef secondTexture)
{
    if (auto status = builder.beginFrame(); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    Render::RenderSceneWriter writer = builder.writer();
    if (auto status = writer.setCamera2D(Render::RenderCamera2DInput{
            .stableCameraKey = 1,
            .worldWidth = 10.0F,
            .worldHeight = 10.0F,
            .actualPixelsPerMeter = 10.0F,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (auto status = writer.addSprite2D(Render::RenderSprite2DInput{
            .texture = firstTexture,
            .stableEntityKey = 1,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (auto status = writer.addSprite2D(Render::RenderSprite2DInput{
            .texture = secondTexture,
            .stableEntityKey = 2,
            .quad = {.centerX = 1.0F},
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return builder.commit();
}

[[nodiscard]] Core::Result<Render::RenderSceneView> oneSpriteScene(
    Render::RenderSceneBuilder& builder,
    Render::FrameResourceRef texture,
    Render::FrameResourceRef normalTexture = {})
{
    if (auto status = builder.beginFrame(); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    Render::RenderSceneWriter writer = builder.writer();
    if (auto status = writer.setCamera2D(Render::RenderCamera2DInput{
            .stableCameraKey = 1,
            .worldWidth = 10.0F,
            .worldHeight = 10.0F,
            .actualPixelsPerMeter = 10.0F,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (auto status = writer.addSprite2D(Render::RenderSprite2DInput{
            .texture = texture,
            .normalTexture = normalTexture,
            .stableEntityKey = 1,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return builder.commit();
}

[[nodiscard]] Core::Result<Render::RenderSceneView> oneMeshScene(
    Render::RenderSceneBuilder& builder,
    Render::FrameResourceRef mesh,
    Render::FrameResourceRef material)
{
    if (auto status = builder.beginFrame({.primarySurfaceAspectRatio = 1.0F}); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    Render::RenderSceneWriter writer = builder.writer();
    if (auto status = writer.setPerspectiveCamera(Render::RenderPerspectiveCameraInput{
            .stableCameraKey = 1,
            .verticalFovDegrees = 60.0F,
            .nearPlaneMeters = 0.1F,
            .farPlaneMeters = 100.0F,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (auto status = writer.addMesh3D(Render::RenderMesh3DInput{
            .mesh = mesh,
            .material = material,
            .stableEntityKey = 1,
            .localBounds = {.radius = 1.0F},
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return builder.commit();
}

[[nodiscard]] Core::Result<Render::RenderSceneView> oneSkinnedMeshScene(
    Render::RenderSceneBuilder& builder,
    Render::FrameResourceRef mesh,
    Render::FrameResourceRef material,
    std::span<const float> palette)
{
    if (auto status = builder.beginFrame({.primarySurfaceAspectRatio = 1.0F}); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    Render::RenderSceneWriter writer = builder.writer();
    if (auto status = writer.setPerspectiveCamera(Render::RenderPerspectiveCameraInput{
            .stableCameraKey = 1,
            .verticalFovDegrees = 60.0F,
            .nearPlaneMeters = 0.1F,
            .farPlaneMeters = 100.0F,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (auto status = writer.addSkinnedMesh3D(Render::RenderSkinnedMesh3DInput{
            .mesh = mesh,
            .material = material,
            .stableEntityKey = 1,
            .localBounds = {.radius = 1.0F},
            .paletteColumnMajorJointMatrices = palette,
        }); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return builder.commit();
}

} // namespace

TEST(NullRenderDeviceTest, ValidatesTransientBufferBudgets)
{
    for (const Tina::u32 bytes : {0U, 1U, 15U, 17U})
    {
        Render::RenderDeviceCreateParams params{};
        params.transientVertexBufferBytes = bytes;
        auto vertex = Render::createNullRenderDevice(params);
        ASSERT_FALSE(vertex.has_value());
        EXPECT_EQ(vertex.error().code, Render::RenderErrorCode::DeviceInitializationFailed);
        params = {};
        params.transientIndexBufferBytes = bytes;
        auto index = Render::createNullRenderDevice(params);
        ASSERT_FALSE(index.has_value());
        EXPECT_EQ(index.error().code, Render::RenderErrorCode::DeviceInitializationFailed);
    }
    Render::RenderDeviceCreateParams params{};
    params.transientVertexBufferBytes = 32U * 1024U * 1024U;
    params.transientIndexBufferBytes = 8U * 1024U * 1024U;
    EXPECT_TRUE(Render::createNullRenderDevice(params).has_value());
    params.drawCallCapacity = 65'536U;
    EXPECT_FALSE(Render::createNullRenderDevice(params).has_value());
}

TEST(NullRenderDeviceTest, RejectsInvalidShadowMapExtentConfiguration)
{
    Render::RenderDeviceCreateParams params{};
    params.shadowMapExtents.pointLightFaceExtent = 384;

    auto result = Render::createNullRenderDevice(params);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code,
              Render::RenderErrorCode::InvalidShadowMapExtentConfig);
}

// A game that asked for Vulkan and got a device implementing no graphics API would
// believe its requirement was met. The Null device can only honour Automatic, and says
// so rather than substituting silently -- the same reason the bgfx device rejects a
// request bgfx did not actually create.
TEST(NullRenderDeviceTest, RefusesAnExplicitGraphicsApiItCannotImplement)
{
    for (const Render::RendererApi api : {
             Render::RendererApi::Vulkan, Render::RendererApi::Direct3D11,
             Render::RendererApi::Direct3D12, Render::RendererApi::Metal,
             Render::RendererApi::OpenGL, Render::RendererApi::OpenGLES,
         })
    {
        Render::RenderDeviceCreateParams params{};
        params.rendererApi = api;

        auto result = Render::createNullRenderDevice(params);

        ASSERT_FALSE(result.has_value()) << "Null device accepted API " << static_cast<int>(api);
        EXPECT_EQ(result.error().code, Render::RenderErrorCode::DeviceInitializationFailed);
    }

    // Automatic is the one it can satisfy, and still does.
    Render::RenderDeviceCreateParams automatic{};
    automatic.rendererApi = Render::RendererApi::Automatic;
    EXPECT_TRUE(Render::createNullRenderDevice(automatic).has_value());
}

TEST(NullRenderDeviceTest, SeedsVsyncFromCreateParamsAndAcceptsRuntimeChanges)
{
    Render::RenderDeviceCreateParams params{};
    ASSERT_TRUE(params.vsync) << "vsync must default on so pixel-evidence gates are unchanged";

    auto enabled = Render::createNullRenderDevice(params);
    ASSERT_TRUE(enabled.has_value()) << enabled.error().message;
    EXPECT_TRUE((*enabled)->vsyncEnabled());

    // Unlike the capacity and MSAA knobs, vsync is mutable after creation.
    (*enabled)->setVsyncEnabled(false);
    EXPECT_FALSE((*enabled)->vsyncEnabled());
    (*enabled)->setVsyncEnabled(false);
    EXPECT_FALSE((*enabled)->vsyncEnabled()) << "redundant disable must be idempotent";
    (*enabled)->setVsyncEnabled(true);
    EXPECT_TRUE((*enabled)->vsyncEnabled());

    params.vsync = false;
    auto disabled = Render::createNullRenderDevice(params);
    ASSERT_TRUE(disabled.has_value()) << disabled.error().message;
    EXPECT_FALSE((*disabled)->vsyncEnabled())
        << "the initial state must come from RenderDeviceCreateParams, not a hardcoded default";
}

TEST(NullRenderDeviceTest, RejectsStructurallyInvalidInitialWindowSurface)
{
    const auto expectRejected = [](const Render::RenderSurfaceState& surface) {
        auto result =
            Render::createNullRenderDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = surface});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, Render::RenderErrorCode::InvalidSurfaceState);
    };

    auto surface = activeSurface();
    surface.surface = {};
    expectRejected(surface);

    surface = activeSurface();
    surface.surface.index = Render::RenderSurfaceId::InvalidIndex;
    expectRejected(surface);

    surface = activeSurface();
    surface.sourceMetricsRevision = 0;
    expectRejected(surface);

    surface = activeSurface();
    surface.surfaceRevision = 0;
    expectRejected(surface);

    surface = activeSurface();
    surface.contentScale.x = 0.0F;
    expectRejected(surface);

    surface = activeSurface();
    surface.contentScale.x = -1.0F;
    expectRejected(surface);

    surface = activeSurface();
    surface.contentScale.x = (std::numeric_limits<float>::quiet_NaN)();
    expectRejected(surface);

    surface = activeSurface();
    surface.contentScale.y = (std::numeric_limits<float>::infinity)();
    expectRejected(surface);

    surface = activeSurface();
    surface.framebufferExtent.width = 0;
    expectRejected(surface);

    surface = activeSurface();
    surface.availability = static_cast<Render::RenderSurfaceAvailability>(255);
    expectRejected(surface);
}

TEST(NullRenderDeviceTest, EnforcesSubmitPresentPairsAndContiguousFrameIndices)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto presentWithoutSubmit = device->present();
    ASSERT_FALSE(presentWithoutSubmit.has_value());
    EXPECT_EQ(presentWithoutSubmit.error().code, Render::RenderErrorCode::NoFrameSubmitted);

    auto wrongFirstFrame = device->submitFrame(Render::RenderFrame{.frameIndex = 1});
    ASSERT_FALSE(wrongFirstFrame.has_value());
    EXPECT_EQ(wrongFirstFrame.error().code, Render::RenderErrorCode::UnexpectedFrameIndex);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    auto duplicateSubmit = device->submitFrame(Render::RenderFrame{.frameIndex = 0});
    ASSERT_FALSE(duplicateSubmit.has_value());
    EXPECT_EQ(duplicateSubmit.error().code, Render::RenderErrorCode::FrameAlreadyOpen);

    ASSERT_TRUE(device->present().has_value());
    auto repeatedFrame = device->submitFrame(Render::RenderFrame{.frameIndex = 0});
    ASSERT_FALSE(repeatedFrame.has_value());
    EXPECT_EQ(repeatedFrame.error().code, Render::RenderErrorCode::UnexpectedFrameIndex);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 1}).has_value());
    ASSERT_TRUE(device->present().has_value());

    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.submitted, 2U);
    EXPECT_EQ(statistics.presented, 2U);
    EXPECT_EQ(statistics.liveResources, 0U);
}

TEST(NullRenderDeviceTest, RejectsInvalidSpotLightSnapshotBeforeConsumingFrameState)
{
    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    ASSERT_TRUE(builder.beginFrame());

    const std::array spotLights{
        Render::Mesh3DSpotLight{
            .positionX = 1.0F,
            .positionY = 2.0F,
            .positionZ = 3.0F,
            .influenceRadius = 8.0F,
            .directionFromLightX = 0.0F,
            .directionFromLightY = -1.0F,
            .directionFromLightZ = 0.0F,
            .innerConeCosine = 0.9F,
            .outerConeCosine = 0.7F,
            .colorR = 1.0F,
            .colorG = 0.8F,
            .colorB = 0.6F,
        },
    };
    ASSERT_TRUE(builder.writer().setMesh3DLighting(Render::Mesh3DLightingDesc{
        .spotLights = spotLights,
        .ambientScale = 0.2F,
    }));
    auto scene = builder.commit();
    ASSERT_TRUE(scene.has_value()) << scene.error().message;
    ASSERT_TRUE(scene->mesh3DLighting().has_value());

    auto committedSpotLights = scene->mesh3DLighting()->spotLights();
    ASSERT_EQ(committedSpotLights.size(), 1U);
    auto* corruptedSpotLight = const_cast<Render::Mesh3DSpotLight*>(committedSpotLights.data());
    corruptedSpotLight->outerConeCosine = corruptedSpotLight->innerConeCosine;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidMesh3DLighting);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().skippedSuspendedSurfaceFrames, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().submitted, 1U);
}

TEST(NullRenderDeviceTest, RejectsInvalidCascadedShadowSnapshotBeforeConsumingFrameState)
{
    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    ASSERT_TRUE(builder.beginFrame());

    const std::array directionalLights{Render::Mesh3DDirectionalLight{}};
    ASSERT_TRUE(builder.writer().setMesh3DLighting(Render::Mesh3DLightingDesc{
        .directionalLights = directionalLights,
        .cascadedDirectionalShadow = Render::Mesh3DCascadedDirectionalShadow{},
    }));
    auto scene = builder.commit();
    ASSERT_TRUE(scene.has_value()) << scene.error().message;
    ASSERT_TRUE(scene->mesh3DLighting().has_value());
    ASSERT_TRUE(scene->mesh3DLighting()->cascadedDirectionalShadow().has_value());

    auto* corruptedShadow = const_cast<Render::Mesh3DCascadedDirectionalShadow*>(
        &*scene->mesh3DLighting()->cascadedDirectionalShadow());
    corruptedShadow->directionalLightIndex = 1U;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidMesh3DLighting);
    EXPECT_EQ(device->statistics().submitted, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().submitted, 1U);
}

TEST(NullRenderDeviceTest, RejectsInvalidSpotShadowSnapshotBeforeConsumingFrameState)
{
    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    ASSERT_TRUE(builder.beginFrame());

    const std::array spotLights{Render::Mesh3DSpotLight{.influenceRadius = 4.0F}};
    ASSERT_TRUE(builder.writer().setMesh3DLighting(Render::Mesh3DLightingDesc{
        .spotLights = spotLights,
        .spotLightShadow = Render::Mesh3DSpotLightShadow{},
    }));
    auto scene = builder.commit();
    ASSERT_TRUE(scene.has_value()) << scene.error().message;
    ASSERT_TRUE(scene->mesh3DLighting().has_value());
    ASSERT_TRUE(scene->mesh3DLighting()->spotLightShadow().has_value());

    auto* corruptedShadow = const_cast<Render::Mesh3DSpotLightShadow*>(
        &*scene->mesh3DLighting()->spotLightShadow());
    corruptedShadow->nearPlaneMeters = spotLights[0].influenceRadius;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidMesh3DLighting);
    EXPECT_EQ(device->statistics().submitted, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().submitted, 1U);
}

TEST(NullRenderDeviceTest, RejectsAnyCrossPacketSpriteTextureBeforeConsumingFrameOrStatistics)
{
    u32 firstReleaseCount = 0;
    u32 secondReleaseCount = 0;
    Render::RenderFramePacket firstPacket;
    Render::RenderFramePacket secondPacket;
    ASSERT_TRUE(firstPacket.beginFrame(0));
    ASSERT_TRUE(secondPacket.beginFrame(0));
    const Render::FrameResourceRef firstTexture = internTexture(firstPacket, 11, firstReleaseCount);
    const Render::FrameResourceRef secondTexture = internTexture(secondPacket, 22, secondReleaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{.spriteCapacity = 2});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = twoSpriteScene(builder, firstTexture, secondTexture);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = firstPacket.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().skippedSuspendedSurfaceFrames, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().submitted, 1U);
}

TEST(NullRenderDeviceTest, RejectsCrossPacketSpriteNormalTextureBeforeConsumingFrameOrStatistics)
{
    u32 firstReleaseCount = 0;
    u32 secondReleaseCount = 0;
    Render::RenderFramePacket firstPacket;
    Render::RenderFramePacket secondPacket;
    ASSERT_TRUE(firstPacket.beginFrame(0));
    ASSERT_TRUE(secondPacket.beginFrame(0));
    const Render::FrameResourceRef texture = internTexture(firstPacket, 11, firstReleaseCount);
    const Render::FrameResourceRef normalTexture = internTexture(secondPacket, 22, secondReleaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{.spriteCapacity = 1});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneSpriteScene(builder, texture, normalTexture);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = firstPacket.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
}

TEST(NullRenderDeviceTest, RejectsStaleSpriteNormalTextureBeforeConsumingFrameOrStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const Render::FrameResourceRef staleNormalTexture = internTexture(packet, 22, releaseCount);
    ASSERT_TRUE(packet.beginFrame(1));
    const Render::FrameResourceRef texture = internTexture(packet, 11, releaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{.spriteCapacity = 1});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneSpriteScene(builder, texture, staleNormalTexture);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = packet.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
}

TEST(NullRenderDeviceTest, RejectsWrongKindSpriteNormalTextureBeforeConsumingFrameOrStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const Render::FrameResourceRef texture = internTexture(packet, 11, releaseCount);
    const Render::FrameResourceRef wrongNormalTexture = internResource(
        packet, Render::FrameResourceKind::Mesh3DMaterial, 22, releaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{.spriteCapacity = 1});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneSpriteScene(builder, texture, wrongNormalTexture);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = packet.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
}

TEST(NullRenderDeviceTest, RejectsOutOfRangeSpriteNormalTextureOnSuspendedFrameBeforeStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const Render::FrameResourceRef texture = internTexture(packet, 11, releaseCount);
    constexpr u64 OversizedBindingKey =
        static_cast<u64>((std::numeric_limits<u32>::max)()) + 1U;
    const Render::FrameResourceRef normalTexture =
        internTexture(packet, OversizedBindingKey, releaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{.spriteCapacity = 1});
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneSpriteScene(builder, texture, normalTexture);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    const Render::RenderSurfaceState suspended = suspendedSurface();
    auto device = createDevice(Render::RenderDeviceCreateParams{
        .initialPrimaryWindowSurface = suspended,
    });
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWindowSurface = suspended,
        .resources = packet.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().skippedSuspendedSurfaceFrames, 0U);
}

TEST(NullRenderDeviceTest, RejectsCrossPacketMeshResourcesBeforeConsumingFrameOrStatistics)
{
    u32 firstReleaseCount = 0;
    u32 secondReleaseCount = 0;
    Render::RenderFramePacket firstPacket;
    Render::RenderFramePacket secondPacket;
    ASSERT_TRUE(firstPacket.beginFrame(0));
    ASSERT_TRUE(secondPacket.beginFrame(0));
    const Render::FrameResourceRef mesh = internResource(
        firstPacket, Render::FrameResourceKind::Mesh3DGeometry, 11, firstReleaseCount);
    const Render::FrameResourceRef material = internResource(
        secondPacket, Render::FrameResourceKind::Mesh3DMaterial, 22, secondReleaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
        .mesh3DItemCapacity = 1,
        .mesh3DBatchCapacity = 1,
    });
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneMeshScene(builder, mesh, material);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = firstPacket.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsWrongKindMeshResourcesBeforeConsumingFrameOrStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const Render::FrameResourceRef wrongMesh = internResource(
        packet, Render::FrameResourceKind::Mesh3DMaterial, 11, releaseCount);
    const Render::FrameResourceRef wrongMaterial = internResource(
        packet, Render::FrameResourceKind::Mesh3DGeometry, 22, releaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
        .mesh3DItemCapacity = 1,
        .mesh3DBatchCapacity = 1,
    });
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneMeshScene(builder, wrongMesh, wrongMaterial);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = packet.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsStaleMeshResourcesBeforeConsumingFrameOrStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const Render::FrameResourceRef mesh = internResource(
        packet, Render::FrameResourceKind::Mesh3DGeometry, 11, releaseCount);
    const Render::FrameResourceRef material = internResource(
        packet, Render::FrameResourceKind::Mesh3DMaterial, 22, releaseCount);
    const Render::FrameResourceTableView staleResources = packet.resourceTableView();

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
        .mesh3DItemCapacity = 1,
        .mesh3DBatchCapacity = 1,
    });
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneMeshScene(builder, mesh, material);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;
    ASSERT_TRUE(packet.abandon().has_value());
    EXPECT_EQ(releaseCount, 2U);

    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .resources = staleResources,
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsOutOfRangeMeshResourcesOnSuspendedFrameBeforeStatistics)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    constexpr u64 OversizedBindingKey =
        static_cast<u64>((std::numeric_limits<u32>::max)()) + 1U;
    const Render::FrameResourceRef mesh = internResource(
        packet, Render::FrameResourceKind::Mesh3DGeometry, OversizedBindingKey, releaseCount);
    const Render::FrameResourceRef material = internResource(
        packet, Render::FrameResourceKind::Mesh3DMaterial, 22, releaseCount);

    auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
        .mesh3DItemCapacity = 1,
        .mesh3DBatchCapacity = 1,
    });
    ASSERT_TRUE(builderResult.has_value()) << builderResult.error().message;
    Render::RenderSceneBuilder builder = std::move(*builderResult);
    auto scene = oneMeshScene(builder, mesh, material);
    ASSERT_TRUE(scene.has_value()) << scene.error().message;

    auto suspended = suspendedSurface();
    auto device = createDevice(Render::RenderDeviceCreateParams{
        .initialPrimaryWindowSurface = suspended,
    });
    ASSERT_NE(device, nullptr);
    auto invalid = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWindowSurface = suspended,
        .resources = packet.resourceTableView(),
        .primaryWorldScene = *scene,
    });
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().skippedSuspendedSurfaceFrames, 0U);

    auto skipped = device->submitFrame(Render::RenderFrame{
        .frameIndex = 0,
        .primaryWindowSurface = suspended,
    });
    ASSERT_TRUE(skipped.has_value());
    EXPECT_EQ(skipped->kind, Render::RenderFrameSubmissionKind::SkippedSuspendedSurface);
}

TEST(NullRenderDeviceTest, SkinnedSubmissionRequiresMatchingBoundSkeletonAndResourceKind)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    std::array<float, 36> vertices{
        0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0,
        1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 0,
        0, 1, 0, 0, 0, 1, 1, 0, 0, 1, 0, 1,
    };
    std::array<u16, 12> jointIndices{};
    const std::array<u16, 12> jointWeights{
        65535, 0, 0, 0,
        65535, 0, 0, 0,
        65535, 0, 0, 0,
    };
    const std::array<u32, 3> indices{0, 1, 2};
    auto skinnedGpu = device->createSkinnedMesh(Render::SkinnedMeshUploadDesc{
        .vertexCount = 3,
        .indexCount = 3,
        .jointCount = 1,
        .vertices = vertices,
        .jointIndices = jointIndices,
        .jointWeights = jointWeights,
        .indices = indices,
    });
    ASSERT_TRUE(skinnedGpu.has_value()) << (skinnedGpu ? "" : skinnedGpu.error().message);
    auto staticGpu = device->createStaticMesh(Render::StaticMeshUploadDesc{
        .vertexCount = 3,
        .indexCount = 3,
        .vertices = vertices,
        .indices = indices,
    });
    ASSERT_TRUE(staticGpu.has_value()) << (staticGpu ? "" : staticGpu.error().message);
    constexpr u64 StaticMeshBytes = sizeof(vertices) + sizeof(indices);
    constexpr u64 SkinBytes = 3U * (4U * sizeof(u8) + 4U * sizeof(float));
    EXPECT_EQ(device->statistics().liveMeshBytes, 2U * StaticMeshBytes + SkinBytes);
    EXPECT_EQ(device->statistics().peakTrackedPayloadBytes, 2U * StaticMeshBytes + SkinBytes);

    ASSERT_TRUE(device->setMesh3DBinding(7U, *skinnedGpu));
    ASSERT_TRUE(device->setMesh3DBinding(8U, *staticGpu));

    constexpr std::array<float, Render::SkinnedMesh3DPaletteFloatsPerJoint> IdentityPalette{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
    };
    const auto submitWith = [&](Render::FrameResourceKind meshKind,
                                u32 meshKey,
                                std::span<const float> palette,
                                u64 frameIndex)
        -> Core::Result<Render::RenderFrameSubmission> {
        u32 releaseCount = 0;
        Render::RenderFramePacket packet;
        EXPECT_TRUE(packet.beginFrame(frameIndex));
        const Render::FrameResourceRef mesh =
            internResource(packet, meshKind, meshKey, releaseCount);
        const Render::FrameResourceRef material = internResource(
            packet, Render::FrameResourceKind::Mesh3DMaterial, 22, releaseCount);
        auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
            .mesh3DItemCapacity = 1,
            .mesh3DBatchCapacity = 1,
            .skinnedMesh3DItemCapacity = 1,
        });
        EXPECT_TRUE(builderResult.has_value());
        if (!builderResult)
        {
            return Core::failure(std::move(builderResult.error()));
        }
        Render::RenderSceneBuilder builder = std::move(*builderResult);
        auto scene = oneSkinnedMeshScene(builder, mesh, material, palette);
        EXPECT_TRUE(scene.has_value());
        if (!scene)
        {
            return Core::failure(std::move(scene.error()));
        }
        return device->submitFrame(Render::RenderFrame{
            .frameIndex = frameIndex,
            .resources = packet.resourceTableView(),
            .primaryWorldScene = *scene,
        });
    };

    auto wrongKind = submitWith(
        Render::FrameResourceKind::Mesh3DGeometry, 7U, IdentityPalette, 0U);
    ASSERT_FALSE(wrongKind.has_value());
    EXPECT_EQ(wrongKind.error().code, Render::RenderErrorCode::InvalidFrameResource);

    auto staticBinding = submitWith(
        Render::FrameResourceKind::SkinnedMesh3DGeometry, 8U, IdentityPalette, 0U);
    ASSERT_FALSE(staticBinding.has_value());
    EXPECT_EQ(staticBinding.error().code, Render::RenderErrorCode::InvalidFrameResource);

    std::array<float, 2U * Render::SkinnedMesh3DPaletteFloatsPerJoint> twoJointPalette{};
    auto mismatchedPalette = submitWith(
        Render::FrameResourceKind::SkinnedMesh3DGeometry, 7U, twoJointPalette, 0U);
    ASSERT_FALSE(mismatchedPalette.has_value());
    EXPECT_EQ(mismatchedPalette.error().code, Render::RenderErrorCode::InvalidFrameResource);

    auto accepted = submitWith(
        Render::FrameResourceKind::SkinnedMesh3DGeometry, 7U, IdentityPalette, 0U);
    ASSERT_TRUE(accepted.has_value()) << (accepted ? "" : accepted.error().message);
    ASSERT_TRUE(device->present());
    ASSERT_TRUE(device->destroyGpuMesh(*skinnedGpu));
    EXPECT_EQ(device->statistics().liveMeshBytes, StaticMeshBytes);
    auto replacement = device->createStaticMesh(Render::StaticMeshUploadDesc{
        .vertexCount = 3, .indexCount = 3, .vertices = vertices, .indices = indices});
    ASSERT_TRUE(replacement);
    EXPECT_EQ(replacement->index, skinnedGpu->index);
    EXPECT_NE(replacement->generation, skinnedGpu->generation);
    EXPECT_FALSE(device->destroyGpuMesh(*skinnedGpu));
    EXPECT_EQ(device->statistics().liveMeshBytes, 2U * StaticMeshBytes);
    ASSERT_TRUE(device->destroyGpuMesh(*replacement));
    ASSERT_TRUE(device->destroyGpuMesh(*staticGpu));
    EXPECT_EQ(device->statistics().trackedPayloadBytes(), 0U);
    EXPECT_EQ(device->statistics().peakTrackedPayloadBytes, 2U * StaticMeshBytes + SkinBytes);
}

TEST(NullRenderDeviceTest, RunsThreeHundredFramesWithoutGpuResources)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto builderResult = Render::UIDisplayListBuilder::Create({
        .commandCount = 1,
        .clipCount = 0,
        .batchCount = 1,
    });
    ASSERT_TRUE(builderResult.has_value());
    auto builder = std::move(*builderResult);
    const Render::UIDrawCommand* fixedCommandStorage = nullptr;

    constexpr u64 frameCount = 300;
    for (u64 frameIndex = 0; frameIndex < frameCount; ++frameIndex)
    {
        ASSERT_TRUE(builder.beginFrame().has_value());
        ASSERT_TRUE(builder
                        .addSolidQuad({
                            .paintOrdinal = 0,
                            .bounds = {0, 0, 64, 64},
                            .color = {.red = 20, .green = 40, .blue = 80, .alpha = 255},
                        })
                        .has_value());
        auto displayList = builder.commit();
        ASSERT_TRUE(displayList.has_value());
        ASSERT_EQ(displayList->commands().size(), 1U);
        if (fixedCommandStorage == nullptr)
        {
            fixedCommandStorage = displayList->commands().data();
        }
        EXPECT_EQ(displayList->commands().data(), fixedCommandStorage);

        ASSERT_TRUE(device
                        ->submitFrame(Render::RenderFrame{
                            .frameIndex = frameIndex,
                            .interpolation = 0.5,
                            .primaryWindowSurface = std::nullopt,
                            .primaryWindowUIDisplayList = *displayList,
                        })
                        .has_value());
        ASSERT_TRUE(device->present().has_value());
    }

    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.submitted, frameCount);
    EXPECT_EQ(statistics.presented, frameCount);
    EXPECT_EQ(statistics.liveResources, 0U);
    EXPECT_EQ(builder.statistics().committedBuildCount, frameCount);
}

TEST(NullRenderDeviceTest, SuspendedWindowSurfaceSkipsSubmissionButKeepsEngineFrameSequence)
{
    auto suspended = suspendedSurface();
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = suspended});
    ASSERT_NE(device, nullptr);

    constexpr u64 suspendedFrameCount = 300;
    for (u64 frameIndex = 0; frameIndex < suspendedFrameCount; ++frameIndex)
    {
        suspended.sourceMetricsRevision = frameIndex + 1;
        auto skipped = device->submitFrame(Render::RenderFrame{
            .frameIndex = frameIndex,
            .primaryWindowSurface = suspended,
        });
        ASSERT_TRUE(skipped.has_value());
        EXPECT_EQ(skipped->kind, Render::RenderFrameSubmissionKind::SkippedSuspendedSurface);
        EXPECT_FALSE(skipped->requiresPresent());
    }

    auto active = suspended;
    active.framebufferExtent = {640, 480};
    active.sourceMetricsRevision = suspendedFrameCount + 1;
    active.surfaceRevision = 2;
    active.availability = Render::RenderSurfaceAvailability::Active;
    auto submitted = device->submitFrame(Render::RenderFrame{
        .frameIndex = suspendedFrameCount,
        .primaryWindowSurface = active,
    });
    ASSERT_TRUE(submitted.has_value());
    EXPECT_EQ(submitted->submissionIndex, 0U);
    ASSERT_TRUE(device->present().has_value());

    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.submitted, 1U);
    EXPECT_EQ(statistics.presented, 1U);
    EXPECT_EQ(statistics.skippedSuspendedSurfaceFrames, suspendedFrameCount);
}

TEST(NullRenderDeviceTest, RejectsWindowSurfaceCompositionPresenceChanges)
{
    const auto initial = activeSurface();
    auto surfaceDevice = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(surfaceDevice, nullptr);

    auto missingSurface = surfaceDevice->submitFrame(Render::RenderFrame{.frameIndex = 0});
    ASSERT_FALSE(missingSurface.has_value());
    EXPECT_EQ(missingSurface.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    auto recoveredSurface =
        surfaceDevice->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial});
    ASSERT_TRUE(recoveredSurface.has_value());
    ASSERT_TRUE(surfaceDevice->present().has_value());

    auto surfaceFreeDevice = createDevice();
    ASSERT_NE(surfaceFreeDevice, nullptr);
    auto unexpectedSurface =
        surfaceFreeDevice->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial});
    ASSERT_FALSE(unexpectedSurface.has_value());
    EXPECT_EQ(unexpectedSurface.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    ASSERT_TRUE(surfaceFreeDevice->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(surfaceFreeDevice->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsWindowSurfaceIdentityChangesWithoutConsumingTheFrame)
{
    const auto initial = activeSurface();
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);

    auto changedIdentity = initial;
    changedIdentity.surface.generation = 2;
    auto invalid = device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = changedIdentity});
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsWindowSurfaceRevisionRollbackWithoutMutatingCommittedState)
{
    auto initial = activeSurface();
    initial.sourceMetricsRevision = 4;
    initial.surfaceRevision = 4;
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);

    auto sourceRevisionRollback = initial;
    sourceRevisionRollback.sourceMetricsRevision = 3;
    auto invalidSourceRevision =
        device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = sourceRevisionRollback});
    ASSERT_FALSE(invalidSourceRevision.has_value());
    EXPECT_EQ(invalidSourceRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    auto surfaceRevisionRollback = initial;
    surfaceRevisionRollback.surfaceRevision = 3;
    auto invalidSurfaceRevision =
        device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = surfaceRevisionRollback});
    ASSERT_FALSE(invalidSurfaceRevision.has_value());
    EXPECT_EQ(invalidSurfaceRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

// Android destroys its ANativeWindow on background and returns a different one on
// resume. Before ADR 0034 that terminated the whole run; now it is an ordinary surface
// event that rebuilds the backbuffer while every device resource and AssetLease stays
// alive. Counted per published change so a rebind cannot be silently skipped or applied
// twice.
TEST(NullRenderDeviceTest, AcceptsNativeBindingRebindAndCountsItOncePerChange)
{
    auto initial = activeSurface();
    initial.sourceMetricsRevision = 4;
    initial.surfaceRevision = 4;
    initial.nativeBindingRevision = 1;
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);
    ASSERT_EQ(device->statistics().nativeSurfaceRebinds, 0U);

    // An ordinary frame on the same binding rebinds nothing.
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().nativeSurfaceRebinds, 0U);

    // Resume with a new native window. The extent is deliberately unchanged: a
    // same-size resume is the case a geometry-only check would miss.
    auto rebound = initial;
    rebound.nativeBindingRevision = 2;
    rebound.surfaceRevision = 5;
    rebound.sourceMetricsRevision = 5;
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 1, .primaryWindowSurface = rebound}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().nativeSurfaceRebinds, 1U);

    // The latch is consumed: a further frame on the same binding does not rebind again.
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 2, .primaryWindowSurface = rebound}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().nativeSurfaceRebinds, 1U)
        << "a rebind was applied again without a new native binding revision";
}

// The rebind must arrive with a new surfaceRevision, or a backend would learn that the
// window changed in one frame and the geometry to reset to in another.
TEST(NullRenderDeviceTest, RejectsNativeBindingChangeWithoutANewSurfaceRevision)
{
    auto initial = activeSurface();
    initial.sourceMetricsRevision = 4;
    initial.surfaceRevision = 4;
    initial.nativeBindingRevision = 1;
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);

    auto reboundWithoutRevision = initial;
    reboundWithoutRevision.nativeBindingRevision = 2;
    reboundWithoutRevision.sourceMetricsRevision = 5;
    auto missingSurfaceRevision = device->submitFrame(
        Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = reboundWithoutRevision});
    ASSERT_FALSE(missingSurfaceRevision.has_value());
    EXPECT_EQ(missingSurfaceRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    // A rebind is a surface fact change, so it also needs new source metrics.
    auto reboundWithoutMetrics = initial;
    reboundWithoutMetrics.nativeBindingRevision = 2;
    reboundWithoutMetrics.surfaceRevision = 5;
    auto missingMetrics =
        device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = reboundWithoutMetrics});
    ASSERT_FALSE(missingMetrics.has_value());
    EXPECT_EQ(missingMetrics.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    // Rolling the binding backward is refused like any other revision rollback.
    auto rolledBack = initial;
    rolledBack.nativeBindingRevision = 0;
    auto invalidZero = device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = rolledBack});
    ASSERT_FALSE(invalidZero.has_value());
    EXPECT_EQ(invalidZero.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    // None of the refusals mutated committed state, so the original binding still works
    // and no rebind was counted.
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = initial}).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().nativeSurfaceRebinds, 0U);
}

TEST(NullRenderDeviceTest, RequiresSurfaceRevisionToMatchCommittedFactChanges)
{
    const auto initial = activeSurface();
    auto device = createDevice(Render::RenderDeviceCreateParams{.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);

    auto changedFactsWithoutRevision = initial;
    changedFactsWithoutRevision.framebufferExtent = {800, 600};
    changedFactsWithoutRevision.sourceMetricsRevision = 2;
    auto missingRevision =
        device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = changedFactsWithoutRevision});
    ASSERT_FALSE(missingRevision.has_value());
    EXPECT_EQ(missingRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    auto changedFactsWithoutNewMetrics = changedFactsWithoutRevision;
    changedFactsWithoutNewMetrics.sourceMetricsRevision = initial.sourceMetricsRevision;
    changedFactsWithoutNewMetrics.surfaceRevision = 2;
    auto staleMetrics = device->submitFrame(
        Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = changedFactsWithoutNewMetrics});
    ASSERT_FALSE(staleMetrics.has_value());
    EXPECT_EQ(staleMetrics.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    auto changedFactsWithSkippedRevision = changedFactsWithoutRevision;
    changedFactsWithSkippedRevision.surfaceRevision = 3;
    auto skippedRevision = device->submitFrame(
        Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = changedFactsWithSkippedRevision});
    ASSERT_FALSE(skippedRevision.has_value());
    EXPECT_EQ(skippedRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    auto changedFacts = changedFactsWithoutRevision;
    changedFacts.surfaceRevision = 2;
    ASSERT_TRUE(
        device->submitFrame(Render::RenderFrame{.frameIndex = 0, .primaryWindowSurface = changedFacts}).has_value());
    ASSERT_TRUE(device->present().has_value());

    auto changedRevisionWithoutFacts = changedFacts;
    changedRevisionWithoutFacts.sourceMetricsRevision = 3;
    changedRevisionWithoutFacts.surfaceRevision = 3;
    auto spuriousRevision =
        device->submitFrame(Render::RenderFrame{.frameIndex = 1, .primaryWindowSurface = changedRevisionWithoutFacts});
    ASSERT_FALSE(spuriousRevision.has_value());
    EXPECT_EQ(spuriousRevision.error().code, Render::RenderErrorCode::InvalidSurfaceState);

    changedFacts.sourceMetricsRevision = 3;
    ASSERT_TRUE(
        device->submitFrame(Render::RenderFrame{.frameIndex = 1, .primaryWindowSurface = changedFacts}).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDeviceTest, RejectsWorkAfterIdempotentShutdown)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    device->shutdown();
    device->shutdown();

    auto submitResult = device->submitFrame(Render::RenderFrame{});
    ASSERT_FALSE(submitResult.has_value());
    EXPECT_EQ(submitResult.error().code, Render::RenderErrorCode::DeviceStopped);

    auto presentResult = device->present();
    ASSERT_FALSE(presentResult.has_value());
    EXPECT_EQ(presentResult.error().code, Render::RenderErrorCode::DeviceStopped);

    EXPECT_EQ(device->statistics().liveResources, 0U);
}

namespace {

[[nodiscard]] Render::RenderTextureDesc hdrColorTarget() noexcept
{
    return Render::RenderTextureDesc{
        .width = 640,
        .height = 480,
        .format = Render::RenderTextureFormat::Rgba16Float,
        .usage = Render::RenderTextureUsage::ColorAttachment |
                 Render::RenderTextureUsage::Sampled,
        .mipCount = 1,
        .sampleCount = 1,
    };
}

[[nodiscard]] Render::RenderTextureDesc depthTarget() noexcept
{
    return Render::RenderTextureDesc{
        .width = 640,
        .height = 480,
        .format = Render::RenderTextureFormat::Depth32Float,
        .usage = Render::RenderTextureUsage::DepthStencilAttachment |
                 Render::RenderTextureUsage::Sampled,
        .mipCount = 1,
        .sampleCount = 1,
    };
}

[[nodiscard]] Render::RenderTextureDesc bloomTarget() noexcept
{
    auto desc = hdrColorTarget();
    desc.width /= 2;
    desc.height /= 2;
    desc.mipCount = 3;
    return desc;
}

[[nodiscard]] Core::Result<Render::RenderSceneView> cameraOnlyScene(Render::RenderSceneBuilder& builder)
{
    if (auto status = builder.beginFrame({.primarySurfaceAspectRatio = 4.0F / 3.0F}); !status)
        return Core::failure(std::move(status.error()));
    if (auto status = builder.writer().setPerspectiveCamera({.stableCameraKey = 1}); !status)
        return Core::failure(std::move(status.error()));
    return builder.commit();
}

} // namespace

// A default RenderFrame carries a default-constructed chain, so the overwhelmingly
// common case must stay free: no render textures, no planned passes, no rejection.
TEST(NullRenderDevicePostProcessTest, AFrameWithoutPostProcessPlansNothing)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
    ASSERT_TRUE(device->present().has_value());

    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.postProcessChainsExecuted, 0U);
    EXPECT_EQ(statistics.postProcessPassesPlanned, 0U);
    EXPECT_EQ(statistics.liveRenderTextures, 0U);
}

TEST(NullRenderDevicePostProcessTest, CreatesBindsAndDestroysRenderTextures)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    EXPECT_TRUE(target->hasValue());
    EXPECT_EQ(device->statistics().liveRenderTextures, 1U);

    // Key 0 is reserved for the primary surface and can never name a target.
    auto reservedKey = device->setRenderTextureBinding(0, *target);
    ASSERT_FALSE(reservedKey.has_value());
    EXPECT_EQ(reservedKey.error().code, Render::RenderErrorCode::InvalidRenderTexture);

    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());
    ASSERT_TRUE(device->clearRenderTextureBinding(1).has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());

    ASSERT_TRUE(device->destroyRenderTexture(*target).has_value());
    EXPECT_EQ(device->statistics().liveRenderTextures, 0U);

    // The handle is stale now, so destroying it twice is rejected rather than
    // silently accepted.
    auto doubleDestroy = device->destroyRenderTexture(*target);
    ASSERT_FALSE(doubleDestroy.has_value());
    EXPECT_EQ(doubleDestroy.error().code, Render::RenderErrorCode::RenderTextureNotFound);
}

TEST(NullRenderDevicePostProcessTest, RejectsInvalidRenderTextureDescriptions)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    Render::RenderTextureDesc zeroExtent = hdrColorTarget();
    zeroExtent.width = 0;
    EXPECT_FALSE(device->createRenderTexture(zeroExtent).has_value());

    Render::RenderTextureDesc noUsage = hdrColorTarget();
    noUsage.usage = Render::RenderTextureUsage::None;
    EXPECT_FALSE(device->createRenderTexture(noUsage).has_value());

    EXPECT_EQ(device->statistics().liveRenderTextures, 0U);
}

TEST(NullRenderDevicePostProcessTest, RejectsAnOffscreenDepthClearWithoutDepthBinding)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto color = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(color.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *color).has_value());

    const std::array<Render::RenderOffscreenPassView, 1> passes{
        Render::RenderOffscreenPassView{.stablePassKey = 7,
                                       .colorTargetBindingKey = 1}};
    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.offscreenPasses = passes;

    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidOffscreenPass);
    EXPECT_EQ(device->statistics().submitted, 0U);

    // Turning the clear off makes an offscreen color-only pass legal and the same
    // frame index remains available after the validation failure.
    auto noDepthClear = passes;
    noDepthClear[0].clearDepth = false;
    frame.postProcess.offscreenPasses = noDepthClear;
    ASSERT_TRUE(device->submitFrame(frame).has_value());
    ASSERT_TRUE(device->present().has_value());
}

TEST(NullRenderDevicePostProcessTest, EnforcesRenderTextureRolesAndSampling)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    Render::RenderTextureDesc colorOnly = hdrColorTarget();
    colorOnly.usage = Render::RenderTextureUsage::ColorAttachment;
    auto target = device->createRenderTexture(colorOnly);
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());

    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.sceneColorTargetBindingKey = 1;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);

    Render::RenderTextureDesc depth = depthTarget();
    auto depthHandle = device->createRenderTexture(depth);
    ASSERT_TRUE(depthHandle.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(2, *depthHandle).has_value());
    frame.postProcess.sceneColorTargetBindingKey = 2;
    rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);

    Render::RenderTextureDesc multisampled = hdrColorTarget();
    multisampled.sampleCount = 4;
    auto msaaHandle = device->createRenderTexture(multisampled);
    ASSERT_TRUE(msaaHandle.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(3, *msaaHandle).has_value());
    frame.postProcess.sceneColorTargetBindingKey = 3;
    rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
}

TEST(NullRenderDevicePostProcessTest, RejectsActualRenderTextureAliases)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(2, *target).has_value());

    const std::array<Render::RenderPostProcessStep, 1> steps{
        Render::RenderPostProcessStep{.kind = Render::RenderPostProcessStepKind::Copy,
                                      .sourceBindingKey = 1,
                                      .destinationBindingKey = 2}};
    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.customSteps = steps;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
    EXPECT_EQ(device->statistics().submitted, 0U);
}

TEST(NullRenderDevicePostProcessTest, RequiresLivePostProcessProgramBeforeConsumingFrame)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());
    auto destination = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(destination.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(2, *destination).has_value());
    const std::array<Render::RenderPostProcessStep, 1> steps{
        Render::RenderPostProcessStep{.kind = Render::RenderPostProcessStepKind::CustomShader,
                                      .sourceBindingKey = 1,
                                      .destinationBindingKey = 2,
                                      .shaderBindingKey = 42}};
    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.customSteps = steps;

    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::ShaderNotFound);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().postProcessChainsExecuted, 0U);

    constexpr std::array bytes{std::byte{0x01}};
    const std::array binaries{Render::GpuShaderBinary{
        .profile = Render::GpuShaderBinaryProfile::Glsl330, .bytes = bytes}};
    auto spriteShader = device->createShader({.shaderKind = Render::GpuShaderKind::Sprite2D, .binaries = binaries});
    ASSERT_TRUE(spriteShader);
    ASSERT_TRUE(device->setShaderBinding(42, *spriteShader));
    rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::ShaderNotFound);
    EXPECT_EQ(device->statistics().submitted, 0U);

    auto postShader = device->createShader({.shaderKind = Render::GpuShaderKind::PostProcess, .binaries = binaries});
    ASSERT_TRUE(postShader);
    ASSERT_TRUE(device->setShaderBinding(42, *postShader));
    ASSERT_TRUE(device->submitFrame(frame));
    ASSERT_TRUE(device->present());
    EXPECT_EQ(device->statistics().postProcessChainsExecuted, 1U);
    EXPECT_EQ(device->statistics().postProcessPassesPlanned, 2U);
    ASSERT_TRUE(device->destroyShader(*postShader));
    frame.frameIndex = 1;
    rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::ShaderNotFound);
    EXPECT_EQ(device->statistics().submitted, 1U);
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 1}));
}

TEST(NullRenderDevicePostProcessTest, CopyToOffscreenEndsWithPrimarySurfaceOutputTransform)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());
    auto source = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(source.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(2, *source).has_value());
    const std::array<Render::RenderPostProcessStep, 1> steps{
        Render::RenderPostProcessStep{.kind = Render::RenderPostProcessStepKind::Copy,
                                      .sourceBindingKey = 2,
                                      .destinationBindingKey = 1}};
    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.customSteps = steps;
    ASSERT_TRUE(device->submitFrame(frame).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().postProcessChainsExecuted, 1U);
    EXPECT_EQ(device->statistics().postProcessPassesPlanned, 2U);
}

// This is the defect the slice exists to close: a chain naming a key nobody bound
// used to be accepted and then do nothing. It must fail on the first frame.
TEST(NullRenderDevicePostProcessTest, RejectsAChainReferencingAnUnboundKey)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.sceneColorTargetBindingKey = 7;

    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::RenderTextureNotFound);

    // Rejection must not consume the frame index or leave a frame open, so the same
    // index can be resubmitted once the caller fixes its bindings.
    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.submitted, 0U);
    EXPECT_EQ(statistics.postProcessChainsExecuted, 0U);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(7, *target).has_value());
    ASSERT_TRUE(device->submitFrame(frame).has_value());
    ASSERT_TRUE(device->present().has_value());
    EXPECT_EQ(device->statistics().postProcessChainsExecuted, 1U);
}

// Destroying a target drops its bindings, so a chain still naming that key is
// rejected instead of resolving through a stale slot.
TEST(NullRenderDevicePostProcessTest, DestroyingATargetInvalidatesItsBinding)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(3, *target).has_value());
    ASSERT_TRUE(device->destroyRenderTexture(*target).has_value());
    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.sceneColorTargetBindingKey = 3;

    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::RenderTextureNotFound);
}

// The Null device is the first real consumer of this contract: it must plan the
// extension passes and drive the shared reference math, not merely accept the chain.
TEST(NullRenderDevicePostProcessTest, ExecutesAnHdrChainAndCountsItsPasses)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto sceneColor = device->createRenderTexture(hdrColorTarget());
    auto ping = device->createRenderTexture(bloomTarget());
    auto pong = device->createRenderTexture(bloomTarget());
    auto depth = device->createRenderTexture(depthTarget());
    ASSERT_TRUE(sceneColor.has_value());
    ASSERT_TRUE(ping.has_value());
    ASSERT_TRUE(pong.has_value());
    ASSERT_TRUE(depth.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *sceneColor).has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(2, *ping).has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(3, *pong).has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(4, *depth).has_value());
    EXPECT_EQ(device->statistics().liveRenderTextures, 4U);

    auto builder = Render::RenderSceneBuilder::Create({});
    ASSERT_TRUE(builder);
    auto scene = cameraOnlyScene(*builder);
    ASSERT_TRUE(scene);
    Render::RenderFrame frame{.frameIndex = 0, .primaryWorldScene = *scene};
    frame.postProcess.sceneColorTargetBindingKey = 1;
    frame.postProcess.sceneDepthTargetBindingKey = 4;
    frame.postProcess.bloomDownsampleTargetBindingKey = 2;
    frame.postProcess.bloomUpsampleTargetBindingKey = 3;
    frame.postProcess.fog.enabled = true;
    frame.postProcess.bloom.enabled = true;
    frame.postProcess.bloom.mipCount = 3;
    frame.postProcess.toneMapping.operation = Render::ToneMappingOperator::AcesFitted;

    ASSERT_TRUE(device->submitFrame(frame).has_value());
    ASSERT_TRUE(device->present().has_value());

    const auto statistics = device->statistics();
    EXPECT_EQ(statistics.postProcessChainsExecuted, 1U);
    // fog + prefilter + 2 downsample + blur + 2 upsample + bloom composite + tone mapping.
    EXPECT_EQ(statistics.postProcessPassesPlanned, 9U);
    EXPECT_EQ(statistics.submitted, 1U);
}

// An invalid chain is refused by the device, not silently clamped, and leaves no
// partial frame state behind.
TEST(NullRenderDevicePostProcessTest, RejectsAnInvalidChainWithoutConsumingTheFrame)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto sceneColor = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(sceneColor.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *sceneColor).has_value());

    Render::RenderFrame frame{.frameIndex = 0};
    frame.postProcess.sceneColorTargetBindingKey = 1;
    // Bloom without ping/pong cannot be executed.
    frame.postProcess.bloom.enabled = true;

    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
    EXPECT_EQ(device->statistics().submitted, 0U);

    // The frame index was not consumed, so index 0 is still the expected next frame.
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.frameIndex = 0}).has_value());
}

TEST(NullRenderDevicePostProcessTest, RejectsBloomWithWrongExtentOrInsufficientMips)
{
    for (bool wrongExtent : {false, true})
    {
        SCOPED_TRACE(wrongExtent);
        auto device = createDevice();
        ASSERT_NE(device, nullptr);
        auto color = device->createRenderTexture(hdrColorTarget());
        auto down = device->createRenderTexture(bloomTarget());
        auto invalidDesc = bloomTarget();
        if (wrongExtent) ++invalidDesc.width;
        else --invalidDesc.mipCount;
        auto up = device->createRenderTexture(invalidDesc);
        ASSERT_TRUE(color);
        ASSERT_TRUE(down);
        ASSERT_TRUE(up);
        ASSERT_TRUE(device->setRenderTextureBinding(1, *color));
        ASSERT_TRUE(device->setRenderTextureBinding(2, *down));
        ASSERT_TRUE(device->setRenderTextureBinding(3, *up));
        Render::RenderFrame frame{};
        frame.postProcess.sceneColorTargetBindingKey = 1;
        frame.postProcess.bloomDownsampleTargetBindingKey = 2;
        frame.postProcess.bloomUpsampleTargetBindingKey = 3;
        frame.postProcess.bloom = {.enabled = true, .mipCount = 3};
        auto rejected = device->submitFrame(frame);
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
        EXPECT_EQ(device->statistics().submitted, 0U);
        ASSERT_TRUE(device->submitFrame(Render::RenderFrame{}));
    }
}

TEST(NullRenderDevicePostProcessTest, ValidatesAttachmentExtentSamplesAndMipBeforeFrameCommit)
{
    for (u8 variant = 0; variant < 3; ++variant)
    {
        SCOPED_TRACE(variant);
        auto device = createDevice();
        ASSERT_NE(device, nullptr);
        auto color = device->createRenderTexture(hdrColorTarget());
        auto depthDesc = depthTarget();
        if (variant == 0) depthDesc.width /= 2;
        if (variant == 1) depthDesc.sampleCount = 4;
        auto depth = device->createRenderTexture(depthDesc);
        ASSERT_TRUE(color);
        ASSERT_TRUE(depth);
        ASSERT_TRUE(device->setRenderTextureBinding(1, *color));
        ASSERT_TRUE(device->setRenderTextureBinding(2, *depth));
        std::array passes{Render::RenderOffscreenPassView{
            .stablePassKey = 1, .colorTargetBindingKey = 1, .depthTargetBindingKey = 2}};
        if (variant == 2) passes[0].colorMipLevel = 1;
        Render::RenderFrame frame{};
        frame.postProcess.offscreenPasses = passes;
        auto rejected = device->submitFrame(frame);
        ASSERT_FALSE(rejected);
        EXPECT_EQ(rejected.error().code, variant == 2
            ? Render::RenderErrorCode::InvalidPostProcessChain : Render::RenderErrorCode::InvalidOffscreenPass);
        ASSERT_TRUE(device->submitFrame(Render::RenderFrame{}));
    }
}

TEST(NullRenderDevicePostProcessTest, DepthEffectsRequirePerspectiveCameraAndSampledDepth)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto color = device->createRenderTexture(hdrColorTarget());
    auto depthDesc = depthTarget();
    depthDesc.usage = Render::RenderTextureUsage::DepthStencilAttachment;
    auto depth = device->createRenderTexture(depthDesc);
    ASSERT_TRUE(color);
    ASSERT_TRUE(depth);
    ASSERT_TRUE(device->setRenderTextureBinding(1, *color));
    ASSERT_TRUE(device->setRenderTextureBinding(2, *depth));
    Render::RenderFrame frame{};
    frame.postProcess.sceneColorTargetBindingKey = 1;
    frame.postProcess.sceneDepthTargetBindingKey = 2;
    frame.postProcess.fog.enabled = true;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);

    auto builder = Render::RenderSceneBuilder::Create({});
    ASSERT_TRUE(builder);
    auto scene = cameraOnlyScene(*builder);
    ASSERT_TRUE(scene);
    frame.primaryWorldScene = *scene;
    rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
    auto sampledDepth = device->createRenderTexture(depthTarget());
    ASSERT_TRUE(sampledDepth);
    ASSERT_TRUE(device->setRenderTextureBinding(2, *sampledDepth));
    ASSERT_TRUE(device->submitFrame(frame));
}

TEST(NullRenderDevicePostProcessTest, DistinctMipsCanBeCopiedButCrossKeySameMipCannot)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto target = device->createRenderTexture(bloomTarget());
    ASSERT_TRUE(target);
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target));
    ASSERT_TRUE(device->setRenderTextureBinding(2, *target));
    std::array steps{Render::RenderPostProcessStep{
        .sourceBindingKey = 1, .destinationBindingKey = 2, .sourceMipLevel = 1, .destinationMipLevel = 1}};
    Render::RenderFrame frame{};
    frame.postProcess.customSteps = steps;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidPostProcessChain);
    steps[0].destinationMipLevel = 2;
    ASSERT_TRUE(device->submitFrame(frame));
    EXPECT_EQ(device->statistics().postProcessPassesPlanned, 2U);
}

TEST(NullRenderDevicePostProcessTest, RejectsInvalidNestedSceneResourcesBeforeFrameCommit)
{
    u32 releaseCount = 0;
    Render::RenderFramePacket packet;
    ASSERT_TRUE(packet.beginFrame(0));
    const auto texture = internTexture(packet, 11, releaseCount);
    auto builder = Render::RenderSceneBuilder::Create({.spriteCapacity = 1});
    ASSERT_TRUE(builder);
    auto scene = oneSpriteScene(*builder, texture);
    ASSERT_TRUE(scene);
    auto device = createDevice();
    ASSERT_NE(device, nullptr);
    auto color = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(color);
    ASSERT_TRUE(device->setRenderTextureBinding(1, *color));
    const std::array passes{Render::RenderOffscreenPassView{
        .stablePassKey = 1, .colorTargetBindingKey = 1, .scene = *scene, .clearDepth = false}};
    Render::RenderFrame frame{};
    frame.postProcess.offscreenPasses = passes;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::InvalidFrameResource);
    EXPECT_EQ(device->statistics().submitted, 0U);
    frame.resources = packet.resourceTableView();
    ASSERT_TRUE(device->submitFrame(frame));
}

TEST(NullRenderDevicePostProcessTest, ScheduleOverflowPreservesFrameSurfaceAndStatistics)
{
    const auto initial = activeSurface();
    auto device = createDevice({.initialPrimaryWindowSurface = initial});
    ASSERT_NE(device, nullptr);
    auto color = device->createRenderTexture(hdrColorTarget());
    auto depth = device->createRenderTexture(depthTarget());
    ASSERT_TRUE(color);
    ASSERT_TRUE(depth);
    ASSERT_TRUE(device->setRenderTextureBinding(1, *color));
    ASSERT_TRUE(device->setRenderTextureBinding(2, *depth));
    auto builder = Render::RenderSceneBuilder::Create({});
    ASSERT_TRUE(builder);
    auto scene = cameraOnlyScene(*builder);
    ASSERT_TRUE(scene);
    std::array<Render::RenderDecal, Render::RenderPipelineSchedule::MaximumPassCount> decals{};
    for (auto& decal : decals) decal.materialBindingKey = 1;
    auto resized = initial;
    resized.framebufferExtent = {800, 600};
    ++resized.surfaceRevision;
    ++resized.sourceMetricsRevision;
    Render::RenderFrame frame{.primaryWindowSurface = resized, .primaryWorldScene = *scene};
    frame.postProcess.sceneColorTargetBindingKey = 1;
    frame.postProcess.sceneDepthTargetBindingKey = 2;
    frame.postProcess.decals = decals;
    auto rejected = device->submitFrame(frame);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Render::RenderErrorCode::PostProcessCapacityExceeded);
    EXPECT_EQ(device->statistics().submitted, 0U);
    EXPECT_EQ(device->statistics().postProcessChainsExecuted, 0U);
    EXPECT_EQ(device->statistics().postProcessPassesPlanned, 0U);
    ASSERT_TRUE(device->submitFrame(Render::RenderFrame{.primaryWindowSurface = initial}));
    ASSERT_TRUE(device->present());
}

TEST(NullRenderDevicePostProcessTest, ShutdownReleasesRenderTextures)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    auto target = device->createRenderTexture(hdrColorTarget());
    ASSERT_TRUE(target.has_value());
    ASSERT_TRUE(device->setRenderTextureBinding(1, *target).has_value());
    ASSERT_EQ(device->statistics().liveRenderTextures, 1U);

    device->shutdown();
    EXPECT_EQ(device->statistics().liveRenderTextures, 0U);

    auto afterShutdown = device->createRenderTexture(hdrColorTarget());
    ASSERT_FALSE(afterShutdown.has_value());
    EXPECT_EQ(afterShutdown.error().code, Render::RenderErrorCode::DeviceStopped);
}

TEST(NullRenderDeviceTest, AcceptsParticlesInTheTransparentOrderAndRejectsAWrongKindTexture)
{
    auto device = createDevice();
    ASSERT_NE(device, nullptr);

    const auto submitParticles = [&](Render::FrameResourceKind textureKind, u64 frameIndex)
        -> Core::Result<Render::RenderFrameSubmission> {
        u32 releaseCount = 0;
        Render::RenderFramePacket packet;
        EXPECT_TRUE(packet.beginFrame(frameIndex));
        const Render::FrameResourceRef texture =
            internResource(packet, textureKind, 31, releaseCount);
        auto builderResult = Render::RenderSceneBuilder::Create(Render::RenderSceneCapacity{
            .particle3DItemCapacity = 2,
        });
        EXPECT_TRUE(builderResult.has_value());
        if (!builderResult)
        {
            return Core::failure(std::move(builderResult.error()));
        }
        Render::RenderSceneBuilder builder = std::move(*builderResult);
        EXPECT_TRUE(builder.beginFrame({.primarySurfaceAspectRatio = 1.0F}));
        {
            Render::RenderSceneWriter writer = builder.writer();
            EXPECT_TRUE(writer.setPerspectiveCamera(Render::RenderPerspectiveCameraInput{
                .stableCameraKey = 1,
                .worldPose = {.positionZ = 10.0F},
                .verticalFovDegrees = 60.0F,
                .nearPlaneMeters = 0.1F,
                .farPlaneMeters = 100.0F,
            }));
            // Added near-first so the committed draw list has to reverse them.
            EXPECT_TRUE(writer.addParticle3D(Render::RenderParticle3DInput{
                .texture = texture,
                .stableParticleKey = 71,
                .worldZ = 4.0F,
            }));
            EXPECT_TRUE(writer.addParticle3D(Render::RenderParticle3DInput{
                .texture = texture,
                .stableParticleKey = 72,
                .worldZ = -4.0F,
                .blendMode = Core::BlendMode::Additive,
            }));
        }
        auto scene = builder.commit();
        EXPECT_TRUE(scene.has_value()) << (scene ? "" : scene.error().message);
        if (!scene)
        {
            return Core::failure(std::move(scene.error()));
        }
        EXPECT_EQ(scene->transparent3DDraws().size(), 2U);
        return device->submitFrame(Render::RenderFrame{
            .frameIndex = frameIndex,
            .resources = packet.resourceTableView(),
            .primaryWorldScene = *scene,
        });
    };

    // A Mesh3DMaterial ref would resolve if the device only checked "is it live",
    // so this pins the kind check rather than the liveness check.
    auto wrongKind = submitParticles(Render::FrameResourceKind::Mesh3DMaterial, 0U);
    ASSERT_FALSE(wrongKind.has_value());
    EXPECT_EQ(wrongKind.error().code, Render::RenderErrorCode::InvalidFrameResource);

    auto accepted = submitParticles(Render::FrameResourceKind::Texture2D, 0U);
    ASSERT_TRUE(accepted.has_value()) << (accepted ? "" : accepted.error().message);
    ASSERT_TRUE(device->present());
}

} // namespace Tina::Tests
