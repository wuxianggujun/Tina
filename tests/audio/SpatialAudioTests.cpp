#include <tina/audio/SpatialAudio.hpp>
#include <gtest/gtest.h>
#include <limits>
namespace Tina::Audio { namespace {
TEST(SpatialAudio, ComputesAttenuationPanOcclusionAndDoppler)
{
    Listener3D listener{};
    Emitter3D source{.position={10,0,0},.velocity={-20,0,0},.nearMeters=1,.farMeters=20,.gain=1,.pitch=1,.occlusion=.25F};
    auto mix=spatialMix(listener,source);
    ASSERT_TRUE(mix);
    EXPECT_NEAR(mix->gain,10.F/19.F*.75F,.001F);
    EXPECT_FLOAT_EQ(mix->pan,1.F);
    EXPECT_GT(mix->pitch,1.F);
    source.position={30,0,0};
    mix=spatialMix(listener,source);
    ASSERT_TRUE(mix);
    EXPECT_FLOAT_EQ(mix->gain,0.F);
}
TEST(SpatialAudio, RejectsInvalidDistanceAndNonFiniteInputs)
{
    Emitter3D source{};
    source.farMeters=source.nearMeters;
    EXPECT_FALSE(spatialMix({},source));
    source.farMeters=20;
    source.position.x=std::numeric_limits<float>::infinity();
    EXPECT_FALSE(spatialMix({},source));
}
} }
