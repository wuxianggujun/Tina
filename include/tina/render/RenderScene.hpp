#pragma once
#include <tina/core/color/BlendMode.hpp>
#include <tina/core/color/ColorTransform.hpp>

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/render/FrameResource.hpp>
#include <tina/render/IsometricProjection2D.hpp>
#include <tina/render/Sprite2DGeometry.hpp>

#include <array>
#include <cstddef>
#include <compare>
#include <memory_resource>
#include <optional>
#include <span>
#include <utility>

namespace Tina::Render {

namespace Detail {
struct RenderSceneLightingStorage;
}

// Frozen mirror of the SkinnedMesh v1 joint bound (256 mat4 = 16 KiB of GPU
// uniform data per draw). Render must not include AssetFormat, so the value is
// restated here; SkinnedMeshWire::MaxJointCount asserts the two stay equal.
inline constexpr u32 MaxSkinnedMesh3DPaletteJointCount = 256;
inline constexpr u32 SkinnedMesh3DPaletteFloatsPerJoint = 16;

struct RenderSceneCapacity final {
    static constexpr u32 DefaultSpriteCapacity = 16'384;
    static constexpr u32 MaximumSpriteCapacity = 1'048'576;
    static constexpr u32 DefaultMesh3DItemCapacity = 16'384;
    static constexpr u32 MaximumMesh3DItemCapacity = 1'048'576;
    static constexpr u32 DefaultMesh3DBatchCapacity = 4'096;
    static constexpr u32 MaximumMesh3DBatchCapacity = 262'144;
    static constexpr u32 DefaultSkinnedMesh3DItemCapacity = 256;
    static constexpr u32 MaximumSkinnedMesh3DItemCapacity = 65'536;
    static constexpr u32 DefaultParticle3DItemCapacity = 8'192;
    static constexpr u32 MaximumParticle3DItemCapacity = 262'144;
    static constexpr u32 DefaultTransparent3DDrawCapacity =
        DefaultMesh3DItemCapacity + DefaultSkinnedMesh3DItemCapacity + DefaultParticle3DItemCapacity;
    static constexpr u32 MaximumTransparent3DDrawCapacity =
        MaximumMesh3DItemCapacity + MaximumSkinnedMesh3DItemCapacity + MaximumParticle3DItemCapacity;
    // Committed palette pool shared by all skinned items of one frame, in mat4
    // units (default 16384 joints = 1 MiB of floats).
    static constexpr u32 DefaultSkinnedMesh3DPaletteJointCapacity = 16'384;
    static constexpr u32 MaximumSkinnedMesh3DPaletteJointCapacity = 1'048'576;

    u32 spriteCapacity = DefaultSpriteCapacity;
    u32 mesh3DItemCapacity = DefaultMesh3DItemCapacity;
    u32 mesh3DBatchCapacity = DefaultMesh3DBatchCapacity;
    u32 skinnedMesh3DItemCapacity = DefaultSkinnedMesh3DItemCapacity;
    u32 particle3DItemCapacity = DefaultParticle3DItemCapacity;
    u32 transparent3DDrawCapacity = DefaultTransparent3DDrawCapacity;
    u32 skinnedMesh3DPaletteJointCapacity = DefaultSkinnedMesh3DPaletteJointCapacity;
};

[[nodiscard]] Core::Status validateRenderSceneCapacity(const RenderSceneCapacity& capacity) noexcept;

// Runtime resolves the primary surface aspect once per frame. Camera
// components never retain Window/Surface state themselves.
struct RenderSceneFrameParameters final {
    std::optional<float> primarySurfaceAspectRatio;
};

struct RenderNormalizedViewport final {
    float x = 0.0F;
    float y = 0.0F;
    float width = 1.0F;
    float height = 1.0F;

