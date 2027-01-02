#include <tina/physics3d/PhysicsWorld3D.hpp>
#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace Tina::Physics3D {
namespace {

TEST(PhysicsExtensions3D, MeshRejectsMalformedAndMovingGeometryBeforePublishing)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 4});
    ASSERT_TRUE(world);
    const std::array points{Math::Vec3{-5,0,-5}, Math::Vec3{0,0,5}, Math::Vec3{5,0,-5}};
    std::array<Core::u32, 3> indices{0,1,3};
    PhysicsBody3DDesc desc{.shape = {.kind = PhysicsShapeKind3D::TriangleMesh, .vertices = points, .triangleIndices = indices}};
    EXPECT_FALSE(world->createBody(desc));
    indices[2] = 1; EXPECT_FALSE(world->createBody(desc));
    indices[2] = 2;
    desc.type = PhysicsBodyType3D::Dynamic; EXPECT_FALSE(world->createBody(desc));
    desc.type = PhysicsBodyType3D::Kinematic; EXPECT_FALSE(world->createBody(desc));
    EXPECT_EQ(world->stats()->bodyCount, 0U);
    desc.type = PhysicsBodyType3D::Static;
    const auto floor = world->createBody(desc); ASSERT_TRUE(floor);
    const auto ball = world->createBody({.type = PhysicsBodyType3D::Dynamic,
        .shape = {.kind = PhysicsShapeKind3D::Sphere, .radiusMeters = 0.25F}, .positionMeters = {0,3,0}});
    ASSERT_TRUE(ball);
    for (int tick=0; tick<180; ++tick) ASSERT_TRUE(world->step());
    EXPECT_NEAR(world->bodyState(*ball)->positionMeters.y, 0.25F, 0.05F);
    const auto hit = world->castRayClosest({{0,2,0}, {0,-5,0}}, {.ignoredBody = *ball});
    ASSERT_TRUE(hit && hit->has_value()); EXPECT_EQ((**hit).body, *floor);
}

TEST(PhysicsExtensions3D, HullAndCompoundCopyBorrowedGeometryAndKeepShapeOrigin)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 5, .gravityMetersPerSecondSquared = {0,0,0}});
    ASSERT_TRUE(world);
    PhysicsBodyId hull, compound;
    {
        const std::array points{Math::Vec3{-1,-1,-1}, Math::Vec3{1,-1,-1}, Math::Vec3{0,-1,1}, Math::Vec3{0,1,0}};
        auto created = world->createBody({.type = PhysicsBodyType3D::Dynamic,
            .shape = {.kind = PhysicsShapeKind3D::ConvexHull, .vertices = points}, .positionMeters = {-4,0,0}});
        ASSERT_TRUE(created); hull = *created;
        const std::array children{
            PhysicsCompoundChild3DDesc{.shape = {.halfExtentsMeters = {0.5F,0.5F,0.5F}}, .positionMeters = {2,0,0}},
            PhysicsCompoundChild3DDesc{.shape = {.kind = PhysicsShapeKind3D::Sphere, .radiusMeters = 0.5F}, .positionMeters = {-2,0,0}}};
        created = world->createBody({.type = PhysicsBodyType3D::Dynamic,
            .shape = {.kind = PhysicsShapeKind3D::Compound, .children = children}, .positionMeters = {4,0,0}});
        ASSERT_TRUE(created); compound = *created;
    }
    for (int tick=0; tick<5; ++tick) ASSERT_TRUE(world->step());
    const auto hullHit = world->castRayClosest({{-4,4,0},{0,-8,0}});
    ASSERT_TRUE(hullHit && hullHit->has_value()); EXPECT_EQ((**hullHit).body, hull);
    const auto childHit = world->castRayClosest({{6,4,0},{0,-8,0}});
    ASSERT_TRUE(childHit && childHit->has_value()); EXPECT_EQ((**childHit).body, compound);
    EXPECT_NEAR(world->bodyState(compound)->positionMeters.x, 4.0F, 0.001F);
}

