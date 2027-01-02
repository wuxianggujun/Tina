#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/math/Vec.hpp>
#include <tina/physics2d/PhysicsIds.hpp>

#include <array>
#include <span>

namespace Tina::Physics2D {

enum class PhysicsBodyType2D : Core::u8 {
    Static,
    Kinematic,
    Dynamic,
};

struct PhysicsCollisionFilter2D final {
    Core::u64 categoryBits = 1;
    Core::u64 maskBits = ~Core::u64{0};
    Core::i32 groupIndex = 0;

    friend constexpr bool operator==(
        const PhysicsCollisionFilter2D&,
        const PhysicsCollisionFilter2D&) noexcept = default;
};

struct PhysicsWorld2DConfig final {
    static constexpr Core::usize DefaultBodyCapacity = 1024;
    static constexpr Core::usize DefaultShapeCapacity = 2048;
    static constexpr Core::usize DefaultJointCapacity = 256;
    static constexpr Core::usize DefaultContactBeginCapacity = 256;
    static constexpr Core::usize DefaultContactEndCapacity = 256;
    static constexpr Core::usize DefaultContactHitCapacity = 64;
    static constexpr Core::usize DefaultCommandCapacity = 256;
    static constexpr Core::usize MaxBodyCapacity = 1'048'576;
    static constexpr Core::usize MaxShapeCapacity = 2'097'152;
    static constexpr Core::usize MaxJointCapacity = 1'048'576;
    static constexpr Core::usize MaxContactEventCapacity = 1'048'576;
    static constexpr Core::usize MaxCommandCapacity = 1'048'576;
    static constexpr Core::u32 DefaultSolverSubStepCount = 4;
    static constexpr Core::u32 MaxSolverSubStepCount = 64;

