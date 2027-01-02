#include <tina/runtime/SimulationReplay.hpp>
#include <gtest/gtest.h>

TEST(SimulationReplay, RecordsOwnedSnapshotsInBoundedTickOrder)
{
    using namespace Tina;
    Runtime::SimulationReplay replay{2};
    const std::array states{InputActionState{InputActionId{1},.5F}};
    const std::array transitions{SimulationActionTransition{InputActionTransition{
        .action=InputActionId{1},.kind=InputActionTransitionKind::Started,.value=.5F,.sourceSequence=10}}};
    ASSERT_TRUE(replay.record({.targetSimulationTick=1,.states=states,.transitions=transitions}));
    const std::array second{InputActionState{InputActionId{1},1.F}};
    ASSERT_TRUE(replay.record({.targetSimulationTick=2,.states=second}));
    EXPECT_FALSE(replay.record({.targetSimulationTick=2,.states=second}));
    auto first=replay.at(1);
    ASSERT_TRUE(first);
    EXPECT_FLOAT_EQ(first->value(InputActionId{1}),.5F);
    EXPECT_EQ(first->transitions.size(),1U);
    ASSERT_TRUE(replay.record({.targetSimulationTick=3,.states=second}));
    EXPECT_FALSE(replay.at(1));
    ASSERT_TRUE(replay.at(2));
}

TEST(SimulationReplay, RejectsMalformedTransitionSnapshotsWithoutAdvancingHistory)
{
    using namespace Tina;
    Runtime::SimulationReplay replay{3};
    const std::array transitions{
        SimulationActionTransition{InputActionTransition{.action = InputActionId{1}, .sourceSequence = 2}},
        SimulationActionTransition{InputActionTransition{.action = InputActionId{2}, .sourceSequence = 1}},
    };
    EXPECT_FALSE(replay.record({.targetSimulationTick = 1, .transitions = transitions}));
    EXPECT_EQ(replay.size(), 0U);
    const std::array invalid{SimulationActionTransition{InputActionTransition{.sourceSequence = 1}}};
    EXPECT_FALSE(replay.record({.targetSimulationTick = 1, .transitions = invalid}));
    EXPECT_EQ(replay.size(), 0U);
}