TEST(PhysicsExtensions3D, CompoundRejectsCyclesAndNestedMeshForDynamicBody)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 2}); ASSERT_TRUE(world);
    std::array<PhysicsCompoundChild3DDesc, 1> children{};
    children[0].shape.kind = PhysicsShapeKind3D::Compound; children[0].shape.children = children;
    PhysicsBody3DDesc desc{.shape = {.kind = PhysicsShapeKind3D::Compound, .children = children}};
    EXPECT_FALSE(world->createBody(desc));
    const std::array points{Math::Vec3{-1,0,-1}, Math::Vec3{0,0,1}, Math::Vec3{1,0,-1}};
    const std::array<Core::u32,3> indices{0,1,2};
    children[0].shape = {.kind = PhysicsShapeKind3D::TriangleMesh, .vertices = points, .triangleIndices = indices};
    desc.type = PhysicsBodyType3D::Dynamic; EXPECT_FALSE(world->createBody(desc));
    desc.type = PhysicsBodyType3D::Static;
    children[0].shape = {}; children[0].positionMeters = {10000,0,0};
    EXPECT_FALSE(world->createBody(desc));
    children[0].positionMeters = {};
    children[0].rotation.w = 2; EXPECT_FALSE(world->createBody(desc));
    children[0].rotation = {};
    auto one = world->createBody(desc); ASSERT_TRUE(one);
    EXPECT_EQ(world->stats()->bodyCount, 1U);
    auto invalidCast = world->castShapeClosest({.shape = desc.shape});
    ASSERT_FALSE(invalidCast); EXPECT_EQ(invalidCast.error().code, Physics3DErrorCode::InvalidQuery);
}

TEST(PhysicsExtensions3D, CollisionMasksAreMutualAndQueriesHaveIndependentSelection)
{
    for (bool collide : {false,true}) {
        auto world = PhysicsWorld3D::Create({.bodyCapacity = 4}); ASSERT_TRUE(world);
        auto floor = world->createBody({.shape = {.halfExtentsMeters = {5,0.5F,5}},
            .positionMeters = {0,-0.5F,0}, .collision = {.categoryBits = 2, .maskBits = collide ? 4U : 0U}});
        auto ball = world->createBody({.type = PhysicsBodyType3D::Dynamic, .positionMeters = {0,2,0},
            .collision = {.categoryBits = 4, .maskBits = 2}});
        ASSERT_TRUE(floor && ball);
        for (int tick=0; tick<90; ++tick) ASSERT_TRUE(world->step());
        const auto state = world->bodyState(*ball); ASSERT_TRUE(state);
        if (collide) EXPECT_GT(state->positionMeters.y, 0.4F); else EXPECT_LT(state->positionMeters.y, -5);
        const auto hit = world->castRayClosest({{0,3,0},{0,-10,0}}, {.categoryMask = 2});
        ASSERT_TRUE(hit && hit->has_value()); EXPECT_EQ((**hit).body, *floor);
        const auto empty = world->castRayClosest({{0,3,0},{0,-10,0}}, {.categoryMask = 0});
        ASSERT_TRUE(empty); EXPECT_FALSE(empty->has_value());
    }
}

TEST(PhysicsExtensions3D, KinematicTargetStopsAndSurvivesOriginShift)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 4, .gravityMetersPerSecondSquared = {0,0,0}}); ASSERT_TRUE(world);
    auto platform = world->createBody({.type = PhysicsBodyType3D::Kinematic, .positionMeters = {100,0,0}});
    ASSERT_TRUE(platform);
    ASSERT_TRUE(world->setKinematicTarget(*platform, {101,0,0}, {}));
    EXPECT_NEAR(world->bodyState(*platform)->positionMeters.x, 100, 0.001F);
    ASSERT_TRUE(world->shiftOrigin({100,0,0}));
    ASSERT_TRUE(world->step());
    EXPECT_NEAR(world->bodyState(*platform)->positionMeters.x, 1, 0.001F);
    ASSERT_TRUE(world->step());
    EXPECT_NEAR(world->bodyState(*platform)->positionMeters.x, 1, 0.001F);
    EXPECT_EQ(world->bodyState(*platform)->linearVelocityMetersPerSecond, Math::Vec3{});
    EXPECT_FALSE(world->setKinematicTarget(*platform, {1000,0,0}, {}));
    ASSERT_TRUE(world->setKinematicTarget(*platform, {2,0,0}, {}));
    ASSERT_TRUE(world->setTransform(*platform, {5,0,0}, {}));
    ASSERT_TRUE(world->step()); EXPECT_NEAR(world->bodyState(*platform)->positionMeters.x, 5, 0.001F);
}