    friend constexpr bool operator==(const RenderNormalizedViewport&, const RenderNormalizedViewport&) noexcept = default;
};

enum class RenderPixelSnapPolicy : u8 {
    Disabled,
    CameraTranslation,
    CameraAndSprites,
};

// This is a resolved render input. Projection policy and surface metrics are
// resolved by the Scene/Runtime integration before it reaches Render.
struct RenderCamera2DInput final {
    u64 stableCameraKey = 0;
    float centerX = 0.0F;
    float centerY = 0.0F;
    float rotationRadians = 0.0F;
    float worldWidth = 1.0F;
    float worldHeight = 1.0F;
    float actualPixelsPerMeter = 1.0F;
    RenderNormalizedViewport normalizedViewport{};
    RenderPixelSnapPolicy pixelSnap = RenderPixelSnapPolicy::Disabled;
    // Set when the authored Camera2D uses an isometric basis (not necessarily the default).
    // The committed camera and pointer picker carry the same value so forward
    // projection and inverse picking cannot disagree.
    std::optional<IsometricProjection2D> isometricProjection{};
};

// texture is a required packet-local Texture2D reference. normalTexture is an
// optional packet-local Texture2D reference; invalid means no normal map. The
// backend resolves both through RenderFrame::resources during synchronous submit.
// UV rect defaults to full texture [0,1]; typed Sprite payload extraction may
// override it. Geometry is fully projected by Scene/Asset extraction. Render
// never applies a second world/grid projection or reconstructs a TRS quad.
struct RenderSprite2DInput final {
    FrameResourceRef texture{};
    FrameResourceRef normalTexture{};
    // Empty means the engine's own fragment shader. A custom shader joins the batch key, so sprites
    // sharing textures but not shaders draw in separate batches.
    FrameResourceRef shader{};
    // Values for the custom shader's author-declared uniforms. Also part of the batch key: uniforms
    // are published once per draw, so two sprites with different values cannot share one.
    FrameResourceRef shaderUniforms{};
    u64 stableEntityKey = 0;
    Sprite2DQuad quad{};
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
    i16 sortingLayer = 0;
    double sortDepth = 0.0;
    i32 orderInLayer = 0;
    Core::ColorTransform colorTransform{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    bool flipX = false;
    bool flipY = false;
    bool visible = true;
};

struct Sprite2DPointLight final {
    float positionX = 0.0F;
    float positionY = 0.0F;
    float radiusMeters = 1.0F;
    // Zero preserves point-source hard shadows. A positive radius produces a
    // bounded penumbra and may not exceed radiusMeters.
    float sourceRadiusMeters = 0.0F;
    float colorR = 1.0F;
    float colorG = 1.0F;
    float colorB = 1.0F;
};

struct Sprite2DShadowSegment final {
    float startX = -0.5F;
    float startY = 0.0F;
    float endX = 0.5F;
    float endY = 0.0F;
};

struct Sprite2DLightingDesc final {
    // Consumed synchronously by the receiving writer; no span is retained.
    std::span<const Sprite2DPointLight> pointLights{};
    std::span<const Sprite2DShadowSegment> shadowSegments{};
    float ambientScale = 0.2F;
};

[[nodiscard]] Core::Status validateSprite2DLightingDesc(const Sprite2DLightingDesc& lighting) noexcept;

// Borrowed committed frame snapshot, with the same lifetime as RenderSceneView.
// Copying this view never copies/allocates light arrays. Sprite ordering is governed by
// RenderSprite2DItem sorting; lighting never reorders or splits transparent items.
class RenderSprite2DLightingView final {
  public:
    [[nodiscard]] std::span<const Sprite2DPointLight> pointLights() const noexcept
    {
        return m_pointLights;
    }

    [[nodiscard]] constexpr float ambientScale() const noexcept
    {
        return m_ambientScale;
    }

    [[nodiscard]] std::span<const Sprite2DShadowSegment> shadowSegments() const noexcept
    {
        return m_shadowSegments;
    }

    [[nodiscard]] Sprite2DLightingDesc descriptor() const noexcept
    {
        return {
            .pointLights = pointLights(),
            .shadowSegments = shadowSegments(),
            .ambientScale = m_ambientScale,
        };
    }

  private:
    friend class RenderSceneBuilder;

    std::span<const Sprite2DPointLight> m_pointLights;
    std::span<const Sprite2DShadowSegment> m_shadowSegments;
    float m_ambientScale = 0.2F;
};

struct RenderPose3DInput final {
    float positionX = 0.0F;
    float positionY = 0.0F;
    float positionZ = 0.0F;
    float rotationX = 0.0F;
    float rotationY = 0.0F;
    float rotationZ = 0.0F;
    float rotationW = 1.0F;
};

struct RenderTransform3DInput final {
    RenderPose3DInput pose{};
    float scaleX = 1.0F;
    float scaleY = 1.0F;
    float scaleZ = 1.0F;
};

struct RenderBoundingSphereInput final {
    float centerX = 0.0F;
    float centerY = 0.0F;
    float centerZ = 0.0F;
    float radius = 1.0F;

    friend constexpr bool operator==(const RenderBoundingSphereInput&, const RenderBoundingSphereInput&) noexcept = default;
};

struct RenderLinearColor final {
    float red = 1.0F;
    float green = 1.0F;
    float blue = 1.0F;
    float alpha = 1.0F;

    friend constexpr bool operator==(const RenderLinearColor&,
                                     const RenderLinearColor&) noexcept = default;
};

// Background a frame is cleared to when the scene does not override it (ADR 0042).
// Linear, because the writer takes linear colours on the same scale as baseColorFactor
// and light radiance; backends encode. These three values are the linear equivalents of
// sRGB 16/42/67, the colour the bgfx backend used to hold as a private constant, and
// they survive a linear -> sRGB -> u8 round trip byte-exactly.
inline constexpr RenderLinearColor DefaultSceneClearColor{
    .red = 0.005182F,
    .green = 0.023153F,
    .blue = 0.056128F,
    .alpha = 1.0F,
};

// Explicit cooked/authoring intent. Runtime never derives a 3D pass from color
// alpha or texture contents.
enum class Mesh3DAlphaMode : u8 {
    Opaque = 1,
    Blend = 2,
    Mask = 3,
};

[[nodiscard]] constexpr bool isSupportedMesh3DAlphaMode(Mesh3DAlphaMode alphaMode) noexcept
{
    return alphaMode == Mesh3DAlphaMode::Opaque || alphaMode == Mesh3DAlphaMode::Blend ||
           alphaMode == Mesh3DAlphaMode::Mask;
}

struct Mesh3DDirectionalLight final {
    float directionTowardLightX = 0.0F;
    float directionTowardLightY = 1.0F;
    float directionTowardLightZ = 0.0F;
    float colorR = 1.0F;
    float colorG = 1.0F;
    float colorB = 1.0F;
};

struct Mesh3DCascadedDirectionalShadow final {
    static constexpr u32 CascadeCount = 4;
    static constexpr float MaximumDistanceMeters = 500.0F;
    static constexpr float MaximumDepthBias = 0.05F;
    static constexpr float MaximumNormalBiasMeters = 1.0F;

