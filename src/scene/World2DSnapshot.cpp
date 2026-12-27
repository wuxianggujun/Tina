#include <tina/scene/World2DSnapshot.hpp>

#include <tina/asset_format/Prefab2DPayload.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/render/Camera2DProjection.hpp>
#include <tina/scene/Camera2D.hpp>
#include <tina/scene/PointLight2D.hpp>
#include <tina/scene/SceneErrors.hpp>
#include <tina/scene/ShadowOccluder2D.hpp>
#include <tina/scene/SpriteRenderer2D.hpp>
#include <tina/scene/Transform.hpp>
#include <tina/scene/World.hpp>

#include <algorithm>
#include <exception>
#include <memory_resource>
#include <new>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Tina::Scene {
namespace {

struct CaptureEntity final {
    EntityId entity{};
    Core::u32 stableEntityId = 0;
    Core::u32 parentStableEntityId = 0;
    Core::usize depth = 0;
};

constexpr Core::u32 NoParent = EntityId::InvalidIndex;

struct PreparedEntity final {
    const AssetFormat::World2DEntityDesc* source = nullptr;
    Core::u32 parentIndex = NoParent;
    LocalTransform local{};
    std::optional<SpriteRenderer2D> sprite{};
    std::optional<Camera2D> camera{};
    std::optional<PointLight2D> pointLight{};
    std::optional<ShadowOccluder2D> shadowOccluder{};
    std::optional<SpriteAnimationBinding2D> spriteAnimation{};
    std::optional<PhysicsBody2D> physicsBody{};
    std::optional<PhysicsShape2D> physicsShape{};
    std::optional<ResourceBinding2D> resourceBinding{};
};

// Body and resource kinds live in the wire node kind rather than the payload, so
// the mapping has to be explicit in both directions or capture cannot reproduce
// the authored node kind.
[[nodiscard]] std::optional<PhysicsBodyKind2D> physicsBodyKindFor(
    AssetFormat::World2DNodeKind kind) noexcept
{
    switch (kind)
    {
    case AssetFormat::World2DNodeKind::StaticBody2D:
        return PhysicsBodyKind2D::Static;
    case AssetFormat::World2DNodeKind::RigidBody2D:
        return PhysicsBodyKind2D::Rigid;
    case AssetFormat::World2DNodeKind::CharacterBody2D:
        return PhysicsBodyKind2D::Character;
    case AssetFormat::World2DNodeKind::Area2D:
        return PhysicsBodyKind2D::Area;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] AssetFormat::World2DNodeKind nodeKindFor(PhysicsBodyKind2D kind) noexcept
{
    switch (kind)
    {
    case PhysicsBodyKind2D::Rigid:
        return AssetFormat::World2DNodeKind::RigidBody2D;
    case PhysicsBodyKind2D::Character:
        return AssetFormat::World2DNodeKind::CharacterBody2D;
    case PhysicsBodyKind2D::Area:
        return AssetFormat::World2DNodeKind::Area2D;
    case PhysicsBodyKind2D::Static:
    default:
        return AssetFormat::World2DNodeKind::StaticBody2D;
    }
}

[[nodiscard]] std::optional<ResourceBindingKind2D> resourceKindFor(
    AssetFormat::World2DNodeKind kind) noexcept
{
    switch (kind)
    {
    case AssetFormat::World2DNodeKind::TileMap2D:
        return ResourceBindingKind2D::TileMap;
    case AssetFormat::World2DNodeKind::FxEmitter2D:
        return ResourceBindingKind2D::FxEmitter;
    case AssetFormat::World2DNodeKind::NavigationRegion2D:
        return ResourceBindingKind2D::NavigationRegion;
    case AssetFormat::World2DNodeKind::AudioPlayer2D:
        return ResourceBindingKind2D::AudioPlayer;
    case AssetFormat::World2DNodeKind::PrefabInstance2D:
        return ResourceBindingKind2D::PrefabInstance;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] AssetFormat::World2DNodeKind nodeKindFor(ResourceBindingKind2D kind) noexcept
{
    switch (kind)
    {
    case ResourceBindingKind2D::FxEmitter:
        return AssetFormat::World2DNodeKind::FxEmitter2D;
    case ResourceBindingKind2D::NavigationRegion:
        return AssetFormat::World2DNodeKind::NavigationRegion2D;
    case ResourceBindingKind2D::AudioPlayer:
        return AssetFormat::World2DNodeKind::AudioPlayer2D;
    case ResourceBindingKind2D::PrefabInstance:
        return AssetFormat::World2DNodeKind::PrefabInstance2D;
    case ResourceBindingKind2D::TileMap:
    default:
        return AssetFormat::World2DNodeKind::TileMap2D;
    }
}

// Resolve locally scoped stable IDs before mutating the World. A prefab may
// reuse IDs from its host or another instance, so each batch has its own index.
[[nodiscard]] Core::Status resolveParents(std::span<PreparedEntity> prepared)
{
    std::unordered_map<Core::u32, Core::u32> prior;
    prior.reserve(prepared.size());
    for (Core::u32 i = 0; i < prepared.size(); ++i)
    {
        auto& entry = prepared[i];
        if (entry.source->parentStableEntityId != 0U)
        {
            const auto parent = prior.find(entry.source->parentStableEntityId);
            if (parent == prior.end())
                return Core::failure(SceneErrorCode::CorruptHierarchy, "World2D restore requires parent-first order");
            entry.parentIndex = parent->second;
        }
        prior.emplace(entry.source->stableEntityId, i);
    }
    return Core::success();
}

[[nodiscard]] Core::Result<SpriteRenderer2D> prepareSprite(const AssetFormat::World2DSpriteDesc& source,
                                                           const World2DSnapshotAssetResolver& assets);
[[nodiscard]] Core::Result<Camera2D> prepareCamera(const AssetFormat::World2DCameraDesc& source);
[[nodiscard]] PointLight2D preparePointLight(const AssetFormat::World2DPointLightDesc& source) noexcept;
[[nodiscard]] ShadowOccluder2D prepareOccluder(const AssetFormat::World2DShadowOccluderDesc& source) noexcept;
[[nodiscard]] Core::Result<SpriteAnimationBinding2D> prepareSpriteAnimation(
    const AssetFormat::World2DSpriteAnimationDesc& source, const World2DSnapshotAssetResolver& assets);

[[nodiscard]] Core::Result<std::vector<CaptureEntity>> captureHierarchy(
    const World& world, std::span<const EntityId> live, const World2DSnapshotCaptureConfig& config)
{
    struct Node final {
        Core::u32 parent = NoParent;
        Core::u32 depth = 0;
        Core::u32 stableId = 0;
        bool expanded = false;
        bool prefab = false;
        bool resolved = false;
    };
    std::vector<Node> nodes(live.size());
    std::unordered_map<Core::u32, Core::u32> byIndex;
    byIndex.reserve(live.size());
    for (Core::u32 i = 0; i < live.size(); ++i) byIndex.emplace(live[i].index(), i);
    for (Core::u32 i = 0; i < live.size(); ++i)
    {
        const auto* binding = world.resourceBinding2D(live[i]);
        nodes[i].prefab = binding && binding->kind == ResourceBindingKind2D::PrefabInstance;
        if (const auto parent = world.parent(live[i]))
        {
            const auto found = byIndex.find(parent.index());
            if (found == byIndex.end() || live[found->second] != parent)
                return Core::failure(SceneErrorCode::CorruptHierarchy, "World2D capture parent is not a live entity");
            nodes[i].parent = found->second;
        }
    }

    // Dense storage may list descendants before their parent. Unwind each path
    // once and cache both depth and prefab ancestry, without recursion.
    constexpr Core::usize limit = AssetFormat::World2DSnapshotWire::MaximumEntities;
    std::vector<Core::u32> path;
    std::unordered_set<Core::u32> ids;
    ids.reserve((std::min)(live.size(), limit));
    for (Core::u32 i = 0; i < live.size(); ++i)
    {
        for (Core::u32 cursor = i; cursor != NoParent && !nodes[cursor].resolved; cursor = nodes[cursor].parent)
        {
            if (path.size() == live.size())
                return Core::failure(SceneErrorCode::CorruptHierarchy, "World2D capture hierarchy is cyclic");
            path.push_back(cursor);
        }
        while (!path.empty())
        {
            auto& node = nodes[path.back()];
            path.pop_back();
            if (node.parent != NoParent)
            {
                const auto& parent = nodes[node.parent];
                node.depth = parent.depth + 1U;
                node.expanded = parent.expanded || parent.prefab;
            }
            node.resolved = true;
        }
        if (nodes[i].expanded) continue;
        const auto id = config.stableEntityId(live[i]);
        if (id == 0U || !ids.insert(id).second)
            return Core::failure(SceneErrorCode::ConstructionFailed,
                                 "World2D capture stable entity IDs must be unique and non-zero");
        if (ids.size() > limit)
            return Core::failure(SceneErrorCode::CapacityExceeded, "World2D capture exceeds the snapshot entity limit");
        nodes[i].stableId = id;
    }

    std::vector<CaptureEntity> ordered;
    ordered.reserve(ids.size());
    for (Core::usize i = 0; i < nodes.size(); ++i)
    {
        const auto& node = nodes[i];
        if (node.expanded) continue;
        ordered.push_back(CaptureEntity{.entity = live[i], .stableEntityId = node.stableId,
            .parentStableEntityId = node.parent == NoParent ? 0U : nodes[node.parent].stableId,
            .depth = node.depth});
    }
    std::sort(ordered.begin(), ordered.end(), [](const CaptureEntity& left, const CaptureEntity& right) {
        return left.depth != right.depth ? left.depth < right.depth : left.stableEntityId < right.stableEntityId;
    });
    return ordered;
}

[[nodiscard]] Core::Result<PreparedEntity> prepareEntity(
    const AssetFormat::World2DEntityDesc& source, const World2DSnapshotAssetResolver& assets)
{
    PreparedEntity entity{
        .source = &source,
        .local =
            {
                .position = {source.positionX, source.positionY, source.positionZ},
                .rotation = {source.rotationX, source.rotationY, source.rotationZ, source.rotationW},
                .scale = {source.scaleX, source.scaleY, source.scaleZ},
            },
    };
    if (!isValid(entity.local))
    {
        return Core::failure(SceneErrorCode::InvalidTransform, "World2D restore local transform is invalid");
    }
    if (source.sprite)
    {
        auto sprite = prepareSprite(*source.sprite, assets);
        if (!sprite)
        {
            return Core::failure(std::move(sprite.error()));
        }
        entity.sprite = std::move(*sprite);
    }
    if (source.camera)
    {
        auto camera = prepareCamera(*source.camera);
        if (!camera)
        {
            return Core::failure(std::move(camera.error()));
        }
        entity.camera = std::move(*camera);
    }
    if (source.pointLight)
    {
        entity.pointLight = preparePointLight(*source.pointLight);
        if (!isValid(*entity.pointLight))
        {
            return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored PointLight2D is invalid");
        }
    }
    if (source.shadowOccluder)
    {
        entity.shadowOccluder = prepareOccluder(*source.shadowOccluder);
        if (!isValid(*entity.shadowOccluder))
        {
            return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored ShadowOccluder2D is invalid");
        }
    }
    if (source.spriteAnimation)
    {
        auto animation = prepareSpriteAnimation(*source.spriteAnimation, assets);
        if (!animation)
        {
            return Core::failure(std::move(animation.error()));
        }
        entity.spriteAnimation = std::move(*animation);
    }
    if (source.physicsBody)
    {
        const auto bodyKind = physicsBodyKindFor(source.nodeKind);
        if (!bodyKind.has_value())
        {
            return Core::failure(SceneErrorCode::InvalidComponent,
                                 "World2D physics body payload does not match a body node kind");
        }
        entity.physicsBody = PhysicsBody2D{
            .kind = *bodyKind,
            .linearVelocityX = source.physicsBody->linearVelocityX,
            .linearVelocityY = source.physicsBody->linearVelocityY,
            .angularVelocityRadiansPerSecond = source.physicsBody->angularVelocityRadiansPerSecond,
            .linearDamping = source.physicsBody->linearDamping,
            .angularDamping = source.physicsBody->angularDamping,
            .gravityScale = source.physicsBody->gravityScale,
            .enabled = source.physicsBody->enabled,
            .enableSleep = source.physicsBody->enableSleep,
            .initiallyAwake = source.physicsBody->initiallyAwake,
            .fixedRotation = source.physicsBody->fixedRotation,
            .continuousCollision = source.physicsBody->continuousCollision,
        };
        if (!isValid(*entity.physicsBody))
        {
            return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored PhysicsBody2D is invalid");
        }
    }
    if (source.physicsShape)
    {
        entity.physicsShape = PhysicsShape2D{
            .kind = static_cast<PhysicsShapeKind2D>(source.physicsShape->kind),
            .halfExtentX = source.physicsShape->halfExtentX,
            .halfExtentY = source.physicsShape->halfExtentY,
            .radius = source.physicsShape->radius,
            .localCenterX = source.physicsShape->localCenterX,
            .localCenterY = source.physicsShape->localCenterY,
            .localAngleRadians = source.physicsShape->localAngleRadians,
            .localPointAX = source.physicsShape->localPointAX,
            .localPointAY = source.physicsShape->localPointAY,
            .localPointBX = source.physicsShape->localPointBX,
            .localPointBY = source.physicsShape->localPointBY,
            .density = source.physicsShape->density,
            .friction = source.physicsShape->friction,
            .restitution = source.physicsShape->restitution,
            .enabled = source.physicsShape->enabled,
            .sensor = source.physicsShape->sensor,
            .sensorEvents = source.physicsShape->sensorEvents,
            .contactEvents = source.physicsShape->contactEvents,
            .hitEvents = source.physicsShape->hitEvents,
        };
        if (!isValid(*entity.physicsShape))
        {
            return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored PhysicsShape2D is invalid");
        }
    }
    if (source.resource)
    {
        const auto resourceKind = resourceKindFor(source.nodeKind);
        if (!resourceKind.has_value())
        {
            return Core::failure(SceneErrorCode::InvalidComponent,
                                 "World2D resource payload does not match a resource node kind");
        }
        entity.resourceBinding = ResourceBinding2D{
            .assetId = source.resource->assetId,
            .kind = *resourceKind,
            .active = source.resource->active,
            .audioLoopMode = source.resource->audioLoopMode,
        };
        if (!isValid(*entity.resourceBinding))
        {
            return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored ResourceBinding2D is invalid");
        }
    }
    return entity;
}

[[nodiscard]] Core::Status applyPreparedComponents(World& world, EntityId entity,
                                                   const PreparedEntity& prepared)
{
    if (prepared.source->nodeKind == AssetFormat::World2DNodeKind::Marker2D)
    {
        if (Core::Status status = world.setMarker2D(entity); !status)
        {
            return status;
        }
    }
    if (Core::Status status = world.setRuntimeName(entity, prepared.source->name); !status)
    {
        return status;
    }
    if (prepared.sprite)
    {
        if (Core::Status status = world.setSpriteRenderer2D(entity, *prepared.sprite); !status)
        {
            return status;
        }
    }
    if (prepared.camera)
    {
        if (Core::Status status = world.setCamera2D(entity, *prepared.camera); !status)
        {
            return status;
        }
    }
    if (prepared.pointLight)
    {
        if (Core::Status status = world.setPointLight2D(entity, *prepared.pointLight); !status)
        {
            return status;
        }
    }
    if (prepared.shadowOccluder)
    {
        if (Core::Status status = world.setShadowOccluder2D(entity, *prepared.shadowOccluder); !status)
        {
            return status;
        }
    }
    if (prepared.spriteAnimation)
    {
        if (Core::Status status = world.setSpriteAnimationBinding2D(entity, *prepared.spriteAnimation); !status)
        {
            return status;
        }
    }
    if (prepared.physicsBody)
    {
        if (Core::Status status = world.setPhysicsBody2D(entity, *prepared.physicsBody); !status)
        {
            return status;
        }
    }
    if (prepared.physicsShape)
    {
        if (Core::Status status = world.setPhysicsShape2D(entity, *prepared.physicsShape); !status)
        {
            return status;
        }
    }
    if (prepared.resourceBinding)
    {
        if (Core::Status status = world.setResourceBinding2D(entity, *prepared.resourceBinding); !status)
        {
            return status;
        }
    }
    return Core::success();
}

[[nodiscard]] Core::Result<AssetFormat::World2DSpriteDesc> captureSprite(const SpriteRenderer2D& sprite,
                                                                         const World2DSnapshotCaptureConfig& config)
{
    constexpr Core::u8 ValidOverrideFlags = static_cast<Core::u8>(SpriteOverrideFlags::Size) |
                                            static_cast<Core::u8>(SpriteOverrideFlags::Pivot) |
                                            static_cast<Core::u8>(SpriteOverrideFlags::UvRect);
    if (!isValid(sprite) ||
        (static_cast<Core::u8>(sprite.overrides) & static_cast<Core::u8>(~ValidOverrideFlags)) != 0U)
    {
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D capture found an invalid SpriteRenderer2D");
    }
    if (!config.assetIdForHandle || !sprite.sprite)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D capture requires a stable AssetId for every sprite handle");
    }
    const Core::AssetId spriteId = config.assetIdForHandle(sprite.sprite);
    if (!spriteId)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D sprite handle did not resolve to a stable AssetId");
    }
    Core::AssetId normalTextureId{};
    if (sprite.normalTexture)
    {
        normalTextureId = config.assetIdForHandle(sprite.normalTexture);
        if (!normalTextureId)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D normal texture handle did not resolve to a stable AssetId");
        }
    }
    Core::AssetId shaderId{};
    if (sprite.shader)
    {
        shaderId = config.assetIdForHandle(sprite.shader);
        if (!shaderId)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D sprite shader handle did not resolve to a stable AssetId");
        }
    }

    AssetFormat::World2DSpriteOverrideFlags overrides = AssetFormat::World2DSpriteOverrideFlags::None;
    if (Scene::hasFlag(sprite.overrides, SpriteOverrideFlags::Size))
    {
        overrides = overrides | AssetFormat::World2DSpriteOverrideFlags::Size;
    }
    if (Scene::hasFlag(sprite.overrides, SpriteOverrideFlags::Pivot))
    {
        overrides = overrides | AssetFormat::World2DSpriteOverrideFlags::Pivot;
    }
    if (Scene::hasFlag(sprite.overrides, SpriteOverrideFlags::UvRect))
    {
        overrides = overrides | AssetFormat::World2DSpriteOverrideFlags::UvRect;
    }
    return AssetFormat::World2DSpriteDesc{
        .spriteId = spriteId,
        .normalTextureId = normalTextureId,
        .shaderId = shaderId,
        .overrides = overrides,
        .sizeX = sprite.sizeOverrideMeters.x,
        .sizeY = sprite.sizeOverrideMeters.y,
        .pivotX = sprite.pivotOverride.x,
        .pivotY = sprite.pivotOverride.y,
        .uvU0 = sprite.uvRectOverride.u0,
        .uvV0 = sprite.uvRectOverride.v0,
        .uvU1 = sprite.uvRectOverride.u1,
        .uvV1 = sprite.uvRectOverride.v1,
        .colorTransform = sprite.colorTransform,
        .blendMode = sprite.blendMode,
        .sortingLayer = sprite.sortingLayer,
        .orderInLayer = sprite.orderInLayer,
        .flipX = sprite.flipX,
        .flipY = sprite.flipY,
        .visible = sprite.visible,
    };
}