TEST(PhysicsExtensions3D, CharacterMaskCanExcludeFloor)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 3}); ASSERT_TRUE(world);
    ASSERT_TRUE(world->createBody({.shape = {.halfExtentsMeters = {10,0.5F,10}}, .positionMeters = {0,-0.5F,0},
        .collision = {.categoryBits = 2, .maskBits = 0}}));
    auto character = world->createCharacter({.positionMeters = {0,2,0}, .collision = {.categoryBits = 4, .maskBits = 2}});
    ASSERT_TRUE(character);
    for (int tick=0; tick<90; ++tick) ASSERT_TRUE(world->step());
    EXPECT_LT(world->characterState(*character)->positionMeters.y, -3);
}

TEST(PhysicsExtensions3D, CharacterRidesKinematicTargetRegardlessOfAllocationOrder)
{
    for (bool characterFirst : {true, false}) {
        auto world = PhysicsWorld3D::Create({.bodyCapacity = 3}); ASSERT_TRUE(world);
        PhysicsBodyId character, platform;
        const auto makeCharacter = [&] {
            auto id = world->createCharacter({.positionMeters = {0,2,0}});
            EXPECT_TRUE(id); if (id) character = *id;
        };
        if (characterFirst) makeCharacter();
        auto floor = world->createBody({.type = PhysicsBodyType3D::Kinematic,
            .shape = {.halfExtentsMeters = {5,0.5F,5}}, .positionMeters = {0,-0.5F,0}});
        ASSERT_TRUE(floor); platform = *floor;
        if (!characterFirst) makeCharacter();
        ASSERT_TRUE(character);
        for (int tick = 0; tick < 90; ++tick) ASSERT_TRUE(world->step());
        ASSERT_EQ(world->characterState(character)->ground, CharacterGroundState3D::Grounded);
        for (int tick = 1; tick <= 30; ++tick) {
            ASSERT_TRUE(world->setKinematicTarget(platform, {static_cast<float>(tick) / 60.0F,-0.5F,0}, {}));
            ASSERT_TRUE(world->step());
        }
        auto state = world->characterState(character); ASSERT_TRUE(state);
        EXPECT_NEAR(state->positionMeters.x, 0.5F, 0.05F);
        EXPECT_EQ(state->groundBody, platform);
        ASSERT_TRUE(world->step());
        EXPECT_NEAR(world->characterState(character)->velocityMetersPerSecond.x, 0, 0.05F);
    }
}

TEST(PhysicsExtensions3D, ContinuousCollisionStopsFastBodyAtThinWall)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 3, .gravityMetersPerSecondSquared = {0,0,0}}); ASSERT_TRUE(world);
    ASSERT_TRUE(world->createBody({.shape = {.halfExtentsMeters = {0.05F,2,2}}}));
    auto projectile = world->createBody({.type = PhysicsBodyType3D::Dynamic,
        .shape = {.kind = PhysicsShapeKind3D::Sphere, .radiusMeters = 0.1F}, .positionMeters = {-2,0,0},
        .linearVelocityMetersPerSecond = {300,0,0}, .continuousCollision = true});
    ASSERT_TRUE(projectile); ASSERT_TRUE(world->step());
    EXPECT_LT(world->bodyState(*projectile)->positionMeters.x, 0.1F);
    EXPECT_TRUE(world->bodyState(*projectile)->continuousCollision);
    EXPECT_FALSE(world->createBody({.continuousCollision = true}));
    EXPECT_FALSE(world->createBody({.type = PhysicsBodyType3D::Dynamic, .sensor = true, .continuousCollision = true}));
}

