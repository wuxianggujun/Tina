#include <tina/render/RenderScene.hpp>

#include <tina/math/Mat4.hpp>
#include <tina/math/Quaternion.hpp>
#include <tina/math/Vec.hpp>
#include <tina/render/RenderErrors.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Tina::Render {

namespace Detail {

// Owns the per-frame lighting arrays the writer copies caller spans into. The
// builder holds this by pointer, so the containers are constructed exactly once
// inside Create's try block where a failed allocation becomes a Result.
struct RenderSceneLightingStorage final {
    explicit RenderSceneLightingStorage(std::pmr::memory_resource& resource)
        : spriteLights(&resource), spriteShadows(&resource), directionalLights(&resource),
          pointLights(&resource), spotLights(&resource)
    {
    }

    std::pmr::vector<Sprite2DPointLight> spriteLights;
    std::pmr::vector<Sprite2DShadowSegment> spriteShadows;
    std::pmr::vector<Mesh3DDirectionalLight> directionalLights;
    std::pmr::vector<Mesh3DPointLight> pointLights;
    std::pmr::vector<Mesh3DSpotLight> spotLights;
};

} // namespace Detail

namespace {

inline constexpr float Pi = 3.14159265358979323846F;
inline constexpr u64 FnvOffset = 14695981039346656037ULL;
inline constexpr u64 FnvPrime = 1099511628211ULL;

[[nodiscard]] bool finite(float value) noexcept
{
    return std::isfinite(value);
}

// Math::normalized reports failure by returning the zero quaternion; this boundary
// turns that into the structured Error the writer contract requires. The two
// rejection cases stay distinct because their messages name different causes.
[[nodiscard]] Core::Result<Math::Quaternion> normalizedQuaternion(const RenderPose3DInput& pose)
{
    const Math::Quaternion authored{
        pose.rotationX, pose.rotationY, pose.rotationZ, pose.rotationW};
    const double lengthSquared = static_cast<double>(authored.x) * authored.x +
                                 static_cast<double>(authored.y) * authored.y +
                                 static_cast<double>(authored.z) * authored.z +
                                 static_cast<double>(authored.w) * authored.w;
    if (!std::isfinite(lengthSquared) || lengthSquared <= Math::MinimumNormalizableLengthSquared)
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene 3D rotation quaternion is invalid");
    }
    const Math::Quaternion normalized = Math::normalized(authored);
    if (!Math::isFinite(normalized))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene 3D rotation normalization overflowed");
    }
    return normalized;
}

// Column-major, and handed to the backend unchanged. Math::fromTrs produces the
// same element order this function built by hand before Tina::Math existed.
[[nodiscard]] std::array<float, 16> makeColumnMajorWorldTransform(
    const RenderTransform3DInput& transform,
    Math::Quaternion rotation) noexcept
{
    return Math::fromTrs(
               Math::Vec3{transform.pose.positionX, transform.pose.positionY,
                   transform.pose.positionZ},
               rotation,
               Math::Vec3{transform.scaleX, transform.scaleY, transform.scaleZ})
        .columns;
}

[[nodiscard]] bool finiteViewport(const RenderNormalizedViewport& viewport) noexcept
{
    if (!finite(viewport.x) || !finite(viewport.y) || !finite(viewport.width) || !finite(viewport.height) ||
        viewport.x < 0.0F || viewport.y < 0.0F || viewport.width <= 0.0F || viewport.height <= 0.0F)
    {
        return false;
    }
    const double right = static_cast<double>(viewport.x) + static_cast<double>(viewport.width);
    const double bottom = static_cast<double>(viewport.y) + static_cast<double>(viewport.height);
    return right <= 1.0 && bottom <= 1.0;
}

[[nodiscard]] bool validPixelSnapPolicy(RenderPixelSnapPolicy policy) noexcept
{
    return policy == RenderPixelSnapPolicy::Disabled || policy == RenderPixelSnapPolicy::CameraTranslation ||
           policy == RenderPixelSnapPolicy::CameraAndSprites;
}

[[nodiscard]] float snapCoordinate(float value, float pixelsPerMeter) noexcept
{
    if (!finite(value) || !finite(pixelsPerMeter) || pixelsPerMeter <= 0.0F)
    {
        return value;
    }
    const double snapped = std::round(static_cast<double>(value) * pixelsPerMeter) / pixelsPerMeter;
    return finite(static_cast<float>(snapped)) ? static_cast<float>(snapped) : value;
}

[[nodiscard]] bool finiteColor(RenderLinearColor color) noexcept
{
    return finite(color.red) && finite(color.green) && finite(color.blue) && finite(color.alpha) &&
           color.red >= 0.0F && color.red <= 1.0F && color.green >= 0.0F && color.green <= 1.0F &&
           color.blue >= 0.0F && color.blue <= 1.0F && color.alpha >= 0.0F && color.alpha <= 1.0F;
}

template <typename Value>
[[nodiscard]] bool checkedStorageBytes(u32 count, usize& bytes) noexcept
{
    const usize elementCount = static_cast<usize>(count);
    if (elementCount > (std::numeric_limits<usize>::max)() / sizeof(Value))
    {
        return false;
    }
    bytes = elementCount * sizeof(Value);
    return true;
}

void hashByte(u64& hash, u8 value) noexcept
{
    hash ^= value;
    hash *= FnvPrime;
}

template <typename Value>
void hashUnsigned(u64& hash, Value value) noexcept
{
    using Unsigned = std::make_unsigned_t<Value>;
    Unsigned unsignedValue = static_cast<Unsigned>(value);
    for (usize shift = 0; shift < sizeof(Value); ++shift)
    {
        hashByte(hash, static_cast<u8>(unsignedValue >> (shift * 8U)));
    }
}

[[nodiscard]] Core::Status buildStateFailure(Core::ErrorCode code, std::string_view message)
{
    return Core::failure(code, message);
}

[[nodiscard]] u32 depthBucket(float cameraDepth, const RenderPerspectiveCamera& camera) noexcept
{
    const double normalized = std::clamp(
        (static_cast<double>(cameraDepth) - camera.nearPlaneMeters) /
            (static_cast<double>(camera.farPlaneMeters) - camera.nearPlaneMeters),
        0.0, 1.0);
    return static_cast<u32>(std::llround(normalized * 65'535.0));
}

[[nodiscard]] bool sameMeshBatch(const RenderMesh3DItem& left, const RenderMesh3DItem& right) noexcept
{
    return left.mesh == right.mesh && left.material == right.material &&
           left.submeshIndex == right.submeshIndex && left.alphaMode == right.alphaMode &&
           left.doubleSided == right.doubleSided && left.shader == right.shader &&
           left.shaderUniforms == right.shaderUniforms;
}

} // namespace

Core::Status validateRenderSceneCapacity(const RenderSceneCapacity& capacity) noexcept
{
    if (capacity.spriteCapacity == 0 || capacity.spriteCapacity > RenderSceneCapacity::MaximumSpriteCapacity ||
        capacity.mesh3DItemCapacity == 0 ||
        capacity.mesh3DItemCapacity > RenderSceneCapacity::MaximumMesh3DItemCapacity ||
        capacity.mesh3DBatchCapacity == 0 ||
        capacity.mesh3DBatchCapacity > RenderSceneCapacity::MaximumMesh3DBatchCapacity ||
        capacity.skinnedMesh3DItemCapacity == 0 ||
        capacity.skinnedMesh3DItemCapacity > RenderSceneCapacity::MaximumSkinnedMesh3DItemCapacity ||
        capacity.particle3DItemCapacity == 0 ||
        capacity.particle3DItemCapacity > RenderSceneCapacity::MaximumParticle3DItemCapacity ||
        capacity.transparent3DDrawCapacity == 0 ||
        capacity.transparent3DDrawCapacity > RenderSceneCapacity::MaximumTransparent3DDrawCapacity ||
        capacity.skinnedMesh3DPaletteJointCapacity < MaxSkinnedMesh3DPaletteJointCount ||
        capacity.skinnedMesh3DPaletteJointCapacity >
            RenderSceneCapacity::MaximumSkinnedMesh3DPaletteJointCapacity)
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneCapacity,
                             "RenderScene capacity is outside the supported range");
    }
    return Core::success();
}