[[nodiscard]] Core::Result<AssetFormat::World2DCameraDesc> captureCamera(const Camera2D& camera)
{
    if (!isValid(camera))
    {
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D capture found an invalid Camera2D");
    }
    AssetFormat::World2DCameraDesc result{
        .viewportX = camera.normalizedViewport.x,
        .viewportY = camera.normalizedViewport.y,
        .viewportWidth = camera.normalizedViewport.width,
        .viewportHeight = camera.normalizedViewport.height,
        .active = camera.active,
    };
    switch (camera.pixelSnap)
    {
    case Render::RenderPixelSnapPolicy::Disabled:
        result.pixelSnap = AssetFormat::World2DPixelSnapPolicy::Disabled;
        break;
    case Render::RenderPixelSnapPolicy::CameraTranslation:
        result.pixelSnap = AssetFormat::World2DPixelSnapPolicy::CameraTranslation;
        break;
    case Render::RenderPixelSnapPolicy::CameraAndSprites:
        result.pixelSnap = AssetFormat::World2DPixelSnapPolicy::CameraAndSprites;
        break;
    default:
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D camera pixel snap policy is unsupported");
    }
    if (const auto* isometric = std::get_if<Render::IsometricProjection2D>(&camera.projection))
    {
        result.projection = AssetFormat::World2DCameraProjectionKind::Isometric;
        result.isometricViewHeightMeters = isometric->viewHeightMeters;
        result.isometricTileWidthMeters = isometric->tileWidthMeters;
        result.isometricTileHeightMeters = isometric->tileHeightMeters;
        result.isometricElevationStepMeters = isometric->elevationStepMeters;
    } else if (const auto* fixed = std::get_if<Render::FixedWorldHeight2D>(&camera.projection))
    {
        result.projection = AssetFormat::World2DCameraProjectionKind::FixedWorldHeight;
        result.fixedWorldHeightMeters = fixed->heightMeters;
    } else if (const auto* pixel = std::get_if<Render::PixelPerfect2D>(&camera.projection))
    {
        result.projection = AssetFormat::World2DCameraProjectionKind::PixelPerfect;
        result.referencePixelsPerMeter = pixel->referencePixelsPerMeter;
        result.referenceHeightPixels = pixel->referenceHeightPixels;
    } else
    {
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D camera projection variant is unsupported");
    }
    return result;
}

