#include <tina/render/RenderErrors.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/render/null/NullRenderDeviceFactory.hpp>

#include "../RenderSurfaceStateTracker.hpp"
#include "../RenderPostProcessValidation.hpp"

#include <array>
#include <cmath>
#include <memory>
#include <new>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Tina::Render {
namespace {

// Fixed distance used to drive the fog operator over the headless probe pixel. The
// Null device has no depth buffer, so a constant keeps the evidence deterministic.
inline constexpr float ProbeCameraDistanceMeters = 25.0F;

[[nodiscard]] Core::Status validateSprite2DResources(const RenderFrame& frame) noexcept
{
    for (const RenderSprite2DItem& sprite : frame.primaryWorldScene.sprites2D())
    {
        const FrameResourceDescriptor* descriptor =
            frame.resources.resolve(sprite.texture, FrameResourceKind::Texture2D);
        if (descriptor == nullptr
            || descriptor->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
        {
            return Core::failure(
                RenderErrorCode::InvalidFrameResource,
                "NullRender Sprite2D texture ref is stale, cross-packet, wrong-kind, or out of binding range");
        }
        if (sprite.normalTexture)
        {
            const FrameResourceDescriptor* normalDescriptor =
                frame.resources.resolve(sprite.normalTexture, FrameResourceKind::Texture2D);
            if (normalDescriptor == nullptr ||
                normalDescriptor->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
            {
                return Core::failure(
                    RenderErrorCode::InvalidFrameResource,
                    "NullRender Sprite2D normal texture ref is stale, cross-packet, wrong-kind, or out of binding range");
            }
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateMesh3DResources(const RenderFrame& frame) noexcept
{
    for (const RenderMesh3DItem& mesh : frame.primaryWorldScene.meshes3D())
    {
        const FrameResourceDescriptor* geometry =
            frame.resources.resolve(mesh.mesh, FrameResourceKind::Mesh3DGeometry);
        const FrameResourceDescriptor* material =
            frame.resources.resolve(mesh.material, FrameResourceKind::Mesh3DMaterial);
        if (geometry == nullptr || material == nullptr ||
            geometry->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()) ||
            material->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
        {
            return Core::failure(
                RenderErrorCode::InvalidFrameResource,
                "NullRender Mesh3D refs are stale, cross-packet, wrong-kind, or out of binding range");
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateSkinnedMesh3DItemShape(const RenderFrame& frame) noexcept
{
    const std::span<const float> palette = frame.primaryWorldScene.skinnedMesh3DPalette();
    const u64 paletteJointCount =
        static_cast<u64>(palette.size() / SkinnedMesh3DPaletteFloatsPerJoint);
    for (const RenderSkinnedMesh3DItem& mesh : frame.primaryWorldScene.skinnedMeshes3D())
    {
        const FrameResourceDescriptor* geometry =
            frame.resources.resolve(mesh.mesh, FrameResourceKind::SkinnedMesh3DGeometry);
        const FrameResourceDescriptor* material =
            frame.resources.resolve(mesh.material, FrameResourceKind::Mesh3DMaterial);
        if (geometry == nullptr || material == nullptr ||
            geometry->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()) ||
            material->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
        {
            return Core::failure(
                RenderErrorCode::InvalidFrameResource,
                "NullRender SkinnedMesh3D refs are stale, cross-packet, wrong-kind, or out of binding range");
        }
        if (mesh.paletteJointCount == 0 ||
            mesh.paletteJointCount > MaxSkinnedMesh3DPaletteJointCount ||
            static_cast<u64>(mesh.paletteJointOffset) + mesh.paletteJointCount > paletteJointCount)
        {
            return Core::failure(
                RenderErrorCode::InvalidFrameResource,
                "NullRender SkinnedMesh3D palette range escapes the committed frame pool");
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateParticle3DResources(const RenderFrame& frame) noexcept
{
    for (const RenderParticle3DItem& particle : frame.primaryWorldScene.particles3D())
    {
        const FrameResourceDescriptor* descriptor =
            frame.resources.resolve(particle.texture, FrameResourceKind::Texture2D);
        if (descriptor == nullptr
            || descriptor->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
        {
            return Core::failure(
                RenderErrorCode::InvalidFrameResource,
                "NullRender Particle3D texture ref is stale, cross-packet, wrong-kind, or out of binding range");
        }
    }
    return Core::success();
}

[[nodiscard]] double cameraDistanceSquared(const RenderPerspectiveCamera& camera,
                                           float x, float y, float z) noexcept
{
    const double deltaX = static_cast<double>(x) - camera.positionX;
    const double deltaY = static_cast<double>(y) - camera.positionY;
    const double deltaZ = static_cast<double>(z) - camera.positionZ;
    return deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
}

[[nodiscard]] bool transparentDrawLess(const RenderTransparent3DDraw& left,
                                       const RenderTransparent3DDraw& right) noexcept
{
    if (left.cameraDistanceSquared != right.cameraDistanceSquared)
    {
        return left.cameraDistanceSquared > right.cameraDistanceSquared;
    }
    if (left.stableEntityKey != right.stableEntityKey)
    {
        return left.stableEntityKey < right.stableEntityKey;
    }
    if (left.kind != right.kind)
    {
        return left.kind < right.kind;
    }
    return left.itemIndex < right.itemIndex;
}

[[nodiscard]] Core::Status validateTransparent3DOrder(const RenderFrame& frame) noexcept
{
    const RenderSceneView scene = frame.primaryWorldScene;
    const std::span<const RenderMesh3DItem> staticItems = scene.meshes3D();
    const std::span<const RenderMesh3DItem> opaqueStaticItems = scene.opaqueMeshes3D();
    const std::span<const RenderSkinnedMesh3DItem> skinnedItems = scene.skinnedMeshes3D();
    const std::span<const RenderSkinnedMesh3DItem> opaqueSkinnedItems =
        scene.opaqueSkinnedMeshes3D();
    // Particles have no opaque partition: every committed particle is a transparent
    // draw, so the whole span is expected to appear in the sorted draw list.
    const std::span<const RenderParticle3DItem> particleItems = scene.particles3D();
    if ((!staticItems.empty() || !skinnedItems.empty() || !particleItems.empty()) &&
        !scene.perspectiveCamera().has_value())
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "NullRender Mesh3D and Particle3D items require a perspective camera");
    }
    for (usize index = 0; index < staticItems.size(); ++index)
    {
        const auto alphaMode = staticItems[index].alphaMode;
        if (!isSupportedMesh3DAlphaMode(alphaMode) ||
            (alphaMode == Mesh3DAlphaMode::Blend) != (index >= opaqueStaticItems.size()))
        {
            return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                 "NullRender static Mesh3D alpha partition is invalid");
        }
    }
    for (usize index = 0; index < skinnedItems.size(); ++index)
    {
        const auto alphaMode = skinnedItems[index].alphaMode;
        if (!isSupportedMesh3DAlphaMode(alphaMode) ||
            (alphaMode == Mesh3DAlphaMode::Blend) != (index >= opaqueSkinnedItems.size()))
        {
            return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                 "NullRender skinned Mesh3D alpha partition is invalid");
        }
    }

    const std::span<const RenderTransparent3DDraw> draws = scene.transparent3DDraws();
    const usize expectedDrawCount =
        staticItems.size() - opaqueStaticItems.size() +
        skinnedItems.size() - opaqueSkinnedItems.size() + particleItems.size();
    if (draws.size() != expectedDrawCount)
    {
        return Core::failure(
            RenderErrorCode::InvalidRenderSceneInput,
            "NullRender Transparent3D draws do not completely cover transparent items");
    }

    const RenderPerspectiveCamera* camera = scene.perspectiveCamera().has_value()
                                                ? &*scene.perspectiveCamera()
                                                : nullptr;
    for (usize drawIndex = 0; drawIndex < draws.size(); ++drawIndex)
    {
        const RenderTransparent3DDraw& draw = draws[drawIndex];
        if (camera == nullptr || !std::isfinite(draw.cameraDistanceSquared) ||
            (drawIndex != 0 && transparentDrawLess(draw, draws[drawIndex - 1U])))
        {
            return Core::failure(
                RenderErrorCode::InvalidRenderSceneInput,
                "NullRender Transparent3D draws are not in deterministic back-to-front order");
        }

        u64 stableEntityKey = 0;
        double distanceSquared = 0.0;
        switch (draw.kind)
        {
        case RenderTransparent3DDrawKind::StaticMesh:
            if (draw.itemIndex < opaqueStaticItems.size() ||
                draw.itemIndex >= staticItems.size())
            {
                return Core::failure(
                    RenderErrorCode::InvalidRenderSceneInput,
                    "NullRender Transparent3D static draw index is invalid");
            }
            stableEntityKey = staticItems[draw.itemIndex].stableEntityKey;
            distanceSquared = cameraDistanceSquared(
                *camera, staticItems[draw.itemIndex].worldBoundsCenterX,
                staticItems[draw.itemIndex].worldBoundsCenterY,
                staticItems[draw.itemIndex].worldBoundsCenterZ);
            break;
        case RenderTransparent3DDrawKind::SkinnedMesh:
            if (draw.itemIndex < opaqueSkinnedItems.size() ||
                draw.itemIndex >= skinnedItems.size())
            {
                return Core::failure(
                    RenderErrorCode::InvalidRenderSceneInput,
                    "NullRender Transparent3D skinned draw index is invalid");
            }
            stableEntityKey = skinnedItems[draw.itemIndex].stableEntityKey;
            distanceSquared = cameraDistanceSquared(
                *camera, skinnedItems[draw.itemIndex].worldBoundsCenterX,
                skinnedItems[draw.itemIndex].worldBoundsCenterY,
                skinnedItems[draw.itemIndex].worldBoundsCenterZ);
            break;
        case RenderTransparent3DDrawKind::Particle:
            // No opaque prefix to skip: the whole particle span is transparent.
            if (draw.itemIndex >= particleItems.size())
            {
                return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                     "NullRender Transparent3D particle draw index is invalid");
            }
            stableEntityKey = particleItems[draw.itemIndex].stableParticleKey;
            distanceSquared = cameraDistanceSquared(
                *camera, particleItems[draw.itemIndex].worldX,
                particleItems[draw.itemIndex].worldY, particleItems[draw.itemIndex].worldZ);
            break;
        default:
            return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                 "NullRender Transparent3D draw kind is invalid");
        }
        if (draw.stableEntityKey != stableEntityKey ||
            draw.cameraDistanceSquared != distanceSquared)
        {
            return Core::failure(
                RenderErrorCode::InvalidRenderSceneInput,
                "NullRender Transparent3D draw identity or camera distance is invalid");
        }
        if (drawIndex != 0)
        {
            const RenderTransparent3DDraw& previous = draws[drawIndex - 1U];
            if (draw.kind == previous.kind && draw.itemIndex == previous.itemIndex)
            {
                return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                     "NullRender Transparent3D draws contain a duplicate item");
            }
        }
    }
    return Core::success();
}

class NullRenderDevice final : public IRenderDevice {
  public:
    NullRenderDevice(Detail::RenderSurfaceStateTracker surfaceStateTracker, bool vsync) noexcept
        : surfaceStateTracker_(std::move(surfaceStateTracker)), vsyncEnabled_(vsync)
    {
    }

    [[nodiscard]] Core::Result<RenderFrameSubmission> submitFrame(const RenderFrame& frame) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (frameOpen_)
        {
            return Core::failure(RenderErrorCode::FrameAlreadyOpen,
                                 "The previously submitted frame has not been presented");
        }
        if (frame.frameIndex != nextFrameIndex_)
        {
            return Core::failure(RenderErrorCode::UnexpectedFrameIndex,
                                 "Render frame indices must be contiguous and begin at zero");
        }
        if (auto status = validateWorldScene(frame); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (auto status = validateUIResources(frame); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        // Before any frame state advances, so a rejected chain leaves the frame
        // index and surface tracker exactly where they were.
        if (auto status = validatePostProcessChain(frame); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        for (const RenderOffscreenPassView& pass : frame.postProcess.offscreenPasses)
        {
            RenderFrame offscreenFrame = frame;
            offscreenFrame.primaryWorldScene = pass.scene;
            offscreenFrame.primaryWindowUIDisplayList = pass.ui;
            if (auto status = validateWorldScene(offscreenFrame); !status)
            {
                return Core::failure(std::move(status.error()));
            }
            if (auto status = validateUIResources(offscreenFrame); !status)
            {
                return Core::failure(std::move(status.error()));
            }
        }
        auto schedule = buildRenderPipelineSchedule(
            frame.postProcess, !frame.primaryWindowUIDisplayList.commands().empty());
        if (!schedule)
        {
            return Core::failure(std::move(schedule.error()));
        }
        auto probe = evaluatePostProcessProbe(frame.postProcess, *schedule);
        if (!probe)
        {
            return Core::failure(std::move(probe.error()));
        }

        auto nativeBindingChanged = surfaceStateTracker_.validate(frame.primaryWindowSurface);
        if (!nativeBindingChanged)
        {
            return Core::failure(std::move(nativeBindingChanged.error()));
        }
        surfaceStateTracker_.commitValidated(frame.primaryWindowSurface);

        // The Null device owns no native surface, so a rebind costs it nothing -- but it
        // still counts one, so the same headless test can assert that a rebind was
        // observed exactly once per published binding change (ADR 0034).
        if (*nativeBindingChanged)
        {
            ++statistics_.nativeSurfaceRebinds;
        }

        ++nextFrameIndex_;
        if (frame.primaryWindowSurface.has_value() &&
            frame.primaryWindowSurface->availability == RenderSurfaceAvailability::Suspended)
        {
            ++statistics_.skippedSuspendedSurfaceFrames;
            return RenderFrameSubmission::SkippedSuspendedSurface();
        }

        if (frame.postProcess.enabled())
        {
            lastPostProcessProbe_ = *probe;
            ++statistics_.postProcessChainsExecuted;
            statistics_.postProcessPassesPlanned += schedule->passes().size();
        }

        statistics_.lastPrimaryScene = frame.primaryWorldScene.statistics();
        frameOpen_ = true;
        ++statistics_.submitted;
        return RenderFrameSubmission::Submitted(nextSubmissionIndex_++);
    }

    [[nodiscard]] Core::Status present() override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!frameOpen_)
        {
            return Core::failure(RenderErrorCode::NoFrameSubmitted,
                                 "A frame must be submitted before it can be presented");
        }

        frameOpen_ = false;
        ++statistics_.presented;
        return Core::success();
    }

    [[nodiscard]] RenderStatistics statistics() const noexcept override
    {
        return statistics_;
    }

    // Nothing to present, but the request is recorded so headless tests and
    // tools can witness the same state a real backend would report.
    void setVsyncEnabled(bool enabled) noexcept override
    {
        vsyncEnabled_ = enabled;
    }

    [[nodiscard]] bool vsyncEnabled() const noexcept override
    {
        return vsyncEnabled_;
    }

    [[nodiscard]] Core::Result<GpuTextureId> createTexture2D(const Texture2DUploadDesc& desc) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        // Shared with bgfx so the two backends cannot drift on what they accept: a
        // descriptor Null records must be one a real device would have taken.
        if (auto status = validateTexture2DUploadDesc(desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        const u32 index = static_cast<u32>(textures_.size());
        textures_.push_back(TextureSlot{
            .generation = 1,
            .width = desc.baseWidth(),
            .height = desc.baseHeight(),
            .live = true,
        });
        ++statistics_.liveResources;
        // Counts every accepted level, not every accepted texture, so a translation
        // that quietly dropped the mip tail is visible from the published statistics
        // instead of only from pixels no headless test can see.
        statistics_.uploadedTextureLevels += desc.levels.size();
        for (const auto& level : desc.levels) { statistics_.uploadedTextureBytes += level.bytes.size(); }
        return GpuTextureId{resourceOwnerId(), index, 1};
    }

    [[nodiscard]] Core::Status validateTexture2D(GpuTextureId texture) const noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!texture || !isLiveTexture(texture))
        {
            return Core::failure(RenderErrorCode::TextureNotFound,
                                 "Texture2D handle is invalid, stale, or belongs to another device");
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status destroyTexture2D(GpuTextureId texture) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!texture || texture.owner != resourceOwnerId() || texture.index >= textures_.size() ||
            !textures_[texture.index].live ||
            textures_[texture.index].generation != texture.generation)
        {
            return Core::failure(RenderErrorCode::TextureNotFound, "Texture2D handle is invalid or already destroyed");
        }
        textures_[texture.index].live = false;
        ++textures_[texture.index].generation;
        if (statistics_.liveResources > 0)
        {
            --statistics_.liveResources;
        }
        for (auto it = textureBindings_.begin(); it != textureBindings_.end();)
        {
            if (it->second == texture)
            {
                it = textureBindings_.erase(it);
            } else
            {
                ++it;
            }
        }
        for (auto& entry : materialBindings_)
        {
            Mesh3DMaterialBindingDesc& binding = entry.second;
            if (binding.baseColorTexture == texture)
            {
                binding.baseColorTexture = {};
            }
            if (binding.metallicRoughnessTexture == texture)
            {
                binding.metallicRoughnessTexture = {};
            }
            if (binding.normalTexture == texture)
            {
                binding.normalTexture = {};
            }
            if (binding.emissiveTexture == texture)
            {
                binding.emissiveTexture = {};
            }
        }
        ++statistics_.completedGpuRetirements;
        return Core::success();
    }

    [[nodiscard]] Core::Result<GpuEnvironmentMapId>
    createEnvironmentMap(const EnvironmentMapUploadDesc& desc) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (auto status = validateEnvironmentMapUploadDesc(desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (environmentMaps_.size() >= (std::numeric_limits<u32>::max)())
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "EnvironmentMap logical slot index space is exhausted");
        }

        const u32 index = static_cast<u32>(environmentMaps_.size());
        try
        {
            environmentMaps_.push_back(EnvironmentMapSlot{.generation = 1, .live = true});
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory);
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
        ++statistics_.liveResources;
        return GpuEnvironmentMapId{resourceOwnerId(), index, 1};
    }

    [[nodiscard]] Core::Status
    validateEnvironmentMap(GpuEnvironmentMapId environmentMap) const noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!environmentMap || !isLiveEnvironmentMap(environmentMap))
        {
            return Core::failure(
                RenderErrorCode::EnvironmentMapNotFound,
                "EnvironmentMap handle is invalid, stale, or belongs to another device");
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status
    destroyEnvironmentMap(GpuEnvironmentMapId environmentMap) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!environmentMap || !isLiveEnvironmentMap(environmentMap))
        {
            return Core::failure(RenderErrorCode::EnvironmentMapNotFound,
                                 "EnvironmentMap handle is invalid or already destroyed");
        }

        EnvironmentMapSlot& slot = environmentMaps_[environmentMap.index];
        slot.live = false;
        ++slot.generation;
        if (mesh3DImageBasedLighting_.has_value() &&
            mesh3DImageBasedLighting_->environmentMap == environmentMap)
        {
            mesh3DImageBasedLighting_.reset();
        }
        if (statistics_.liveResources > 0)
        {
            --statistics_.liveResources;
        }
        ++statistics_.completedGpuRetirements;
        return Core::success();
    }

    [[nodiscard]] Core::Status setTexture2DBinding(u32 deviceBindingKey,
                                                   GpuTextureId texture) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload,
                                 "Texture2D device binding key must be non-zero");
        }
        if (!texture)
        {
            textureBindings_.erase(deviceBindingKey);
            return Core::success();
        }
        if (texture.owner != resourceOwnerId() || texture.index >= textures_.size() ||
            !textures_[texture.index].live ||
            textures_[texture.index].generation != texture.generation)
        {
            return Core::failure(RenderErrorCode::TextureNotFound, "Texture2D handle is invalid");
        }
        textureBindings_[deviceBindingKey] = texture;
        return Core::success();
    }

    [[nodiscard]] Core::Result<GpuShaderId> createShader(const GpuShaderUploadDesc& desc) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        // Shared with bgfx so the two backends cannot drift on what they accept.
        if (auto status = validateShaderUploadDesc(desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        if (shaders_.size() >= (std::numeric_limits<u32>::max)())
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "Shader logical slot index space is exhausted");
        }
        const u32 index = static_cast<u32>(shaders_.size());
        try
        {
            shaders_.push_back(ShaderSlot{
                .generation = 1,
                .shaderKind = desc.shaderKind,
                .binaryCount = static_cast<u8>(desc.binaries.size()),
                .live = true,
            });
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory);
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
        ++statistics_.liveResources;
        return GpuShaderId{resourceOwnerId(), index, 1};
    }

    [[nodiscard]] Core::Status validateShader(GpuShaderId shader) const noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!isLiveShader(shader))
        {
            return Core::failure(RenderErrorCode::ShaderNotFound,
                                 "Shader handle is invalid, stale, or belongs to another device");
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status destroyShader(GpuShaderId shader) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!isLiveShader(shader))
        {
            return Core::failure(RenderErrorCode::ShaderNotFound,
                                 "Shader handle is invalid or already destroyed");
        }
        // Bindings drop before the slot retires so a stale key cannot resolve in a later frame.
        for (auto binding = shaderBindings_.begin(); binding != shaderBindings_.end();)
        {
            binding = binding->second == shader ? shaderBindings_.erase(binding)
                                                : std::next(binding);
        }
        ShaderSlot& slot = shaders_[shader.index];
        slot.live = false;
        slot.shaderKind = GpuShaderKind::Invalid;
        slot.binaryCount = 0;
        ++slot.generation;
        if (statistics_.liveResources > 0)
        {
            --statistics_.liveResources;
        }
        ++statistics_.completedGpuRetirements;
        return Core::success();
    }

    [[nodiscard]] Core::Status setShaderBinding(u32 deviceBindingKey,
                                                GpuShaderId shader) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidShaderUpload,
                                 "Shader device binding key must be non-zero");
        }
        if (!shader)
        {
            shaderBindings_.erase(deviceBindingKey);
            return Core::success();
        }
        if (!isLiveShader(shader))
        {
            return Core::failure(RenderErrorCode::ShaderNotFound, "Shader handle is invalid");
        }
        shaderBindings_[deviceBindingKey] = shader;
        return Core::success();
    }

    [[nodiscard]] Core::Status
    setShaderUniformBinding(u32 deviceBindingKey, const GpuShaderUniformBindingDesc& desc) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidShaderUpload,
                                 "Shader uniform device binding key must be non-zero");
        }
        if (!desc.values.empty())
        {
            if (auto status = validateShaderUniformBindingDesc(desc); !status)
            {
                return Core::failure(std::move(status.error()));
            }
        }
        // An empty table clears only the value half: the textures under this key are published through
        // a separate call, so erasing the whole entry would drop state the caller never touched.
        const auto existing = shaderUniformBindings_.find(deviceBindingKey);
        if (desc.values.empty() && existing == shaderUniformBindings_.end())
        {
            return Core::success();
        }
        ShaderBindingValues& entry = existing != shaderUniformBindings_.end()
                                         ? existing->second
                                         : shaderUniformBindings_[deviceBindingKey];
        entry.values.assign(desc.values.begin(), desc.values.end());
        if (entry.values.empty() && entry.textures.empty())
        {
            shaderUniformBindings_.erase(deviceBindingKey);
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status
    setShaderTextureBinding(u32 deviceBindingKey, const GpuShaderTextureBindingDesc& desc) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidShaderUpload,
                                 "Shader texture device binding key must be non-zero");
        }
        if (!desc.values.empty())
        {
            if (auto status = validateShaderTextureBindingDesc(desc); !status)
            {
                return Core::failure(std::move(status.error()));
            }
            // Liveness, like the bgfx backend: shape is the validator's job, but whether the id names a
            // live resource of *this* device is device state, and a bind is the last point that can
            // report it.
            for (const GpuShaderTextureValue& value : desc.values)
            {
                if (value.texture.owner != resourceOwnerId() || !isLiveTexture(value.texture))
                {
                    return Core::failure(RenderErrorCode::TextureNotFound,
                                         "Shader texture binding names a texture that is not a live "
                                         "resource of this device");
                }
            }
        }
        const auto existing = shaderUniformBindings_.find(deviceBindingKey);
        if (desc.values.empty() && existing == shaderUniformBindings_.end())
        {
            return Core::success();
        }
        ShaderBindingValues& entry = existing != shaderUniformBindings_.end()
                                         ? existing->second
                                         : shaderUniformBindings_[deviceBindingKey];
        entry.textures.assign(desc.values.begin(), desc.values.end());
        if (entry.values.empty() && entry.textures.empty())
        {
            shaderUniformBindings_.erase(deviceBindingKey);
        }
        return Core::success();
    }

    [[nodiscard]] Core::Result<GpuRenderTextureId> createRenderTexture(
        const RenderTextureDesc& desc) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (auto status = validateRenderTextureDesc(desc); !status)
        {
            return Core::failure(std::move(status.error()));
        }
        constexpr Tina::Core::usize MaximumRenderTextures = 64;
        for (Tina::Core::usize index = 0; index < renderTextures_.size(); ++index)
        {
            if (!renderTextures_[index].live)
            {
                renderTextures_[index].live = true;
                renderTextures_[index].desc = desc;
                ++statistics_.liveRenderTextures;
                return GpuRenderTextureId{resourceOwnerId(), static_cast<u32>(index),
                                          renderTextures_[index].generation};
            }
        }
        if (renderTextures_.size() >= MaximumRenderTextures)
        {
            return Core::failure(RenderErrorCode::RenderTextureBindingKeyExhausted,
                                 "The null render device render texture capacity is exhausted");
        }
        renderTextures_.push_back(RenderTextureSlot{.desc = desc, .live = true});
        ++statistics_.liveRenderTextures;
        return GpuRenderTextureId{resourceOwnerId(),
                                  static_cast<u32>(renderTextures_.size() - 1U),
                                  renderTextures_.back().generation};
    }

    [[nodiscard]] Core::Status destroyRenderTexture(GpuRenderTextureId target) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!isLiveRenderTexture(target))
        {
            return Core::failure(RenderErrorCode::RenderTextureNotFound,
                                 "Render texture handle is invalid");
        }
        // Bindings are dropped before the slot retires so a stale key cannot be
        // resolved by a later frame.
        for (auto binding = renderTextureBindings_.begin();
             binding != renderTextureBindings_.end();)
        {
            binding = binding->second == target ? renderTextureBindings_.erase(binding)
                                                : std::next(binding);
        }
        RenderTextureSlot& slot = renderTextures_[target.index];
        slot.live = false;
        slot.desc = RenderTextureDesc{};
        ++slot.generation;
        if (statistics_.liveRenderTextures > 0)
        {
            --statistics_.liveRenderTextures;
        }
        return Core::success();
    }

    [[nodiscard]] bool isRenderTextureBindingKeyInUse(u32 key) const noexcept override
    {
        return renderTextureBindings_.contains(key);
    }

    [[nodiscard]] Core::Status setRenderTextureBinding(u32 deviceBindingKey,
                                                      GpuRenderTextureId target) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        // Key 0 means "the primary surface" throughout the post-process contract,
        // so it can never name an offscreen target.
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidRenderTexture,
                                 "Render texture device binding key must be non-zero");
        }
        if (!target)
        {
            renderTextureBindings_.erase(deviceBindingKey);
            return Core::success();
        }
        if (!isLiveRenderTexture(target))
        {
            return Core::failure(RenderErrorCode::RenderTextureNotFound,
                                 "Render texture handle is invalid");
        }
        renderTextureBindings_[deviceBindingKey] = target;
        return Core::success();
    }

    [[nodiscard]] Core::Status clearRenderTextureBinding(u32 deviceBindingKey) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (deviceBindingKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidRenderTexture,
                                 "Render texture device binding key must be non-zero");
        }
        renderTextureBindings_.erase(deviceBindingKey);
        return Core::success();
    }

    [[nodiscard]] Core::Result<GpuMeshId> createStaticMesh(const StaticMeshUploadDesc& desc) override
    {
        return createStaticMeshRecord(desc);
    }

    [[nodiscard]] Core::Result<GpuMeshId> createSkinnedMesh(const SkinnedMeshUploadDesc& desc) override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        constexpr u16 MaxJointCount = static_cast<u16>(MaxSkinnedMesh3DPaletteJointCount);
        constexpr u32 InfluencesPerVertex = 4;
        if (desc.jointCount == 0 || desc.jointCount > MaxJointCount ||
            desc.vertexCount > (std::numeric_limits<u32>::max)() / InfluencesPerVertex ||
            desc.jointIndices.size() !=
                static_cast<Tina::Core::usize>(desc.vertexCount) * InfluencesPerVertex ||
            desc.jointWeights.size() !=
                static_cast<Tina::Core::usize>(desc.vertexCount) * InfluencesPerVertex)
        {
            return Core::failure(RenderErrorCode::InvalidMeshUpload,
                                 "invalid SkinnedMesh upload skin stream shape");
        }
        for (const u16 jointIndex : desc.jointIndices)
        {
            if (jointIndex >= desc.jointCount)
            {
                return Core::failure(RenderErrorCode::InvalidMeshUpload,
                                     "SkinnedMesh joint index out of range");
            }
        }
        for (Tina::Core::usize vertexIndex = 0; vertexIndex < desc.vertexCount; ++vertexIndex)
        {
            u32 weightSum = 0;
            for (Tina::Core::usize influence = 0; influence < InfluencesPerVertex; ++influence)
            {
                weightSum += desc.jointWeights[vertexIndex * InfluencesPerVertex + influence];
            }
            if (weightSum != 0xFFFFU)
            {
                return Core::failure(RenderErrorCode::InvalidMeshUpload,
                                     "SkinnedMesh vertex weights must sum to 0xFFFF");
            }
        }

        auto meshId = createStaticMeshRecord(StaticMeshUploadDesc{
            .vertexCount = desc.vertexCount,
            .indexCount = desc.indexCount,
            .vertices = desc.vertices,
            .indices = desc.indices,
        });
        if (!meshId)
        {
            return meshId;
        }
        MeshSlot& slot = meshes_[meshId->index];
        slot.skinned = true;
        slot.jointCount = desc.jointCount;
        return meshId;
    }

    [[nodiscard]] Core::Status destroyGpuMesh(GpuMeshId mesh) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!mesh || mesh.owner != resourceOwnerId() || mesh.index >= meshes_.size() ||
            !meshes_[mesh.index].live ||
            meshes_[mesh.index].generation != mesh.generation)
        {
            return Core::failure(RenderErrorCode::MeshNotFound,
                                 "GPU mesh handle is invalid or already destroyed");
        }
        meshes_[mesh.index].live = false;
        ++meshes_[mesh.index].generation;
        if (statistics_.liveResources > 0)
        {
            --statistics_.liveResources;
        }
        for (auto it = meshBindings_.begin(); it != meshBindings_.end();)
        {
            if (it->second == mesh)
            {
                const u32 releasedKey = it->first;
                it = meshBindings_.erase(it);
                recycleMesh3DBindingKey(releasedKey);
            }
            else
            {
                ++it;
            }
        }
        ++statistics_.completedGpuRetirements;
        return Core::success();
    }

    [[nodiscard]] Core::Status setMesh3DBinding(u32 meshKey, GpuMeshId mesh) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (meshKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidMeshUpload, "meshKey must be non-zero");
        }
        if (!mesh)
        {
            if (meshBindings_.erase(meshKey) != 0U)
            {
                recycleMesh3DBindingKey(meshKey);
            }
            return Core::success();
        }
        if (mesh.owner != resourceOwnerId() || mesh.index >= meshes_.size() ||
            !meshes_[mesh.index].live ||
            meshes_[mesh.index].generation != mesh.generation)
        {
            return Core::failure(RenderErrorCode::MeshNotFound, "GPU mesh handle is invalid");
        }
        meshBindings_[meshKey] = mesh;
        return Core::success();
    }

  protected:
    [[nodiscard]] bool isMesh3DBindingKeyInUse(u32 key) const noexcept override
    {
        return meshBindings_.find(key) != meshBindings_.end();
    }

    [[nodiscard]] bool isMesh3DMaterialBindingKeyInUse(u32 key) const noexcept override
    {
        return materialBindings_.find(key) != materialBindings_.end();
    }

  public:

    [[nodiscard]] Core::Status setMesh3DMaterialBinding(
        u32 materialKey, const Mesh3DMaterialBindingDesc& desc) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }
        // Emissive is checked for finite and non-negative but not for an upper bound: it is
        // radiance, on the same scale as light colour, not a [0,1] BRDF parameter (ADR 0043).
        const auto emissiveValid = [](float value) noexcept {
            return std::isfinite(value) && value >= 0.0F;
        };
        if (!(desc.metallicFactor >= 0.0F && desc.metallicFactor <= 1.0F) ||
            !(desc.roughnessFactor >= 0.0F && desc.roughnessFactor <= 1.0F) ||
            !std::isfinite(desc.metallicFactor) || !std::isfinite(desc.roughnessFactor) ||
            !emissiveValid(desc.emissiveFactorR) || !emissiveValid(desc.emissiveFactorG) ||
            !emissiveValid(desc.emissiveFactorB) || !isSupportedMesh3DAlphaMode(desc.alphaMode) ||
            !std::isfinite(desc.alphaCutoff) || desc.alphaCutoff < 0.0F)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload,
                                 "Mesh3D material factors or alpha mode are invalid");
        }

        if (!isLiveTexture(desc.baseColorTexture) || !isLiveTexture(desc.metallicRoughnessTexture) ||
            !isLiveTexture(desc.normalTexture) || !isLiveTexture(desc.emissiveTexture))
        {
            return Core::failure(RenderErrorCode::TextureNotFound,
                                 "Mesh3D material binding contains an invalid Texture2D handle");
        }
        return commitMaterialBinding(materialKey, desc);
    }

    [[nodiscard]] Core::Status clearMesh3DMaterialBinding(u32 materialKey) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }

        if (materialBindings_.erase(materialKey) != 0U)
        {
            recycleMesh3DMaterialBindingKey(materialKey);
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status setMesh3DMaterialTextureBinding(u32 materialKey, GpuTextureId texture) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }
        if (!texture)
        {
            const auto existing = materialBindings_.find(materialKey);
            if (existing == materialBindings_.end())
            {
                return Core::success();
            }
            Mesh3DMaterialBindingDesc binding = existing->second;
            binding.baseColorTexture = {};
            return commitMaterialBinding(materialKey, binding);
        }
        if (!isLiveTexture(texture))
        {
            return Core::failure(RenderErrorCode::TextureNotFound, "Texture2D handle is invalid");
        }
        Mesh3DMaterialBindingDesc binding = materialBindingOrDefault(materialKey);
        binding.baseColorTexture = texture;
        return commitMaterialBinding(materialKey, binding);
    }

    [[nodiscard]] Core::Status setMesh3DMaterialFactors(u32 materialKey, float metallic,
                                                        float roughness) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }
        if (!(metallic >= 0.0F && metallic <= 1.0F) || !(roughness >= 0.0F && roughness <= 1.0F) ||
            !std::isfinite(metallic) || !std::isfinite(roughness))
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload,
                                 "metallic and roughness must be finite values in [0,1]");
        }
        Mesh3DMaterialBindingDesc binding = materialBindingOrDefault(materialKey);
        binding.metallicFactor = metallic;
        binding.roughnessFactor = roughness;
        return commitMaterialBinding(materialKey, binding);
    }

    [[nodiscard]] Core::Status setMesh3DMaterialNormalTextureBinding(u32 materialKey,
                                                                     GpuTextureId texture) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }
        if (!texture)
        {
            const auto existing = materialBindings_.find(materialKey);
            if (existing == materialBindings_.end())
            {
                return Core::success();
            }
            Mesh3DMaterialBindingDesc binding = existing->second;
            binding.normalTexture = {};
            return commitMaterialBinding(materialKey, binding);
        }
        if (!isLiveTexture(texture))
        {
            return Core::failure(RenderErrorCode::TextureNotFound, "Texture2D handle is invalid");
        }
        Mesh3DMaterialBindingDesc binding = materialBindingOrDefault(materialKey);
        binding.normalTexture = texture;
        return commitMaterialBinding(materialKey, binding);
    }

    [[nodiscard]] Core::Status setMesh3DLighting(const Mesh3DLightingDesc& lighting) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (auto status = validateMesh3DLightingDesc(lighting); !status)
        {
            return status;
        }

        directionalLights_.assign(lighting.directionalLights.begin(), lighting.directionalLights.end());
        for (Mesh3DDirectionalLight& light : directionalLights_)
        {
            const float lengthSquared =
                light.directionTowardLightX * light.directionTowardLightX +
                light.directionTowardLightY * light.directionTowardLightY +
                light.directionTowardLightZ * light.directionTowardLightZ;
            const float inverseLength = 1.0F / std::sqrt(lengthSquared);
            light.directionTowardLightX *= inverseLength;
            light.directionTowardLightY *= inverseLength;
            light.directionTowardLightZ *= inverseLength;
        }
        pointLights_.assign(lighting.pointLights.begin(), lighting.pointLights.end());
        spotLights_.clear();
        spotLights_.reserve(lighting.spotLights.size());
        for (const Mesh3DSpotLight& source : lighting.spotLights)
        {
            const float lengthSquared = source.directionFromLightX * source.directionFromLightX +
                                        source.directionFromLightY * source.directionFromLightY +
                                        source.directionFromLightZ * source.directionFromLightZ;
            const float inverseLength = 1.0F / std::sqrt(lengthSquared);
            spotLights_.push_back(Mesh3DSpotLight{
                .positionX = source.positionX,
                .positionY = source.positionY,
                .positionZ = source.positionZ,
                .influenceRadius = source.influenceRadius,
                .directionFromLightX = source.directionFromLightX * inverseLength,
                .directionFromLightY = source.directionFromLightY * inverseLength,
                .directionFromLightZ = source.directionFromLightZ * inverseLength,
                .innerConeCosine = source.innerConeCosine,
                .outerConeCosine = source.outerConeCosine,
                .colorR = source.colorR,
                .colorG = source.colorG,
                .colorB = source.colorB,
            });
        }
        cascadedDirectionalShadow_ = lighting.cascadedDirectionalShadow;
        pointLightShadow_ = lighting.pointLightShadow;
        spotLightShadow_ = lighting.spotLightShadow;
        ambientScale_ = lighting.ambientScale;
        return Core::success();
    }

    [[nodiscard]] Core::Status setMesh3DImageBasedLighting(
        const Mesh3DImageBasedLightingDesc& lighting) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (!lighting.environmentMap || !isLiveEnvironmentMap(lighting.environmentMap))
        {
            return Core::failure(RenderErrorCode::EnvironmentMapNotFound,
                                 "Mesh3D IBL requires a live EnvironmentMap handle");
        }
        if (!std::isfinite(lighting.intensity) || lighting.intensity < 0.0F ||
            !std::isfinite(lighting.rotationRadians))
        {
            return Core::failure(RenderErrorCode::InvalidEnvironmentMapUpload,
                                 "Mesh3D IBL parameters must be finite and intensity non-negative");
        }
        mesh3DImageBasedLighting_ = lighting;
        return Core::success();
    }

    [[nodiscard]] Core::Status clearMesh3DImageBasedLighting() noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        mesh3DImageBasedLighting_.reset();
        return Core::success();
    }

    [[nodiscard]] Core::Status setMesh3DMaterialMetallicRoughnessTextureBinding(
        u32 materialKey, GpuTextureId texture) noexcept override
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        if (materialKey == 0)
        {
            return Core::failure(RenderErrorCode::InvalidTextureUpload, "materialKey must be non-zero");
        }
        if (!texture)
        {
            const auto existing = materialBindings_.find(materialKey);
            if (existing == materialBindings_.end())
            {
                return Core::success();
            }
            Mesh3DMaterialBindingDesc binding = existing->second;
            binding.metallicRoughnessTexture = {};
            return commitMaterialBinding(materialKey, binding);
        }
        if (!isLiveTexture(texture))
        {
            return Core::failure(RenderErrorCode::TextureNotFound, "Texture2D handle is invalid");
        }
        Mesh3DMaterialBindingDesc binding = materialBindingOrDefault(materialKey);
        binding.metallicRoughnessTexture = texture;
        return commitMaterialBinding(materialKey, binding);
    }

    void shutdown() noexcept override
    {
        stopped_ = true;
        frameOpen_ = false;
        textureBindings_.clear();
        textures_.clear();
        renderTextureBindings_.clear();
        renderTextures_.clear();
        shaderBindings_.clear();
        shaderUniformBindings_.clear();
        shaders_.clear();
        mesh3DImageBasedLighting_.reset();
        environmentMaps_.clear();
        meshBindings_.clear();
        materialBindings_.clear();
        meshes_.clear();
        statistics_.liveResources = 0;
        statistics_.liveRenderTextures = 0;
    }

  private:
    struct TextureSlot final {
        u32 generation = 1;
        u16 width = 0;
        u16 height = 0;
        bool live = false;
    };
    struct MeshSlot final {
        u32 generation = 1;
        u32 vertexCount = 0;
        u32 indexCount = 0;
        u16 jointCount = 0;
        bool skinned = false;
        bool live = false;
    };
    struct EnvironmentMapSlot final {
        u32 generation = 1;
        bool live = false;
    };
    struct RenderTextureSlot final {
        u32 generation = 1;
        RenderTextureDesc desc{};
        bool live = false;
    };
    // The binaries themselves are not retained: Null has no renderer type, so it cannot pick one,
    // and copying them would only prove that a std::vector works. What a headless test can check is
    // the identity, the kind, and how many profiles the cook actually delivered.
    struct ShaderSlot final {
        u32 generation = 1;
        GpuShaderKind shaderKind = GpuShaderKind::Invalid;
        u8 binaryCount = 0;
        bool live = false;
    };

    [[nodiscard]] Core::Result<GpuMeshId> createStaticMeshRecord(const StaticMeshUploadDesc& desc)
    {
        if (stopped_)
        {
            return Core::failure(RenderErrorCode::DeviceStopped, "The null render device is stopped");
        }
        constexpr Tina::Core::usize MaxUploadBytes = (std::numeric_limits<u32>::max)();
        constexpr Tina::Core::usize FloatsPerVertex = 12U;
        const Tina::Core::usize vertexStrideBytes = FloatsPerVertex * sizeof(float);
        if (desc.vertexCount == 0 || desc.indexCount == 0 ||
            (desc.indexCount % 3U) != 0U ||
            desc.vertexCount > (std::numeric_limits<Tina::Core::usize>::max)() / FloatsPerVertex ||
            desc.vertices.size() != static_cast<Tina::Core::usize>(desc.vertexCount) * FloatsPerVertex ||
            desc.indices.size() != desc.indexCount ||
            desc.vertexCount > MaxUploadBytes / vertexStrideBytes ||
            desc.indexCount > MaxUploadBytes / sizeof(u32))
        {
            return Core::failure(RenderErrorCode::InvalidMeshUpload, "invalid StaticMesh upload descriptor");
        }
        for (const float value : desc.vertices)
        {
            if (!std::isfinite(value))
            {
                return Core::failure(RenderErrorCode::InvalidMeshUpload, "StaticMesh vertices must be finite");
            }
        }
        constexpr float MinimumTangentLengthSquared = 1.0e-12F;
        for (Tina::Core::usize vertexIndex = 0; vertexIndex < desc.vertexCount; ++vertexIndex)
        {
            const Tina::Core::usize tangentOffset = vertexIndex * FloatsPerVertex + 6U;
            const float tangentX = desc.vertices[tangentOffset];
            const float tangentY = desc.vertices[tangentOffset + 1U];
            const float tangentZ = desc.vertices[tangentOffset + 2U];
            const float tangentHandedness = desc.vertices[tangentOffset + 3U];
            const float tangentLengthSquared =
                tangentX * tangentX + tangentY * tangentY + tangentZ * tangentZ;
            if (!std::isfinite(tangentLengthSquared) ||
                tangentLengthSquared <= MinimumTangentLengthSquared ||
                (tangentHandedness != -1.0F && tangentHandedness != 1.0F))
            {
                return Core::failure(
                    RenderErrorCode::InvalidMeshUpload,
                    "StaticMesh vertex tangents require non-zero xyz and -1 or +1 handedness");
            }
        }
        for (const u32 index : desc.indices)
        {
            if (index >= desc.vertexCount)
            {
                return Core::failure(RenderErrorCode::InvalidMeshUpload, "StaticMesh index out of range");
            }
        }

        if (meshes_.size() >= (std::numeric_limits<u32>::max)())
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                 "StaticMesh logical slot index space is exhausted");
        }
        const u32 slotIndex = static_cast<u32>(meshes_.size());
        try
        {
            meshes_.push_back(MeshSlot{.generation = 1,
                                       .vertexCount = desc.vertexCount,
                                       .indexCount = desc.indexCount,
                                       .live = true});
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory);
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
        ++statistics_.liveResources;
        return GpuMeshId{resourceOwnerId(), slotIndex, 1};
    }

    [[nodiscard]] Core::Status validateWorldScene(const RenderFrame& frame) const noexcept
    {
        if (auto status = validateSprite2DResources(frame); !status) return status;
        if (auto status = validateMesh3DResources(frame); !status) return status;
        if (auto status = validateSkinnedMesh3DItemShape(frame); !status) return status;
        if (auto status = validateParticle3DResources(frame); !status) return status;
        if (auto status = validateTransparent3DOrder(frame); !status) return status;
        if (auto status = validateMesh3DMaterialAlphaBindings(frame); !status) return status;
        if (auto status = validateSkinnedMesh3DBindings(frame); !status) return status;
        if (frame.primaryWorldScene.sprite2DLighting())
        {
            if (auto status = validateSprite2DLightingDesc(
                    frame.primaryWorldScene.sprite2DLighting()->descriptor()); !status) return status;
        }
        if (frame.primaryWorldScene.mesh3DLighting())
        {
            return validateMesh3DLightingDesc(frame.primaryWorldScene.mesh3DLighting()->descriptor());
        }
        return Core::success();
    }

    [[nodiscard]] Core::Status validateMesh3DMaterialAlphaBindings(
        const RenderFrame& frame) const noexcept
    {
        const auto validateItems = [this, &frame](const auto items) noexcept -> Core::Status {
            for (const auto& item : items)
            {
                const FrameResourceDescriptor* material = frame.resources.resolve(
                    item.material, FrameResourceKind::Mesh3DMaterial);
                if (material == nullptr ||
                    material->deviceBindingKey >
                        static_cast<u64>((std::numeric_limits<u32>::max)()))
                {
                    return Core::failure(
                        RenderErrorCode::InvalidFrameResource,
                        "NullRender Mesh3D item references an invalid material resource");
                }
                const u32 materialKey = static_cast<u32>(material->deviceBindingKey);
                const auto binding = materialBindings_.find(materialKey);
                const Mesh3DAlphaMode resolvedAlphaMode =
                    binding == materialBindings_.end() ? Mesh3DAlphaMode::Opaque
                                                       : binding->second.alphaMode;
                if (resolvedAlphaMode != item.alphaMode)
                {
                    return Core::failure(
                        RenderErrorCode::InvalidFrameResource,
                        "NullRender Mesh3D item alpha mode does not match its material binding");
                }
            }
            return Core::success();
        };

        if (auto status = validateItems(frame.primaryWorldScene.meshes3D()); !status)
        {
            return status;
        }
        return validateItems(frame.primaryWorldScene.skinnedMeshes3D());
    }

    // Binding-level preflight: a bound static key must map to a non-skinned
    // slot, a bound skinned key must map to a skinned slot whose joint count
    // matches the item palette. Unbound keys stay tolerated like the static
    // path (bindings may arrive later; bgfx substitutes its fixture).
    [[nodiscard]] Core::Status validateSkinnedMesh3DBindings(const RenderFrame& frame) const noexcept
    {
        for (const RenderMesh3DItem& mesh : frame.primaryWorldScene.meshes3D())
        {
            const FrameResourceDescriptor* geometry =
                frame.resources.resolve(mesh.mesh, FrameResourceKind::Mesh3DGeometry);
            if (geometry == nullptr)
            {
                continue;
            }
            const MeshSlot* slot = boundMeshSlot(static_cast<u32>(geometry->deviceBindingKey));
            if (slot != nullptr && slot->skinned)
            {
                return Core::failure(
                    RenderErrorCode::InvalidFrameResource,
                    "NullRender static Mesh3D item resolves a skinned mesh binding");
            }
        }
        for (const RenderSkinnedMesh3DItem& mesh : frame.primaryWorldScene.skinnedMeshes3D())
        {
            const FrameResourceDescriptor* geometry =
                frame.resources.resolve(mesh.mesh, FrameResourceKind::SkinnedMesh3DGeometry);
            if (geometry == nullptr)
            {
                continue;
            }
            const MeshSlot* slot = boundMeshSlot(static_cast<u32>(geometry->deviceBindingKey));
            if (slot == nullptr)
            {
                continue;
            }
            if (!slot->skinned)
            {
                return Core::failure(
                    RenderErrorCode::InvalidFrameResource,
                    "NullRender SkinnedMesh3D item resolves a non-skinned mesh binding");
            }
            if (slot->jointCount != mesh.paletteJointCount)
            {
                return Core::failure(
                    RenderErrorCode::InvalidFrameResource,
                    "NullRender SkinnedMesh3D palette joint count does not match the bound skeleton");
            }
        }
        return Core::success();
    }

    [[nodiscard]] const MeshSlot* boundMeshSlot(u32 meshKey) const noexcept
    {
        const auto binding = meshBindings_.find(meshKey);
        if (binding == meshBindings_.end())
        {
            return nullptr;
        }
        const GpuMeshId id = binding->second;
        if (id.index >= meshes_.size() || !meshes_[id.index].live ||
            meshes_[id.index].generation != id.generation)
        {
            return nullptr;
        }
        return &meshes_[id.index];
    }

    [[nodiscard]] Core::Status validateUIResources(const RenderFrame& frame) const noexcept
    {
        for (const UIDrawCommand& command : frame.primaryWindowUIDisplayList.commands())
        {
            if (command.kind != UIDrawCommandKind::ImageQuad)
            {
                continue;
            }
            const FrameResourceDescriptor* descriptor =
                frame.resources.resolve(command.texture, FrameResourceKind::Texture2D);
            if (descriptor == nullptr ||
                descriptor->deviceBindingKey > static_cast<u64>((std::numeric_limits<u32>::max)()))
            {
                return Core::failure(
                    RenderErrorCode::InvalidFrameResource,
                    "NullRender UI image texture ref is stale, cross-packet, wrong-kind, or out of binding range");
            }
            const auto binding = textureBindings_.find(static_cast<u32>(descriptor->deviceBindingKey));
            if (binding == textureBindings_.end() || !binding->second || !isLiveTexture(binding->second))
            {
                return Core::failure(RenderErrorCode::InvalidFrameResource,
                                     "NullRender UI image texture binding is missing or no longer live");
            }
        }
        return Core::success();
    }

    [[nodiscard]] bool isLiveTexture(GpuTextureId texture) const noexcept
    {
        return !texture || (texture.owner == resourceOwnerId() && texture.index < textures_.size() &&
                            textures_[texture.index].live &&
                            textures_[texture.index].generation == texture.generation);
    }

    // Unlike isLiveTexture, an empty handle is NOT live here: every post-process
    // binding key must name a real target, and accepting a default-constructed id
    // would let an unbound key silently resolve.
    [[nodiscard]] bool isLiveRenderTexture(GpuRenderTextureId target) const noexcept
    {
        return target && target.owner == resourceOwnerId() &&
               target.index < renderTextures_.size() && renderTextures_[target.index].live &&
               renderTextures_[target.index].generation == target.generation;
    }

    // Like isLiveRenderTexture and unlike isLiveTexture, an empty handle is NOT live: every shader
    // binding key must name a real program, and accepting a default-constructed id would let an
    // unbound key resolve and draw with whatever the previous batch left set.
    [[nodiscard]] bool isLiveShader(GpuShaderId shader) const noexcept
    {
        return shader && shader.owner == resourceOwnerId() && shader.index < shaders_.size() &&
               shaders_[shader.index].live &&
               shaders_[shader.index].generation == shader.generation;
    }

    // Runs the chain for real rather than merely accepting it: builds the extension
    // schedule and drives the shared reference math over a probe pixel. That makes
    // the Null device an actual consumer, so "the chain did nothing" is a test
    // failure here instead of an invisible no-op in a product.
    [[nodiscard]] static Core::Result<LinearRgba> evaluatePostProcessProbe(
        const RenderPostProcessChainView& chain, const RenderPipelineSchedule& schedule) noexcept
    {
        // Scene-linear probe. The Null device has no framebuffer, so one pixel is
        // enough to prove the operators are wired and finite.
        LinearRgba probe{0.75F, 0.5F, 0.25F, 1.0F};
        for (const RenderPipelinePassPlan& pass : schedule.passes())
        {
            switch (pass.kind)
            {
            case RenderPipelinePassKind::Fog:
                probe = applyFogToLinearColor(probe, ProbeCameraDistanceMeters, chain.fog);
                break;
            case RenderPipelinePassKind::BloomPrefilter:
                probe = bloomPrefilterLinearColor(probe, chain.bloom);
                break;
            case RenderPipelinePassKind::ToneMapping:
                probe = toneMapLinearColor(probe, chain.toneMapping);
                break;
            default:
                break;
            }
        }
        if (!std::isfinite(probe.r) || !std::isfinite(probe.g) || !std::isfinite(probe.b) ||
            !std::isfinite(probe.a))
        {
            return Core::failure(RenderErrorCode::InvalidPostProcessChain,
                                 "Post-process reference math produced a non-finite result");
        }

        return probe;
    }

    [[nodiscard]] Core::Status validatePostProcessChain(const RenderFrame& frame) noexcept
    {
        const RenderPostProcessChainView& chain = frame.postProcess;
        if (!chain.enabled())
        {
            return Core::success();
        }
        if (auto status = validateRenderPostProcessChain(chain); !status)
        {
            return status;
        }
        // Null validates the same typed program binding as the GPU backend. It
        // cannot execute arbitrary compiled fragment code or predict its pixels.
        for (const RenderPostProcessStep& step : chain.customSteps)
        {
            if (step.kind == RenderPostProcessStepKind::CustomShader)
            {
                const auto binding = shaderBindings_.find(step.shaderBindingKey);
                if (binding == shaderBindings_.end() || !isLiveShader(binding->second) ||
                    shaders_[binding->second.index].shaderKind != GpuShaderKind::PostProcess)
                    return Core::failure(RenderErrorCode::ShaderNotFound,
                                         "A post-process step requires a live PostProcess shader binding");
                if (const auto values = shaderUniformBindings_.find(step.shaderUniformBindingKey);
                    values != shaderUniformBindings_.end())
                    for (const auto& texture : values->second.textures)
                        if (!texture.texture || texture.texture.owner != resourceOwnerId() ||
                            !isLiveTexture(texture.texture))
                            return Core::failure(RenderErrorCode::TextureNotFound,
                                                 "A post-process material references a retired texture");
            }
        }

        return Detail::validatePostProcessResources(chain, frame.primaryWorldScene,
            [this](u32 key) -> std::optional<Detail::RenderTextureResourceView> {
                const auto binding = renderTextureBindings_.find(key);
                if (binding == renderTextureBindings_.end() || !isLiveRenderTexture(binding->second))
                    return std::nullopt;
                return Detail::RenderTextureResourceView{
                    binding->second, renderTextures_[binding->second.index].desc};
            });
    }

    [[nodiscard]] bool isLiveEnvironmentMap(GpuEnvironmentMapId environmentMap) const noexcept
    {
        return environmentMap.owner == resourceOwnerId() &&
               environmentMap.index < environmentMaps_.size() &&
               environmentMaps_[environmentMap.index].live &&
               environmentMaps_[environmentMap.index].generation == environmentMap.generation;
    }

    [[nodiscard]] Mesh3DMaterialBindingDesc materialBindingOrDefault(u32 materialKey) const noexcept
    {
        const auto existing = materialBindings_.find(materialKey);
        return existing == materialBindings_.end() ? Mesh3DMaterialBindingDesc{} : existing->second;
    }

    [[nodiscard]] Core::Status commitMaterialBinding(
        u32 materialKey, const Mesh3DMaterialBindingDesc& binding) noexcept
    {
        try
        {
            materialBindings_.insert_or_assign(materialKey, binding);
            return Core::success();
        }
        catch (const std::bad_alloc&)
        {
            return Core::failure(Core::CoreErrorCode::OutOfMemory);
        }
        catch (const std::length_error&)
        {
            return Core::failure(Core::CoreErrorCode::CapacityExceeded);
        }
    }

    Detail::RenderSurfaceStateTracker surfaceStateTracker_;
    RenderStatistics statistics_{};
    std::vector<TextureSlot> textures_{};
    std::unordered_map<u32, GpuTextureId> textureBindings_{};
    std::vector<EnvironmentMapSlot> environmentMaps_{};
    std::vector<RenderTextureSlot> renderTextures_{};
    std::unordered_map<u32, GpuRenderTextureId> renderTextureBindings_{};
    std::vector<ShaderSlot> shaders_{};
    std::unordered_map<u32, GpuShaderId> shaderBindings_{};
    // Both halves of one key, mirroring the bgfx backend: a material's numbers and textures travel
    // together, and each is cleared by its own empty table.
    struct ShaderBindingValues final {
        std::vector<GpuShaderUniformValue> values{};
        std::vector<GpuShaderTextureValue> textures{};
    };
    std::unordered_map<u32, ShaderBindingValues> shaderUniformBindings_{};
    // Result of the last executed chain's probe pixel. Kept so a headless test can
    // assert the operators actually changed the color.
    LinearRgba lastPostProcessProbe_{};
    std::optional<Mesh3DImageBasedLightingDesc> mesh3DImageBasedLighting_{};
    std::vector<MeshSlot> meshes_{};
    std::unordered_map<u32, GpuMeshId> meshBindings_{};
    std::unordered_map<u32, Mesh3DMaterialBindingDesc> materialBindings_{};
    std::vector<Mesh3DDirectionalLight> directionalLights_{
        Mesh3DDirectionalLight{
            .directionTowardLightX = 0.4F,
            .directionTowardLightY = 0.85F,
            .directionTowardLightZ = 0.35F,
            .colorR = 1.0F,
            .colorG = 0.98F,
            .colorB = 0.92F,
        }};
    std::vector<Mesh3DPointLight> pointLights_{};
    std::vector<Mesh3DSpotLight> spotLights_{};
    std::optional<Mesh3DCascadedDirectionalShadow> cascadedDirectionalShadow_{};
    std::optional<Mesh3DPointLightShadow> pointLightShadow_{};
    std::optional<Mesh3DSpotLightShadow> spotLightShadow_{};
    float ambientScale_ = 0.18F;
    u64 nextFrameIndex_ = 0;
    u64 nextSubmissionIndex_ = 0;
    bool frameOpen_ = false;
    bool stopped_ = false;
    bool vsyncEnabled_ = true;
};

} // namespace

