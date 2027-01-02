#include <gtest/gtest.h>
#include <tina/animation3d/AnimationGraph3D.hpp>
#include <tina/asset/AssetStore.hpp>
#include <tina/gameplay3d/SceneSpatial3D.hpp>
#include <tina/gameplay3d/Scene3DRuntime.hpp>
#include <array>
#include <memory_resource>
#include <utility>
#include <vector>

TEST(Gameplay3D, PublicHeaderIsolationCompiles) {
    SUCCEED();
}

TEST(Gameplay3D, SharedSceneWorldStepsDisjointInstancesAndRejectsDuplicateOwnership)
{
    auto created = Tina::Scene::World::Create({.initialEntityReserve = 0});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    std::pmr::unsynchronized_pool_resource memory;
    auto assetsResult = Tina::Asset::AssetSystem::Create({.memoryResource = &memory});
    ASSERT_TRUE(assetsResult);
    auto assets = std::move(*assetsResult);
    const std::array nodes{Tina::AssetFormat::PrefabNodeView{.stableNodeId = 1}};
    const Tina::AssetFormat::PrefabPayloadView prefab{Tina::AssetFormat::PrefabWire::SchemaVersion, nodes};
    const auto firstEntity = world.createEntity();
    const auto secondEntity = world.createEntity();
    ASSERT_TRUE(firstEntity);
    ASSERT_TRUE(secondEntity);
    const std::array firstIds{*firstEntity}, secondIds{*secondEntity};
    Tina::Gameplay3D::Scene3DRuntime first, second, overlapping;
    ASSERT_TRUE(first.build(world, prefab, firstIds, assets));
    ASSERT_TRUE(second.build(world, prefab, secondIds, assets));
    ASSERT_TRUE(overlapping.build(world, prefab, firstIds, assets));
    using Participant = Tina::Gameplay3D::Scene3DRuntime::Participant;
    std::array<Tina::Gameplay3D::Scene3DStepResult, 2> results{};
    const std::array duplicated{Participant{first, world}, Participant{first, world}};
    auto duplicateStatus = Tina::Gameplay3D::Scene3DRuntime::stepTogether(duplicated, results);
    ASSERT_FALSE(duplicateStatus);
    EXPECT_EQ(duplicateStatus.error().code, Tina::Core::CoreErrorCode::AlreadyExists);
    const std::array overlap{Participant{first, world}, Participant{overlapping, world}};
    auto overlapStatus = Tina::Gameplay3D::Scene3DRuntime::stepTogether(overlap, results);
    ASSERT_FALSE(overlapStatus);
    EXPECT_EQ(overlapStatus.error().code, Tina::Core::CoreErrorCode::AlreadyExists);
    EXPECT_EQ(first.stats().fixedSteps, 0U);
    EXPECT_EQ(second.stats().fixedSteps, 0U);
    EXPECT_EQ(overlapping.stats().fixedSteps, 0U);
    EXPECT_FALSE(first.stats().faulted);
    EXPECT_FALSE(overlapping.stats().faulted);

    const std::array participants{Participant{first, world}, Participant{second, world}};
    for (int tick = 0; tick < 60; ++tick)
        ASSERT_TRUE(Tina::Gameplay3D::Scene3DRuntime::stepTogether(participants, results));
    EXPECT_EQ(first.stats().fixedSteps, 60U);
    EXPECT_EQ(second.stats().fixedSteps, 60U);
    EXPECT_EQ(overlapping.stats().fixedSteps, 0U);
    EXPECT_EQ(first.index()->find(1, world), *firstEntity);
    EXPECT_EQ(second.index()->find(1, world), *secondEntity);
    EXPECT_TRUE(world.contains(*firstEntity));
    EXPECT_TRUE(world.contains(*secondEntity));
}

TEST(Gameplay3D, SpatialIndexUsesPublishedTransformsAndRejectsStaleQueries)
{
    auto result=Tina::Scene::World::Create({.initialEntityReserve=4});
    ASSERT_TRUE(result);
    auto world=std::move(*result);
    const auto entity=world.createEntity().value();
    ASSERT_TRUE(world.setMeshRenderer3D(entity,{}));
    ASSERT_TRUE(world.updateWorldTransforms());
    Tina::Gameplay3D::SpatialIndex3D index;
    ASSERT_TRUE(index.rebuild(world));
    const Tina::Math::Aabb3 bounds{{-1,-1,-1},{1,1,1}};
    std::array<Tina::Gameplay3D::SpatialHit3D,2> hits{};
    Tina::Core::u32 written=0,remaining=0;
    ASSERT_TRUE(index.query(world,bounds,hits,written,remaining));
    EXPECT_EQ(written,1U);
    EXPECT_EQ(hits[0].entity,entity);
    Tina::Scene::LocalTransform move{};move.position={10,0,0};
    ASSERT_TRUE(world.setLocalTransform(entity,move));
    EXPECT_FALSE(index.query(world,bounds,hits,written,remaining));
    ASSERT_TRUE(index.rebuild(world));
    ASSERT_TRUE(index.query(world,bounds,hits,written,remaining));
    EXPECT_EQ(written,0U);
}