[[nodiscard]] AssetFormat::World2DPointLightDesc capturePointLight(const PointLight2D& light) noexcept
{
    return AssetFormat::World2DPointLightDesc{
        .colorRed = light.color.red,
        .colorGreen = light.color.green,
        .colorBlue = light.color.blue,
        .colorAlpha = light.color.alpha,
        .intensity = light.intensity,
        .radiusMeters = light.radiusMeters,
        .sourceRadiusMeters = light.sourceRadiusMeters,
        .active = light.active,
    };
}

[[nodiscard]] AssetFormat::World2DShadowOccluderDesc captureOccluder(const ShadowOccluder2D& occluder) noexcept
{
    return AssetFormat::World2DShadowOccluderDesc{
        .localStartX = occluder.localStartX,
        .localStartY = occluder.localStartY,
        .localEndX = occluder.localEndX,
        .localEndY = occluder.localEndY,
        .active = occluder.active,
    };
}

[[nodiscard]] Core::Result<AssetFormat::World2DSpriteAnimationDesc>
captureSpriteAnimation(const SpriteAnimationBinding2D& binding,
                       const World2DSnapshotCaptureConfig& config)
{
    if (!isValid(binding))
    {
        return Core::failure(SceneErrorCode::InvalidComponent,
                             "World2D capture found an invalid SpriteAnimationBinding2D");
    }
    if (!config.assetIdForHandle)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D capture requires an AssetId mapper for animation clips");
    }
    const Core::AssetId clipId = config.assetIdForHandle(binding.clip);
    if (!clipId)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D animation clip handle did not map to an AssetId");
    }
    return AssetFormat::World2DSpriteAnimationDesc{
        .clipId = clipId,
        .playbackSpeed = binding.playbackSpeed,
        .autoPlay = binding.autoPlay,
    };
}

