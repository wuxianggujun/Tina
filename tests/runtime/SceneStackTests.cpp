#include <tina/runtime/SceneStack.hpp>
#include <gtest/gtest.h>

#include <memory_resource>

TEST(SceneStack, ReplaceCommitsAtomicallyAndCancelsPendingNonPersistentScenes)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assetsResult = Tina::Asset::AssetSystem::Create({.memoryResource = &memory});
    ASSERT_TRUE(assetsResult);
    auto assets = std::move(*assetsResult);
    auto stackResult = Tina::Runtime::SceneStack::Create(assets);
    ASSERT_TRUE(stackResult);
    auto stack = std::move(*stackResult);

    const auto populate = [](Tina::Scene::World& world, Tina::Asset::AssetSystem&) {
        auto entity = world.createEntity();
        return entity ? Tina::Core::success() : Tina::Core::failure(std::move(entity.error()));
    };

    ASSERT_TRUE(stack.begin(1, Tina::Runtime::SceneLoadMode::Additive, {}, populate));
    ASSERT_TRUE(stack.commit(1));
    ASSERT_NE(stack.world(1), nullptr);
    ASSERT_TRUE(stack.begin(2, Tina::Runtime::SceneLoadMode::Persistent, {}, populate));
    ASSERT_TRUE(stack.commit(2));
    ASSERT_TRUE(stack.begin(3, Tina::Runtime::SceneLoadMode::Additive, {}, populate));
    ASSERT_TRUE(stack.begin(4, Tina::Runtime::SceneLoadMode::Replace, {}, populate));
    ASSERT_TRUE(stack.commit(4));

    EXPECT_EQ(stack.world(1), nullptr);
    EXPECT_NE(stack.world(2), nullptr);
    EXPECT_EQ(stack.world(3), nullptr);
    EXPECT_NE(stack.world(4), nullptr);
    EXPECT_FALSE(stack.progress(3));
}

TEST(SceneStack, FailedPopulationKeepsCurrentScenesAndCandidateInvisible)
{
    std::pmr::unsynchronized_pool_resource memory;
    auto assetsResult = Tina::Asset::AssetSystem::Create({.memoryResource = &memory});
    ASSERT_TRUE(assetsResult);
    auto assets = std::move(*assetsResult);
    auto stackResult = Tina::Runtime::SceneStack::Create(assets);
    ASSERT_TRUE(stackResult);
    auto stack = std::move(*stackResult);
    ASSERT_TRUE(stack.begin(1, Tina::Runtime::SceneLoadMode::Additive, {},
        [](Tina::Scene::World&, Tina::Asset::AssetSystem&) { return Tina::Core::success(); }));
    ASSERT_TRUE(stack.commit(1));

    ASSERT_TRUE(stack.begin(2, Tina::Runtime::SceneLoadMode::Replace, {},
        [](Tina::Scene::World& world, Tina::Asset::AssetSystem&) {
            const auto created = world.createEntity();
            if (!created) return Tina::Core::failure(std::move(created.error()));
            return Tina::Core::failure(Tina::Core::CoreErrorCode::InvalidArgument, "intentional candidate failure");
        }));
    EXPECT_FALSE(stack.commit(2));
    EXPECT_NE(stack.world(1), nullptr);
    EXPECT_EQ(stack.world(2), nullptr);
    ASSERT_TRUE(stack.unload(2));
    EXPECT_NE(stack.world(1), nullptr);
}