    Core::usize bodyCapacity = DefaultBodyCapacity;
    Core::usize shapeCapacity = DefaultShapeCapacity;
    Core::usize jointCapacity = DefaultJointCapacity;
    Core::usize contactBeginCapacity = DefaultContactBeginCapacity;
    Core::usize contactEndCapacity = DefaultContactEndCapacity;
    Core::usize contactHitCapacity = DefaultContactHitCapacity;
    Core::usize commandCapacity = DefaultCommandCapacity;
    Math::Vec2 gravityMetersPerSecondSquared{0.0F, -9.8F};
    float fixedDeltaSeconds = 1.0F / 60.0F;
    Core::u32 solverSubStepCount = DefaultSolverSubStepCount;
};

// World-position components and AABB query corners must be strictly within this
// range to stay inside Box2D's supported world scale.
inline constexpr float PhysicsWorldCoordinateLimitMeters2D = 100'000.0F;

struct PhysicsBody2DDesc final {
    PhysicsBodyType2D type = PhysicsBodyType2D::Static;
    Math::Vec2 positionMeters{};
    float angleRadians = 0.0F;
    Math::Vec2 linearVelocityMetersPerSecond{};
    float angularVelocityRadiansPerSecond = 0.0F;
    float linearDamping = 0.0F;
    float angularDamping = 0.0F;
    float gravityScale = 1.0F;
    bool enableSleep = true;
    bool initiallyAwake = true;
    bool fixedRotation = false;
    bool continuousCollision = false;
    bool enabled = true;
};

enum class PhysicsShapeKind2D : Core::u8 {
    Box,
    Circle,
    Capsule,
    ConvexPolygon,
    Chain,
};

inline constexpr Core::usize MaximumConvexPolygonVertices2D = 8;
inline constexpr Core::usize MinimumChainVertices2D = 4;
inline constexpr Core::usize MaximumChainVertices2D = 64;
inline constexpr float MinimumChainVertexSeparationMeters2D = 0.005F;

struct PhysicsShape2DDesc final {
    PhysicsShapeKind2D kind = PhysicsShapeKind2D::Box;
    // Only geometry fields documented for kind are consumed or validated.
    // Box: positive halfExtentsMeters, localCenterMeters, localAngleRadians.
    // Circle: positive radiusMeters, localCenterMeters.
    // Capsule: positive radiusMeters, distinct localPointA/BMeters.
    Math::Vec2 halfExtentsMeters{0.5F, 0.5F};
    float radiusMeters = 0.5F;
    Math::Vec2 localCenterMeters{};
    float localAngleRadians = 0.0F;
    Math::Vec2 localPointAMeters{-0.5F, 0.0F};
    Math::Vec2 localPointBMeters{0.5F, 0.0F};
    // ConvexPolygon: 3..8 finite, distinct vertices in clockwise or
    // counter-clockwise strictly convex boundary order. Self-intersection and
    // collinear boundary vertices are rejected. The local center/angle transform
    // is applied before backend upload.
    std::array<Math::Vec2, MaximumConvexPolygonVertices2D> polygonVertices{};
    Core::u32 polygonVertexCount = 0;
    // Chain: 4..64 finite body-local points separated by more than 0.005 m.
    // Box2D creates one-sided segments whose collision face is on the right of
    // each directed edge, and requires a static owner body. A loop closes the
    // last point to the first, so do not repeat the first point last.
    std::array<Math::Vec2, MaximumChainVertices2D> chainVertices{};
    Core::u32 chainVertexCount = 0;
    bool chainLoop = false;
    float density = 1.0F;
    float friction = 0.6F;
    float restitution = 0.0F;
    bool isSensor = false;
    bool enableSensorEvents = false;
    bool enableContactEvents = true;
    bool enableHitEvents = false;
    PhysicsCollisionFilter2D filter{};
};

struct PhysicsShapeState2D final {
    PhysicsBodyId body{};
    PhysicsShapeKind2D kind = PhysicsShapeKind2D::Box;
    bool isSensor = false;
    PhysicsCollisionFilter2D filter{};
};

enum class PhysicsJointKind2D : Core::u8 {
    Distance,
    Revolute,
    Prismatic,
};

struct PhysicsJoint2DDesc final {
    PhysicsJointKind2D kind = PhysicsJointKind2D::Distance;
    PhysicsBodyId bodyA{};
    PhysicsBodyId bodyB{};
    Math::Vec2 localAnchorAMeters{};
    Math::Vec2 localAnchorBMeters{};
    // Prismatic: finite, non-zero local translation direction in body A. Its
    // magnitude is ignored and the runtime normalizes it before backend upload.
    Math::Vec2 localAxisA{1.0F, 0.0F};
    // Distance only.
    float lengthMeters = 1.0F;
    // All joint kinds support an optional spring. targetAngleRadians applies to
    // Revolute; targetTranslationMeters applies to Prismatic.
    bool enableSpring = false;
    float hertz = 0.0F;
    // Non-negative. Values above 1 represent an overdamped spring.
    float dampingRatio = 0.0F;
    // Revolute reference/target angles are restricted to [-pi, pi], and limits
    // are relative to referenceAngleRadians. Prismatic uses the reference angle
    // to constrain relative rotation.
    float referenceAngleRadians = 0.0F;
    float targetAngleRadians = 0.0F;
    // Revolute/Prismatic only; numeric limit and motor fields are kind-specific.
    bool enableLimit = false;
    float lowerAngleRadians = 0.0F;
    float upperAngleRadians = 0.0F;
    bool enableMotor = false;
    float motorSpeedRadiansPerSecond = 0.0F;
    float maxMotorTorqueNewtonMeters = 0.0F;
    // Prismatic: translation target/limits and motor force in meters/newtons.
    float targetTranslationMeters = 0.0F;
    float lowerTranslationMeters = 0.0F;
    float upperTranslationMeters = 0.0F;
    float motorSpeedMetersPerSecond = 0.0F;
    float maxMotorForceNewtons = 0.0F;
    bool collideConnected = false;
};

// Owning backend snapshot. Fields that do not apply to kind remain at defaults.
// limitEnabled/motorEnabled apply to Revolute and Prismatic; their configured
// values remain in the corresponding angle/translation fields.
struct PhysicsJointState2D final {
    PhysicsJointKind2D kind = PhysicsJointKind2D::Distance;
    PhysicsBodyId bodyA{};
    PhysicsBodyId bodyB{};
    float lengthMeters = 0.0F;
    float currentAngleRadians = 0.0F;
    float targetAngleRadians = 0.0F;
    float currentTranslationMeters = 0.0F;
    float targetTranslationMeters = 0.0F;
    bool springEnabled = false;
    float springHertz = 0.0F;
    float springDampingRatio = 0.0F;
    bool limitEnabled = false;
    float lowerAngleRadians = 0.0F;
    float upperAngleRadians = 0.0F;
    bool motorEnabled = false;
    float motorSpeedRadiansPerSecond = 0.0F;
    float maxMotorTorqueNewtonMeters = 0.0F;
    float lowerTranslationMeters = 0.0F;
    float upperTranslationMeters = 0.0F;
    float motorSpeedMetersPerSecond = 0.0F;
    float maxMotorForceNewtons = 0.0F;
    bool collideConnected = false;
};

struct PhysicsBodyState2D final {
    Math::Vec2 positionMeters{};
    float angleRadians = 0.0F;
    Math::Vec2 linearVelocityMetersPerSecond{};
    float angularVelocityRadiansPerSecond = 0.0F;
    bool awake = false;
    bool enabled = false;
};

// Owning snapshots copied from Box2D before step() returns. End events may
// reference shapes already destroyed between the previous step and this one;
// those carry last-known generation IDs with destroyed* flags set.
struct PhysicsContactBeginEvent2D final {
    PhysicsBodyId bodyA{};
    PhysicsBodyId bodyB{};
    PhysicsShapeId shapeA{};
    PhysicsShapeId shapeB{};
    // true means an explicit sensor enter. shapeA/bodyA identify the sensor.
    bool isSensor = false;
};

struct PhysicsContactEndEvent2D final {
    PhysicsBodyId bodyA{};
    PhysicsBodyId bodyB{};
    PhysicsShapeId shapeA{};
    PhysicsShapeId shapeB{};
    bool shapeADestroyed = false;
    bool shapeBDestroyed = false;
    // true means an explicit sensor exit. shapeA/bodyA identify the sensor.
    bool isSensor = false;
};

struct PhysicsContactHitEvent2D final {
    PhysicsBodyId bodyA{};
    PhysicsBodyId bodyB{};
    PhysicsShapeId shapeA{};
    PhysicsShapeId shapeB{};
    Math::Vec2 pointMeters{};
    Math::Vec2 normalFromAToB{};
    float approachSpeedMetersPerSecond = 0.0F;
};

// Borrowed view into World-owned fixed storage. Valid on the owner thread from
// a successful step() return until the next step(), shutdown(), move, or destroy.
struct PhysicsContactEvents2DView final {
    std::span<const PhysicsContactBeginEvent2D> beginEvents{};
    std::span<const PhysicsContactEndEvent2D> endEvents{};
    std::span<const PhysicsContactHitEvent2D> hitEvents{};
    bool beginOverflow = false;
    bool endOverflow = false;
    bool hitOverflow = false;
};

// Spatial query inputs/results. Hits are owning small values written into a
// caller-provided buffer; overflow reports totalFound without expanding storage.
struct PhysicsQueryFilter2D final {
    Core::u64 categoryBits = 1;
    Core::u64 maskBits = ~Core::u64{0};