[[nodiscard]] Core::Result<SpriteAnimationBinding2D>
prepareSpriteAnimation(const AssetFormat::World2DSpriteAnimationDesc& source,
                       const World2DSnapshotAssetResolver& assets)
{
    if (!assets.resolveAnimationClip)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D restore requires an animation clip AssetId resolver");
    }
    const Asset::AssetHandle clipHandle = assets.resolveAnimationClip(source.clipId);
    if (!clipHandle)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D animation clip AssetId did not resolve to a weak handle");
    }
    SpriteAnimationBinding2D binding{
        .clip = clipHandle,
        .playbackSpeed = source.playbackSpeed,
        .autoPlay = source.autoPlay,
    };
    if (!isValid(binding))
    {
        return Core::failure(SceneErrorCode::InvalidComponent,
                             "World2D restored SpriteAnimationBinding2D is invalid");
    }
    return binding;
}

[[nodiscard]] Core::Result<SpriteRenderer2D> prepareSprite(const AssetFormat::World2DSpriteDesc& source,
                                                           const World2DSnapshotAssetResolver& assets)
{
    if (!assets.resolveSprite)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite, "World2D restore requires a sprite AssetId resolver");
    }
    const Asset::AssetHandle spriteHandle = assets.resolveSprite(source.spriteId);
    if (!spriteHandle)
    {
        return Core::failure(SceneErrorCode::UnresolvedSprite,
                             "World2D sprite AssetId did not resolve to a weak handle");
    }
    Asset::AssetHandle normalTexture{};
    if (source.normalTextureId)
    {
        if (!assets.resolveTexture)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D restore requires a normal texture AssetId resolver");
        }
        normalTexture = assets.resolveTexture(source.normalTextureId);
        if (!normalTexture)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D normal texture AssetId did not resolve to a weak handle");
        }
    }
    Asset::AssetHandle shader{};
    if (source.shaderId)
    {
        if (!assets.resolveShader)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D restore requires a shader AssetId resolver");
        }
        shader = assets.resolveShader(source.shaderId);
        if (!shader)
        {
            return Core::failure(SceneErrorCode::UnresolvedSprite,
                                 "World2D sprite shader AssetId did not resolve to a weak handle");
        }
    }

    SpriteOverrideFlags overrides = SpriteOverrideFlags::None;
    if (AssetFormat::hasFlag(source.overrides, AssetFormat::World2DSpriteOverrideFlags::Size))
    {
        overrides = overrides | SpriteOverrideFlags::Size;
    }
    if (AssetFormat::hasFlag(source.overrides, AssetFormat::World2DSpriteOverrideFlags::Pivot))
    {
        overrides = overrides | SpriteOverrideFlags::Pivot;
    }
    if (AssetFormat::hasFlag(source.overrides, AssetFormat::World2DSpriteOverrideFlags::UvRect))
    {
        overrides = overrides | SpriteOverrideFlags::UvRect;
    }
    SpriteRenderer2D result{
        .sprite = spriteHandle,
        .normalTexture = normalTexture,
        .shader = shader,
        .overrides = overrides,
        .sizeOverrideMeters = {source.sizeX, source.sizeY},
        .pivotOverride = {source.pivotX, source.pivotY},
        .uvRectOverride = {source.uvU0, source.uvV0, source.uvU1, source.uvV1},
        .colorTransform = source.colorTransform,
        .blendMode = source.blendMode,
        .sortingLayer = source.sortingLayer,
        .orderInLayer = source.orderInLayer,
        .flipX = source.flipX,
        .flipY = source.flipY,
        .visible = source.visible,
    };
    if (!isValid(result))
    {
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored SpriteRenderer2D is invalid");
    }
    return result;
}