    u32 directionalLightIndex = 0;
    float maximumDistanceMeters = 50.0F;
    float depthBias = 0.0015F;
    float normalBiasMeters = 0.02F;

    friend constexpr bool operator==(const Mesh3DCascadedDirectionalShadow&,
                                     const Mesh3DCascadedDirectionalShadow&) noexcept = default;
};

struct Mesh3DPointLight final {
    float positionX = 0.0F;
    float positionY = 0.0F;
    float positionZ = 0.0F;
    float influenceRadius = 1.0F;
    float colorR = 1.0F;
    float colorG = 1.0F;
    float colorB = 1.0F;
};

struct Mesh3DPointLightShadow final {
    static constexpr u32 FaceCount = 6;
    static constexpr float MaximumDepthBias = 0.05F;
    static constexpr float MaximumNormalBiasMeters = 1.0F;

    u32 pointLightIndex = 0;
    float nearPlaneMeters = 0.05F;
    float depthBias = 0.0015F;
    float normalBiasMeters = 0.02F;

    friend constexpr bool operator==(const Mesh3DPointLightShadow&,
                                     const Mesh3DPointLightShadow&) noexcept = default;
};

struct Mesh3DSpotLight final {
    float positionX = 0.0F;
    float positionY = 0.0F;
    float positionZ = 0.0F;
    float influenceRadius = 1.0F;
    float directionFromLightX = 0.0F;
    float directionFromLightY = 0.0F;
    float directionFromLightZ = -1.0F;
    float innerConeCosine = 0.9396926F;
    float outerConeCosine = 0.8660254F;
    float colorR = 1.0F;
    float colorG = 1.0F;
    float colorB = 1.0F;
};

struct Mesh3DSpotLightShadow final {
    static constexpr float MaximumDepthBias = 0.05F;
    static constexpr float MaximumNormalBiasMeters = 1.0F;

    // The referenced light must have outerConeCosine > 0 so its shadow
    // perspective projection remains below 180 degrees.
    u32 spotLightIndex = 0;
    float nearPlaneMeters = 0.05F;
    float depthBias = 0.0015F;
    float normalBiasMeters = 0.02F;

    friend constexpr bool operator==(const Mesh3DSpotLightShadow&,
                                     const Mesh3DSpotLightShadow&) noexcept = default;
};

struct Mesh3DLightingDesc final {
    // Consumed synchronously by the receiving writer/device; no span is retained.
    std::span<const Mesh3DDirectionalLight> directionalLights{};
    std::span<const Mesh3DPointLight> pointLights{};
    std::span<const Mesh3DSpotLight> spotLights{};
    std::optional<Mesh3DCascadedDirectionalShadow> cascadedDirectionalShadow{};
    std::optional<Mesh3DPointLightShadow> pointLightShadow{};
    std::optional<Mesh3DSpotLightShadow> spotLightShadow{};
    float ambientScale = 0.18F;
};

[[nodiscard]] Core::Status validateMesh3DLightingDesc(const Mesh3DLightingDesc& lighting) noexcept;

// Borrowed committed frame snapshot. Light arrays belong to RenderSceneBuilder
// and expire with its RenderSceneView; obtaining/copying a view is allocation-free.
class RenderMesh3DLightingView final {
  public:
    [[nodiscard]] std::span<const Mesh3DDirectionalLight> directionalLights() const noexcept
    {
        return m_directionalLights;
    }

    [[nodiscard]] std::span<const Mesh3DPointLight> pointLights() const noexcept
    {
        return m_pointLights;
    }

    [[nodiscard]] std::span<const Mesh3DSpotLight> spotLights() const noexcept
    {
        return m_spotLights;
    }

    [[nodiscard]] constexpr float ambientScale() const noexcept
    {
        return m_ambientScale;
    }

    [[nodiscard]] constexpr const std::optional<Mesh3DCascadedDirectionalShadow>&
    cascadedDirectionalShadow() const noexcept
    {
        return m_cascadedDirectionalShadow;
    }

    [[nodiscard]] constexpr const std::optional<Mesh3DSpotLightShadow>&
    spotLightShadow() const noexcept
    {
        return m_spotLightShadow;
    }

    [[nodiscard]] constexpr const std::optional<Mesh3DPointLightShadow>&
    pointLightShadow() const noexcept
    {
        return m_pointLightShadow;
    }

    [[nodiscard]] Mesh3DLightingDesc descriptor() const noexcept
    {
        return {
            .directionalLights = directionalLights(),
            .pointLights = pointLights(),
            .spotLights = spotLights(),
            .cascadedDirectionalShadow = m_cascadedDirectionalShadow,
            .pointLightShadow = m_pointLightShadow,
            .spotLightShadow = m_spotLightShadow,
            .ambientScale = m_ambientScale,
        };
    }

  private:
    friend class RenderSceneBuilder;