Core::Result<RenderSceneBuilder> RenderSceneBuilder::Create(RenderSceneCapacity capacity,
                                                            std::pmr::memory_resource& storage)
{
    if (auto status = validateRenderSceneCapacity(capacity); !status)
    {
        return Core::failure(std::move(status.error()));
    }

    // Configured capacities bound the submitted frame. Reserve only a small
    // working set at startup. No array is shared outside the builder until commit.
    const RenderSceneCapacity reserved{
        .spriteCapacity = (std::min)(capacity.spriteCapacity, 128U),
        .mesh3DItemCapacity = (std::min)(capacity.mesh3DItemCapacity, 32U),
        .mesh3DBatchCapacity = (std::min)(capacity.mesh3DBatchCapacity, 16U),
        .skinnedMesh3DItemCapacity = (std::min)(capacity.skinnedMesh3DItemCapacity, 4U),
        .particle3DItemCapacity = (std::min)(capacity.particle3DItemCapacity, 32U),
        .transparent3DDrawCapacity = (std::min)(capacity.transparent3DDrawCapacity, 32U),
        .skinnedMesh3DPaletteJointCapacity = (std::min)(capacity.skinnedMesh3DPaletteJointCapacity, 128U),
    };
    usize spriteBytes = 0;
    usize mesh3DBytes = 0;
    usize mesh3DBatchBytes = 0;
    usize skinnedMesh3DBytes = 0;
    usize particle3DBytes = 0;
    usize transparent3DDrawBytes = 0;
    usize skinnedPaletteFloatCount = 0;
    usize skinnedPaletteBytes = 0;
    if (!checkedStorageBytes<RenderSprite2DItem>(reserved.spriteCapacity, spriteBytes) ||
        !checkedStorageBytes<RenderMesh3DItem>(reserved.mesh3DItemCapacity, mesh3DBytes) ||
        !checkedStorageBytes<RenderMesh3DBatch>(reserved.mesh3DBatchCapacity, mesh3DBatchBytes) ||
        !checkedStorageBytes<RenderSkinnedMesh3DItem>(reserved.skinnedMesh3DItemCapacity, skinnedMesh3DBytes) ||
        !checkedStorageBytes<RenderParticle3DItem>(reserved.particle3DItemCapacity, particle3DBytes) ||
        !checkedStorageBytes<RenderTransparent3DDraw>(reserved.transparent3DDrawCapacity,
                                                     transparent3DDrawBytes))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneCapacity,
                             "RenderScene capacity exceeds addressable storage");
    }
    skinnedPaletteFloatCount = static_cast<usize>(reserved.skinnedMesh3DPaletteJointCapacity) *
                               SkinnedMesh3DPaletteFloatsPerJoint;
    if (skinnedPaletteFloatCount > (std::numeric_limits<usize>::max)() / sizeof(float))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneCapacity,
                             "RenderScene capacity exceeds addressable storage");
    }
    skinnedPaletteBytes = skinnedPaletteFloatCount * sizeof(float);

    RenderSprite2DItem* sprites = nullptr;
    RenderMesh3DItem* meshes3D = nullptr;
    RenderMesh3DBatch* mesh3DBatches = nullptr;
    RenderSkinnedMesh3DItem* skinnedMeshes3D = nullptr;
    RenderParticle3DItem* particles3D = nullptr;
    RenderTransparent3DDraw* transparent3DDraws = nullptr;
    float* skinnedMesh3DPalette = nullptr;
    Detail::RenderSceneLightingStorage* lighting = nullptr;
    try
    {
        sprites = static_cast<RenderSprite2DItem*>(storage.allocate(spriteBytes, alignof(RenderSprite2DItem)));
        meshes3D = static_cast<RenderMesh3DItem*>(storage.allocate(mesh3DBytes, alignof(RenderMesh3DItem)));
        mesh3DBatches =
            static_cast<RenderMesh3DBatch*>(storage.allocate(mesh3DBatchBytes, alignof(RenderMesh3DBatch)));
        skinnedMeshes3D = static_cast<RenderSkinnedMesh3DItem*>(
            storage.allocate(skinnedMesh3DBytes, alignof(RenderSkinnedMesh3DItem)));
        particles3D = static_cast<RenderParticle3DItem*>(
            storage.allocate(particle3DBytes, alignof(RenderParticle3DItem)));
        transparent3DDraws = static_cast<RenderTransparent3DDraw*>(
            storage.allocate(transparent3DDrawBytes, alignof(RenderTransparent3DDraw)));
        skinnedMesh3DPalette = static_cast<float*>(storage.allocate(skinnedPaletteBytes, alignof(float)));
        lighting = static_cast<Detail::RenderSceneLightingStorage*>(
            storage.allocate(sizeof(Detail::RenderSceneLightingStorage),
                             alignof(Detail::RenderSceneLightingStorage)));
        new (lighting) Detail::RenderSceneLightingStorage{storage};
    }
    catch (const std::bad_alloc&)
    {
        // A throwing placement-new destroys the subobjects it built but never
        // releases these bytes, so the raw block is ours to return either way.
        if (lighting != nullptr)
        {
            storage.deallocate(lighting, sizeof(Detail::RenderSceneLightingStorage),
                               alignof(Detail::RenderSceneLightingStorage));
        }
        if (skinnedMesh3DPalette != nullptr)
        {
            storage.deallocate(skinnedMesh3DPalette, skinnedPaletteBytes, alignof(float));
        }
        if (transparent3DDraws != nullptr)
        {
            storage.deallocate(transparent3DDraws, transparent3DDrawBytes,
                               alignof(RenderTransparent3DDraw));
        }
        if (particles3D != nullptr)
        {
            storage.deallocate(particles3D, particle3DBytes, alignof(RenderParticle3DItem));
        }
        if (skinnedMeshes3D != nullptr)
        {
            storage.deallocate(skinnedMeshes3D, skinnedMesh3DBytes, alignof(RenderSkinnedMesh3DItem));
        }
        if (mesh3DBatches != nullptr)
        {
            storage.deallocate(mesh3DBatches, mesh3DBatchBytes, alignof(RenderMesh3DBatch));
        }
        if (meshes3D != nullptr)
        {
            storage.deallocate(meshes3D, mesh3DBytes, alignof(RenderMesh3DItem));
        }
        if (sprites != nullptr)
        {
            storage.deallocate(sprites, spriteBytes, alignof(RenderSprite2DItem));
        }
        return Core::failure(RenderErrorCode::RenderSceneStorageAllocationFailed,
                             "RenderScene initial storage allocation failed");
    }
    return RenderSceneBuilder{capacity, reserved, storage, lighting, sprites, meshes3D, mesh3DBatches,
                              skinnedMeshes3D, particles3D, transparent3DDraws, skinnedMesh3DPalette};
}

RenderSceneBuilder::RenderSceneBuilder(RenderSceneCapacity capacity, RenderSceneCapacity reserved,
                                       std::pmr::memory_resource& storage,
                                       Detail::RenderSceneLightingStorage* lighting,
                                       RenderSprite2DItem* sprites, RenderMesh3DItem* meshes3D,
                                       RenderMesh3DBatch* mesh3DBatches,
                                       RenderSkinnedMesh3DItem* skinnedMeshes3D,
                                       RenderParticle3DItem* particles3D,
                                       RenderTransparent3DDraw* transparent3DDraws,
                                       float* skinnedMesh3DPalette) noexcept
    : m_capacity(capacity), m_reserved(reserved), m_storage(&storage),
      m_lighting(lighting), m_sprites(sprites), m_meshes3D(meshes3D),
      m_mesh3DBatches(mesh3DBatches), m_skinnedMeshes3D(skinnedMeshes3D),
      m_particles3D(particles3D), m_transparent3DDraws(transparent3DDraws),
      m_skinnedMesh3DPalette(skinnedMesh3DPalette)
{
}

RenderSceneBuilder::RenderSceneBuilder(RenderSceneBuilder&& other) noexcept
    : m_capacity(other.m_capacity), m_reserved(other.m_reserved),
      m_storage(std::exchange(other.m_storage, nullptr)),
      m_lighting(std::exchange(other.m_lighting, nullptr)),
      m_sprites(std::exchange(other.m_sprites, nullptr)), m_meshes3D(std::exchange(other.m_meshes3D, nullptr)),
      m_mesh3DBatches(std::exchange(other.m_mesh3DBatches, nullptr)),
      m_skinnedMeshes3D(std::exchange(other.m_skinnedMeshes3D, nullptr)),
      m_particles3D(std::exchange(other.m_particles3D, nullptr)),
      m_transparent3DDraws(std::exchange(other.m_transparent3DDraws, nullptr)),
      m_skinnedMesh3DPalette(std::exchange(other.m_skinnedMesh3DPalette, nullptr)),
      m_spriteCount(std::exchange(other.m_spriteCount, 0)), m_mesh3DCount(std::exchange(other.m_mesh3DCount, 0)),
      m_mesh3DBatchCount(std::exchange(other.m_mesh3DBatchCount, 0)),
      m_skinnedMesh3DCount(std::exchange(other.m_skinnedMesh3DCount, 0)),
      m_particle3DCount(std::exchange(other.m_particle3DCount, 0)),
      m_opaqueMesh3DCount(std::exchange(other.m_opaqueMesh3DCount, 0)),
      m_opaqueSkinnedMesh3DCount(std::exchange(other.m_opaqueSkinnedMesh3DCount, 0)),
      m_transparent3DDrawCount(std::exchange(other.m_transparent3DDrawCount, 0)),
      m_skinnedMesh3DPaletteJointCount(std::exchange(other.m_skinnedMesh3DPaletteJointCount, 0)),
      m_camera(std::move(other.m_camera)),
      m_cameraCosine(other.m_cameraCosine), m_cameraSine(other.m_cameraSine),
      m_sprite2DLighting(std::move(other.m_sprite2DLighting)),
      m_perspectiveCamera(std::move(other.m_perspectiveCamera)),
      m_mesh3DLighting(std::move(other.m_mesh3DLighting)), m_clearColor(other.m_clearColor),
      m_frameParameters(other.m_frameParameters),
      m_candidateStatistics(other.m_candidateStatistics), m_publishedStatistics(other.m_publishedStatistics),
      m_statistics(other.m_statistics), m_stickyBuildError(std::move(other.m_stickyBuildError)), m_state(other.m_state)
{
    other.m_capacity = {};
    other.m_camera.reset();
    other.m_sprite2DLighting.reset();
    other.m_perspectiveCamera.reset();
    other.m_mesh3DLighting.reset();
    other.m_clearColor = DefaultSceneClearColor;
    other.m_frameParameters = {};
    other.m_candidateStatistics = {};
    other.m_publishedStatistics = {};
    other.m_statistics = {};
    other.m_stickyBuildError.reset();
    other.m_state = State::Ready;
}

RenderSceneBuilder::~RenderSceneBuilder()
{
    releaseStorage();
}

Core::Status RenderSceneBuilder::beginFrame(RenderSceneFrameParameters parameters)
{
    if (m_state == State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildAlreadyOpen,
                                 "A RenderScene build is already open");
    }
    if (parameters.primarySurfaceAspectRatio.has_value() &&
        (!finite(*parameters.primarySurfaceAspectRatio) || *parameters.primarySurfaceAspectRatio <= 0.0F))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene primary surface aspect ratio must be finite and positive");
    }

    clearCandidate();
    m_publishedStatistics = {};
    m_stickyBuildError.reset();
    m_frameParameters = parameters;
    m_state = State::Building;
    ++m_statistics.begunBuildCount;
    return Core::success();
}

RenderSceneWriter RenderSceneBuilder::writer() noexcept
{
    return RenderSceneWriter{*this};
}

Core::Status RenderSceneWriter::setCamera2D(const RenderCamera2DInput& camera)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->setCamera2D(camera);
}

Core::Result<RenderCamera2D> RenderSceneWriter::camera2D() const
{
    if (m_builder == nullptr || m_builder->m_state != RenderSceneBuilder::State::Building)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "Camera2D can only be read during scene extraction");
    }
    if (m_builder->m_stickyBuildError)
    {
        return Core::failure(*m_builder->m_stickyBuildError);
    }
    if (!m_builder->m_camera)
    {
        return Core::failure(RenderErrorCode::RenderSceneMissingCamera,
                             "Extract Camera2D before projection-aware sprites, tiles or effects");
    }
    return *m_builder->m_camera;
}

bool RenderSceneWriter::cullSprite2D(const Sprite2DQuad& quad) noexcept
{
    if (!m_builder || m_builder->m_state != RenderSceneBuilder::State::Building ||
        m_builder->m_stickyBuildError || !m_builder->m_camera) { return false; }
    const auto& camera = *m_builder->m_camera;
    auto projected = quad;
    if (camera.pixelSnap == RenderPixelSnapPolicy::CameraAndSprites)
    {
        projected.centerX = snapCoordinate(quad.centerX, camera.actualPixelsPerMeter);
        projected.centerY = snapCoordinate(quad.centerY, camera.actualPixelsPerMeter);
    }
    if (m_builder->intersectsCamera(projected, camera, m_builder->m_cameraCosine, m_builder->m_cameraSine))
        return false;
    ++m_builder->m_candidateStatistics.submittedSpriteCount;
    ++m_builder->m_candidateStatistics.culledSpriteCount;
    return true;
}