[[nodiscard]] Core::Result<Camera2D> prepareCamera(const AssetFormat::World2DCameraDesc& source)
{
    Camera2D result{
        .normalizedViewport =
            {
                .x = source.viewportX,
                .y = source.viewportY,
                .width = source.viewportWidth,
                .height = source.viewportHeight,
            },
        .active = source.active,
    };
    switch (source.pixelSnap)
    {
    case AssetFormat::World2DPixelSnapPolicy::Disabled:
        result.pixelSnap = Render::RenderPixelSnapPolicy::Disabled;
        break;
    case AssetFormat::World2DPixelSnapPolicy::CameraTranslation:
        result.pixelSnap = Render::RenderPixelSnapPolicy::CameraTranslation;
        break;
    case AssetFormat::World2DPixelSnapPolicy::CameraAndSprites:
        result.pixelSnap = Render::RenderPixelSnapPolicy::CameraAndSprites;
        break;
    default:
        return Core::failure(SceneErrorCode::InvalidComponent,
                             "World2D restored camera pixel snap policy is unsupported");
    }
    switch (source.projection)
    {
    case AssetFormat::World2DCameraProjectionKind::Isometric:
        result.projection = Render::IsometricProjection2D{
            .tileWidthMeters = source.isometricTileWidthMeters,
            .tileHeightMeters = source.isometricTileHeightMeters,
            .elevationStepMeters = source.isometricElevationStepMeters,
            .viewHeightMeters = source.isometricViewHeightMeters,
        };
        break;
    case AssetFormat::World2DCameraProjectionKind::FixedWorldHeight:
        result.projection = Render::FixedWorldHeight2D{.heightMeters = source.fixedWorldHeightMeters};
        break;
    case AssetFormat::World2DCameraProjectionKind::PixelPerfect:
        result.projection = Render::PixelPerfect2D{
            .referencePixelsPerMeter = source.referencePixelsPerMeter,
            .referenceHeightPixels = source.referenceHeightPixels,
        };
        break;
    default:
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored camera projection is unsupported");
    }
    if (!isValid(result))
    {
        return Core::failure(SceneErrorCode::InvalidComponent, "World2D restored Camera2D is invalid");
    }
    return result;
}

[[nodiscard]] PointLight2D preparePointLight(const AssetFormat::World2DPointLightDesc& source) noexcept
{
    return PointLight2D{
        .color =
            {
                .red = source.colorRed,
                .green = source.colorGreen,
                .blue = source.colorBlue,
                .alpha = source.colorAlpha,
            },
        .intensity = source.intensity,
        .radiusMeters = source.radiusMeters,
        .sourceRadiusMeters = source.sourceRadiusMeters,
        .active = source.active,
    };
}

[[nodiscard]] ShadowOccluder2D prepareOccluder(const AssetFormat::World2DShadowOccluderDesc& source) noexcept
{
    return ShadowOccluder2D{
        .localStartX = source.localStartX,
        .localStartY = source.localStartY,
        .localEndX = source.localEndX,
        .localEndY = source.localEndY,
        .active = source.active,
    };
}

} // namespace