    std::span<const Mesh3DDirectionalLight> m_directionalLights;
    std::span<const Mesh3DPointLight> m_pointLights;
    std::span<const Mesh3DSpotLight> m_spotLights;
    std::optional<Mesh3DCascadedDirectionalShadow> m_cascadedDirectionalShadow{};
    std::optional<Mesh3DPointLightShadow> m_pointLightShadow{};
    std::optional<Mesh3DSpotLightShadow> m_spotLightShadow{};
    float m_ambientScale = 0.18F;
};

// The camera pose is resolved from Scene WorldTransform. Local -Z is forward
// and local +Y is up. Runtime supplies the current surface aspect separately.
struct RenderPerspectiveCameraInput final {
    u64 stableCameraKey = 0;
    RenderPose3DInput worldPose{};
    float verticalFovDegrees = 60.0F;
    float nearPlaneMeters = 0.1F;
    float farPlaneMeters = 1000.0F;
    RenderNormalizedViewport normalizedViewport{};
};

// mesh/material are packet-local refs produced by Scene extraction from weak
// AssetHandles. The backend resolves them synchronously through RenderFrame::resources.
struct RenderMesh3DInput final {
    FrameResourceRef mesh{};
    FrameResourceRef material{};
    FrameResourceRef shader{};          // optional custom fragment program
    FrameResourceRef shaderUniforms{};  // optional uniform values
    u32 submeshIndex = 0;
    u64 stableEntityKey = 0;
    RenderTransform3DInput worldTransform{};
    RenderBoundingSphereInput localBounds{};
    RenderLinearColor baseColorFactor{};
    Mesh3DAlphaMode alphaMode = Mesh3DAlphaMode::Opaque;
    bool doubleSided = false;
    bool visible = true;
};

// Skinned draw intent. mesh must resolve as SkinnedMesh3DGeometry. The palette
// span carries column-major globalPose * inverseBind joint matrices; it is
// consumed synchronously and copied into the committed snapshot pool, so the
// caller may reuse its storage immediately after addSkinnedMesh3D returns.
// Size must be jointCount * 16 floats with 1..MaxSkinnedMesh3DPaletteJointCount
// joints and every value finite. localBounds is an authored conservative sphere:
// commit culls with it as-is and does not expand it for pose deformation.
struct RenderSkinnedMesh3DInput final {
    FrameResourceRef mesh{};
    FrameResourceRef material{};
    FrameResourceRef shader{};          // optional custom fragment program
    FrameResourceRef shaderUniforms{};  // optional uniform values
    u32 submeshIndex = 0;
    u64 stableEntityKey = 0;
    RenderTransform3DInput worldTransform{};
    RenderBoundingSphereInput localBounds{};
    RenderLinearColor baseColorFactor{};
    std::span<const float> paletteColumnMajorJointMatrices{};
    Mesh3DAlphaMode alphaMode = Mesh3DAlphaMode::Opaque;
    bool doubleSided = false;
    bool visible = true;
};

// Billboard particle. texture is a packet-local Texture2D ref. The backend expands
// a camera-facing quad from (worldX, worldY, worldZ), widthMeters x heightMeters,
// and rotationRadians around the view axis. Particles are always transparent and
// enter the unified Transparent3D draw list; there is no opaque particle path.
struct RenderParticle3DInput final {
    FrameResourceRef texture{};
    u64 stableParticleKey = 0;
    float worldX = 0.0F;
    float worldY = 0.0F;
    float worldZ = 0.0F;
    float widthMeters = 1.0F;
    float heightMeters = 1.0F;
    float rotationRadians = 0.0F;
    u8 red = 255;
    u8 green = 255;
    u8 blue = 255;
    u8 alpha = 255;
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    bool visible = true;
};

struct RenderCamera2D final {
    // Apply the configured pixel snap to an already resolved projection.
    [[nodiscard]] static RenderCamera2D fromInput(const RenderCamera2DInput& camera) noexcept;