Core::Status RenderSceneWriter::addSprite2D(const RenderSprite2DInput& sprite)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->addSprite2D(sprite);
}

Core::Status RenderSceneWriter::setSprite2DLighting(const Sprite2DLightingDesc& lighting)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->setSprite2DLighting(lighting);
}

Core::Status RenderSceneWriter::setPerspectiveCamera(const RenderPerspectiveCameraInput& camera)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->setPerspectiveCamera(camera);
}

Core::Status RenderSceneWriter::addMesh3D(const RenderMesh3DInput& mesh)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->addMesh3D(mesh);
}

Core::Status RenderSceneWriter::addSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->addSkinnedMesh3D(mesh);
}

Core::Status RenderSceneWriter::addParticle3D(const RenderParticle3DInput& particle)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "A RenderScene writer must reference an open build");
    }
    return m_builder->addParticle3D(particle);
}

Core::Status RenderSceneWriter::setMesh3DLighting(const Mesh3DLightingDesc& lighting)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->setMesh3DLighting(lighting);
}

Core::Status RenderSceneWriter::setClearColor(const RenderLinearColor& color)
{
    if (m_builder == nullptr)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "The RenderScene writer is no longer attached to a builder");
    }
    return m_builder->setClearColor(color);
}

Core::Status RenderSceneBuilder::validateCamera(const RenderCamera2DInput& camera) const noexcept
{
    if (camera.stableCameraKey == 0 || !finite(camera.centerX) || !finite(camera.centerY) ||
        !finite(camera.rotationRadians) || !finite(camera.worldWidth) || !finite(camera.worldHeight) ||
        !finite(camera.actualPixelsPerMeter) || camera.worldWidth <= 0.0F || camera.worldHeight <= 0.0F ||
        camera.actualPixelsPerMeter <= 0.0F || !finiteViewport(camera.normalizedViewport) ||
        !validPixelSnapPolicy(camera.pixelSnap))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene Camera2D contains invalid projection or viewport values");
    }
    if (camera.isometricProjection.has_value() && !camera.isometricProjection->isValid())
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene Camera2D contains an invalid isometric projection");
    }
    if (camera.isometricProjection.has_value() && std::abs(camera.rotationRadians) > 1.0e-5F)
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene isometric Camera2D rotation must be zero");
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::validateSprite(const RenderSprite2DInput& sprite) const noexcept
{
    if (!sprite.texture || sprite.stableEntityKey == 0 || !sprite.quad.isValid() ||
        !Core::isValidColorTransform(sprite.colorTransform) ||
        !Core::isSupportedBlendMode(sprite.blendMode) ||
        !std::isfinite(sprite.sortDepth) || !finite(sprite.u0) || !finite(sprite.v0) || !finite(sprite.u1) ||
        !finite(sprite.v1) || sprite.u0 < 0.0F || sprite.v0 < 0.0F || sprite.u1 > 1.0F || sprite.v1 > 1.0F ||
        !(sprite.u0 < sprite.u1) || !(sprite.v0 < sprite.v1))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene Sprite2D contains invalid geometry or resource values");
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::validatePerspectiveCamera(const RenderPerspectiveCameraInput& camera) const noexcept
{
    const RenderPose3DInput& pose = camera.worldPose;
    if (camera.stableCameraKey == 0 || !finite(pose.positionX) || !finite(pose.positionY) ||
        !finite(pose.positionZ) || !finite(pose.rotationX) || !finite(pose.rotationY) ||
        !finite(pose.rotationZ) || !finite(pose.rotationW) || !finite(camera.verticalFovDegrees) ||
        !finite(camera.nearPlaneMeters) || !finite(camera.farPlaneMeters) || camera.verticalFovDegrees < 1.0F ||
        camera.verticalFovDegrees > 179.0F || camera.nearPlaneMeters <= 0.0F ||
        camera.farPlaneMeters <= camera.nearPlaneMeters || !finiteViewport(camera.normalizedViewport) ||
        !m_frameParameters.primarySurfaceAspectRatio.has_value())
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene PerspectiveCamera contains invalid pose, projection, or surface values");
    }
    if (auto rotation = normalizedQuaternion(pose); !rotation)
    {
        return Core::failure(std::move(rotation.error()));
    }
    const double viewportAspect = static_cast<double>(*m_frameParameters.primarySurfaceAspectRatio) *
                                  static_cast<double>(camera.normalizedViewport.width) /
                                  camera.normalizedViewport.height;
    if (!std::isfinite(viewportAspect) || viewportAspect <= 0.0 ||
        viewportAspect > (std::numeric_limits<float>::max)())
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene PerspectiveCamera viewport aspect is invalid");
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::validateMesh3D(const RenderMesh3DInput& mesh) const noexcept
{
    const RenderPose3DInput& pose = mesh.worldTransform.pose;
    const RenderBoundingSphereInput& bounds = mesh.localBounds;
    if (!mesh.mesh.hasValue() || !mesh.material.hasValue() || mesh.stableEntityKey == 0 || !finite(pose.positionX) ||
        !finite(pose.positionY) || !finite(pose.positionZ) || !finite(pose.rotationX) ||
        !finite(pose.rotationY) || !finite(pose.rotationZ) || !finite(pose.rotationW) ||
        !finite(mesh.worldTransform.scaleX) || !finite(mesh.worldTransform.scaleY) ||
        !finite(mesh.worldTransform.scaleZ) || mesh.worldTransform.scaleX <= 0.0F ||
        mesh.worldTransform.scaleY <= 0.0F || mesh.worldTransform.scaleZ <= 0.0F ||
        !finite(bounds.centerX) || !finite(bounds.centerY) || !finite(bounds.centerZ) || !finite(bounds.radius) ||
        bounds.radius <= 0.0F || !finiteColor(mesh.baseColorFactor) ||
        !isSupportedMesh3DAlphaMode(mesh.alphaMode))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene Mesh3D contains invalid geometry, transform, material, or resource values");
    }
    if (auto rotation = normalizedQuaternion(pose); !rotation)
    {
        return Core::failure(std::move(rotation.error()));
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::failBuild(Core::ErrorCode code, const char* message)
{
    if (!m_stickyBuildError.has_value())
    {
        m_stickyBuildError.emplace(code, message);
        if (code == RenderErrorCode::RenderSceneCapacityExceeded)
        {
            ++m_statistics.capacityFailureCount;
        }
        else
        {
            ++m_statistics.invalidInputFailureCount;
        }
    }
    return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                     m_stickyBuildError->origin});
}

template <typename T>
bool RenderSceneBuilder::ensureSpace(T*& items, u32& reserved, u32 limit, u32 used,
                                     u32 additional, usize stride)
{
    static_assert(std::is_nothrow_move_constructible_v<T>);
    if (additional <= reserved - used) { return true; }
    // The caller has checked the logical limit, including the palette stride.
    const u32 next = (std::min)(limit, (std::max)(used + additional, reserved * 2U));
    if (next > (std::numeric_limits<usize>::max)() / sizeof(T) / stride) { return false; }
    T* replacement = nullptr;
    try {
        replacement = static_cast<T*>(m_storage->allocate(sizeof(T) * stride * next, alignof(T)));
    } catch (const std::bad_alloc&) {
        return false;
    }
    std::uninitialized_move_n(items, stride * used, replacement);
    std::destroy_n(items, stride * used);
    m_storage->deallocate(items, sizeof(T) * stride * reserved, alignof(T));
    items = replacement;
    reserved = next;
    ++m_candidateStatistics.itemStorageGrowths;
    return true;
}

RenderCamera2D RenderCamera2D::fromInput(const RenderCamera2DInput& camera) noexcept
{
    RenderCamera2D resolved{
        .stableCameraKey = camera.stableCameraKey,
        .centerX = camera.centerX,
        .centerY = camera.centerY,
        .rotationRadians = camera.rotationRadians,
        .worldWidth = camera.worldWidth,
        .worldHeight = camera.worldHeight,
        .actualPixelsPerMeter = camera.actualPixelsPerMeter,
        .normalizedViewport = camera.normalizedViewport,
        .pixelSnap = camera.pixelSnap,
        .isometricProjection = camera.isometricProjection,
    };
    if (camera.pixelSnap != RenderPixelSnapPolicy::Disabled)
    {
        resolved.centerX = snapCoordinate(resolved.centerX, resolved.actualPixelsPerMeter);
        resolved.centerY = snapCoordinate(resolved.centerY, resolved.actualPixelsPerMeter);
    }
    return resolved;
}

Core::Status RenderSceneBuilder::setCamera2D(const RenderCamera2DInput& camera)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before setting a camera");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (m_camera.has_value())
    {
        return failBuild(RenderErrorCode::RenderSceneCameraConflict,
                         "A RenderScene may contain only one active Camera2D");
    }
    if (auto status = validateCamera(camera); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    m_camera = RenderCamera2D::fromInput(camera);
    m_cameraCosine = std::cos(camera.rotationRadians);
    m_cameraSine = std::sin(camera.rotationRadians);
    ++m_candidateStatistics.cameraCount;
    m_candidateStatistics.camera2DCount = 1;
    return Core::success();
}

Core::Status RenderSceneBuilder::addSprite2D(const RenderSprite2DInput& sprite)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before adding a sprite");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (auto status = validateSprite(sprite); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    ++m_candidateStatistics.submittedSpriteCount;
    if (!sprite.visible)
    {
        ++m_candidateStatistics.prunedInvisibleCount;
        return Core::success();
    }
    if (!sprite.shader && Core::isFullyTransparent(sprite.colorTransform))
    {
        ++m_candidateStatistics.prunedTransparentCount;
        return Core::success();
    }
    if (m_spriteCount >= m_capacity.spriteCapacity)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene sprite capacity was exceeded");
    }

    if (!ensureSpace(m_sprites, m_reserved.spriteCapacity, m_capacity.spriteCapacity, m_spriteCount))
    {
        return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Sprite storage growth failed");
    }
    std::construct_at(&m_sprites[m_spriteCount], RenderSprite2DItem{
        .texture = sprite.texture,
        .normalTexture = sprite.normalTexture,
        .shader = sprite.shader,
        .shaderUniforms = sprite.shaderUniforms,
        .stableEntityKey = sprite.stableEntityKey,
        .insertionOrder = m_spriteCount,
        .quad = sprite.quad,
        .u0 = sprite.u0,
        .v0 = sprite.v0,
        .u1 = sprite.u1,
        .v1 = sprite.v1,
        .sortingLayer = sprite.sortingLayer,
        .sortDepth = sprite.sortDepth,
        .orderInLayer = sprite.orderInLayer,
        .colorTransform = sprite.colorTransform,
        .blendMode = sprite.blendMode,
        .flipX = sprite.flipX,
        .flipY = sprite.flipY,
    });
    ++m_spriteCount;
    return Core::success();
}

