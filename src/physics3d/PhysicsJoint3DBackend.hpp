#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <tina/physics3d/PhysicsJoint3D.hpp>
#include <tina/core/error/Result.hpp>

namespace Tina::Physics3D::Detail {
[[nodiscard]] bool validJoint(const PhysicsJoint3DDesc& desc) noexcept;
[[nodiscard]] Core::Result<JPH::Ref<JPH::TwoBodyConstraint>>
createJoint(const PhysicsJoint3DDesc& desc, JPH::Body& first, JPH::Body& second);
} // namespace Tina::Physics3D::Detail
