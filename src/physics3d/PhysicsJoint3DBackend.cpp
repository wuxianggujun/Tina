#include "PhysicsJoint3DBackend.hpp"

#include <tina/physics3d/PhysicsErrors.hpp>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>

#include <cmath>

namespace Tina::Physics3D::Detail {
namespace {
JPH::RVec3 point(Math::Vec3 value) noexcept { return {value.x, value.y, value.z}; }
JPH::Vec3 vector(Math::Vec3 value) noexcept { return {value.x, value.y, value.z}; }
bool bounded(Math::Vec3 value) noexcept
{
    return Math::isFinite(value) && Math::largestComponent(Math::absolute(value)) <= Physics3DLimits::MaximumLocalCoordinateMeters;
}
}

bool validJoint(const PhysicsJoint3DDesc& desc) noexcept
{
    if (desc.kind > PhysicsJointKind3D::Hinge || !desc.first || !desc.second || desc.first == desc.second) return false;
    if (desc.kind == PhysicsJointKind3D::Fixed) return true;
    if (!bounded(desc.firstAnchorMeters) || !bounded(desc.secondAnchorMeters)) return false;
    if (desc.kind == PhysicsJointKind3D::Distance)
        return std::isfinite(desc.minimumDistanceMeters) && std::isfinite(desc.maximumDistanceMeters) &&
            desc.minimumDistanceMeters >= 0 && desc.maximumDistanceMeters >= desc.minimumDistanceMeters &&
            desc.maximumDistanceMeters <= Physics3DLimits::MaximumLocalCoordinateMeters;
    if (desc.kind != PhysicsJointKind3D::Hinge) return true;
    return Math::isFinite(desc.hingeAxis) && Math::isFinite(desc.normalAxis) &&
        std::abs(Math::lengthSquared(desc.hingeAxis) - 1.0F) <= 0.0001F &&
        std::abs(Math::lengthSquared(desc.normalAxis) - 1.0F) <= 0.0001F &&
        std::abs(Math::dot(desc.hingeAxis, desc.normalAxis)) <= 0.0001F &&
        std::isfinite(desc.minimumAngleRadians) && std::isfinite(desc.maximumAngleRadians) &&
        desc.minimumAngleRadians >= -3.14159265358979323846F && desc.minimumAngleRadians <= 0 &&
        desc.maximumAngleRadians >= 0 && desc.maximumAngleRadians <= 3.14159265358979323846F;
}

Core::Result<JPH::Ref<JPH::TwoBodyConstraint>> createJoint(const PhysicsJoint3DDesc& desc, JPH::Body& first, JPH::Body& second)
{
    JPH::Ref<JPH::TwoBodyConstraint> result;
    switch (desc.kind) {
    case PhysicsJointKind3D::Fixed: {
        JPH::FixedConstraintSettings settings;
        settings.mAutoDetectPoint = true;
        result = settings.Create(first, second);
        break;
    }
    case PhysicsJointKind3D::Point: {
        JPH::PointConstraintSettings settings;
        settings.mPoint1 = point(desc.firstAnchorMeters); settings.mPoint2 = point(desc.secondAnchorMeters);
        result = settings.Create(first, second);
        break;
    }
    case PhysicsJointKind3D::Distance: {
        JPH::DistanceConstraintSettings settings;
        settings.mPoint1 = point(desc.firstAnchorMeters); settings.mPoint2 = point(desc.secondAnchorMeters);
        settings.mMinDistance = desc.minimumDistanceMeters; settings.mMaxDistance = desc.maximumDistanceMeters;
        result = settings.Create(first, second);
        break;
    }
    case PhysicsJointKind3D::Hinge: {
        JPH::HingeConstraintSettings settings;
        settings.mPoint1 = point(desc.firstAnchorMeters); settings.mPoint2 = point(desc.secondAnchorMeters);
        settings.mHingeAxis1 = settings.mHingeAxis2 = vector(desc.hingeAxis);
        settings.mNormalAxis1 = settings.mNormalAxis2 = vector(desc.normalAxis);
        settings.mLimitsMin = desc.minimumAngleRadians; settings.mLimitsMax = desc.maximumAngleRadians;
        result = settings.Create(first, second);
        break;
    }
    }
    if (result == nullptr) return Core::failure(Physics3DErrorCode::BackendFailure);
    return result;
}
} // namespace Tina::Physics3D::Detail