Core::Result<std::vector<std::byte>> captureWorld2DSnapshotBytes(const World& world,
                                                                 const World2DSnapshotCaptureConfig& config)
{
    if (!world.isOwnerThread())
    {
        return Core::failure(SceneErrorCode::WrongOwnerThread,
                             "World2D capture requires access from the World owner thread");
    }
    const std::span<const EntityId> live = world.liveEntities();
    if (!live.empty() && !config.stableEntityId)
    {
        return Core::failure(SceneErrorCode::ConstructionFailed,
                             "World2D capture requires a stable entity ID callback");
    }

    try
    {
        auto ordered = captureHierarchy(world, live, config);
        if (!ordered) return Core::failure(std::move(ordered.error()));

        std::vector<AssetFormat::World2DEntityDesc> entities;
        entities.reserve(ordered->size());
        for (const CaptureEntity& captured : *ordered)
        {
            if (world.perspectiveCamera3D(captured.entity) != nullptr ||
                world.meshRenderer3D(captured.entity) != nullptr ||
                world.skinnedMeshRenderer3D(captured.entity) != nullptr ||
                world.directionalLight3D(captured.entity) != nullptr ||
                world.pointLight3D(captured.entity) != nullptr || world.spotLight3D(captured.entity) != nullptr)
            {
                return Core::failure(SceneErrorCode::InvalidComponent,
                                     "World2D capture refuses entities with unsupported 3D components");
            }
            const LocalTransform* local = world.localTransform(captured.entity);
            if (local == nullptr || !isValid(*local))
            {
                return Core::failure(SceneErrorCode::InvalidTransform,
                                     "World2D capture could not read a valid local transform");
            }
            // Body and resource kinds are not part of their payloads; they are
            // recovered here so the derived node kind matches what was authored.
            PhysicsBodyKind2D capturedBodyKind = PhysicsBodyKind2D::Static;
            ResourceBindingKind2D capturedResourceKind = ResourceBindingKind2D::TileMap;
            AssetFormat::World2DEntityDesc entity{
                .stableEntityId = captured.stableEntityId,
                .parentStableEntityId = captured.parentStableEntityId,
                .name = std::string(world.runtimeName(captured.entity)),
                .positionX = local->position.x,
                .positionY = local->position.y,
                .positionZ = local->position.z,
                .rotationX = local->rotation.x,
                .rotationY = local->rotation.y,
                .rotationZ = local->rotation.z,
                .rotationW = local->rotation.w,
                .scaleX = local->scale.x,
                .scaleY = local->scale.y,
                .scaleZ = local->scale.z,
            };
            if (const SpriteRenderer2D* sprite = world.spriteRenderer2D(captured.entity))
            {
                auto capturedSprite = captureSprite(*sprite, config);
                if (!capturedSprite)
                {
                    return Core::failure(std::move(capturedSprite.error()));
                }
                entity.sprite = std::move(*capturedSprite);
            }
            if (const Camera2D* camera = world.camera2D(captured.entity))
            {
                auto capturedCamera = captureCamera(*camera);
                if (!capturedCamera)
                {
                    return Core::failure(std::move(capturedCamera.error()));
                }
                entity.camera = std::move(*capturedCamera);
            }
            if (const PointLight2D* light = world.pointLight2D(captured.entity))
            {
                if (!isValid(*light))
                {
                    return Core::failure(SceneErrorCode::InvalidComponent,
                                         "World2D capture found an invalid PointLight2D");
                }
                entity.pointLight = capturePointLight(*light);
            }
            if (const ShadowOccluder2D* occluder = world.shadowOccluder2D(captured.entity))
            {
                if (!isValid(*occluder))
                {
                    return Core::failure(SceneErrorCode::InvalidComponent,
                                         "World2D capture found an invalid ShadowOccluder2D");
                }
                entity.shadowOccluder = captureOccluder(*occluder);
            }
            if (const SpriteAnimationBinding2D* animation =
                    world.spriteAnimationBinding2D(captured.entity))
            {
                auto capturedAnimation = captureSpriteAnimation(*animation, config);
                if (!capturedAnimation)
                {
                    return Core::failure(std::move(capturedAnimation.error()));
                }
                entity.spriteAnimation = std::move(*capturedAnimation);
            }
            if (const PhysicsBody2D* body = world.physicsBody2D(captured.entity))
            {
                if (!isValid(*body))
                {
                    return Core::failure(SceneErrorCode::InvalidComponent,
                                         "World2D capture found an invalid PhysicsBody2D");
                }
                entity.physicsBody = AssetFormat::World2DPhysicsBodyDesc{
                    .linearVelocityX = body->linearVelocityX,
                    .linearVelocityY = body->linearVelocityY,
                    .angularVelocityRadiansPerSecond = body->angularVelocityRadiansPerSecond,
                    .linearDamping = body->linearDamping,
                    .angularDamping = body->angularDamping,
                    .gravityScale = body->gravityScale,
                    .enabled = body->enabled,
                    .enableSleep = body->enableSleep,
                    .initiallyAwake = body->initiallyAwake,
                    .fixedRotation = body->fixedRotation,
                    .continuousCollision = body->continuousCollision,
                };
                capturedBodyKind = body->kind;
            }
            if (const PhysicsShape2D* shape = world.physicsShape2D(captured.entity))
            {
                if (!isValid(*shape))
                {
                    return Core::failure(SceneErrorCode::InvalidComponent,
                                         "World2D capture found an invalid PhysicsShape2D");
                }
                entity.physicsShape = AssetFormat::World2DPhysicsShapeDesc{
                    .kind = static_cast<AssetFormat::World2DPhysicsShapeKind>(shape->kind),
                    .halfExtentX = shape->halfExtentX,
                    .halfExtentY = shape->halfExtentY,
                    .radius = shape->radius,
                    .localCenterX = shape->localCenterX,
                    .localCenterY = shape->localCenterY,
                    .localAngleRadians = shape->localAngleRadians,
                    .localPointAX = shape->localPointAX,
                    .localPointAY = shape->localPointAY,
                    .localPointBX = shape->localPointBX,
                    .localPointBY = shape->localPointBY,
                    .density = shape->density,
                    .friction = shape->friction,
                    .restitution = shape->restitution,
                    .enabled = shape->enabled,
                    .sensor = shape->sensor,
                    .sensorEvents = shape->sensorEvents,
                    .contactEvents = shape->contactEvents,
                    .hitEvents = shape->hitEvents,
                };
            }
            if (const ResourceBinding2D* binding = world.resourceBinding2D(captured.entity))
            {
                if (!isValid(*binding))
                {
                    return Core::failure(SceneErrorCode::InvalidComponent,
                                         "World2D capture found an invalid ResourceBinding2D");
                }
                entity.resource = AssetFormat::World2DResourceNodeDesc{
                    .assetId = binding->assetId,
                    .active = binding->active,
                    .audioLoopMode = binding->audioLoopMode,
                };
                capturedResourceKind = binding->kind;
            }
            const Core::usize payloadCount =
                static_cast<Core::usize>(entity.sprite.has_value()) +
                static_cast<Core::usize>(entity.camera.has_value()) +
                static_cast<Core::usize>(entity.pointLight.has_value()) +
                static_cast<Core::usize>(entity.shadowOccluder.has_value()) +
                static_cast<Core::usize>(entity.spriteAnimation.has_value()) +
                static_cast<Core::usize>(entity.physicsBody.has_value()) +
                static_cast<Core::usize>(entity.physicsShape.has_value()) +
                static_cast<Core::usize>(entity.resource.has_value());
            const bool hasMarker = world.marker2D(captured.entity) != nullptr;
            if (payloadCount == 0U)
            {
                entity.nodeKind = hasMarker ? AssetFormat::World2DNodeKind::Marker2D
                                            : AssetFormat::World2DNodeKind::Node2D;
            }
            else if (hasMarker)
            {
                return Core::failure(
                    SceneErrorCode::InvalidComponent,
                    "World2D capture cannot combine Marker2D with payload-bearing components");
            }
            else if (payloadCount == 2U && entity.sprite &&
                     entity.spriteAnimation)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::AnimatedSprite2D;
            }
            else if (payloadCount == 1U && entity.sprite)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::Sprite2D;
            }
            else if (payloadCount == 1U && entity.camera)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::Camera2D;
            }
            else if (payloadCount == 1U && entity.pointLight)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::PointLight2D;
            }
            else if (payloadCount == 1U && entity.shadowOccluder)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::ShadowOccluder2D;
            }
            else if (payloadCount == 1U && entity.physicsBody)
            {
                entity.nodeKind = nodeKindFor(capturedBodyKind);
            }
            else if (payloadCount == 1U && entity.physicsShape)
            {
                entity.nodeKind = AssetFormat::World2DNodeKind::CollisionShape2D;
            }
            else if (payloadCount == 1U && entity.resource)
            {
                entity.nodeKind = nodeKindFor(capturedResourceKind);
            }
            else
            {
                return Core::failure(
                    SceneErrorCode::InvalidComponent,
                    "World2D capture requires one exact current node kind per entity");
            }
            entities.push_back(std::move(entity));
        }

        return AssetFormat::writeWorld2DSnapshotBytes(AssetFormat::World2DSnapshotDesc{
            .entities = entities,
            .gameplaySchema = config.gameplaySchema,
            .gameplayVersion = config.gameplayVersion,
            .gameplayBytes = config.gameplayBytes,
        });
    } catch (const std::bad_alloc&)
    {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "World2D capture allocation failed");
    } catch (const std::exception& exception)
    {
        return Core::failure(SceneErrorCode::ConstructionFailed, exception.what());
    } catch (...)
    {
        return Core::failure(SceneErrorCode::ConstructionFailed, "World2D capture callback threw an unknown exception");
    }
}

