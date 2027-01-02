#include <tina/scene/EntityRuntime.hpp>
#include <gtest/gtest.h>

namespace Tina::Scene { namespace {
struct Health final { int value = 0; };

TEST(EntityRuntime, ObserverComponentsPoolAndTransformHistoryFollowGenerations)
{
    auto created = World::Create({.initialEntityReserve = 4});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    EntityObserver observer;
    ASSERT_TRUE(observer.poll(world));
    GameComponents<Health> health{world};
    auto player = world.createEntity();
    ASSERT_TRUE(player);
    ASSERT_TRUE(health.emplace(world, *player, 42));
    auto first = observer.poll(world);
    ASSERT_TRUE(first);
    ASSERT_EQ(first->spawned.size(), 1U);
    EXPECT_EQ(first->spawned.front(), *player);
    TransformHistory history;
    ASSERT_TRUE(world.updateWorldTransforms());
    ASSERT_TRUE(history.capture(world));
    LocalTransform moved{};
    moved.position.x = 10;
    ASSERT_TRUE(world.setLocalTransform(*player, moved));
    ASSERT_TRUE(world.updateWorldTransforms());
    ASSERT_TRUE(history.capture(world));
    auto sample = history.sample(world, *player, .5F);
    ASSERT_TRUE(sample);
    EXPECT_FLOAT_EQ(sample->position.x, 5.F);
    PrefabPool pool{world};
    auto spawned = pool.spawn(world);
    ASSERT_TRUE(spawned);
    ASSERT_EQ(pool.members(*spawned).size(), 1U);
    ASSERT_TRUE(pool.despawn(world, *spawned));
    EXPECT_FALSE(world.contains(*spawned));
    const auto stale = *player;
    ASSERT_TRUE(world.destroyEntity(*player));
    ASSERT_TRUE(health.collect(world));
    EXPECT_FALSE(health.get(world, stale));
    auto removed = observer.poll(world);
    ASSERT_TRUE(removed);
    ASSERT_EQ(removed->despawned.size(), 1U);
    EXPECT_EQ(removed->despawned.front(), stale);
}

TEST(EntityRuntime, ComponentTraversalDefersDespawnCleanupUntilTraversalEnds)
{
    auto created = World::Create({});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    auto entity = world.createEntity();
    ASSERT_TRUE(entity);
    GameComponents<Health> components{world};
    ASSERT_TRUE(components.emplace(world, *entity, 7));
    ASSERT_TRUE(components.each(world, [&](EntityId id, Health&) { EXPECT_TRUE(world.destroyEntity(id)); }));
    EXPECT_EQ(components.size(), 0U);
}
} }
