#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <tina/core/error/Result.hpp>
#include <tina/physics3d/PhysicsTypes.hpp>

namespace Tina::Physics3D::Detail {
[[nodiscard]] bool validShape(const PhysicsShape3DDesc& shape, PhysicsBodyType3D bodyType) noexcept;
[[nodiscard]] Core::Result<JPH::RefConst<JPH::Shape>> createShape(const PhysicsShape3DDesc& shape);
} // namespace Tina::Physics3D::Detail