    u64 stableCameraKey = 0;
    float centerX = 0.0F;
    float centerY = 0.0F;
    float rotationRadians = 0.0F;
    float worldWidth = 1.0F;
    float worldHeight = 1.0F;
    float actualPixelsPerMeter = 1.0F;
    RenderNormalizedViewport normalizedViewport{};
    RenderPixelSnapPolicy pixelSnap = RenderPixelSnapPolicy::Disabled;
    std::optional<IsometricProjection2D> isometricProjection{};
};

struct RenderSprite2DItem final {
    FrameResourceRef texture{};
    FrameResourceRef normalTexture{};
    FrameResourceRef shader{};
    FrameResourceRef shaderUniforms{};
    u64 stableEntityKey = 0;
    u32 insertionOrder = 0;
    Sprite2DQuad quad{};
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
    i16 sortingLayer = 0;
    double sortDepth = 0.0;
    i32 orderInLayer = 0;
    Core::ColorTransform colorTransform{};
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
    bool flipX = false;
    bool flipY = false;
};

// Painter order is shared by the builder and backend validation. Authored order
// only breaks equal-depth ties; a different sorting layer is the explicit override.
[[nodiscard]] inline bool sprite2DOrderedBefore(
    const RenderSprite2DItem& left, const RenderSprite2DItem& right) noexcept
{
    if (left.sortingLayer != right.sortingLayer) return left.sortingLayer < right.sortingLayer;
    if (left.sortDepth != right.sortDepth) return left.sortDepth < right.sortDepth;
    if (left.orderInLayer != right.orderInLayer) return left.orderInLayer < right.orderInLayer;
    if (left.stableEntityKey != right.stableEntityKey) return left.stableEntityKey < right.stableEntityKey;
    return left.insertionOrder < right.insertionOrder;
}

struct RenderPerspectiveCamera final {
    u64 stableCameraKey = 0;
    float positionX = 0.0F;
    float positionY = 0.0F;
    float positionZ = 0.0F;
    float forwardX = 0.0F;
    float forwardY = 0.0F;
    float forwardZ = -1.0F;
    float upX = 0.0F;
    float upY = 1.0F;
    float upZ = 0.0F;
    float verticalFovDegrees = 60.0F;
    float nearPlaneMeters = 0.1F;
    float farPlaneMeters = 1000.0F;
    float aspectRatio = 1.0F;
    RenderNormalizedViewport normalizedViewport{};
};

struct RenderMesh3DItem final {
    FrameResourceRef mesh{};
    FrameResourceRef material{};
    FrameResourceRef shader{};
    FrameResourceRef shaderUniforms{};
    u32 submeshIndex = 0;
    u64 stableEntityKey = 0;
    u32 insertionOrder = 0;
    u32 depthBucket = 0;
    float cameraDepth = 0.0F;
    float worldBoundsCenterX = 0.0F;
    float worldBoundsCenterY = 0.0F;
    float worldBoundsCenterZ = 0.0F;
    float worldBoundsRadius = 1.0F;
    std::array<float, 16> columnMajorWorldTransform{};
    RenderLinearColor baseColorFactor{};
    Mesh3DAlphaMode alphaMode = Mesh3DAlphaMode::Opaque;
    bool doubleSided = false;
    bool shadowOnly = false;
};

struct RenderMesh3DBatch final {
    u32 firstItem = 0;
    u32 itemCount = 0;
    // Camera-visible instances form a prefix. Depth passes use the full range.
    u32 cameraItemCount = 0;
    FrameResourceRef mesh{};
    FrameResourceRef material{};
    FrameResourceRef shader{};
    FrameResourceRef shaderUniforms{};
    u32 submeshIndex = 0;
    bool doubleSided = false;
};

// Skinned items are not instanced or batched: each item owns a palette range
// in the committed frame pool and submits as one draw. paletteJointOffset is in
// mat4 units into RenderSceneView::skinnedMesh3DPalette().
struct RenderSkinnedMesh3DItem final {
    FrameResourceRef mesh{};
    FrameResourceRef material{};
    // Per-item rather than per-batch because skinned draws are never batched: each item submits
    // alone, so there is no batch key to carry the program on.
    FrameResourceRef shader{};
    FrameResourceRef shaderUniforms{};
    u32 submeshIndex = 0;
    u64 stableEntityKey = 0;
    u32 insertionOrder = 0;
    u32 depthBucket = 0;
    float cameraDepth = 0.0F;
    float worldBoundsCenterX = 0.0F;
    float worldBoundsCenterY = 0.0F;
    float worldBoundsCenterZ = 0.0F;
    float worldBoundsRadius = 1.0F;
    std::array<float, 16> columnMajorWorldTransform{};
    RenderLinearColor baseColorFactor{};
    u32 paletteJointOffset = 0;
    u32 paletteJointCount = 0;
    Mesh3DAlphaMode alphaMode = Mesh3DAlphaMode::Opaque;
    bool doubleSided = false;
    bool shadowOnly = false;
};

struct RenderParticle3DItem final {
    FrameResourceRef texture{};
    u64 stableParticleKey = 0;
    u32 insertionOrder = 0;
    float worldX = 0.0F;
    float worldY = 0.0F;
    float worldZ = 0.0F;
    float widthMeters = 1.0F;
    float heightMeters = 1.0F;
    float rotationRadians = 0.0F;
    float worldBoundsRadius = 1.0F;
    u8 red = 255;
    u8 green = 255;
    u8 blue = 255;
    u8 alpha = 255;
    Core::BlendMode blendMode = Core::BlendMode::PremultipliedAlpha;
};

enum class RenderTransparent3DDrawKind : u8 {
    StaticMesh,
    SkinnedMesh,
    Particle,
};

// Unified ordering domain for transparent static, skinned, and particle draws.
// itemIndex addresses the matching committed item span (meshes3D, skinnedMeshes3D,
// or particles3D). Distance is squared Euclidean distance from the active camera
// to the item's world-space bounds center (particle world position).
struct RenderTransparent3DDraw final {
    RenderTransparent3DDrawKind kind = RenderTransparent3DDrawKind::StaticMesh;
    u32 itemIndex = 0;
    u64 stableEntityKey = 0;
    double cameraDistanceSquared = 0.0;
};

struct RenderSceneStatistics final {
    // Seven retained scene arrays, excluding lighting and allocator overhead.
    u64 reservedItemBytes = 0;
    u32 itemStorageGrowths = 0;
    u32 cameraCount = 0;
    u32 camera2DCount = 0;
    u32 perspectiveCameraCount = 0;
    u32 submittedSpriteCount = 0;
    u32 visibleSpriteCount = 0;
    u32 culledSpriteCount = 0;
    u32 prunedInvisibleCount = 0;
    u32 prunedTransparentCount = 0;
    u64 sortOrderChecksum = 0;
    bool sprite2DLightingConfigured = false;
    u32 pointLight2DCount = 0;
    u32 shadowOccluder2DCount = 0;
    u32 submittedMesh3DCount = 0;
    u32 visibleMesh3DCount = 0;
    u32 opaqueMesh3DCount = 0;
    u32 transparentMesh3DCount = 0;
    u32 culledMesh3DCount = 0;
    u32 shadowOnlyMesh3DCount = 0;
    u32 prunedInvisibleMesh3DCount = 0;
    u32 mesh3DBatchCount = 0;
    u64 mesh3DSortOrderChecksum = 0;
    bool mesh3DLightingConfigured = false;
    u32 directionalLightCount = 0;
    u32 pointLight3DCount = 0;
    u32 spotLight3DCount = 0;
    u32 submittedSkinnedMesh3DCount = 0;
    u32 visibleSkinnedMesh3DCount = 0;
    u32 opaqueSkinnedMesh3DCount = 0;
    u32 transparentSkinnedMesh3DCount = 0;
    u32 culledSkinnedMesh3DCount = 0;
    u32 shadowOnlySkinnedMesh3DCount = 0;
    u32 prunedInvisibleSkinnedMesh3DCount = 0;
    // Total mat4 slots consumed in the committed palette pool, including
    // ranges owned by items that were later frustum-culled.
    u32 skinnedMesh3DPaletteJointCount = 0;
    u64 skinnedMesh3DSortOrderChecksum = 0;
    u32 submittedParticle3DCount = 0;
    u32 visibleParticle3DCount = 0;
    u32 culledParticle3DCount = 0;
    u32 prunedInvisibleParticle3DCount = 0;
    u32 prunedTransparentParticle3DCount = 0;
    u32 transparent3DDrawCount = 0;
    u64 transparent3DSortOrderChecksum = 0;
    // False means the frame kept DefaultSceneClearColor. The colour is readable either
    // way; this only says whether the game named it.
    bool clearColorConfigured = false;
};

struct RenderSceneBuilderStatistics final {
    u64 begunBuildCount = 0;
    u64 committedBuildCount = 0;
    u64 rolledBackBuildCount = 0;
    u64 capacityFailureCount = 0;
    u64 invalidInputFailureCount = 0;
};

// Borrowed view. A successful beginFrame(), rollback(), a successful
// replacement commit, move, or destruction invalidates the previous view.
// A beginFrame() preflight failure preserves the last published view.
class RenderSceneView final {
  public:
    constexpr RenderSceneView() noexcept = default;

