#include <tina/gameplay2d/Scene2DPhysicsBridge.hpp>

#include <tina/scene/SceneErrors.hpp>
#include <tina/core/base/ScopeExit.hpp>

#include <algorithm>
#include <cmath>
#include <new>

namespace Tina::Gameplay2D {
namespace {

[[nodiscard]] Physics2D::PhysicsBodyType2D physicsTypeFor(Scene::PhysicsBodyKind2D kind) noexcept
{
    switch (kind)
    {
    case Scene::PhysicsBodyKind2D::Rigid:
        return Physics2D::PhysicsBodyType2D::Dynamic;
    // A character body is driven by gameplay movement rather than forces, and an
    // area is a trigger volume, so both map to Kinematic: they move without
    // reacting to collisions.
    case Scene::PhysicsBodyKind2D::Character:
    case Scene::PhysicsBodyKind2D::Area:
        return Physics2D::PhysicsBodyType2D::Kinematic;
    case Scene::PhysicsBodyKind2D::Static:
    default:
        return Physics2D::PhysicsBodyType2D::Static;
    }
}

[[nodiscard]] Physics2D::PhysicsShapeKind2D physicsShapeKindFor(Scene::PhysicsShapeKind2D kind) noexcept
{
    switch (kind)
    {
    case Scene::PhysicsShapeKind2D::Circle:
        return Physics2D::PhysicsShapeKind2D::Circle;
    case Scene::PhysicsShapeKind2D::Capsule:
        return Physics2D::PhysicsShapeKind2D::Capsule;
    case Scene::PhysicsShapeKind2D::Box:
    default:
        return Physics2D::PhysicsShapeKind2D::Box;
    }
}

// 2D bodies rotate about Z only, so the planar angle is recovered from the
// quaternion's Z/W terms rather than a full Euler decomposition.
[[nodiscard]] float planarAngleRadians(const Math::Quaternion& rotation) noexcept
{
    return 2.0F * std::atan2(rotation.z, rotation.w);
}

[[nodiscard]] Math::Quaternion planarRotation(float angleRadians) noexcept
{
    const float half = angleRadians * 0.5F;
    return Math::Quaternion{.x = 0.0F, .y = 0.0F, .z = std::sin(half), .w = std::cos(half)};
}

[[nodiscard]] bool planar(const Scene::WorldTransform& t) noexcept
{
    return Scene::isValid(t) && std::abs(t.rotation.x) < 1.0e-5F && std::abs(t.rotation.y) < 1.0e-5F &&
           t.scale.x > 1.0e-6F && t.scale.y > 1.0e-6F && std::abs(t.scale.x - t.scale.y) <= 1.0e-5F * t.scale.x;
}

[[nodiscard]] Math::Vec2 rotateXY(float x, float y, float angle) noexcept
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {c * x - s * y, s * x + c * y};
}

} // namespace

Core::Status Scene2DPhysicsBridge::build(const Scene::World& world, Physics2D::PhysicsWorld2D& physicsWorld,
                                         Scene2DPhysicsBridgeConfig config)
try
{
    if (config.bodyCapacity == 0 || config.shapeCapacity == 0)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Scene2DPhysicsBridge capacities must be non-zero");
    }
    if (m_physics)
    {
        return Core::failure(Core::CoreErrorCode::AlreadyExists,
                             "Scene2DPhysicsBridge is already built; shutdown first");
    }
    m_config = config;
    m_owner = world.owner();
    m_physics = &physicsWorld;
    auto result = synchronize(world, physicsWorld);
    if (!result) (void)shutdown(physicsWorld);
    return result;
}
catch (const std::bad_alloc&)
{
    (void)shutdown(physicsWorld);
    return Core::failure(Core::CoreErrorCode::OutOfMemory);
}

Core::Status Scene2DPhysicsBridge::synchronize(const Scene::World& world,
                                               Physics2D::PhysicsWorld2D& physicsWorld)