TEST(PhysicsExtensions3D, JointsGrowRetainGenerationAndAutoRetireWithBody)
{
    auto world = PhysicsWorld3D::Create({.bodyCapacity = 8, .gravityMetersPerSecondSquared = {0,0,0}});
    auto foreign = PhysicsWorld3D::Create({.bodyCapacity = 1}); ASSERT_TRUE(world && foreign);
    auto first = world->createBody({.positionMeters = {100,0,0}, .collision = {.maskBits = 0}});
    auto second = world->createBody({.type = PhysicsBodyType3D::Dynamic, .positionMeters = {102,0,0}, .collision = {.maskBits = 0}});
    ASSERT_TRUE(first && second);
    auto fixed = world->createJoint({.first = *first, .second = *second}); ASSERT_TRUE(fixed);
    EXPECT_FALSE(foreign->jointState(*fixed));
    ASSERT_TRUE(world->addLinearImpulse(*second, {20,0,0}));
    ASSERT_TRUE(world->shiftOrigin({100,0,0}));
    for (int tick=0; tick<60; ++tick) ASSERT_TRUE(world->step());
    EXPECT_NEAR(world->bodyState(*second)->positionMeters.x, 2, 0.02F);
    ASSERT_TRUE(world->destroyJoint(*fixed));
    EXPECT_FALSE(world->jointState(*fixed));
    const auto replacement = world->createJoint({.first = *first, .second = *second}); ASSERT_TRUE(replacement);
    EXPECT_EQ(replacement->index(), fixed->index()); EXPECT_NE(replacement->generation(), fixed->generation());
    for (const auto kind : {PhysicsJointKind3D::Point, PhysicsJointKind3D::Distance, PhysicsJointKind3D::Hinge}) {
        auto joint = world->createJoint({.kind = kind, .first = *first, .second = *second,
            .firstAnchorMeters = {1,0,0}, .secondAnchorMeters = {1,0,0}}); ASSERT_TRUE(joint);
        EXPECT_EQ(world->jointState(*joint)->kind, kind);
    }
    EXPECT_EQ(world->stats()->jointCount, 4U);
    EXPECT_FALSE(world->createJoint({.first = *first, .second = *first}));
    EXPECT_FALSE(world->createJoint({.kind = PhysicsJointKind3D::Hinge, .first = *first, .second = *second, .hingeAxis = {0,0,0}}));
    ASSERT_TRUE(world->destroyBody(*second));
    EXPECT_EQ(world->stats()->jointCount, 0U); EXPECT_FALSE(world->jointState(*replacement));
}

TEST(PhysicsExtensions3D, PointDistanceAndHingeConstrainDynamicBodiesUnderImpulse)
{
    for (const auto kind : {PhysicsJointKind3D::Point, PhysicsJointKind3D::Distance, PhysicsJointKind3D::Hinge}) {
        auto world = PhysicsWorld3D::Create({.bodyCapacity = 2}); ASSERT_TRUE(world);
        auto anchor = world->createBody({.collision = {.maskBits = 0}});
        auto bob = world->createBody({.type = PhysicsBodyType3D::Dynamic, .positionMeters = {0,-2,0},
            .collision = {.maskBits = 0}});
        ASSERT_TRUE(anchor && bob);
        ASSERT_TRUE(world->setAwake(*bob, false));
        PhysicsJoint3DDesc desc{.kind = kind, .first = *anchor, .second = *bob};
        if (kind == PhysicsJointKind3D::Distance) {
            desc.secondAnchorMeters = {0,-2,0}; desc.minimumDistanceMeters = desc.maximumDistanceMeters = 2;
        }
        desc.hingeAxis = {0,0,1}; desc.normalAxis = {1,0,0};
        auto joint = world->createJoint(desc); ASSERT_TRUE(joint);
        ASSERT_TRUE(world->addLinearImpulse(*bob, {2,0,0}));
        for (int tick = 0; tick < 120; ++tick) ASSERT_TRUE(world->step());
        auto state = world->bodyState(*bob); ASSERT_TRUE(state);
        EXPECT_NEAR(Math::length(state->positionMeters), 2, 0.15F);
        EXPECT_NEAR(state->positionMeters.z, 0, 0.01F);
    }
}

} // namespace
} // namespace Tina::Physics3D