    [[nodiscard]] constexpr const std::optional<RenderCamera2D>& camera2D() const noexcept
    {
        return m_camera;
    }

    [[nodiscard]] constexpr std::span<const RenderSprite2DItem> sprites2D() const noexcept
    {
        return m_sprites;
    }

    [[nodiscard]] constexpr const std::optional<RenderSprite2DLightingView>& sprite2DLighting() const noexcept
    {
        return m_sprite2DLighting;
    }

    [[nodiscard]] constexpr const std::optional<RenderPerspectiveCamera>& perspectiveCamera() const noexcept
    {
        return m_perspectiveCamera;
    }

    [[nodiscard]] constexpr std::span<const RenderMesh3DItem> meshes3D() const noexcept
    {
        return m_meshes3D;
    }

    [[nodiscard]] constexpr std::span<const RenderMesh3DBatch> mesh3DBatches() const noexcept
    {
        return m_mesh3DBatches;
    }

    [[nodiscard]] constexpr std::span<const RenderMesh3DItem> opaqueMeshes3D() const noexcept
    {
        return m_meshes3D.first(m_opaqueMesh3DCount);
    }

    [[nodiscard]] constexpr std::span<const RenderSkinnedMesh3DItem> skinnedMeshes3D() const noexcept
    {
        return m_skinnedMeshes3D;
    }

    [[nodiscard]] constexpr std::span<const RenderSkinnedMesh3DItem> opaqueSkinnedMeshes3D() const noexcept
    {
        return m_skinnedMeshes3D.first(m_opaqueSkinnedMesh3DCount);
    }

    [[nodiscard]] constexpr std::span<const RenderParticle3DItem> particles3D() const noexcept
    {
        return m_particles3D;
    }

    [[nodiscard]] constexpr std::span<const RenderTransparent3DDraw> transparent3DDraws() const noexcept
    {
        return m_transparent3DDraws;
    }

    // Committed frame palette pool in floats. Item ranges index this span as
    // [paletteJointOffset * 16, (paletteJointOffset + paletteJointCount) * 16).
    [[nodiscard]] constexpr std::span<const float> skinnedMesh3DPalette() const noexcept
    {
        return m_skinnedMesh3DPalette;
    }

    [[nodiscard]] constexpr const std::optional<RenderMesh3DLightingView>& mesh3DLighting() const noexcept
    {
        return m_mesh3DLighting;
    }

    // Always present: every frame has a background whether or not the game named one.
    // statistics().clearColorConfigured says which of the two this is.
    [[nodiscard]] constexpr const RenderLinearColor& clearColor() const noexcept
    {
        return m_clearColor;
    }

    [[nodiscard]] constexpr const RenderSceneStatistics& statistics() const noexcept
    {
        return m_statistics;
    }

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return !m_camera.has_value() && m_sprites.empty() && !m_sprite2DLighting.has_value() &&
               !m_perspectiveCamera.has_value() && m_meshes3D.empty() && m_skinnedMeshes3D.empty() &&
               m_particles3D.empty() && !m_mesh3DLighting.has_value();
    }

  private:
    friend class RenderSceneBuilder;