TEST(Gameplay3D, SpatialIndexTracksRenderersAndLodBindingAppliesLevelZero)
{
    auto result = Tina::Scene::World::Create({.initialEntityReserve = 4});
    ASSERT_TRUE(result);
    auto world = std::move(*result);
    std::pmr::unsynchronized_pool_resource memory;
    auto storeResult = Tina::Asset::AssetStore::Create({.memoryResource = &memory});
    ASSERT_TRUE(storeResult);
    auto store = std::move(*storeResult);
    const auto makeAsset = [&](Tina::Core::u8 seed) {
        Tina::Core::AssetId::Bytes bytes{};
        bytes[0] = static_cast<std::byte>(seed);
        bytes[15] = static_cast<std::byte>(seed ^ 0x5AU);
        return store.beginQueued(*Tina::Core::AssetId::fromBytes(bytes),
                                 Tina::AssetFormat::AssetKind::StaticMesh).value();
    };
    const auto mesh0 = makeAsset(1), material0 = makeAsset(2);
    const auto mesh1 = makeAsset(3), material1 = makeAsset(4);
    const auto entity = world.createEntity().value();
    Tina::Scene::MeshRenderer3D base{};
    base.mesh = mesh0;
    base.material = material0;
    ASSERT_TRUE(world.setMeshRenderer3D(entity, base));
    ASSERT_TRUE(world.updateWorldTransforms());

    Tina::Gameplay3D::SpatialIndex3D index;
    ASSERT_TRUE(index.rebuild(world));
    const Tina::Math::Aabb3 bounds{{-2, -2, -2}, {2, 2, 2}};
    std::array<Tina::Gameplay3D::SpatialHit3D, 2> hits{};
    Tina::Core::u32 written = 0, remaining = 0;
    ASSERT_TRUE(index.query(world, bounds, hits, written, remaining));
    ASSERT_EQ(written, 1U);
    EXPECT_DOUBLE_EQ(hits[0].distanceSquared, 0.0);

    auto hidden = base;
    hidden.visible = false;
    ASSERT_TRUE(world.setMeshRenderer3D(entity, hidden));
    EXPECT_FALSE(index.query(world, bounds, hits, written, remaining));
    ASSERT_TRUE(index.rebuild(world));
    ASSERT_TRUE(index.query(world, bounds, hits, written, remaining));
    EXPECT_EQ(written, 0U);

    hidden.visible = true;
    ASSERT_TRUE(world.setMeshRenderer3D(entity, hidden));
    Tina::Gameplay3D::MeshLodController3D lod;
    const std::array levels{
        Tina::Gameplay3D::MeshLodLevel3D{.maximumDistanceMeters = 10,
            .mesh = mesh1, .material = material1},
        Tina::Gameplay3D::MeshLodLevel3D{.maximumDistanceMeters = 20,
            .mesh = mesh0, .material = material0},
    };
    ASSERT_TRUE(lod.bind(world, entity, levels));
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, levels[0].mesh);
    // The default one-meter hysteresis keeps the current level at both edges.
    ASSERT_TRUE(lod.update(world, entity, {11, 0, 0}));
    EXPECT_EQ(lod.selected(entity), 0U);
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, levels[0].mesh);
    ASSERT_TRUE(lod.update(world, entity, {12, 0, 0}));
    EXPECT_EQ(lod.selected(entity), 1U);
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, levels[1].mesh);
    ASSERT_TRUE(lod.update(world, entity, {9, 0, 0}));
    EXPECT_EQ(lod.selected(entity), 1U);
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, levels[1].mesh);
    ASSERT_TRUE(lod.update(world, entity, {8, 0, 0}));
    EXPECT_EQ(lod.selected(entity), 0U);
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, levels[0].mesh);
    ASSERT_TRUE(lod.clear(world, entity));
    EXPECT_EQ(world.meshRenderer3D(entity)->mesh, base.mesh);
}

TEST(Gameplay3D, SpatialIndexIncludesVisibleSkinnedMeshes)
{
    auto created = Tina::Scene::World::Create({});
    ASSERT_TRUE(created);
    auto world = std::move(*created);
    const auto entity = world.createEntity().value();
    ASSERT_TRUE(world.setSkinnedMeshRenderer3D(entity, {}));
    ASSERT_TRUE(world.updateWorldTransforms());
    Tina::Gameplay3D::SpatialIndex3D index;
    ASSERT_TRUE(index.rebuild(world));
    std::array<Tina::Gameplay3D::SpatialHit3D, 1> hits{};
    Tina::Core::u32 written = 0, remaining = 0;
    ASSERT_TRUE(index.query(world, {{-1, -1, -1}, {1, 1, 1}}, hits, written, remaining));
    EXPECT_EQ(written, 1U);
    EXPECT_EQ(hits[0].entity, entity);
}