Core::Result<std::unique_ptr<IRenderDevice>> createNullRenderDevice(const RenderDeviceCreateParams& params)
{
    if (auto status = validateShadowMapExtentConfig(params.shadowMapExtents); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (!RenderDeviceCreateParams::isSupportedDrawCallCapacity(params.drawCallCapacity) ||
        !RenderDeviceCreateParams::isSupportedTransientBufferSize(params.transientVertexBufferBytes) ||
        !RenderDeviceCreateParams::isSupportedTransientBufferSize(params.transientIndexBufferBytes))
    {
        return Core::failure(RenderErrorCode::DeviceInitializationFailed,
                             "Invalid render draw-call or transient buffer capacity");
    }
    // The Null device implements no graphics API, so it can only honour Automatic.
    // Accepting an explicit request would make a headless run look like it satisfied
    // "I need Vulkan", which is exactly the silent substitution this selection exists
    // to prevent.
    if (params.rendererApi != RendererApi::Automatic)
    {
        return Core::failure(RenderErrorCode::DeviceInitializationFailed,
                             "The Null render device implements no graphics API and cannot honour an "
                             "explicit Render::RendererApi request");
    }
    auto surfaceStateTracker = Detail::RenderSurfaceStateTracker::create(params.initialPrimaryWindowSurface);
    if (!surfaceStateTracker)
    {
        return Core::failure(std::move(surfaceStateTracker.error()));
    }

    std::unique_ptr<IRenderDevice> renderDevice =
        std::make_unique<NullRenderDevice>(std::move(*surfaceStateTracker), params.vsync);
    return renderDevice;
}

} // namespace Tina::Render