Core::Result<std::vector<World2DEntityBinding>>
instantiateWorld2DSnapshot(World& world, const AssetFormat::World2DSnapshotView& snapshot,
                           const World2DSnapshotAssetResolver& assets)
{
    if (snapshot.schemaVersion != AssetFormat::World2DSnapshotWire::SchemaVersion)
    {
        return Core::failure(SceneErrorCode::ConstructionFailed, "World2D restore requires the current schema version");
    }
    if (const Core::Status status = AssetFormat::validateWorld2DSnapshotDesc(AssetFormat::World2DSnapshotDesc{
            .entities = snapshot.entities,
            .gameplaySchema = snapshot.gameplaySchema,
            .gameplayVersion = snapshot.gameplayVersion,
            .gameplayBytes = snapshot.gameplayBytes,
        });
        !status)
    {
        return Core::failure(std::move(status.error()));
    }
    if (!world.isOwnerThread())
    {
        return Core::failure(SceneErrorCode::WrongOwnerThread,
                             "World2D restore requires access from the World owner thread");
    }

    std::vector<World2DEntityBinding> bindings;
    const auto rollback = [&]() noexcept {
        if (bindings.empty())
        {
            return;
        }
        for (auto it = bindings.rbegin(); it != bindings.rend(); ++it)
        {
            if (world.contains(it->entity))
            {
                // destroyEntity() first republishes dirty transforms so it
                // cannot recover a hierarchy whose publication just failed.
                (void)world.destroySubtree(it->entity);
            }
        }
        bindings.clear();
        (void)world.updateWorldTransforms();
    };

    try
    {
        std::vector<PreparedEntity> prepared;
        prepared.reserve(snapshot.entities.size());
        for (const AssetFormat::World2DEntityDesc& source : snapshot.entities)
        {
            auto entity = prepareEntity(source, assets);
            if (!entity)
            {
                return Core::failure(std::move(entity.error()));
            }
            prepared.push_back(std::move(*entity));
        }

        if (auto status = resolveParents(prepared); !status) return Core::failure(std::move(status.error()));
        struct PrefabExpansionPlan final {
            Core::usize instancePreparedIndex = 0;
            std::vector<PreparedEntity> children{};
        };
        std::vector<std::vector<AssetFormat::World2DEntityDesc>> prefabPayloads;
        prefabPayloads.reserve(prepared.size());
        std::vector<PrefabExpansionPlan> expansions;
        expansions.reserve(prepared.size());
        Core::usize totalEntityCount = prepared.size();
        for (Core::usize index = 0; index < prepared.size(); ++index)
        {
            const ResourceBinding2D* binding = prepared[index].resourceBinding
                                                   ? &*prepared[index].resourceBinding
                                                   : nullptr;
            if (binding == nullptr || binding->kind != ResourceBindingKind2D::PrefabInstance)
            {
                continue;
            }
            if (!assets.resolvePrefab2D)
            {
                return Core::failure(SceneErrorCode::UnresolvedSprite,
                                     "World2D restore requires a Prefab2D AssetId resolver");
            }
            auto payload = assets.resolvePrefab2D(binding->assetId);
            if (!payload)
            {
                return Core::failure(std::move(payload.error()));
            }
            if (const Core::Status status = AssetFormat::validatePrefab2DSnapshot(*payload); !status)
            {
                return Core::failure(std::move(status.error()));
            }
            prefabPayloads.push_back(std::move(*payload));
            auto& stored = prefabPayloads.back();
            PrefabExpansionPlan plan{.instancePreparedIndex = index};
            plan.children.reserve(stored.size());
            for (const AssetFormat::World2DEntityDesc& child : stored)
            {
                auto preparedChild = prepareEntity(child, assets);
                if (!preparedChild)
                {
                    return Core::failure(std::move(preparedChild.error()));
                }
                plan.children.push_back(std::move(*preparedChild));
            }
            if (auto status = resolveParents(plan.children); !status) return Core::failure(std::move(status.error()));
            if (plan.children.size() > bindings.max_size() - totalEntityCount)
                return Core::failure(SceneErrorCode::CapacityExceeded, "World2D expansion is too large");
            totalEntityCount += plan.children.size();
            expansions.push_back(std::move(plan));
        }
        if (totalEntityCount != 0U)
        {
            if (auto status = world.reserveAdditionalEntities(totalEntityCount); !status)
            {
                return Core::failure(std::move(status.error()));
            }
        }

        bindings.reserve(prepared.size());
        for (const PreparedEntity& preparedEntity : prepared)
        {
            auto entity = world.createEntity(preparedEntity.local);
            if (!entity)
            {
                rollback();
                return Core::failure(std::move(entity.error()));
            }
            bindings.push_back(World2DEntityBinding{
                .stableEntityId = preparedEntity.source->stableEntityId,
                .entity = *entity,
            });
            if (preparedEntity.parentIndex != NoParent)
            {
                const EntityId parent = bindings[preparedEntity.parentIndex].entity;
                if (Core::Status status = world.setParent(*entity, parent, ReparentMode::KeepLocal); !status)
                {
                    rollback();
                    return Core::failure(std::move(status.error()));
                }
            }
            if (Core::Status status = applyPreparedComponents(world, *entity, preparedEntity); !status)
            {
                rollback();
                return Core::failure(std::move(status.error()));
            }
        }
        for (const PrefabExpansionPlan& plan : expansions)
        {
            const EntityId instanceEntity = bindings[plan.instancePreparedIndex].entity;
            std::vector<EntityId> expansionBindings;
            expansionBindings.reserve(plan.children.size());
            for (const PreparedEntity& child : plan.children)
            {
                auto entity = world.createEntity(child.local);
                if (!entity)
                {
                    rollback();
                    return Core::failure(std::move(entity.error()));
                }
                const EntityId parent = child.parentIndex == NoParent
                    ? instanceEntity : expansionBindings[child.parentIndex];
                if (Core::Status status = world.setParent(*entity, parent, ReparentMode::KeepLocal); !status)
                {
                    (void)world.destroySubtree(*entity);
                    rollback();
                    return Core::failure(std::move(status.error()));
                }
                if (Core::Status status = applyPreparedComponents(world, *entity, child); !status)
                {
                    rollback();
                    return Core::failure(std::move(status.error()));
                }
                expansionBindings.push_back(*entity);
            }
        }
        if (Core::Status status = world.updateWorldTransforms(); !status)
        {
            rollback();
            return Core::failure(std::move(status.error()));
        }
        return bindings;
    } catch (const std::bad_alloc&)
    {
        rollback();
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "World2D restore allocation failed");
    } catch (const std::exception& exception)
    {
        rollback();
        return Core::failure(SceneErrorCode::ConstructionFailed, exception.what());
    } catch (...)
    {
        rollback();
        return Core::failure(SceneErrorCode::ConstructionFailed, "World2D restore callback threw an unknown exception");
    }
}