Core::Status RenderSceneBuilder::setPerspectiveCamera(const RenderPerspectiveCameraInput& camera)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before setting a perspective camera");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (m_perspectiveCamera.has_value())
    {
        return failBuild(RenderErrorCode::RenderSceneCameraConflict,
                         "A RenderScene may contain only one active PerspectiveCamera");
    }
    if (auto status = validatePerspectiveCamera(camera); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    auto rotationResult = normalizedQuaternion(camera.worldPose);
    if (!rotationResult)
    {
        return failBuild(rotationResult.error().code, rotationResult.error().message.c_str());
    }
    const Math::Quaternion rotation = *rotationResult;
    const Math::Vec3 forward = Math::rotate(rotation, Math::Vec3{0.0F, 0.0F, -1.0F});
    const Math::Vec3 up = Math::rotate(rotation, Math::Vec3{0.0F, 1.0F, 0.0F});
    const float aspectRatio = *m_frameParameters.primarySurfaceAspectRatio *
                              camera.normalizedViewport.width / camera.normalizedViewport.height;
    m_perspectiveCamera = RenderPerspectiveCamera{
        .stableCameraKey = camera.stableCameraKey,
        .positionX = camera.worldPose.positionX,
        .positionY = camera.worldPose.positionY,
        .positionZ = camera.worldPose.positionZ,
        .forwardX = forward.x,
        .forwardY = forward.y,
        .forwardZ = forward.z,
        .upX = up.x,
        .upY = up.y,
        .upZ = up.z,
        .verticalFovDegrees = camera.verticalFovDegrees,
        .nearPlaneMeters = camera.nearPlaneMeters,
        .farPlaneMeters = camera.farPlaneMeters,
        .aspectRatio = aspectRatio,
        .normalizedViewport = camera.normalizedViewport,
    };
    ++m_candidateStatistics.cameraCount;
    m_candidateStatistics.perspectiveCameraCount = 1;
    return Core::success();
}

Core::Status RenderSceneBuilder::addMesh3D(const RenderMesh3DInput& mesh)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before adding a 3D mesh");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (auto status = validateMesh3D(mesh); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    ++m_candidateStatistics.submittedMesh3DCount;
    if (!mesh.visible)
    {
        ++m_candidateStatistics.prunedInvisibleMesh3DCount;
        return Core::success();
    }
    if (m_mesh3DCount >= m_capacity.mesh3DItemCapacity)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene Mesh3D item capacity was exceeded");
    }

    auto rotationResult = normalizedQuaternion(mesh.worldTransform.pose);
    if (!rotationResult)
    {
        return failBuild(rotationResult.error().code, rotationResult.error().message.c_str());
    }
    const Math::Quaternion rotation = *rotationResult;
    const Math::Vec3 scaledLocalCenter =
        Math::Vec3{mesh.localBounds.centerX, mesh.localBounds.centerY, mesh.localBounds.centerZ} *
        Math::Vec3{mesh.worldTransform.scaleX, mesh.worldTransform.scaleY, mesh.worldTransform.scaleZ};
    const Math::Vec3 worldCenter =
        Math::Vec3{mesh.worldTransform.pose.positionX, mesh.worldTransform.pose.positionY,
            mesh.worldTransform.pose.positionZ} +
        Math::rotate(rotation, scaledLocalCenter);
    const float worldRadius = mesh.localBounds.radius *
                              std::max({mesh.worldTransform.scaleX, mesh.worldTransform.scaleY,
                                        mesh.worldTransform.scaleZ});
    const std::array<float, 16> worldTransform = makeColumnMajorWorldTransform(mesh.worldTransform, rotation);
    if (!Math::isFinite(worldCenter) || !finite(worldRadius) || worldRadius <= 0.0F ||
        !std::ranges::all_of(worldTransform, [](float value) noexcept { return finite(value); }))
    {
        return failBuild(RenderErrorCode::InvalidRenderSceneInput,
                         "RenderScene Mesh3D world transform or bounds overflowed");
    }

    if (!ensureSpace(m_meshes3D, m_reserved.mesh3DItemCapacity, m_capacity.mesh3DItemCapacity, m_mesh3DCount))
    {
        return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Mesh storage growth failed");
    }
    std::construct_at(&m_meshes3D[m_mesh3DCount], RenderMesh3DItem{
        .mesh = mesh.mesh,
        .material = mesh.material,
        .shader = mesh.shader,
        .shaderUniforms = mesh.shaderUniforms,
        .submeshIndex = mesh.submeshIndex,
        .stableEntityKey = mesh.stableEntityKey,
        .insertionOrder = m_mesh3DCount,
        .depthBucket = 0,
        .cameraDepth = 0.0F,
        .worldBoundsCenterX = worldCenter.x,
        .worldBoundsCenterY = worldCenter.y,
        .worldBoundsCenterZ = worldCenter.z,
        .worldBoundsRadius = worldRadius,
        .columnMajorWorldTransform = worldTransform,
        .baseColorFactor = mesh.baseColorFactor,
        .alphaMode = mesh.alphaMode,
        .doubleSided = mesh.doubleSided,
    });
    ++m_mesh3DCount;
    return Core::success();
}

Core::Status RenderSceneBuilder::validateSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh) const noexcept
{
    const RenderPose3DInput& pose = mesh.worldTransform.pose;
    const RenderBoundingSphereInput& bounds = mesh.localBounds;
    const usize paletteFloatCount = mesh.paletteColumnMajorJointMatrices.size();
    if (!mesh.mesh.hasValue() || !mesh.material.hasValue() || mesh.stableEntityKey == 0 ||
        !finite(pose.positionX) || !finite(pose.positionY) || !finite(pose.positionZ) ||
        !finite(pose.rotationX) || !finite(pose.rotationY) || !finite(pose.rotationZ) ||
        !finite(pose.rotationW) || !finite(mesh.worldTransform.scaleX) ||
        !finite(mesh.worldTransform.scaleY) || !finite(mesh.worldTransform.scaleZ) ||
        mesh.worldTransform.scaleX <= 0.0F || mesh.worldTransform.scaleY <= 0.0F ||
        mesh.worldTransform.scaleZ <= 0.0F || !finite(bounds.centerX) || !finite(bounds.centerY) ||
        !finite(bounds.centerZ) || !finite(bounds.radius) || bounds.radius <= 0.0F ||
        !finiteColor(mesh.baseColorFactor) || !isSupportedMesh3DAlphaMode(mesh.alphaMode))
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene SkinnedMesh3D contains invalid geometry, transform, material, or "
                             "resource values");
    }
    if (paletteFloatCount == 0 || (paletteFloatCount % SkinnedMesh3DPaletteFloatsPerJoint) != 0 ||
        paletteFloatCount / SkinnedMesh3DPaletteFloatsPerJoint > MaxSkinnedMesh3DPaletteJointCount)
    {
        return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                             "RenderScene SkinnedMesh3D palette must contain 1..256 column-major joint matrices");
    }
    for (const float value : mesh.paletteColumnMajorJointMatrices)
    {
        if (!finite(value))
        {
            return Core::failure(RenderErrorCode::InvalidRenderSceneInput,
                                 "RenderScene SkinnedMesh3D palette values must be finite");
        }
    }
    if (auto rotation = normalizedQuaternion(pose); !rotation)
    {
        return Core::failure(std::move(rotation.error()));
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::addSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before adding a skinned 3D mesh");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (auto status = validateSkinnedMesh3D(mesh); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    ++m_candidateStatistics.submittedSkinnedMesh3DCount;
    if (!mesh.visible)
    {
        ++m_candidateStatistics.prunedInvisibleSkinnedMesh3DCount;
        return Core::success();
    }
    if (m_skinnedMesh3DCount >= m_capacity.skinnedMesh3DItemCapacity)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene SkinnedMesh3D item capacity was exceeded");
    }
    const u32 paletteJointCount = static_cast<u32>(
        mesh.paletteColumnMajorJointMatrices.size() / SkinnedMesh3DPaletteFloatsPerJoint);
    if (paletteJointCount > m_capacity.skinnedMesh3DPaletteJointCapacity - m_skinnedMesh3DPaletteJointCount)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene SkinnedMesh3D palette pool capacity was exceeded");
    }

    auto rotationResult = normalizedQuaternion(mesh.worldTransform.pose);
    if (!rotationResult)
    {
        return failBuild(rotationResult.error().code, rotationResult.error().message.c_str());
    }
    const Math::Quaternion rotation = *rotationResult;
    const Math::Vec3 scaledLocalCenter =
        Math::Vec3{mesh.localBounds.centerX, mesh.localBounds.centerY, mesh.localBounds.centerZ} *
        Math::Vec3{mesh.worldTransform.scaleX, mesh.worldTransform.scaleY, mesh.worldTransform.scaleZ};
    const Math::Vec3 worldCenter =
        Math::Vec3{mesh.worldTransform.pose.positionX, mesh.worldTransform.pose.positionY,
            mesh.worldTransform.pose.positionZ} +
        Math::rotate(rotation, scaledLocalCenter);
    const float worldRadius = mesh.localBounds.radius *
                              std::max({mesh.worldTransform.scaleX, mesh.worldTransform.scaleY,
                                        mesh.worldTransform.scaleZ});
    const std::array<float, 16> worldTransform = makeColumnMajorWorldTransform(mesh.worldTransform, rotation);
    if (!Math::isFinite(worldCenter) || !finite(worldRadius) || worldRadius <= 0.0F ||
        !std::ranges::all_of(worldTransform, [](float value) noexcept { return finite(value); }))
    {
        return failBuild(RenderErrorCode::InvalidRenderSceneInput,
                         "RenderScene SkinnedMesh3D world transform or bounds overflowed");
    }

    if (!ensureSpace(m_skinnedMeshes3D, m_reserved.skinnedMesh3DItemCapacity,
                     m_capacity.skinnedMesh3DItemCapacity, m_skinnedMesh3DCount) ||
        !ensureSpace(m_skinnedMesh3DPalette, m_reserved.skinnedMesh3DPaletteJointCapacity,
                     m_capacity.skinnedMesh3DPaletteJointCapacity, m_skinnedMesh3DPaletteJointCount,
                     paletteJointCount, SkinnedMesh3DPaletteFloatsPerJoint))
    {
        return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Skin storage growth failed");
    }
    const u32 paletteJointOffset = m_skinnedMesh3DPaletteJointCount;
    std::ranges::copy(mesh.paletteColumnMajorJointMatrices,
                      m_skinnedMesh3DPalette +
                          static_cast<usize>(paletteJointOffset) * SkinnedMesh3DPaletteFloatsPerJoint);
    m_skinnedMesh3DPaletteJointCount += paletteJointCount;

    std::construct_at(&m_skinnedMeshes3D[m_skinnedMesh3DCount], RenderSkinnedMesh3DItem{
        .mesh = mesh.mesh,
        .material = mesh.material,
        .shader = mesh.shader,
        .shaderUniforms = mesh.shaderUniforms,
        .submeshIndex = mesh.submeshIndex,
        .stableEntityKey = mesh.stableEntityKey,
        .insertionOrder = m_skinnedMesh3DCount,
        .depthBucket = 0,
        .cameraDepth = 0.0F,
        .worldBoundsCenterX = worldCenter.x,
        .worldBoundsCenterY = worldCenter.y,
        .worldBoundsCenterZ = worldCenter.z,
        .worldBoundsRadius = worldRadius,
        .columnMajorWorldTransform = worldTransform,
        .baseColorFactor = mesh.baseColorFactor,
        .paletteJointOffset = paletteJointOffset,
        .paletteJointCount = paletteJointCount,
        .alphaMode = mesh.alphaMode,
        .doubleSided = mesh.doubleSided,
    });
    ++m_skinnedMesh3DCount;
    return Core::success();
}