    constexpr RenderSceneView(std::optional<RenderCamera2D> camera,
                              std::span<const RenderSprite2DItem> sprites,
                              std::optional<RenderSprite2DLightingView> sprite2DLighting,
                              std::optional<RenderPerspectiveCamera> perspectiveCamera,
                              std::span<const RenderMesh3DItem> meshes3D,
                              u32 opaqueMesh3DCount,
                              std::span<const RenderMesh3DBatch> mesh3DBatches,
                              std::span<const RenderSkinnedMesh3DItem> skinnedMeshes3D,
                              u32 opaqueSkinnedMesh3DCount,
                              std::span<const RenderParticle3DItem> particles3D,
                              std::span<const RenderTransparent3DDraw> transparent3DDraws,
                              std::span<const float> skinnedMesh3DPalette,
                              std::optional<RenderMesh3DLightingView> mesh3DLighting,
                              RenderLinearColor clearColor,
                              RenderSceneStatistics statistics) noexcept
        : m_camera(std::move(camera)), m_sprites(sprites), m_sprite2DLighting(std::move(sprite2DLighting)),
          m_perspectiveCamera(std::move(perspectiveCamera)), m_meshes3D(meshes3D),
          m_opaqueMesh3DCount(opaqueMesh3DCount), m_mesh3DBatches(mesh3DBatches),
          m_skinnedMeshes3D(skinnedMeshes3D), m_opaqueSkinnedMesh3DCount(opaqueSkinnedMesh3DCount),
          m_particles3D(particles3D), m_transparent3DDraws(transparent3DDraws),
          m_skinnedMesh3DPalette(skinnedMesh3DPalette), m_mesh3DLighting(std::move(mesh3DLighting)),
          m_clearColor(clearColor), m_statistics(statistics)
    {
    }

    std::optional<RenderCamera2D> m_camera{};
    std::span<const RenderSprite2DItem> m_sprites{};
    std::optional<RenderSprite2DLightingView> m_sprite2DLighting{};
    std::optional<RenderPerspectiveCamera> m_perspectiveCamera{};
    std::span<const RenderMesh3DItem> m_meshes3D{};
    u32 m_opaqueMesh3DCount = 0;
    std::span<const RenderMesh3DBatch> m_mesh3DBatches{};
    std::span<const RenderSkinnedMesh3DItem> m_skinnedMeshes3D{};
    u32 m_opaqueSkinnedMesh3DCount = 0;
    std::span<const RenderParticle3DItem> m_particles3D{};
    std::span<const RenderTransparent3DDraw> m_transparent3DDraws{};
    std::span<const float> m_skinnedMesh3DPalette{};
    std::optional<RenderMesh3DLightingView> m_mesh3DLighting{};
    RenderLinearColor m_clearColor = DefaultSceneClearColor;
    RenderSceneStatistics m_statistics{};
};

class RenderSceneBuilder;

// Game-facing, phase-local writer. It cannot publish or resize the builder.
class RenderSceneWriter final {
  public:
    RenderSceneWriter(const RenderSceneWriter&) = delete;
    RenderSceneWriter& operator=(const RenderSceneWriter&) = delete;

    [[nodiscard]] Core::Status setCamera2D(const RenderCamera2DInput& camera);
    // Current, pixel-snapped camera by value. Projection-aware producers run
    // after camera extraction; a missing camera fails instead of assuming a basis.
    [[nodiscard]] Core::Result<RenderCamera2D> camera2D() const;
    // A true result accounts for this sprite in the frame statistics. The
    // caller must then skip binding and submission. Requires a validated quad.
    [[nodiscard]] bool cullSprite2D(const Sprite2DQuad& quad) noexcept;
    [[nodiscard]] Core::Status addSprite2D(const RenderSprite2DInput& sprite);
    [[nodiscard]] Core::Status setSprite2DLighting(const Sprite2DLightingDesc& lighting);
    [[nodiscard]] Core::Status setPerspectiveCamera(const RenderPerspectiveCameraInput& camera);
    [[nodiscard]] Core::Status addMesh3D(const RenderMesh3DInput& mesh);
    [[nodiscard]] Core::Status addSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh);
    [[nodiscard]] Core::Status addParticle3D(const RenderParticle3DInput& particle);
    [[nodiscard]] Core::Status setMesh3DLighting(const Mesh3DLightingDesc& lighting);
    [[nodiscard]] Core::Status setClearColor(const RenderLinearColor& color);

  private:
    friend class RenderSceneBuilder;

    explicit RenderSceneWriter(RenderSceneBuilder& builder) noexcept : m_builder(&builder)
    {
    }

    RenderSceneBuilder* m_builder = nullptr;
};

class RenderSceneBuilder final {
  public:
    [[nodiscard]] static Core::Result<RenderSceneBuilder> Create(
        RenderSceneCapacity capacity = {},
        std::pmr::memory_resource& storage = *std::pmr::get_default_resource());

    RenderSceneBuilder(const RenderSceneBuilder&) = delete;
    RenderSceneBuilder& operator=(const RenderSceneBuilder&) = delete;
    RenderSceneBuilder(RenderSceneBuilder&&) noexcept;
    RenderSceneBuilder& operator=(RenderSceneBuilder&&) = delete;
    ~RenderSceneBuilder();

    [[nodiscard]] Core::Status beginFrame(RenderSceneFrameParameters parameters = {});
    [[nodiscard]] RenderSceneWriter writer() noexcept;
    [[nodiscard]] Core::Result<RenderSceneView> commit();
    void rollback() noexcept;

    [[nodiscard]] RenderSceneView publishedView() const noexcept;
    [[nodiscard]] RenderSceneCapacity capacity() const noexcept;
    [[nodiscard]] RenderSceneBuilderStatistics statistics() const noexcept;

  private:
    friend class RenderSceneWriter;

