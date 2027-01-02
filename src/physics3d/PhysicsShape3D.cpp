#include "PhysicsShape3D.hpp"

#include <tina/physics3d/PhysicsErrors.hpp>

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace Tina::Physics3D::Detail {
namespace {
constexpr float MinimumExtent = 0.001F;

bool validExtent(float value) noexcept
{
    return std::isfinite(value) && value >= MinimumExtent && value <= Physics3DLimits::MaximumShapeExtentMeters;
}

bool validate(const PhysicsShape3DDesc& shape, PhysicsBodyType3D type, Core::u32 depth,
              Core::usize& nodes, float& radius) noexcept
{
    if (depth > Physics3DLimits::MaximumCompoundDepth || ++nodes > Physics3DLimits::MaximumShapeNodes) return false;
    if (shape.kind != PhysicsShapeKind3D::Compound && !shape.children.empty()) return false;
    if (shape.kind != PhysicsShapeKind3D::TriangleMesh && !shape.triangleIndices.empty()) return false;
    if (shape.kind != PhysicsShapeKind3D::TriangleMesh && shape.kind != PhysicsShapeKind3D::ConvexHull &&
        !shape.vertices.empty()) return false;
    switch (shape.kind) {
    case PhysicsShapeKind3D::Box:
        radius = Math::length(shape.halfExtentsMeters);
        return validExtent(shape.halfExtentsMeters.x) && validExtent(shape.halfExtentsMeters.y) &&
               validExtent(shape.halfExtentsMeters.z);
    case PhysicsShapeKind3D::Sphere:
        radius = shape.radiusMeters;
        return validExtent(radius);
    case PhysicsShapeKind3D::Capsule:
        radius = shape.radiusMeters + shape.halfHeightMeters;
        return validExtent(shape.radiusMeters) && validExtent(shape.halfHeightMeters) && validExtent(radius);
    case PhysicsShapeKind3D::ConvexHull:
    case PhysicsShapeKind3D::TriangleMesh: {
        const bool mesh = shape.kind == PhysicsShapeKind3D::TriangleMesh;
        if (shape.vertices.size() < (mesh ? 3U : 4U) ||
            shape.vertices.size() > static_cast<Core::usize>((std::numeric_limits<int>::max)())) return false;
        if (mesh && (type != PhysicsBodyType3D::Static || shape.triangleIndices.empty() ||
            shape.triangleIndices.size() % 3 != 0 ||
            shape.triangleIndices.size() / 3 > static_cast<Core::usize>((std::numeric_limits<int>::max)()))) return false;
        radius = 0;
        for (const auto point : shape.vertices) {
            if (!Math::isFinite(point) || Math::largestComponent(Math::absolute(point)) >
                Physics3DLimits::MaximumShapeExtentMeters) return false;
            radius = (std::max)(radius, Math::length(point));
        }
        if (!mesh) return true; // Hull topology/volume is checked by the backend before publishing a body.
        for (Core::usize index = 0; index < shape.triangleIndices.size(); index += 3) {
            const auto a = shape.triangleIndices[index], b = shape.triangleIndices[index + 1], c = shape.triangleIndices[index + 2];
            if (a >= shape.vertices.size() || b >= shape.vertices.size() || c >= shape.vertices.size()) return false;
            if (!(Math::lengthSquared(Math::cross(shape.vertices[b] - shape.vertices[a],
                                                 shape.vertices[c] - shape.vertices[a])) > 0)) return false;
        }
        return true;
    }
    case PhysicsShapeKind3D::Compound:
        if (shape.children.empty()) return false;
        radius = 0;
        for (const auto& child : shape.children) {
            if (!Math::isFinite(child.positionMeters) || !Math::isFinite(child.rotation) ||
                std::abs(Math::lengthSquared(child.rotation) - 1.0F) > 0.0001F) return false;
            float childRadius = 0;
            if (!validate(child.shape, type, depth + 1, nodes, childRadius)) return false;
            radius = (std::max)(radius, Math::length(child.positionMeters) + childRadius);
            // Conservative, rotation-independent bound for a complete compound.
            if (!std::isfinite(radius) || radius > Physics3DLimits::MaximumShapeExtentMeters) return false;
        }
        return true;
    }
    return false;
}

JPH::Vec3 vector(Math::Vec3 value) noexcept { return {value.x, value.y, value.z}; }
JPH::Quat quaternion(Math::Quaternion value) noexcept { return {value.x, value.y, value.z, value.w}; }
}

bool validShape(const PhysicsShape3DDesc& shape, PhysicsBodyType3D bodyType) noexcept
{
    Core::usize nodes = 0;
    float radius = 0;
    return validate(shape, bodyType, 0, nodes, radius);
}

Core::Result<JPH::RefConst<JPH::Shape>> createShape(const PhysicsShape3DDesc& desc)
{
    JPH::ShapeSettings::ShapeResult shape;
    switch (desc.kind) {
    case PhysicsShapeKind3D::Box:
        shape = JPH::BoxShapeSettings(vector(desc.halfExtentsMeters),
            (std::min)(0.05F, Math::smallestComponent(desc.halfExtentsMeters) * 0.1F)).Create();
        break;
    case PhysicsShapeKind3D::Sphere:
        shape = JPH::SphereShapeSettings(desc.radiusMeters).Create();
        break;
    case PhysicsShapeKind3D::Capsule:
        shape = JPH::CapsuleShapeSettings(desc.halfHeightMeters, desc.radiusMeters).Create();
        break;
    case PhysicsShapeKind3D::ConvexHull: {
        JPH::Array<JPH::Vec3> points;
        points.reserve(desc.vertices.size());
        for (const auto point : desc.vertices) points.push_back(vector(point));
        shape = JPH::ConvexHullShapeSettings(points).Create();
        break;
    }
    case PhysicsShapeKind3D::TriangleMesh: {
        JPH::VertexList vertices;
        vertices.reserve(desc.vertices.size());
        for (const auto point : desc.vertices) vertices.emplace_back(point.x, point.y, point.z);
        JPH::IndexedTriangleList triangles;
        triangles.reserve(desc.triangleIndices.size() / 3);
        for (Core::usize index = 0; index < desc.triangleIndices.size(); index += 3)
            triangles.emplace_back(desc.triangleIndices[index], desc.triangleIndices[index + 1], desc.triangleIndices[index + 2], 0);
        shape = JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create();
        break;
    }
    case PhysicsShapeKind3D::Compound: {
        JPH::StaticCompoundShapeSettings settings;
        for (const auto& child : desc.children) {
            auto childShape = createShape(child.shape);
            if (!childShape) return Core::failure(std::move(childShape.error()));
            if (desc.children.size() == 1) {
                shape = JPH::RotatedTranslatedShapeSettings(vector(child.positionMeters), quaternion(child.rotation),
                                                           childShape->GetPtr()).Create();
                break;
            }
            settings.AddShape(vector(child.positionMeters), quaternion(child.rotation), childShape->GetPtr());
        }
        if (desc.children.size() != 1) shape = settings.Create();
        break;
    }
    default: return Core::failure(Physics3DErrorCode::InvalidBodyDescription);
    }
    if (shape.HasError()) return Core::failure(Physics3DErrorCode::InvalidBodyDescription, shape.GetError().c_str());
    return JPH::RefConst<JPH::Shape>(shape.Get());
}

} // namespace Tina::Physics3D::Detail