Core::Status RenderSceneBuilder::validateParticle3D(const RenderParticle3DInput& particle) const noexcept
{
    if (!particle.texture.hasValue() || particle.stableParticleKey == 0 || !finite(particle.worldX) ||
        !finite(particle.worldY) || !finite(particle.worldZ) || !finite(particle.widthMeters) ||
        !finite(particle.heightMeters) || particle.widthMeters <= 0.0F || particle.heightMeters <= 0.0F ||
        !finite(particle.rotationRadians) || !Core::isSupportedBlendMode(particle.blendMode))
    {
        return Core::failure(
            RenderErrorCode::InvalidRenderSceneInput,
            "RenderScene Particle3D contains an invalid texture, key, position, size, or blend mode");
    }
    return Core::success();
}

Core::Status RenderSceneBuilder::addParticle3D(const RenderParticle3DInput& particle)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before adding a 3D particle");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (auto status = validateParticle3D(particle); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    ++m_candidateStatistics.submittedParticle3DCount;
    if (!particle.visible)
    {
        ++m_candidateStatistics.prunedInvisibleParticle3DCount;
        return Core::success();
    }
    // A fully transparent particle contributes nothing under either blend state:
    // AlphaBlend leaves the destination untouched and Additive adds a premultiplied
    // zero. Dropping it here keeps it out of the sorted draw list entirely.
    if (particle.alpha == 0)
    {
        ++m_candidateStatistics.prunedTransparentParticle3DCount;
        return Core::success();
    }
    if (m_particle3DCount >= m_capacity.particle3DItemCapacity)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene Particle3D item capacity was exceeded");
    }

    // Conservative view-independent bound: the billboard rotates around the view
    // axis, so the circumscribed sphere of the quad's own diagonal covers every
    // rotation and every camera orientation.
    const double halfWidth = 0.5 * static_cast<double>(particle.widthMeters);
    const double halfHeight = 0.5 * static_cast<double>(particle.heightMeters);
    const double radius = std::sqrt(halfWidth * halfWidth + halfHeight * halfHeight);
    if (!std::isfinite(radius) || radius <= 0.0 ||
        radius > static_cast<double>((std::numeric_limits<float>::max)()))
    {
        return failBuild(RenderErrorCode::InvalidRenderSceneInput,
                         "RenderScene Particle3D billboard bounds overflowed");
    }

    if (!ensureSpace(m_particles3D, m_reserved.particle3DItemCapacity,
                     m_capacity.particle3DItemCapacity, m_particle3DCount))
    {
        return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Particle storage growth failed");
    }
    std::construct_at(&m_particles3D[m_particle3DCount], RenderParticle3DItem{
        .texture = particle.texture,
        .stableParticleKey = particle.stableParticleKey,
        .insertionOrder = m_particle3DCount,
        .worldX = particle.worldX,
        .worldY = particle.worldY,
        .worldZ = particle.worldZ,
        .widthMeters = particle.widthMeters,
        .heightMeters = particle.heightMeters,
        .rotationRadians = particle.rotationRadians,
        .worldBoundsRadius = static_cast<float>(radius),
        .red = particle.red,
        .green = particle.green,
        .blue = particle.blue,
        .alpha = particle.alpha,
        .blendMode = particle.blendMode,
    });
    ++m_particle3DCount;
    return Core::success();
}

