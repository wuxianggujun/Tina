#include <tina/runtime/SceneStack.hpp>
#include <tina/runtime/StateTaskScope.hpp>
#include <tina/scene/EntityRuntime.hpp>
#include <tina/save/SaveStore.hpp>
#include <tina/task/TaskErrors.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include "support/CatalogPackageTestSupport.hpp"

#include <deque>
#include <thread>

namespace Tina::Asset { namespace {
class ControlledIo final : public Task::ITaskSystem {
public:
    std::deque<Task::TaskCallable> io;
    ~ControlledIo() override { executeAll(); }
    void executeAll() { while (!io.empty()) { auto work = std::move(io.front()); io.pop_front(); work(); } }
    Core::Status scheduleIo(Task::TaskCallable work) override { io.push_back(std::move(work)); return Core::success(); }
    Core::Status scheduleCpu(Task::TaskCallable) override { return Core::failure(Task::TaskErrorCode::NotSupported); }
    Core::Status postMain(Task::TaskCallable) override { return Core::failure(Task::TaskErrorCode::NotSupported); }
    Core::Result<Core::u32> pumpMain(Core::u32) override { return 0; }
    Task::TaskFailureStats failureStats() const noexcept override { return {}; }
    bool isIdle() const noexcept override { return io.empty(); }
    bool isStopping() const noexcept override { return false; }
    void requestStop() noexcept override {}
    Core::Status shutdownAndJoinFor(Core::Duration) noexcept override { executeAll(); return Core::success(); }
    void shutdownAndJoin() noexcept override { executeAll(); }
};

TEST(CoreGameplayIntegration, ScopedIoLoadsSceneSpawnsSavesAndReleasesDependencies)
{
    const auto package = TestSupport::writeTextureMaterialPackage("tina_core_gameplay_scope");
    auto cleanup = Core::makeScopeExit([&]() noexcept { TestSupport::removePackage(package); });
    std::pmr::unsynchronized_pool_resource memory;
    ControlledIo tasks;
    StateTaskScope scope(tasks, std::this_thread::get_id());
    auto system = AssetSystem::Create({.memoryResource = &memory,
        .batch = {.file = {.memoryResource = &memory}, .memoryResource = &memory},
        .taskSystem = &scope.scheduler()});
    ASSERT_TRUE(system);
    ASSERT_TRUE(system->openAndBindCatalog(TestSupport::toUtf8(package.root)));
    auto stack = Runtime::SceneStack::Create(*system);
    ASSERT_TRUE(stack);
    // Accepted work finishes before the scene, asset system and scope teardown.
    auto drain = Core::makeScopeExit([&]() noexcept { tasks.executeAll(); });
    const auto populate = [](Scene::World& world, AssetSystem&) -> Core::Status {
        auto id = world.createEntity();
        return id ? Core::success() : Core::failure(std::move(id.error()));
    };
    ASSERT_TRUE(stack->begin(1, Runtime::SceneLoadMode::Replace, std::array{package.materialId}, populate));
    ASSERT_EQ(stack->loadStatus(1)->phase, Runtime::SceneLoadPhase::Loading);
    for (int i = 0; i < 8 && stack->loadStatus(1)->phase != Runtime::SceneLoadPhase::Ready; ++i) {
        ASSERT_TRUE(stack->pump(8)); tasks.executeAll();
    }
    ASSERT_EQ(stack->loadStatus(1)->phase, Runtime::SceneLoadPhase::Ready);
    ASSERT_TRUE(stack->commit(1));
    auto* world = stack->world(1);
    ASSERT_NE(world, nullptr);
    Scene::PrefabPool pool(*world);
    Scene::GameComponents<int> health(*world);
    auto enemy = pool.spawn(*world); ASSERT_TRUE(enemy);
    ASSERT_TRUE(health.emplace(*world, *enemy, 87));
    ASSERT_TRUE(pool.despawn(*world, *enemy));
    auto replacement = pool.spawn(*world); ASSERT_TRUE(replacement);
    EXPECT_NE(*replacement, *enemy);
    EXPECT_EQ(health.get(*world, *enemy), nullptr);
    ASSERT_TRUE(health.collect(*world)); EXPECT_EQ(health.size(), 0U);
    ASSERT_TRUE(pool.clear(*world));

    const auto saveRoot = package.root / "saves";
    auto store = Save::SaveStore::Create({.rootDirectoryUtf8 = TestSupport::toUtf8(saveRoot),
        .gameId = "core-gameplay", .taskSystem = &scope.scheduler()});
    ASSERT_TRUE(store);
    const std::array payload{std::byte{87}, std::byte{2}};
    auto writing = (*store)->beginSave({.slot = {4}, .dataVersion = 1, .payload = payload});
    ASSERT_TRUE(writing); EXPECT_FALSE(writing->ready());
    tasks.executeAll(); ASSERT_TRUE(writing->take());
    auto loading = (*store)->beginLoad({4}); ASSERT_TRUE(loading);
    ASSERT_TRUE(scope.requestCancellation());
    EXPECT_FALSE(scope.cancelAndJoinFor(Core::Duration{0}));
    tasks.executeAll(); // Accepted module IO must reach terminal state after cancellation.
    ASSERT_TRUE(scope.cancelAndJoinFor(Core::Duration{0}));
    auto restored = loading->take(); ASSERT_TRUE(restored);
    EXPECT_EQ(restored->payload, (std::vector<std::byte>(payload.begin(), payload.end())));
    EXPECT_FALSE((*store)->beginLoad({4}));
    EXPECT_FALSE((*store)->isBusy());
    ASSERT_TRUE(stack->unload(1));
    auto trimmed = stack->trim(0); ASSERT_TRUE(trimmed);
    EXPECT_EQ(trimmed->afterBytes, 0U);
}

TEST(CoreGameplayIntegration, FailedBundleDoesNotBlockIndependentScene)
{
    const auto package = TestSupport::writeTextureMaterialPackage("tina_core_scene_failure", false);
    auto cleanup = Core::makeScopeExit([&]() noexcept { TestSupport::removePackage(package); });
    std::pmr::unsynchronized_pool_resource memory;
    auto system = AssetSystem::Create({.memoryResource = &memory,
        .batch = {.file = {.memoryResource = &memory}, .memoryResource = &memory}});
    ASSERT_TRUE(system);
    ASSERT_TRUE(system->openAndBindCatalog(TestSupport::toUtf8(package.root),
        {.objectValidation = CatalogObjectValidation::OnDemand}));
    auto stack = Runtime::SceneStack::Create(*system); ASSERT_TRUE(stack);
    const auto populate = [](Scene::World&, AssetSystem&) { return Core::success(); };
    ASSERT_TRUE(stack->begin(1, Runtime::SceneLoadMode::Replace, std::array{package.materialId}, populate));
    ASSERT_TRUE(stack->begin(2, Runtime::SceneLoadMode::Persistent, std::array{package.textureId}, populate));
    for (int i = 0; i < 8; ++i) ASSERT_TRUE(stack->pump(8));
    EXPECT_EQ(stack->loadStatus(1)->phase, Runtime::SceneLoadPhase::Failed);
    ASSERT_EQ(stack->loadStatus(2)->phase, Runtime::SceneLoadPhase::Ready);
    ASSERT_TRUE(stack->commit(2));
    EXPECT_NE(stack->world(2), nullptr);
    EXPECT_FALSE(stack->commit(1));
    ASSERT_TRUE(stack->unload(1)); ASSERT_TRUE(stack->unload(2));
    auto trimmed = stack->trim(0); ASSERT_TRUE(trimmed); EXPECT_EQ(trimmed->afterBytes, 0U);
}
} }