Core::Result<World2DSceneLoadResult>
loadWorld2DSceneFromFile(World& world, std::string_view utf8Path, const World2DSnapshotAssetResolver& assets)
try
{
    // readFile requires an explicit resource. The buffer is scoped to this call,
    // so the default resource is correct and no allocator has to be threaded
    // through the public signature.
    auto bytes = Core::readFile(utf8Path, {.memoryResource = std::pmr::get_default_resource()});
    if (!bytes)
    {
        return Core::failure(std::move(bytes.error()));
    }
    // entityStorage must outlive the view, and the view borrows `bytes`, so both
    // stay alive until instantiate has finished copying what it needs.
    std::vector<AssetFormat::World2DEntityDesc> entityStorage;
    auto snapshot = AssetFormat::parseWorld2DSnapshot(*bytes, entityStorage);
    if (!snapshot)
    {
        return Core::failure(std::move(snapshot.error()));
    }
    auto bindings = instantiateWorld2DSnapshot(world, *snapshot, assets);
    if (!bindings)
    {
        return Core::failure(std::move(bindings.error()));
    }

    auto restoredBindings = std::move(*bindings);
    const auto rollback = [&world, &restoredBindings]() noexcept {
        for (auto it = restoredBindings.rbegin(); it != restoredBindings.rend(); ++it)
        {
            if (world.contains(it->entity))
            {
                (void)world.destroySubtree(it->entity);
            }
        }
        restoredBindings.clear();
        (void)world.updateWorldTransforms();
    };

    try
    {
        auto index = World2DSceneIndex::Create(*snapshot, restoredBindings);
        if (!index)
        {
            auto error = std::move(index.error());
            rollback();
            return Core::failure(std::move(error));
        }
        World2DSceneLoadResult result{
            .bindings = {},
            .index = std::move(*index),
            .gameplaySchema = snapshot->gameplaySchema,
            .gameplayVersion = snapshot->gameplayVersion,
        };
        result.gameplayBytes.assign(snapshot->gameplayBytes.begin(), snapshot->gameplayBytes.end());
        result.bindings = std::move(restoredBindings);
        return result;
    } catch (const std::bad_alloc&)
    {
        rollback();
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "World2D scene load allocation failed");
    }
    catch (const std::exception& exception)
    {
        rollback();
        return Core::failure(SceneErrorCode::ConstructionFailed, exception.what());
    }
    catch (...)
    {
        rollback();
        return Core::failure(SceneErrorCode::ConstructionFailed,
                             "World2D scene load failed during index or gameplay setup");
    }
}
catch (const std::bad_alloc&)
{
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "World2D scene load allocation failed");
}
catch (const std::exception& exception)
{
    return Core::failure(SceneErrorCode::ConstructionFailed, exception.what());
}
catch (...)
{
    return Core::failure(SceneErrorCode::ConstructionFailed, "World2D scene file processing failed");
}

} // namespace Tina::Scene
