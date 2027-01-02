#include <tina/network/Prediction.hpp>
#include <gtest/gtest.h>
#include <array>
namespace Tina::Network { namespace {
TEST(Prediction, ReplaysOnlyUnacknowledgedTicksAndPublishesSnapshotsAtomically)
{
    Prediction<int,int> client{0,0,8};
    const auto step=[](int& state,const int& input)->Core::Status { state+=input; return Core::success(); };
    ASSERT_TRUE(client.predict(2,step));
    ASSERT_TRUE(client.predict(3,step));
    EXPECT_EQ(client.state(),5);
    ASSERT_TRUE(client.reconcile(1,100,step));
    EXPECT_EQ(client.state(),103);
    EXPECT_EQ(client.acknowledged(),1U);
    EXPECT_EQ(client.tick(),2U);
    EXPECT_FALSE(client.reconcile(1,0,step));
}
TEST(Prediction, ReplicationRejectsStaleAndDuplicateIdsWithoutChangingSnapshot)
{
    ReplicatedSet<int> replicas;
    const std::array first{ReplicatedSet<int>::Entry{1,10},ReplicatedSet<int>::Entry{2,20}};
    ASSERT_TRUE(replicas.apply(1,first));
    const std::array bad{ReplicatedSet<int>::Entry{3,30},ReplicatedSet<int>::Entry{3,31}};
    EXPECT_FALSE(replicas.apply(2,bad));
    EXPECT_EQ(replicas.sequence(),1U);
    EXPECT_EQ(*replicas.find(1),10);
    EXPECT_FALSE(replicas.apply(1,first));
    const std::array current{ReplicatedSet<int>::Entry{2,40}};
    ASSERT_TRUE(replicas.apply(2,current));
    EXPECT_EQ(replicas.find(1),nullptr);
    EXPECT_EQ(*replicas.find(2),40);
}
} }
