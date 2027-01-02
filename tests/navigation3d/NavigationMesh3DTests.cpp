#include <tina/navigation3d/NavigationMesh3D.hpp>
#include <gtest/gtest.h>
namespace Tina::Navigation3D { namespace {
TEST(NavigationMesh3D, BuildsConnectedPortalsAndFollowsDeterministicWaypoints)
{
    const std::array vertices{Math::Vec3{0,0,0},Math::Vec3{1,0,0},Math::Vec3{0,0,1},
                              Math::Vec3{1,0,1},Math::Vec3{2,0,1},Math::Vec3{1,0,2}};
    const std::array faces{NavigationMesh3D::Triangle{0,1,2}, NavigationMesh3D::Triangle{1,3,2},
                           NavigationMesh3D::Triangle{3,4,5}};
    auto mesh=NavigationMesh3D::Create(vertices,faces);
    ASSERT_TRUE(mesh);
    NavigationAgent3D agent;
    ASSERT_TRUE(agent.route(*mesh,{.1F,0,.1F},{.9F,0,.9F}));
    auto moved=agent.advance(2,1);
    ASSERT_TRUE(moved);
    EXPECT_NEAR(moved->x,.9F,.001F);
    EXPECT_NEAR(moved->z,.9F,.001F);
    EXPECT_TRUE(agent.arrived());
    EXPECT_FALSE(mesh->path({50,0,50},{.5F,0,.5F}));
}
TEST(NavigationMesh3D, RejectsNonManifoldAndDegenerateFaces)
{
    const std::array vertices{Math::Vec3{0,0,0},Math::Vec3{1,0,0},Math::Vec3{0,0,1},Math::Vec3{1,0,1}};
    const std::array faces{NavigationMesh3D::Triangle{0,1,2},NavigationMesh3D::Triangle{1,0,3},NavigationMesh3D::Triangle{0,1,3}};
    EXPECT_FALSE(NavigationMesh3D::Create(vertices,faces));
}
TEST(NavigationMesh3D, LocalAvoidancePushesApartAndClampsSpeed)
{
    const std::array neighbors{SteeringNeighbor3D{{.1F,0,0},{-1,0,0}},
                               SteeringNeighbor3D{{2,0,0},{0,0,1}}};
    auto velocity=avoidNeighbors3D({0,0,0},{1,0,0},neighbors,
        {.neighborRadiusMeters=3,.personalSpaceMeters=1,.separationWeight=2,.alignmentWeight=0,
         .maximumSpeedMetersPerSecond=3});
    ASSERT_TRUE(velocity);
    EXPECT_LT(velocity->x,0.F);
    EXPECT_LE(Math::length(*velocity),3.001F);
}
TEST(NavigationMesh3D, OverlappingNeighborsProduceOrderIndependentSteering)
{
    const std::array neighbors{SteeringNeighbor3D{{0, 0, 0}, {}}, SteeringNeighbor3D{{0, 0, 0}, {}}};
    const auto config = LocalAvoidanceConfig3D{.neighborRadiusMeters = 2, .personalSpaceMeters = 1,
        .separationWeight = 1, .alignmentWeight = 0, .maximumSpeedMetersPerSecond = 10};
    auto forward = avoidNeighbors3D({}, {}, neighbors, config);
    auto reverse = avoidNeighbors3D({}, {}, std::array{neighbors[1], neighbors[0]}, config);
    ASSERT_TRUE(forward);
    ASSERT_TRUE(reverse);
    EXPECT_EQ(*forward, *reverse);
}
} }
