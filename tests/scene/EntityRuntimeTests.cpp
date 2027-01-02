#include <tina/scene/EntityRuntime.hpp>
#include <gtest/gtest.h>
#include <array>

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

TEST(EntityRuntime, RepeatedSpawnDespawnCollectsComponentsAndInvalidatesOldGenerations)
{
    auto created = World::Create({.initialEntityReserve = 0});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    PrefabPool pool{world};
    GameComponents<Health> health{world};
    EntityObserver observer;
    ASSERT_TRUE(observer.poll(world));
    std::vector<EntityId> batch;
    batch.reserve(1000);
    EntityId previous{};
    for (int cycle = 0; cycle < 100; ++cycle) {
        batch.clear();
        for (int index = 0; index < 1000; ++index) {
            auto spawned = pool.spawn(world);
            ASSERT_TRUE(spawned);
            ASSERT_TRUE(health.emplace(world, *spawned, index));
            batch.push_back(*spawned);
        }
        EXPECT_EQ(world.entityCount(), 1000U);
        EXPECT_EQ(pool.activeCount(), 1000U);
        if (previous) {
            EXPECT_FALSE(world.contains(previous));
            EXPECT_EQ(health.get(world, previous), nullptr);
        }
        auto added = observer.poll(world);
        ASSERT_TRUE(added);
        EXPECT_EQ(added->spawned.size(), 1000U);
        EXPECT_TRUE(added->despawned.empty());
        for (const auto id : batch) ASSERT_TRUE(pool.despawn(world, id));
        ASSERT_TRUE(health.collect(world));
        auto removed = observer.poll(world);
        ASSERT_TRUE(removed);
        EXPECT_TRUE(removed->spawned.empty());
        EXPECT_EQ(removed->despawned.size(), 1000U);
        EXPECT_EQ(world.entityCount(), 0U);
        EXPECT_EQ(pool.activeCount(), 0U);
        EXPECT_EQ(health.size(), 0U);
        previous = batch.front();
    }
}

TEST(EntityRuntime, DespawningPrefabPreservesExternalChildren)
{
    auto created = World::Create({});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    PrefabPool pool{world};
    const std::array nodes{AssetFormat::PrefabNodeView{.stableNodeId = 1},
                           AssetFormat::PrefabNodeView{.stableNodeId = 2, .parentIndex = 0}};
    const AssetFormat::PrefabPayloadView prefab{AssetFormat::PrefabWire::SchemaVersion, nodes};
    auto root = pool.spawn3D(world, prefab);
    ASSERT_TRUE(root);
    ASSERT_EQ(pool.members(*root).size(), 2U);
    const auto child = pool.members(*root)[1];
    auto external = world.createEntity();
    ASSERT_TRUE(external);
    ASSERT_TRUE(world.setParent(*external, child));
    ASSERT_TRUE(pool.despawn(world, *root));
    EXPECT_FALSE(world.contains(*root));
    EXPECT_FALSE(world.contains(child));
    EXPECT_TRUE(world.contains(*external));
    EXPECT_FALSE(world.parent(*external));
    EXPECT_EQ(world.entityCount(), 1U);
}
} }