Core::Status RenderSceneBuilder::setMesh3DLighting(const Mesh3DLightingDesc& lighting)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before setting 3D lighting");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (m_mesh3DLighting.has_value())
    {
        return failBuild(RenderErrorCode::RenderSceneLightingConflict,
                         "A RenderScene may contain only one Mesh3D lighting snapshot");
    }
    if (auto status = validateMesh3DLightingDesc(lighting); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    try
    {
        m_lighting->directionalLights.assign(lighting.directionalLights.begin(),
                                             lighting.directionalLights.end());
        m_lighting->pointLights.assign(lighting.pointLights.begin(), lighting.pointLights.end());
        m_lighting->spotLights.assign(lighting.spotLights.begin(), lighting.spotLights.end());
    }
    catch (const std::bad_alloc&)
    { return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Mesh3D lighting storage allocation failed"); }
    catch (const std::length_error&)
    { return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Mesh3D lighting exceeds addressable storage"); }
    RenderMesh3DLightingView snapshot;
    snapshot.m_directionalLights = m_lighting->directionalLights;
    snapshot.m_pointLights = m_lighting->pointLights;
    snapshot.m_spotLights = m_lighting->spotLights;
    snapshot.m_cascadedDirectionalShadow = lighting.cascadedDirectionalShadow;
    snapshot.m_pointLightShadow = lighting.pointLightShadow;
    snapshot.m_spotLightShadow = lighting.spotLightShadow;
    snapshot.m_ambientScale = lighting.ambientScale;
    m_mesh3DLighting = snapshot;
    m_candidateStatistics.mesh3DLightingConfigured = true;
    m_candidateStatistics.directionalLightCount = static_cast<u32>(snapshot.m_directionalLights.size());
    m_candidateStatistics.pointLight3DCount = static_cast<u32>(snapshot.m_pointLights.size());
    m_candidateStatistics.spotLight3DCount = static_cast<u32>(snapshot.m_spotLights.size());
    return Core::success();
}

Core::Status RenderSceneBuilder::setClearColor(const RenderLinearColor& color)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before setting the clear color");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (m_candidateStatistics.clearColorConfigured)
    {
        return failBuild(RenderErrorCode::InvalidSceneClearColor,
                         "A RenderScene may contain only one clear color");
    }
    // Linear radiance, so values above 1 are meaningful for lights but not for a
    // background: the surface cannot display more than full white, and letting an
    // over-range value through would silently clamp in the backend instead of here.
    if (!finite(color.red) || !finite(color.green) || !finite(color.blue) || !finite(color.alpha) ||
        color.red < 0.0F || color.green < 0.0F || color.blue < 0.0F || color.alpha < 0.0F ||
        color.red > 1.0F || color.green > 1.0F || color.blue > 1.0F || color.alpha > 1.0F)
    {
        return failBuild(RenderErrorCode::InvalidSceneClearColor,
                         "RenderScene clear color components must be finite and within [0, 1]");
    }

    m_clearColor = color;
    m_candidateStatistics.clearColorConfigured = true;
    return Core::success();
}

Core::Status RenderSceneBuilder::setSprite2DLighting(const Sprite2DLightingDesc& lighting)
{
    if (m_state != State::Building)
    {
        return buildStateFailure(RenderErrorCode::RenderSceneBuildNotOpen,
                                 "A RenderScene build must be open before setting 2D lighting");
    }
    if (m_stickyBuildError.has_value())
    {
        return Core::failure(Core::Error{m_stickyBuildError->code, m_stickyBuildError->message,
                                         m_stickyBuildError->origin});
    }
    if (m_sprite2DLighting.has_value())
    {
        return failBuild(RenderErrorCode::RenderSceneLightingConflict,
                         "A RenderScene may contain only one Sprite2D lighting snapshot");
    }
    if (auto status = validateSprite2DLightingDesc(lighting); !status)
    {
        return failBuild(status.error().code, status.error().message.c_str());
    }

    try
    {
        m_lighting->spriteLights.assign(lighting.pointLights.begin(), lighting.pointLights.end());
        m_lighting->spriteShadows.assign(lighting.shadowSegments.begin(), lighting.shadowSegments.end());
    }
    catch (const std::bad_alloc&)
    { return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Sprite2D lighting storage allocation failed"); }
    catch (const std::length_error&)
    { return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Sprite2D lighting exceeds addressable storage"); }
    RenderSprite2DLightingView snapshot;
    snapshot.m_pointLights = m_lighting->spriteLights;
    snapshot.m_shadowSegments = m_lighting->spriteShadows;
    snapshot.m_ambientScale = lighting.ambientScale;
    m_sprite2DLighting = snapshot;
    m_candidateStatistics.sprite2DLightingConfigured = true;
    m_candidateStatistics.pointLight2DCount = static_cast<u32>(snapshot.m_pointLights.size());
    m_candidateStatistics.shadowOccluder2DCount = static_cast<u32>(snapshot.m_shadowSegments.size());
    return Core::success();
}

bool RenderSceneBuilder::intersectsCamera(const Sprite2DQuad& quad,
                                          const RenderCamera2D& camera,
                                          float cameraCosine, float cameraSine) const noexcept
{
    const double relativeX = static_cast<double>(quad.centerX) - camera.centerX;
    const double relativeY = static_cast<double>(quad.centerY) - camera.centerY;
    const double localX = relativeX * cameraCosine + relativeY * cameraSine;
    const double localY = -relativeX * cameraSine + relativeY * cameraCosine;
    const double halfWidth = std::abs(static_cast<double>(quad.halfAxisXX) * cameraCosine +
                                      static_cast<double>(quad.halfAxisXY) * cameraSine) +
                             std::abs(static_cast<double>(quad.halfAxisYX) * cameraCosine +
                                      static_cast<double>(quad.halfAxisYY) * cameraSine);
    const double halfHeight = std::abs(-static_cast<double>(quad.halfAxisXX) * cameraSine +
                                       static_cast<double>(quad.halfAxisXY) * cameraCosine) +
                              std::abs(-static_cast<double>(quad.halfAxisYX) * cameraSine +
                                       static_cast<double>(quad.halfAxisYY) * cameraCosine);
    return std::abs(localX) - halfWidth <= static_cast<double>(camera.worldWidth) * 0.5 &&
           std::abs(localY) - halfHeight <= static_cast<double>(camera.worldHeight) * 0.5;
}

namespace {

// Deliberately NOT Math::sphereIntersectsPerspectiveFrustum, for two reasons.
//
// It also returns the view depth, which the caller needs for depth bucketing and
// transparent sorting — the shared helper only answers the visibility question.
//
// And it accumulates in float where the shared helper uses double. Switching this
// one to double would reclassify spheres sitting within a float epsilon of a
// frustum plane, changing published draw counts; that is a re-baselining exercise,
// not a refactor. The two must stay as they are until it is done deliberately.
[[nodiscard]] bool sphereIntersectsPerspectiveCamera(Math::Vec3 worldCenter, float radius,
                                                     const RenderPerspectiveCamera& camera,
                                                     float& cameraDepth) noexcept
{
    const Math::Vec3 cameraPosition{camera.positionX, camera.positionY, camera.positionZ};
    const Math::Vec3 forward{camera.forwardX, camera.forwardY, camera.forwardZ};
    const Math::Vec3 up{camera.upX, camera.upY, camera.upZ};
    const Math::Vec3 right = Math::cross(forward, up);
    const Math::Vec3 relative = worldCenter - cameraPosition;
    const float x = Math::dot(relative, right);
    const float y = Math::dot(relative, up);
    const float depth = Math::dot(relative, forward);
    cameraDepth = depth;

    if (!finite(x) || !finite(y) || !finite(depth) || !finite(radius) ||
        depth + radius < camera.nearPlaneMeters || depth - radius > camera.farPlaneMeters)
    {
        return false;
    }

    const float tangentY = std::tan(camera.verticalFovDegrees * Pi / 360.0F);
    const float tangentX = tangentY * camera.aspectRatio;
    const float horizontalRadiusScale = std::sqrt(tangentX * tangentX + 1.0F);
    const float verticalRadiusScale = std::sqrt(tangentY * tangentY + 1.0F);
    return depth * tangentX + x >= -radius * horizontalRadiusScale &&
           depth * tangentX - x >= -radius * horizontalRadiusScale &&
           depth * tangentY + y >= -radius * verticalRadiusScale &&
           depth * tangentY - y >= -radius * verticalRadiusScale;
}

} // namespace

bool RenderSceneBuilder::intersectsPerspectiveCamera(const RenderMesh3DItem& mesh,
                                                     const RenderPerspectiveCamera& camera,
                                                     float& cameraDepth) const noexcept
{
    return sphereIntersectsPerspectiveCamera(
        {mesh.worldBoundsCenterX, mesh.worldBoundsCenterY, mesh.worldBoundsCenterZ},
        mesh.worldBoundsRadius, camera, cameraDepth);
}

Core::Status RenderSceneBuilder::finalizeMesh3DBatches()
{
    if (m_opaqueMesh3DCount == 0)
    {
        return Core::success();
    }

    u32 firstItem = 0;
    while (firstItem < m_opaqueMesh3DCount)
    {
        u32 nextItem = firstItem + 1;
        while (nextItem < m_opaqueMesh3DCount &&
               sameMeshBatch(m_meshes3D[firstItem], m_meshes3D[nextItem]))
        {
            ++nextItem;
        }
        if (m_mesh3DBatchCount >= m_capacity.mesh3DBatchCapacity)
        {
            return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                             "RenderScene Mesh3D batch capacity was exceeded");
        }

        if (!ensureSpace(m_mesh3DBatches, m_reserved.mesh3DBatchCapacity,
                         m_capacity.mesh3DBatchCapacity, m_mesh3DBatchCount))
        {
            return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Batch storage growth failed");
        }
        const RenderMesh3DItem& item = m_meshes3D[firstItem];
        u32 cameraEnd = nextItem;
        while (cameraEnd > firstItem && m_meshes3D[cameraEnd - 1].shadowOnly) { --cameraEnd; }
        std::construct_at(&m_mesh3DBatches[m_mesh3DBatchCount], RenderMesh3DBatch{
            .firstItem = firstItem,
            .itemCount = nextItem - firstItem,
            .cameraItemCount = cameraEnd - firstItem,
            .mesh = item.mesh,
            .material = item.material,
            .shader = item.shader,
            .shaderUniforms = item.shaderUniforms,
            .submeshIndex = item.submeshIndex,
            .doubleSided = item.doubleSided,
        });
        ++m_mesh3DBatchCount;
        firstItem = nextItem;
    }
    m_candidateStatistics.mesh3DBatchCount = m_mesh3DBatchCount;
    return Core::success();
}

Core::Status RenderSceneBuilder::finalizeTransparent3DDraws()
{
    const u32 transparentStaticCount = m_mesh3DCount - m_opaqueMesh3DCount;
    const u32 transparentSkinnedCount = m_skinnedMesh3DCount - m_opaqueSkinnedMesh3DCount;
    // Every surviving particle is transparent: there is no opaque particle partition.
    const u64 transparentCount = static_cast<u64>(transparentStaticCount) +
                                 transparentSkinnedCount + m_particle3DCount;
    if (transparentCount > m_capacity.transparent3DDrawCapacity)
    {
        return failBuild(RenderErrorCode::RenderSceneCapacityExceeded,
                         "RenderScene Transparent3D draw capacity was exceeded");
    }
    if (transparentCount == 0)
    {
        return Core::success();
    }
    if (!m_perspectiveCamera.has_value())
    {
        return failBuild(RenderErrorCode::RenderSceneMissingCamera,
                         "Transparent3D draws require an active PerspectiveCamera");
    }

    if (!ensureSpace(m_transparent3DDraws, m_reserved.transparent3DDrawCapacity,
                     m_capacity.transparent3DDrawCapacity, 0, static_cast<u32>(transparentCount)))
    {
        return failBuild(RenderErrorCode::RenderSceneStorageAllocationFailed, "Transparent storage growth failed");
    }
    const RenderPerspectiveCamera& camera = *m_perspectiveCamera;
    const auto distanceSquared = [&camera](float x, float y, float z) noexcept {
        const double deltaX = static_cast<double>(x) - camera.positionX;
        const double deltaY = static_cast<double>(y) - camera.positionY;
        const double deltaZ = static_cast<double>(z) - camera.positionZ;
        return deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
    };
    const auto append = [&](RenderTransparent3DDrawKind kind, u32 itemIndex,
                            u64 stableEntityKey, double itemDistanceSquared) {
        std::construct_at(&m_transparent3DDraws[m_transparent3DDrawCount],
                          RenderTransparent3DDraw{
                              .kind = kind,
                              .itemIndex = itemIndex,
                              .stableEntityKey = stableEntityKey,
                              .cameraDistanceSquared = itemDistanceSquared,
                          });
        ++m_transparent3DDrawCount;
    };

    for (u32 index = m_opaqueMesh3DCount; index < m_mesh3DCount; ++index)
    {
        const RenderMesh3DItem& item = m_meshes3D[index];
        append(RenderTransparent3DDrawKind::StaticMesh, index, item.stableEntityKey,
               distanceSquared(item.worldBoundsCenterX, item.worldBoundsCenterY,
                               item.worldBoundsCenterZ));
    }
    for (u32 index = m_opaqueSkinnedMesh3DCount; index < m_skinnedMesh3DCount; ++index)
    {
        const RenderSkinnedMesh3DItem& item = m_skinnedMeshes3D[index];
        append(RenderTransparent3DDrawKind::SkinnedMesh, index, item.stableEntityKey,
               distanceSquared(item.worldBoundsCenterX, item.worldBoundsCenterY,
                               item.worldBoundsCenterZ));
    }
    for (u32 index = 0; index < m_particle3DCount; ++index)
    {
        const RenderParticle3DItem& item = m_particles3D[index];
        append(RenderTransparent3DDrawKind::Particle, index, item.stableParticleKey,
               distanceSquared(item.worldX, item.worldY, item.worldZ));
    }

    std::sort(m_transparent3DDraws, m_transparent3DDraws + m_transparent3DDrawCount,
              [](const RenderTransparent3DDraw& left,
                 const RenderTransparent3DDraw& right) noexcept {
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
    });

    m_candidateStatistics.transparentMesh3DCount = transparentStaticCount;
    m_candidateStatistics.transparentSkinnedMesh3DCount = transparentSkinnedCount;
    m_candidateStatistics.transparent3DDrawCount = m_transparent3DDrawCount;
    u64 checksum = FnvOffset;
    for (const RenderTransparent3DDraw& draw :
         std::span<const RenderTransparent3DDraw>{m_transparent3DDraws,
                                                  m_transparent3DDrawCount})
    {
        hashUnsigned(checksum, static_cast<u8>(draw.kind));
        hashUnsigned(checksum, draw.stableEntityKey);
        hashUnsigned(checksum, draw.itemIndex);
    }
    m_candidateStatistics.transparent3DSortOrderChecksum = checksum;
    return Core::success();
}

Core::Result<RenderSceneView> RenderSceneBuilder::commit()
{
    if (m_state != State::Building)
    {
        return Core::failure(RenderErrorCode::RenderSceneBuildNotOpen,
                             "A RenderScene build must be open before commit");
    }
    if (m_stickyBuildError.has_value())
    {
        Core::Error error{m_stickyBuildError->code, m_stickyBuildError->message, m_stickyBuildError->origin};
        rollbackBuilding();
        return Core::failure(std::move(error));
    }
    if (m_spriteCount != 0 && !m_camera.has_value())
    {
        Core::Status status = failBuild(RenderErrorCode::RenderSceneMissingCamera,
                                        "World sprites require exactly one active Camera2D");
        Core::Error error = std::move(status.error());
        rollbackBuilding();
        return Core::failure(std::move(error));
    }
    if ((m_mesh3DCount != 0 || m_skinnedMesh3DCount != 0 || m_particle3DCount != 0) &&
        !m_perspectiveCamera.has_value())
    {
        Core::Status status = failBuild(RenderErrorCode::RenderSceneMissingCamera,
                                        "World meshes and particles require exactly one active PerspectiveCamera");
        Core::Error error = std::move(status.error());
        rollbackBuilding();
        return Core::failure(std::move(error));
    }

    if (m_camera.has_value() && m_camera->pixelSnap == RenderPixelSnapPolicy::CameraAndSprites)
    {
        for (RenderSprite2DItem& sprite : std::span<RenderSprite2DItem>{m_sprites, m_spriteCount})
        {
            sprite.quad.centerX = snapCoordinate(sprite.quad.centerX, m_camera->actualPixelsPerMeter);
            sprite.quad.centerY = snapCoordinate(sprite.quad.centerY, m_camera->actualPixelsPerMeter);
        }
    }

    if (m_camera.has_value())
    {
        usize writeIndex = 0;
        for (usize readIndex = 0; readIndex < m_spriteCount; ++readIndex)
        {
            const RenderSprite2DItem& candidate = m_sprites[readIndex];
            if (!intersectsCamera(candidate.quad, *m_camera, m_cameraCosine, m_cameraSine))
            {
                ++m_candidateStatistics.culledSpriteCount;
                continue;
            }
            if (writeIndex != readIndex)
            {
                m_sprites[writeIndex] = candidate;
            }
            ++writeIndex;
        }
        if (writeIndex < m_spriteCount)
        {
            std::destroy_n(m_sprites + writeIndex, m_spriteCount - writeIndex);
            m_spriteCount = static_cast<u32>(writeIndex);
        }
    }

    std::sort(m_sprites, m_sprites + m_spriteCount, sprite2DOrderedBefore);

    const bool shadows = m_mesh3DLighting && (m_mesh3DLighting->cascadedDirectionalShadow() ||
        m_mesh3DLighting->pointLightShadow() || m_mesh3DLighting->spotLightShadow());
    if (m_perspectiveCamera.has_value())
    {
        usize writeIndex = 0;
        for (usize readIndex = 0; readIndex < m_mesh3DCount; ++readIndex)
        {
            RenderMesh3DItem candidate = m_meshes3D[readIndex];
            float cameraDepth = 0.0F;
            if (!intersectsPerspectiveCamera(candidate, *m_perspectiveCamera, cameraDepth))
            {
                ++m_candidateStatistics.culledMesh3DCount;
                if (!shadows || candidate.alphaMode == Mesh3DAlphaMode::Blend) { continue; }
                candidate.shadowOnly = true;
                ++m_candidateStatistics.shadowOnlyMesh3DCount;
                cameraDepth = 0.0F;
            }
            candidate.cameraDepth = cameraDepth;
            candidate.depthBucket = depthBucket(cameraDepth, *m_perspectiveCamera);
            if (writeIndex != readIndex)
            {
                m_meshes3D[writeIndex] = candidate;
            }
            else
            {
                m_meshes3D[readIndex] = candidate;
            }
            ++writeIndex;
        }
        if (writeIndex < m_mesh3DCount)
        {
            std::destroy_n(m_meshes3D + writeIndex, m_mesh3DCount - writeIndex);
            m_mesh3DCount = static_cast<u32>(writeIndex);
        }

        // Particles cull against the same frustum but keep insertion order: the
        // back-to-front draw order is decided by finalizeTransparent3DDraws, so this
        // array only needs a deterministic, gap-free survivor sequence.
        usize particleWriteIndex = 0;
        for (usize readIndex = 0; readIndex < m_particle3DCount; ++readIndex)
        {
            const RenderParticle3DItem& candidate = m_particles3D[readIndex];
            float particleCameraDepth = 0.0F;
            if (!sphereIntersectsPerspectiveCamera(
                    Math::Vec3{candidate.worldX, candidate.worldY, candidate.worldZ},
                    candidate.worldBoundsRadius, *m_perspectiveCamera, particleCameraDepth))
            {
                ++m_candidateStatistics.culledParticle3DCount;
                continue;
            }
            if (particleWriteIndex != readIndex)
            {
                m_particles3D[particleWriteIndex] = candidate;
            }
            ++particleWriteIndex;
        }
        if (particleWriteIndex < m_particle3DCount)
        {
            std::destroy_n(m_particles3D + particleWriteIndex,
                           m_particle3DCount - particleWriteIndex);
            m_particle3DCount = static_cast<u32>(particleWriteIndex);
        }
    }

    std::sort(m_meshes3D, m_meshes3D + m_mesh3DCount, [](const RenderMesh3DItem& left,
                                                         const RenderMesh3DItem& right) noexcept {
        if (left.alphaMode != right.alphaMode)
        {
            if (left.alphaMode == Mesh3DAlphaMode::Blend || right.alphaMode == Mesh3DAlphaMode::Blend)
            {
                return right.alphaMode == Mesh3DAlphaMode::Blend;
            }
            return left.alphaMode < right.alphaMode;
        }
        if (left.alphaMode == Mesh3DAlphaMode::Blend)
        {
            if (left.stableEntityKey != right.stableEntityKey)
            {
                return left.stableEntityKey < right.stableEntityKey;
            }
            return left.insertionOrder < right.insertionOrder;
        }
        if (left.material != right.material)
        {
            return left.material < right.material;
        }
        if (left.mesh != right.mesh)
        {
            return left.mesh < right.mesh;
        }
        if (left.submeshIndex != right.submeshIndex)
        {
            return left.submeshIndex < right.submeshIndex;
        }
        if (left.doubleSided != right.doubleSided)
        {
            return left.doubleSided < right.doubleSided;
        }
        // Match every pipeline field used by sameMeshBatch before depth ordering.
        if (left.shader != right.shader)
        {
            return left.shader < right.shader;
        }
        if (left.shaderUniforms != right.shaderUniforms)
        {
            return left.shaderUniforms < right.shaderUniforms;
        }
        if (left.shadowOnly != right.shadowOnly) { return !left.shadowOnly; }
        if (left.depthBucket != right.depthBucket)
        {
            return left.depthBucket < right.depthBucket;
        }
        if (left.stableEntityKey != right.stableEntityKey)
        {
            return left.stableEntityKey < right.stableEntityKey;
        }
        return left.insertionOrder < right.insertionOrder;
    });

    m_opaqueMesh3DCount = static_cast<u32>(std::distance(
        m_meshes3D,
        std::find_if(m_meshes3D, m_meshes3D + m_mesh3DCount,
                     [](const RenderMesh3DItem& item) noexcept {
                         return item.alphaMode == Mesh3DAlphaMode::Blend;
                     })));
    m_candidateStatistics.opaqueMesh3DCount = m_opaqueMesh3DCount - m_candidateStatistics.shadowOnlyMesh3DCount;
    m_candidateStatistics.transparentMesh3DCount = m_mesh3DCount - m_opaqueMesh3DCount;

    if (auto batchStatus = finalizeMesh3DBatches(); !batchStatus)
    {
        Core::Error error = std::move(batchStatus.error());
        rollbackBuilding();
        return Core::failure(std::move(error));
    }

    if (m_perspectiveCamera.has_value())
    {
        // Palette ranges are not compacted: culled items simply leave their
        // pool slots unused for the remainder of this frame.
        usize writeIndex = 0;
        for (usize readIndex = 0; readIndex < m_skinnedMesh3DCount; ++readIndex)
        {
            RenderSkinnedMesh3DItem candidate = m_skinnedMeshes3D[readIndex];
            float cameraDepth = 0.0F;
            if (!sphereIntersectsPerspectiveCamera(
                    {candidate.worldBoundsCenterX, candidate.worldBoundsCenterY, candidate.worldBoundsCenterZ},
                    candidate.worldBoundsRadius, *m_perspectiveCamera, cameraDepth))
            {
                ++m_candidateStatistics.culledSkinnedMesh3DCount;
                if (!shadows || candidate.alphaMode == Mesh3DAlphaMode::Blend) { continue; }
                candidate.shadowOnly = true;
                ++m_candidateStatistics.shadowOnlySkinnedMesh3DCount;
                cameraDepth = 0.0F;
            }
            candidate.cameraDepth = cameraDepth;
            candidate.depthBucket = depthBucket(cameraDepth, *m_perspectiveCamera);
            m_skinnedMeshes3D[writeIndex] = candidate;
            ++writeIndex;
        }
        if (writeIndex < m_skinnedMesh3DCount)
        {
            std::destroy_n(m_skinnedMeshes3D + writeIndex, m_skinnedMesh3DCount - writeIndex);
            m_skinnedMesh3DCount = static_cast<u32>(writeIndex);
        }
    }

    std::sort(m_skinnedMeshes3D, m_skinnedMeshes3D + m_skinnedMesh3DCount,
              [](const RenderSkinnedMesh3DItem& left, const RenderSkinnedMesh3DItem& right) noexcept {
        if (left.alphaMode != right.alphaMode)
        {
            if (left.alphaMode == Mesh3DAlphaMode::Blend || right.alphaMode == Mesh3DAlphaMode::Blend)
            {
                return right.alphaMode == Mesh3DAlphaMode::Blend;
            }
            return left.alphaMode < right.alphaMode;
        }
        if (left.alphaMode == Mesh3DAlphaMode::Blend)
        {
            if (left.stableEntityKey != right.stableEntityKey)
            {
                return left.stableEntityKey < right.stableEntityKey;
            }
            return left.insertionOrder < right.insertionOrder;
        }
        if (left.material != right.material)
        {
            return left.material < right.material;
        }
        if (left.mesh != right.mesh)
        {
            return left.mesh < right.mesh;
        }
        if (left.submeshIndex != right.submeshIndex)
        {
            return left.submeshIndex < right.submeshIndex;
        }
        if (left.doubleSided != right.doubleSided)
        {
            return left.doubleSided < right.doubleSided;
        }
        if (left.depthBucket != right.depthBucket)
        {
            return left.depthBucket < right.depthBucket;
        }
        if (left.stableEntityKey != right.stableEntityKey)
        {
            return left.stableEntityKey < right.stableEntityKey;
        }
        return left.insertionOrder < right.insertionOrder;
    });

    m_opaqueSkinnedMesh3DCount = static_cast<u32>(std::distance(
        m_skinnedMeshes3D,
        std::find_if(m_skinnedMeshes3D, m_skinnedMeshes3D + m_skinnedMesh3DCount,
                     [](const RenderSkinnedMesh3DItem& item) noexcept {
                         return item.alphaMode == Mesh3DAlphaMode::Blend;
                     })));
    m_candidateStatistics.opaqueSkinnedMesh3DCount = m_opaqueSkinnedMesh3DCount - m_candidateStatistics.shadowOnlySkinnedMesh3DCount;
    m_candidateStatistics.transparentSkinnedMesh3DCount =
        m_skinnedMesh3DCount - m_opaqueSkinnedMesh3DCount;

    if (auto transparentStatus = finalizeTransparent3DDraws(); !transparentStatus)
    {
        Core::Error error = std::move(transparentStatus.error());
        rollbackBuilding();
        return Core::failure(std::move(error));
    }

    m_candidateStatistics.visibleSpriteCount = m_spriteCount;
    u64 spriteChecksum = FnvOffset;
    for (const RenderSprite2DItem& sprite : std::span<const RenderSprite2DItem>{m_sprites, m_spriteCount})
    {
        hashUnsigned(spriteChecksum, sprite.sortingLayer);
        hashUnsigned(spriteChecksum, std::bit_cast<u64>(sprite.sortDepth == 0.0 ? 0.0 : sprite.sortDepth));
        hashUnsigned(spriteChecksum, sprite.orderInLayer);
        hashUnsigned(spriteChecksum, sprite.stableEntityKey);
        hashUnsigned(spriteChecksum, sprite.insertionOrder);
    }
    m_candidateStatistics.sortOrderChecksum = spriteChecksum;

    m_candidateStatistics.visibleMesh3DCount = m_mesh3DCount - m_candidateStatistics.shadowOnlyMesh3DCount;
    u64 meshChecksum = FnvOffset;
    for (const RenderMesh3DItem& mesh : std::span<const RenderMesh3DItem>{m_meshes3D, m_mesh3DCount})
    {
        hashUnsigned(meshChecksum, mesh.material.index());
        hashUnsigned(meshChecksum, mesh.mesh.index());
        hashUnsigned(meshChecksum, mesh.submeshIndex);
        hashUnsigned(meshChecksum, static_cast<u8>(mesh.alphaMode));
        hashUnsigned(meshChecksum, mesh.depthBucket);
        hashUnsigned(meshChecksum, mesh.stableEntityKey);
        hashUnsigned(meshChecksum, mesh.insertionOrder);
    }
    m_candidateStatistics.mesh3DSortOrderChecksum = meshChecksum;

    m_candidateStatistics.visibleParticle3DCount = m_particle3DCount;

    m_candidateStatistics.visibleSkinnedMesh3DCount = m_skinnedMesh3DCount - m_candidateStatistics.shadowOnlySkinnedMesh3DCount;
    m_candidateStatistics.skinnedMesh3DPaletteJointCount = m_skinnedMesh3DPaletteJointCount;
    u64 skinnedChecksum = FnvOffset;
    for (const RenderSkinnedMesh3DItem& mesh :
         std::span<const RenderSkinnedMesh3DItem>{m_skinnedMeshes3D, m_skinnedMesh3DCount})
    {
        hashUnsigned(skinnedChecksum, mesh.material.index());
        hashUnsigned(skinnedChecksum, mesh.mesh.index());
        hashUnsigned(skinnedChecksum, mesh.submeshIndex);
        hashUnsigned(skinnedChecksum, static_cast<u8>(mesh.alphaMode));
        hashUnsigned(skinnedChecksum, mesh.depthBucket);
        hashUnsigned(skinnedChecksum, mesh.stableEntityKey);
        hashUnsigned(skinnedChecksum, mesh.insertionOrder);
        hashUnsigned(skinnedChecksum, mesh.paletteJointCount);
    }
    m_candidateStatistics.skinnedMesh3DSortOrderChecksum = skinnedChecksum;

    m_candidateStatistics.reservedItemBytes =
        sizeof(RenderSprite2DItem) * m_reserved.spriteCapacity +
        sizeof(RenderMesh3DItem) * m_reserved.mesh3DItemCapacity +
        sizeof(RenderMesh3DBatch) * m_reserved.mesh3DBatchCapacity +
        sizeof(RenderSkinnedMesh3DItem) * m_reserved.skinnedMesh3DItemCapacity +
        sizeof(RenderParticle3DItem) * m_reserved.particle3DItemCapacity +
        sizeof(RenderTransparent3DDraw) * m_reserved.transparent3DDrawCapacity +
        sizeof(float) * SkinnedMesh3DPaletteFloatsPerJoint * m_reserved.skinnedMesh3DPaletteJointCapacity;
    m_publishedStatistics = m_candidateStatistics;
    m_state = State::Published;
    ++m_statistics.committedBuildCount;
    return makePublishedView();
}

void RenderSceneBuilder::rollback() noexcept
{
    if (m_state == State::Building)
    {
        rollbackBuilding();
    }
}

void RenderSceneBuilder::clearCandidate() noexcept
{
    if (m_transparent3DDrawCount != 0)
    {
        std::destroy_n(m_transparent3DDraws, m_transparent3DDrawCount);
        m_transparent3DDrawCount = 0;
    }
    m_opaqueMesh3DCount = 0;
    m_opaqueSkinnedMesh3DCount = 0;
    if (m_particle3DCount != 0)
    {
        std::destroy_n(m_particles3D, m_particle3DCount);
        m_particle3DCount = 0;
    }
    if (m_skinnedMesh3DCount != 0)
    {
        std::destroy_n(m_skinnedMeshes3D, m_skinnedMesh3DCount);
        m_skinnedMesh3DCount = 0;
    }
    m_skinnedMesh3DPaletteJointCount = 0;
    if (m_mesh3DBatchCount != 0)
    {
        std::destroy_n(m_mesh3DBatches, m_mesh3DBatchCount);
        m_mesh3DBatchCount = 0;
    }
    if (m_mesh3DCount != 0)
    {
        std::destroy_n(m_meshes3D, m_mesh3DCount);
        m_mesh3DCount = 0;
    }
    if (m_spriteCount != 0)
    {
        std::destroy_n(m_sprites, m_spriteCount);
        m_spriteCount = 0;
    }
    m_camera.reset();
    m_sprite2DLighting.reset();
    m_perspectiveCamera.reset();
    m_mesh3DLighting.reset();
    if (m_lighting != nullptr)
    {
        // clear() keeps the capacity, which is what makes the next frame reuse
        // these buffers instead of allocating again.
        m_lighting->spriteLights.clear();
        m_lighting->spriteShadows.clear();
        m_lighting->directionalLights.clear();
        m_lighting->pointLights.clear();
        m_lighting->spotLights.clear();
    }
    // Back to the engine default, not to the previous frame's colour: a frame that stops
    // calling setClearColor must go back to the documented background rather than latch
    // whatever the last frame happened to ask for.
    m_clearColor = DefaultSceneClearColor;
    m_frameParameters = {};
    m_candidateStatistics = {};
    m_stickyBuildError.reset();
}

void RenderSceneBuilder::releaseStorage() noexcept
{
    if (m_storage == nullptr)
    {
        return;
    }
    clearCandidate();
    if (m_lighting != nullptr)
    {
        std::destroy_at(m_lighting);
        m_storage->deallocate(m_lighting, sizeof(Detail::RenderSceneLightingStorage),
                              alignof(Detail::RenderSceneLightingStorage));
        m_lighting = nullptr;
    }
    m_storage->deallocate(m_transparent3DDraws,
                          sizeof(RenderTransparent3DDraw) *
                              static_cast<usize>(m_reserved.transparent3DDrawCapacity),
                          alignof(RenderTransparent3DDraw));
    m_storage->deallocate(m_skinnedMesh3DPalette,
                          sizeof(float) * static_cast<usize>(m_reserved.skinnedMesh3DPaletteJointCapacity) *
                              SkinnedMesh3DPaletteFloatsPerJoint,
                          alignof(float));
    m_storage->deallocate(m_particles3D,
                          sizeof(RenderParticle3DItem) *
                              static_cast<usize>(m_reserved.particle3DItemCapacity),
                          alignof(RenderParticle3DItem));
    m_storage->deallocate(m_skinnedMeshes3D,
                          sizeof(RenderSkinnedMesh3DItem) *
                              static_cast<usize>(m_reserved.skinnedMesh3DItemCapacity),
                          alignof(RenderSkinnedMesh3DItem));
    m_storage->deallocate(m_mesh3DBatches,
                          sizeof(RenderMesh3DBatch) * static_cast<usize>(m_reserved.mesh3DBatchCapacity),
                          alignof(RenderMesh3DBatch));
    m_storage->deallocate(m_meshes3D,
                          sizeof(RenderMesh3DItem) * static_cast<usize>(m_reserved.mesh3DItemCapacity),
                          alignof(RenderMesh3DItem));
    m_storage->deallocate(m_sprites,
                          sizeof(RenderSprite2DItem) * static_cast<usize>(m_reserved.spriteCapacity),
                          alignof(RenderSprite2DItem));
    m_storage = nullptr;
    m_sprites = nullptr;
    m_meshes3D = nullptr;
    m_mesh3DBatches = nullptr;
    m_skinnedMeshes3D = nullptr;
    m_particles3D = nullptr;
    m_transparent3DDraws = nullptr;
    m_skinnedMesh3DPalette = nullptr;
}

void RenderSceneBuilder::rollbackBuilding() noexcept
{
    clearCandidate();
    m_publishedStatistics = {};
    m_state = State::Ready;
    ++m_statistics.rolledBackBuildCount;
}

RenderSceneView RenderSceneBuilder::makePublishedView() const noexcept
{
    if (m_state != State::Published)
    {
        return {};
    }
    return RenderSceneView{
        m_camera,
        std::span<const RenderSprite2DItem>{m_sprites, m_spriteCount},
        m_sprite2DLighting,
        m_perspectiveCamera,
        std::span<const RenderMesh3DItem>{m_meshes3D, m_mesh3DCount},
        m_opaqueMesh3DCount,
        std::span<const RenderMesh3DBatch>{m_mesh3DBatches, m_mesh3DBatchCount},
        std::span<const RenderSkinnedMesh3DItem>{m_skinnedMeshes3D, m_skinnedMesh3DCount},
        m_opaqueSkinnedMesh3DCount,
        std::span<const RenderParticle3DItem>{m_particles3D, m_particle3DCount},
        std::span<const RenderTransparent3DDraw>{m_transparent3DDraws,
                                                 m_transparent3DDrawCount},
        std::span<const float>{m_skinnedMesh3DPalette,
                               static_cast<usize>(m_skinnedMesh3DPaletteJointCount) *
                                   SkinnedMesh3DPaletteFloatsPerJoint},
        m_mesh3DLighting,
        m_clearColor,
        m_publishedStatistics,
    };
}

RenderSceneView RenderSceneBuilder::publishedView() const noexcept
{
    return makePublishedView();
}

RenderSceneCapacity RenderSceneBuilder::capacity() const noexcept
{
    return m_capacity;
}

RenderSceneBuilderStatistics RenderSceneBuilder::statistics() const noexcept
{
    return m_statistics;
}

} // namespace Tina::Render