try
{
    if (!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (world.owner() != m_owner || &physicsWorld != m_physics || !physicsWorld.isOpen())
        return Core::failure(Scene::SceneErrorCode::WrongWorld);
    if (!m_dirty && world.physicsRevision2D() == m_revision) return Core::success();
    m_dirty = true;
    const auto config = m_config;
    m_bodies.reserve((std::min)(world.liveEntities().size(), config.bodyCapacity));
    m_shapes.reserve((std::min)(world.liveEntities().size(), config.shapeCapacity));
    // Release obsolete shapes before their owners. This also allows replacement
    // in a completely full physics pool without reserving an extra slot.
    for (auto& entry : m_shapes)
    {
        const auto* current = world.physicsShape2D(entry.entity);
        auto ancestor = entry.entity;
        while (ancestor && !world.physicsBody2D(ancestor)) ancestor = world.parent(ancestor);
        const auto* body = world.physicsBody2D(ancestor);
        const auto previous = std::ranges::lower_bound(m_bodies, ancestor, {}, &BodyEntry::entity);
        if (current && *current == entry.authored && body && previous != m_bodies.end() &&
            previous->entity == ancestor && previous->body == entry.owner && previous->authored == *body &&
            physicsWorld.contains(entry.shape)) continue;
        if (physicsWorld.contains(entry.shape))
            if (auto status = physicsWorld.destroyShape(entry.shape); !status) return status;
        entry.shape = {};
    }
    std::erase_if(m_shapes, [](const auto& item) { return !item.shape; });
    for (auto& entry : m_bodies)
    {
        const auto* current = world.physicsBody2D(entry.entity);
        if (current && entry.authored == *current && physicsWorld.contains(entry.body)) continue;
        if (physicsWorld.contains(entry.body))
            if (auto status = physicsWorld.destroyBody(entry.body); !status) return status;
        entry.body = {};
    }
    std::erase_if(m_bodies, [](const auto& item) { return !item.body; });
    m_stats.bodyCount = m_bodies.size();
    m_stats.shapeCount = m_shapes.size();
    m_stats.orphanShapeCount = 0;
    auto rollback = Core::makeScopeExit([this, &physicsWorld]() noexcept {
        while (m_shapes.size() > m_stats.shapeCount)
        {
            (void)physicsWorld.destroyShape(m_shapes.back().shape);
            m_shapes.pop_back();
        }
        while (m_bodies.size() > m_stats.bodyCount)
        {
            (void)physicsWorld.destroyBody(m_bodies.back().body);
            m_bodies.pop_back();
        }
    });
    const auto existingBodies = std::span{m_bodies};
    const auto existingShapes = std::span{m_shapes};
    for (const Scene::EntityId entity : world.liveEntities())
    {
        const Scene::PhysicsBody2D* body = world.physicsBody2D(entity);
        if (body == nullptr || std::ranges::binary_search(existingBodies, entity, {}, &BodyEntry::entity))
        {
            continue;
        }
        const Scene::WorldTransform* transform = world.worldTransform(entity);
        if (transform == nullptr || !planar(*transform))
        {
            return Core::failure(Scene::SceneErrorCode::InvalidTransform,
                                 "Physics2D requires planar transforms with positive uniform XY scale");
        }
        if (m_bodies.size() == config.bodyCapacity)
        {
            return Core::failure(Scene::SceneErrorCode::CapacityExceeded,
                                 "Scene2DPhysicsBridge body capacity is exhausted");
        }
        auto created = physicsWorld.createBody(Physics2D::PhysicsBody2DDesc{
            .type = physicsTypeFor(body->kind),
            .positionMeters = {transform->position.x, transform->position.y},
            .angleRadians = planarAngleRadians(transform->rotation),
            .linearVelocityMetersPerSecond = {body->linearVelocityX, body->linearVelocityY},
            .angularVelocityRadiansPerSecond = body->angularVelocityRadiansPerSecond,
            .linearDamping = body->linearDamping,
            .angularDamping = body->angularDamping,
            .gravityScale = body->gravityScale,
            .enableSleep = body->enableSleep,
            .initiallyAwake = body->initiallyAwake,
            .fixedRotation = body->fixedRotation,
            .continuousCollision = body->continuousCollision,
            .enabled = body->enabled,
        });
        if (!created)
        {
            return Core::failure(std::move(created.error()));
        }
        m_bodies.push_back(BodyEntry{
            .entity = entity,
            .body = *created,
            .authored = *body,
        });
    }

    // Keep new entries in a sorted suffix until every allocation succeeds.
    const auto added = std::span{m_bodies}.subspan(m_stats.bodyCount);
    std::ranges::sort(added, {}, &BodyEntry::entity);
    for (const Scene::EntityId entity : world.liveEntities())
    {
        const Scene::PhysicsShape2D* shape = world.physicsShape2D(entity);
        if (shape == nullptr || !shape->enabled ||
            std::ranges::binary_search(existingShapes, entity, {}, &ShapeEntry::entity))
        {
            continue;
        }
        // Walk up to the nearest ancestor that owns a body. The shape's own entity
        // is checked first so a body and its shape may share one entity.
        Physics2D::PhysicsBodyId owner{};
        for (Scene::EntityId candidate = entity; candidate.hasValue();
             candidate = world.parent(candidate))
        {
            const auto old = std::ranges::lower_bound(existingBodies, candidate, {}, &BodyEntry::entity);
            if (old != existingBodies.end() && old->entity == candidate) owner = old->body;
            else
            {
                const auto fresh = std::ranges::lower_bound(added, candidate, {}, &BodyEntry::entity);
                if (fresh != added.end() && fresh->entity == candidate) owner = fresh->body;
            }
            if (owner.hasValue())
            {
                break;
            }
        }
        if (!owner.hasValue())
        {
            ++m_stats.orphanShapeCount;
            continue;
        }
        if (m_shapes.size() == config.shapeCapacity)
        {
            return Core::failure(Scene::SceneErrorCode::CapacityExceeded,
                                 "Scene2DPhysicsBridge shape capacity is exhausted");
        }
        // CollisionShape2D stores metre values in the owning body's space.
        // Its editor node has no independent transform in the physics model.
        auto created = physicsWorld.createShape(
            owner, Physics2D::PhysicsShape2DDesc{
                       .kind = physicsShapeKindFor(shape->kind),
                       .halfExtentsMeters = {shape->halfExtentX, shape->halfExtentY},
                       .radiusMeters = shape->radius,
                       .localCenterMeters = {shape->localCenterX, shape->localCenterY},
                       .localAngleRadians = shape->localAngleRadians,
                       .localPointAMeters = {shape->localPointAX, shape->localPointAY},
                       .localPointBMeters = {shape->localPointBX, shape->localPointBY},
                       .density = shape->density,
                       .friction = shape->friction,
                       .restitution = shape->restitution,
                       .isSensor = shape->sensor,
                       .enableSensorEvents = shape->sensorEvents,
                       .enableContactEvents = shape->contactEvents,
                       .enableHitEvents = shape->hitEvents,
                   });
        if (!created)
        {
            return Core::failure(std::move(created.error()));
        }
        m_shapes.push_back({entity, owner, *created, *shape});
    }

    rollback.release();
    std::ranges::sort(m_bodies, {}, &BodyEntry::entity);
    std::ranges::sort(m_shapes, {}, &ShapeEntry::entity);
    m_stats.bodyCount = m_bodies.size();
    m_stats.shapeCount = m_shapes.size();
    m_revision = world.physicsRevision2D();
    m_dirty = false;
    return Core::success();
}
catch (const std::bad_alloc&)
{
    return Core::failure(Core::CoreErrorCode::OutOfMemory);
}

Core::Status Scene2DPhysicsBridge::applyTo(Scene::World& world,
                                           const Physics2D::PhysicsWorld2D& physicsWorld)
{
    if (m_physics && (m_physics != &physicsWorld || m_owner != world.owner()))
        return Core::failure(Scene::SceneErrorCode::WrongWorld);
    if (m_bodies.empty()) { return Core::success(); }
    if (auto status = world.updateWorldTransforms(); !status) { return status; }
    for (BodyEntry& entry : m_bodies)
    {
        entry.changed = false;
        const Scene::LocalTransform* current = world.localTransform(entry.entity);
        if (current == nullptr)
        {
            // The game destroyed the entity while the bridge still tracks its body.
            // That is legal, so skip rather than fail the frame.
            continue;
        }
        auto state = physicsWorld.bodyState(entry.body);
        if (!state)
        {
            return Core::failure(std::move(state.error()));
        }
        auto& updated = entry.projected;
        updated = *current;
        auto position = state->positionMeters;
        float angle = state->angleRadians;
        const auto parent = world.parent(entry.entity);
        if (parent.hasValue())
        {
            const auto* pose = world.worldTransform(parent);
            if (!pose || !planar(*pose))
                return Core::failure(Scene::SceneErrorCode::InvalidTransform, "Physics2D cannot invert this parent");
            float parentAngle = planarAngleRadians(pose->rotation);
            Math::Vec2 origin{pose->position.x, pose->position.y};
            // Apply the nearest simulated ancestor's rigid delta to all intervening
            // ordinary nodes. This also works when the child precedes it in storage.
            for (auto id = parent; id.hasValue(); id = world.parent(id))
            {
                const auto ancestor = bodyFor(id);
                if (!ancestor.hasValue()) { continue; }
                const auto* old = world.worldTransform(id);
                if (!old || !planar(*old))
                    return Core::failure(Scene::SceneErrorCode::InvalidTransform, "Invalid Physics2D ancestor");
                auto now = physicsWorld.bodyState(ancestor);
                if (!now) { return Core::failure(std::move(now.error())); }
                const float delta = now->angleRadians - planarAngleRadians(old->rotation);
                origin = now->positionMeters + rotateXY(origin.x - old->position.x, origin.y - old->position.y, delta);
                parentAngle += delta;
                break;
            }
            position = rotateXY(position.x - origin.x, position.y - origin.y, -parentAngle);
            position.x /= pose->scale.x;
            position.y /= pose->scale.y;
            angle -= parentAngle;
        }
        updated.position.x = position.x;
        updated.position.y = position.y;
        updated.rotation = planarRotation(angle);
        if (!Scene::isValid(updated) || (parent.hasValue() && !Scene::supportsTrsComposition(*world.worldTransform(parent), updated)))
            return Core::failure(Scene::SceneErrorCode::InvalidTransform, "Physics2D projection would require shear");
        entry.changed = updated != *current;
    }
    for (const auto& entry : m_bodies)
    {
        if (!entry.changed) { continue; }
        if (Core::Status status = world.setLocalTransform(entry.entity, entry.projected); !status)
        {
            return status;
        }
        ++m_stats.transformWriteBackCount;
    }
    return Core::success();
}

Core::Status Scene2DPhysicsBridge::shutdown(Physics2D::PhysicsWorld2D& physicsWorld) noexcept
{
    if (m_physics && m_physics != &physicsWorld) return Core::failure(Scene::SceneErrorCode::WrongWorld);
    while (!m_shapes.empty())
    {
        const auto id = m_shapes.back().shape;
        if (physicsWorld.contains(id))
            if (auto status = physicsWorld.destroyShape(id); !status) return status;
        m_shapes.pop_back();
    }
    while (!m_bodies.empty())
    {
        const auto id = m_bodies.back().body;
        if (physicsWorld.contains(id))
            if (auto status = physicsWorld.destroyBody(id); !status) return status;
        m_bodies.pop_back();
    }
    m_physics = nullptr;
    m_owner = {};
    m_dirty = true;
    m_stats = {};
    return Core::success();
}

Physics2D::PhysicsBodyId Scene2DPhysicsBridge::bodyFor(Scene::EntityId entity) const noexcept
{
    const auto found = std::ranges::lower_bound(m_bodies, entity, {}, &BodyEntry::entity);
    return found != m_bodies.end() && found->entity == entity ? found->body : Physics2D::PhysicsBodyId{};
}

Scene::EntityId Scene2DPhysicsBridge::entityFor(Physics2D::PhysicsBodyId body) const noexcept
{
    const auto found = std::ranges::find(m_bodies, body, &BodyEntry::body);
    return found == m_bodies.end() ? Scene::EntityId{} : found->entity;
}

} // namespace Tina::Gameplay2D