    enum class State : u8 {
        Ready,
        Building,
        Published,
    };

    RenderSceneBuilder(RenderSceneCapacity capacity, RenderSceneCapacity reserved,
                       std::pmr::memory_resource& storage,
                       Detail::RenderSceneLightingStorage* lighting, RenderSprite2DItem* sprites,
                       RenderMesh3DItem* meshes3D, RenderMesh3DBatch* mesh3DBatches,
                       RenderSkinnedMesh3DItem* skinnedMeshes3D, RenderParticle3DItem* particles3D,
                       RenderTransparent3DDraw* transparent3DDraws,
                       float* skinnedMesh3DPalette) noexcept;

    [[nodiscard]] Core::Status setCamera2D(const RenderCamera2DInput& camera);
    [[nodiscard]] Core::Status addSprite2D(const RenderSprite2DInput& sprite);
    [[nodiscard]] Core::Status setSprite2DLighting(const Sprite2DLightingDesc& lighting);
    [[nodiscard]] Core::Status setPerspectiveCamera(const RenderPerspectiveCameraInput& camera);
    [[nodiscard]] Core::Status addMesh3D(const RenderMesh3DInput& mesh);
    [[nodiscard]] Core::Status addSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh);
    [[nodiscard]] Core::Status addParticle3D(const RenderParticle3DInput& particle);
    [[nodiscard]] Core::Status setMesh3DLighting(const Mesh3DLightingDesc& lighting);
    [[nodiscard]] Core::Status setClearColor(const RenderLinearColor& color);
    [[nodiscard]] Core::Status failBuild(Core::ErrorCode code, const char* message);
    [[nodiscard]] Core::Status validateCamera(const RenderCamera2DInput& camera) const noexcept;
    [[nodiscard]] Core::Status validateSprite(const RenderSprite2DInput& sprite) const noexcept;
    [[nodiscard]] Core::Status validatePerspectiveCamera(const RenderPerspectiveCameraInput& camera) const noexcept;
    [[nodiscard]] Core::Status validateMesh3D(const RenderMesh3DInput& mesh) const noexcept;
    [[nodiscard]] Core::Status validateSkinnedMesh3D(const RenderSkinnedMesh3DInput& mesh) const noexcept;
    [[nodiscard]] Core::Status validateParticle3D(const RenderParticle3DInput& particle) const noexcept;
    [[nodiscard]] bool intersectsCamera(const Sprite2DQuad& quad,
                                         const RenderCamera2D& camera,
                                         float cameraCosine, float cameraSine) const noexcept;
    [[nodiscard]] bool intersectsPerspectiveCamera(const RenderMesh3DItem& mesh,
                                                   const RenderPerspectiveCamera& camera,
                                                   float& cameraDepth) const noexcept;
    template <typename T>
    [[nodiscard]] bool ensureSpace(T*& items, u32& reserved, u32 limit, u32 used,
                                   u32 additional = 1, usize stride = 1);
    [[nodiscard]] Core::Status finalizeMesh3DBatches();
    [[nodiscard]] Core::Status finalizeTransparent3DDraws();
    void clearCandidate() noexcept;
    void releaseStorage() noexcept;
    void rollbackBuilding() noexcept;
    [[nodiscard]] RenderSceneView makePublishedView() const noexcept;

    RenderSceneCapacity m_capacity{};
    RenderSceneCapacity m_reserved{};
    std::pmr::memory_resource* m_storage = nullptr;
    // Reused across frames; a writer copies caller spans once into this owner.
    // Held behind a pointer so construction and move never allocate: a container
    // member would allocate its debug proxy inside noexcept paths and terminate.
    Detail::RenderSceneLightingStorage* m_lighting = nullptr;
    RenderSprite2DItem* m_sprites = nullptr;
    RenderMesh3DItem* m_meshes3D = nullptr;
    RenderMesh3DBatch* m_mesh3DBatches = nullptr;
    RenderSkinnedMesh3DItem* m_skinnedMeshes3D = nullptr;
    RenderParticle3DItem* m_particles3D = nullptr;
    RenderTransparent3DDraw* m_transparent3DDraws = nullptr;
    float* m_skinnedMesh3DPalette = nullptr;
    u32 m_spriteCount = 0;
    u32 m_mesh3DCount = 0;
    u32 m_mesh3DBatchCount = 0;
    u32 m_skinnedMesh3DCount = 0;
    u32 m_particle3DCount = 0;
    u32 m_opaqueMesh3DCount = 0;
    u32 m_opaqueSkinnedMesh3DCount = 0;
    u32 m_transparent3DDrawCount = 0;
    u32 m_skinnedMesh3DPaletteJointCount = 0;
    std::optional<RenderCamera2D> m_camera{};
    float m_cameraCosine = 1.0F;
    float m_cameraSine = 0.0F;
    std::optional<RenderSprite2DLightingView> m_sprite2DLighting{};
    std::optional<RenderPerspectiveCamera> m_perspectiveCamera{};
    std::optional<RenderMesh3DLightingView> m_mesh3DLighting{};
    RenderLinearColor m_clearColor = DefaultSceneClearColor;
    RenderSceneFrameParameters m_frameParameters{};
    RenderSceneStatistics m_candidateStatistics{};
    RenderSceneStatistics m_publishedStatistics{};
    RenderSceneBuilderStatistics m_statistics{};
    std::optional<Core::Error> m_stickyBuildError{};
    State m_state = State::Ready;
};

} // namespace Tina::Render
