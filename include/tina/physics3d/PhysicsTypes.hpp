#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/math/Geometry3D.hpp>
#include <tina/math/Quaternion.hpp>
#include <tina/physics3d/PhysicsIds.hpp>

#include <span>

namespace Tina::Physics3D {

namespace Physics3DLimits {
inline constexpr Core::u32 MaximumBodies = 65536;
inline constexpr Core::u32 MaximumBodyPairs = 1024U * 1024U;
inline constexpr Core::u32 MaximumContactConstraints = 65536;
inline constexpr float MaximumLocalCoordinateMeters = 1000000.0F;
inline constexpr float MaximumShapeExtentMeters = 10000.0F;
// Per-description safety budgets for borrowed compound graphs, including cycles.
inline constexpr Core::u32 MaximumCompoundDepth = 16;
inline constexpr Core::usize MaximumShapeNodes = 65536;
// Keeps global double precision below a millimeter. This is not an infinite world.
inline constexpr double MaximumGlobalCoordinateMeters = 1.0e12;
} // namespace Physics3DLimits

// Global position is deliberately distinct from a local simulation Vec3.
// Global values must be subtracted in double before narrowing to local float.
struct PhysicsGlobalPosition3D final {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    friend bool operator==(const PhysicsGlobalPosition3D&, const PhysicsGlobalPosition3D&) noexcept = default;
};

struct PhysicsOrigin3D final {
    PhysicsGlobalPosition3D positionMeters{};
    Core::u64 revision = 0;
};

enum class PhysicsBodyType3D : Core::u8 { Static, Kinematic, Dynamic };
enum class PhysicsShapeKind3D : Core::u8 { Box, Sphere, Capsule, ConvexHull, TriangleMesh, Compound };

struct PhysicsCollisionFilter3D final {
    Core::u32 categoryBits = 1;
    Core::u32 maskBits = ~Core::u32{0};
    friend bool operator==(const PhysicsCollisionFilter3D&, const PhysicsCollisionFilter3D&) noexcept = default;
};

[[nodiscard]] constexpr bool collisionFiltersMatch(PhysicsCollisionFilter3D first,
                                                  PhysicsCollisionFilter3D second) noexcept
{
    return (first.categoryBits & second.maskBits) != 0 && (second.categoryBits & first.maskBits) != 0;
}

struct PhysicsCompoundChild3DDesc;

// Immutable shape, copied by createBody/castShapeClosest. All spans (including
// child spans) are borrowed for that call only. Capsule axis is local Y and
// halfHeight excludes hemispheres. Mesh triangles use counter-clockwise winding
// and are static-only, including inside compounds. ConvexHull needs >=4 points.
struct PhysicsShape3DDesc final {
    PhysicsShapeKind3D kind = PhysicsShapeKind3D::Box;
    Math::Vec3 halfExtentsMeters{0.5F, 0.5F, 0.5F};
    float radiusMeters = 0.5F;
    float halfHeightMeters = 0.5F;
    std::span<const Math::Vec3> vertices{};
    std::span<const Core::u32> triangleIndices{};
    std::span<const PhysicsCompoundChild3DDesc> children{};
};

struct PhysicsCompoundChild3DDesc final {
    PhysicsShape3DDesc shape{};
    Math::Vec3 positionMeters{};
    Math::Quaternion rotation{};
};

struct PhysicsBody3DDesc final {
    PhysicsBodyType3D type = PhysicsBodyType3D::Static;
    PhysicsShape3DDesc shape{};
    Math::Vec3 positionMeters{};
    Math::Quaternion rotation{};
    Math::Vec3 linearVelocityMetersPerSecond{};
    Math::Vec3 angularVelocityRadiansPerSecond{};
    float massKilograms = 1.0F;
    float friction = 0.5F;
    float restitution = 0.0F;
    float gravityFactor = 1.0F;
    bool sensor = false;
    bool startAwake = true;
    PhysicsCollisionFilter3D collision{};
    // Linear-cast CCD for dynamic bodies. Sensors do not provide swept contacts.
    bool continuousCollision = false;
};

struct PhysicsBodyState3D final {
    PhysicsBodyId body{};
    PhysicsBodyType3D type = PhysicsBodyType3D::Static;
    Math::Vec3 positionMeters{};
    Math::Quaternion rotation{};
    Math::Vec3 linearVelocityMetersPerSecond{};
    Math::Vec3 angularVelocityRadiansPerSecond{};
    Core::u64 originRevision = 0;
    bool sensor = false;
    bool awake = false;
    PhysicsCollisionFilter3D collision{};
    bool continuousCollision = false;
};

struct PhysicsWorld3DConfig final {
    Core::u32 bodyCapacity = 1024;
    Core::u32 bodyPairCapacity = 4096;
    Core::u32 contactConstraintCapacity = 2048;
    float fixedDeltaSeconds = 1.0F / 60.0F;
    Core::u32 collisionSteps = 1;
    Math::Vec3 gravityMetersPerSecondSquared{0.0F, -9.81F, 0.0F};
    PhysicsGlobalPosition3D initialOriginMeters{};
    Core::u32 contactEventCapacity = 4096;
    Core::usize initialJointReserve = 0;
};

struct PhysicsQueryFilter3D final {
    bool includeStatic = true;
    bool includeMoving = true;
    bool includeSensors = false;
    PhysicsBodyId ignoredBody{};
    // Query selection is independent of simulation masks. Zero selects no bodies.
    Core::u32 categoryMask = ~Core::u32{0};
};

// displacement is the complete finite segment, not a normalized direction.
struct PhysicsRayCast3D final {
    Math::Vec3 originMeters{};
    Math::Vec3 displacementMeters{0.0F, -1.0F, 0.0F};
};

struct PhysicsRayHit3D final {
    PhysicsBodyId body{};
    float fraction = 0.0F;
    Math::Vec3 positionMeters{};
    Math::Vec3 normal{};
    Core::u64 originRevision = 0;
};

struct PhysicsShapeCast3D final {
    // Cast source must be convex: Box/Sphere/Capsule/ConvexHull.
    PhysicsShape3DDesc shape{};
    Math::Vec3 positionMeters{};
    Math::Quaternion rotation{};
    Math::Vec3 displacementMeters{0.0F, -1.0F, 0.0F};
};

enum class PhysicsContactPhase3D : Core::u8 { Enter, Stay, Exit };

// Historical identities: an Exit can refer to a destroyed body. Never resolve it
// by index alone. Normal points from first to second; Exit retains the last pose.
// Character contacts are directed from each controller's solve; inner-proxy
// callbacks are suppressed. Two controllers can each report their own contact.
struct PhysicsContactEvent3D final {
    PhysicsContactPhase3D phase = PhysicsContactPhase3D::Enter;
    PhysicsBodyId first{};
    PhysicsBodyId second{};
    Math::Vec3 positionMeters{};
    Math::Vec3 normal{};
    Core::u64 originRevision = 0;
    bool sensor = false;
};

struct PhysicsContactRead3D final {
    Core::usize writtenCount = 0;
    Core::usize remainingCount = 0;
    Core::u64 droppedCount = 0;
};

// Y-up capsule centered at positionMeters. The world owns the controller and its
// kinematic query/contact proxy under one generation-safe PhysicsBodyId.
struct CharacterController3DDesc final {
    Math::Vec3 positionMeters{};
    Math::Quaternion rotation{};
    float radiusMeters = 0.3F;
    float halfHeightMeters = 0.6F;
    float maximumSlopeRadians = 0.785398163F;
    float stepHeightMeters = 0.3F;
    float floorSnapMeters = 0.3F;
    float massKilograms = 80.0F;
    PhysicsCollisionFilter3D collision{};
};

struct CharacterController3DInput final {
    // Horizontal velocity is held until replaced. Jump is consumed once per step.
    Math::Vec3 horizontalVelocityMetersPerSecond{};
    float jumpSpeedMetersPerSecond = 0.0F;
};

enum class CharacterGroundState3D : Core::u8 { Grounded, Steep, Unsupported, Airborne };

struct CharacterController3DState final {
    PhysicsBodyId body{};
    Math::Vec3 positionMeters{};
    Math::Vec3 velocityMetersPerSecond{};
    Math::Vec3 groundNormal{};
    PhysicsBodyId groundBody{};
    CharacterGroundState3D ground = CharacterGroundState3D::Airborne;
    Core::u64 originRevision = 0;
};

struct PhysicsQueryWriteResult3D final {
    Core::usize writtenCount = 0;
    Core::usize totalCount = 0;
    Core::u64 originRevision = 0;
    [[nodiscard]] bool overflowed() const noexcept
    {
        return writtenCount < totalCount;
    }
};

struct PhysicsOriginShift3D final {
    PhysicsOrigin3D before{};
    PhysicsOrigin3D after{};
    Math::Vec3 offsetMeters{};
    Core::usize shiftedBodyCount = 0;
};

struct PhysicsWorld3DStats final {
    Core::usize bodyCount = 0;
    Core::u64 stepCount = 0;
    Core::u64 originShiftCount = 0;
    bool faulted = false;
    Core::usize jointCount = 0;
};

} // namespace Tina::Physics3D