    friend constexpr bool operator==(
        const PhysicsQueryFilter2D&,
        const PhysicsQueryFilter2D&) noexcept = default;
};

struct PhysicsAabb2D final {
    // Each corner component must be strictly within the supported world scale.
    Math::Vec2 lowerMeters{};
    Math::Vec2 upperMeters{};

    friend constexpr bool operator==(const PhysicsAabb2D&, const PhysicsAabb2D&) noexcept = default;
};

struct PhysicsRayCast2D final {
    Math::Vec2 originMeters{};
    Math::Vec2 translationMeters{};

    friend constexpr bool operator==(const PhysicsRayCast2D&, const PhysicsRayCast2D&) noexcept = default;
};

struct PhysicsOverlapHit2D final {
    PhysicsBodyId body{};
    PhysicsShapeId shape{};

    friend constexpr bool operator==(const PhysicsOverlapHit2D&, const PhysicsOverlapHit2D&) noexcept = default;
};

struct PhysicsCastHit2D final {
    PhysicsBodyId body{};
    PhysicsShapeId shape{};
    Math::Vec2 pointMeters{};
    Math::Vec2 normalMeters{};
    float fraction = 0.0F;

    friend constexpr bool operator==(const PhysicsCastHit2D&, const PhysicsCastHit2D&) noexcept = default;
};

struct PhysicsQueryWriteResult2D final {
    Core::usize written = 0;
    Core::usize totalFound = 0;
    bool overflow = false;
};

// Deferred gameplay mutations. Enqueue on the owner thread before step(); the
// world applies them in FIFO order immediately before the fixed Box2D step.
// Body, shape, and joint creation are immediate. Commands never create handles.
enum class PhysicsCommandKind2D : Core::u8 {
    DestroyBody,
    SetTransform,
    SetLinearVelocity,
    SetAngularVelocity,
    ApplyForceToCenter,
    ApplyLinearImpulseToCenter,
    SetEnabled,
    SetAwake,
};

struct PhysicsCommand2D final {
    PhysicsCommandKind2D kind = PhysicsCommandKind2D::DestroyBody;
    PhysicsBodyId body{};
    Math::Vec2 vectorMeters{};
    float scalar = 0.0F;
    bool flag = false;
};

struct PhysicsWorld2DStats final {
    Core::usize bodyCount = 0;
    Core::usize shapeCount = 0;
    Core::usize jointCount = 0;
    Core::usize bodyCapacity = 0;
    Core::usize shapeCapacity = 0;
    Core::usize jointCapacity = 0;
    Core::usize contactBeginCapacity = 0;
    Core::usize contactEndCapacity = 0;
    Core::usize contactHitCapacity = 0;
    Core::usize commandCapacity = 0;
    Core::usize pendingCommandCount = 0;
    Core::u64 completedStepCount = 0;
    Core::u64 appliedCommandCount = 0;
    Core::u64 skippedStaleCommandCount = 0;
    Core::u64 droppedBeginContactCount = 0;
    Core::u64 droppedEndContactCount = 0;
    Core::u64 droppedHitContactCount = 0;
    bool open = false;
};

} // namespace Tina::Physics2D
