#pragma once

#include <tina/physics3d/PhysicsTypes.hpp>

namespace Tina::Physics3D {

enum class PhysicsJointKind3D : Core::u8 { Fixed, Point, Distance, Hinge };

// Borrowed runtime identities. Both bodies must belong to this World, neither
// may be a character and at least one must be dynamic. Destroying either body
// destroys its joints. Joint slots grow on demand and retain generation checks.
// Anchors/axes use the current local simulation frame; creation converts them
// to body-local frames, so floating-origin shifts preserve constraints.
// Joints do not change collision masks for connected bodies.
struct PhysicsJoint3DDesc final {
    PhysicsJointKind3D kind = PhysicsJointKind3D::Fixed;
    PhysicsBodyId first{};
    PhysicsBodyId second{};
    Math::Vec3 firstAnchorMeters{};
    Math::Vec3 secondAnchorMeters{};
    // Hinge frame: finite, unit length and perpendicular.
    Math::Vec3 hingeAxis{0, 1, 0};
    Math::Vec3 normalAxis{1, 0, 0};
    float minimumDistanceMeters = 0;
    float maximumDistanceMeters = 1;
    float minimumAngleRadians = -3.14159265358979323846F;
    float maximumAngleRadians = 3.14159265358979323846F;
    // Fixed captures the current relative pose; its anchor fields are ignored.
};

struct PhysicsJoint3DState final {
    PhysicsJointId joint{};
    PhysicsJointKind3D kind = PhysicsJointKind3D::Fixed;
    PhysicsBodyId first{};
    PhysicsBodyId second{};
};

} // namespace Tina::Physics3D
