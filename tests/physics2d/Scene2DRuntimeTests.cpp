#include <tina/gameplay2d/Scene2DRuntime.hpp>

#include <tina/asset/CatalogCook.hpp>
#include <tina/asset/GridCollision.hpp>
#include <tina/audio/AudioErrors.hpp>
#include <tina/render/FramePin.hpp>
#include <tina/render/RenderFramePacket.hpp>
#include <tina/scene/SceneErrors.hpp>

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <memory_resource>
#include <new>
#include <string>
#include <system_error>
#include <utility>

namespace Tina::Gameplay2D {
namespace {

// Ids match the recipe below. Kept apart from the wrong-kind probe so a mismatch
// test cannot accidentally reference a real asset of the right kind.
constexpr Core::u8 TextureSeed = 0x11;
constexpr Core::u8 SpriteSeed = 0x12;
constexpr Core::u8 Fx2DSeed = 0x13;
constexpr Core::u8 NavigationSeed = 0x14;
constexpr Core::u8 AudioSeed = 0x15;
constexpr Core::u8 TilesetSeed = 0x16;
constexpr Core::u8 TileMapSeed = 0x17;

// Layer 10 is authored visible, layer 20 invisible. Both must stream -- a game
// queries the invisible one for collision -- but only the visible one may emit.
constexpr AssetFormat::TileMapLayerId VisualLayerId = 10;
constexpr AssetFormat::TileMapLayerId CollisionLayerId = 20;

[[nodiscard]] Core::AssetId assetId(Core::u8 seed)
{
    Core::AssetId::Bytes bytes{};
    bytes[0] = static_cast<std::byte>(seed);
    bytes[15] = static_cast<std::byte>(seed ^ 0xA5U);
    return *Core::AssetId::fromBytes(bytes);
}

[[nodiscard]] std::string idText(Core::u8 seed)
{
    const auto text = assetId(seed).canonicalText();
    return std::string{text.data(), text.size()};
}

// One Fx2D, one NavigationGrid2D and one AudioClip, which is enough to prove the
// build/lease/shutdown contract for three of the four kinds. TileMap needs a
// chunked multi-line fixture and is covered by its own suites; what matters here
// is that the runtime enforces ordering, which the commitReady guard asserts.
[[nodiscard]] std::string recipeText()
{
    std::string recipe;
    recipe += "texture2d " + idText(TextureSeed) + " 2 1 F08C28FF 28C8DCFF\n";
    recipe += "sprite " + idText(SpriteSeed) + " " + idText(TextureSeed) +
              " 0 0 0.5 1 0.5 0.5 1\n";
    recipe += "navigation2d " + idText(NavigationSeed) +
              " 2 2 0 0 1 0:1 0:1 1:1 0:1\n";
    recipe += "audioclip " + idText(AudioSeed) + " 48000 1 480 sine 880\n";
    // A real chunked TileMap: 4x2 cells at 1 m, so the cooker emits one 16-cell
    // chunk per layer. Without this fixture the TileMap path has no coverage at all.
    recipe += "tileset " + idText(TilesetSeed) + " " + idText(TextureSeed) + " 1 1\n";
    recipe += "tile 1 1 0 0 0.5 1\n";
    recipe += "tile 2 0 0.5 0 1 1\n";
    recipe += "tilemap " + idText(TileMapSeed) + " " + idText(TilesetSeed) + " 4 2 1.0\n";
    recipe += "tilelayer 10 1 visual\n";
    recipe += "row 1 1 2 2\n";
    recipe += "row 0 1 0 2\n";
    recipe += "endlayer\n";
    recipe += "tilelayer 20 0 collision\n";
    recipe += "row 1 1 1 1\n";
    recipe += "row 0 0 0 0\n";
    recipe += "endlayer\n";
    recipe += "endtilemap\n";
    recipe += "fx2d " + idText(Fx2DSeed) + " " + idText(SpriteSeed) +
              " 12 10 1414090305 4294967296 4.0 2.0 -0.55 -0.35 0.55 0.35 -0.02 -0.01"
              " 0.02 0.02 10 10 0.20 0.20 0.12 0.12 0.352941176,0.862745098,1,0.901960784,0,0,0,0 0.313725490,0.549019608,1,0.470588235,0,0,0,0 0.0 2 11 8 10"
              " 0.18 0.04 8589934592 0 0 1 1 0.274509804,0.901960784,0.705882353,0.823529412,0,0,0,0 1 8\n";
    return recipe;
}

// Minimal stand-in for the Sprite/Tileset registry a product owns. Extraction only
// needs a live FrameResourceRef; what device binding it names is the product's
// business, not the runtime's.
struct TestBindingResolver final {
    [[nodiscard]] Asset::AssetFrameResourceResolver resolver() noexcept
    {
        return Asset::AssetFrameResourceResolver{.userData = this, .resolve = &resolve};
    }

    [[nodiscard]] static Core::Result<Render::FrameResourceRef>
    resolve(void* userData, Asset::AssetHandle asset, Render::FrameResourceSink& sink) noexcept
    {
        auto& self = *static_cast<TestBindingResolver*>(userData);
        ++self.resolveCalls;
        Render::FramePin pin{Render::FramePinKind::Custom, self.bindingKey, nullptr, nullptr};
        static_cast<void>(asset);
        return sink.intern(
            Render::FrameResourceDescriptor{
                .kind = Render::FrameResourceKind::Texture2D,
                .deviceBindingKey = self.bindingKey,
            },
            std::move(pin));
    }

    Core::u32 bindingKey = 71U;
    Core::usize resolveCalls = 0;
};

class SealedMemoryResource final : public std::pmr::memory_resource {
  public:
    void seal() noexcept { m_sealed = true; }
  private:
    void* do_allocate(Core::usize bytes, Core::usize alignment) override
    {
        if (m_sealed) { throw std::bad_alloc{}; }
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }
    void do_deallocate(void* pointer, Core::usize bytes, Core::usize alignment) override
    {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }
    bool m_sealed = false;
};

class Scene2DRuntimeTest : public ::testing::Test {
  protected:
    void SetUp() override
    {
        catalogRoot_ = std::filesystem::temp_directory_path() / "tina_scene2d_runtime_test";
        std::error_code cleanup;
        std::filesystem::remove_all(catalogRoot_, cleanup);

        auto request = Asset::parseCatalogCookRecipe(recipeText(), catalogRoot_.string());
        ASSERT_TRUE(request.has_value()) << request.error().message;
        ASSERT_TRUE(Asset::cookAndPublishCatalogPackage(catalogRoot_.string(), *request))
            << "failed to publish the test catalog";

        auto system = Asset::AssetSystem::Create(Asset::AssetSystemConfig{
            .initialAssetReserve = 16,
            .memoryResource = &memory_,
            .batch =
                Asset::CookedAssetBatchLoadConfig{
                    .file = Asset::CookedAssetFileLoadConfig{.memoryResource = &memory_},
                    .memoryResource = &memory_,
                },
            .maxPendingRequests = 16,
            .defaultPumpBudget = 8,
        });
        ASSERT_TRUE(system.has_value()) << system.error().message;
        assets_.emplace(std::move(*system));
        ASSERT_TRUE(assets_->openAndBindCatalog(catalogRoot_.string()))
            << "failed to bind the test catalog";
        // Everything the runtime resolves must already be resident: it acquires
        // leases from handles, it does not trigger loads.
        // Chunks are deliberately absent: they are deferred dependencies the stream
        // requests itself, which is the behaviour the TileMap test exercises.
        for (const Core::u8 seed :
             {TextureSeed, SpriteSeed, Fx2DSeed, NavigationSeed, AudioSeed, TilesetSeed, TileMapSeed})
        {
            auto loaded = assets_->loadOne(assetId(seed));
            ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
        }
    }

    void TearDown() override
    {
        assets_.reset();
        std::error_code cleanup;
        std::filesystem::remove_all(catalogRoot_, cleanup);
    }

    [[nodiscard]] Scene::World makeWorld(Core::usize capacity = 16)
    {
        auto world = Scene::World::Create(Scene::WorldConfig{.initialEntityReserve = capacity});
        EXPECT_TRUE(world) << (world ? "" : world.error().message);
        return std::move(*world);
    }

    [[nodiscard]] Scene::EntityId addResourceNode(Scene::World& world, Core::u8 seed,
                                                 Scene::ResourceBindingKind2D kind,
                                                 bool active = true)
    {
        const Scene::EntityId entity = world.createEntity().value();
        EXPECT_TRUE(world.setResourceBinding2D(entity, Scene::ResourceBinding2D{
                                                          .assetId = assetId(seed),
                                                          .kind = kind,
                                                          .active = active,
                                                      }));
        return entity;
    }

    // Places the node so a transform-sensitive assertion can tell the authored
    // position apart from the payload's own origin.
    void setWorldPosition(Scene::World& world, Scene::EntityId entity, float x, float y)
    {
        Scene::LocalTransform transform{};
        transform.position = {x, y, 0.0F};
        EXPECT_TRUE(world.setLocalTransform(entity, transform));
    }

    [[nodiscard]] Audio::AudioEngine makeAudioEngine(Audio::AudioEngineConfig config = {})
    {
        auto engine = Audio::AudioEngine::Create(config, memory_);
        EXPECT_TRUE(engine.has_value()) << (engine ? "" : engine.error().message);
        return std::move(*engine);
    }

    [[nodiscard]] Physics2D::PhysicsWorld2D makePhysicsWorld()
    {
        auto world = Physics2D::PhysicsWorld2D::Create(Physics2D::PhysicsWorld2DConfig{
            .gravityMetersPerSecondSquared = {0.0F, -10.0F},
            .fixedDeltaSeconds = 1.0 / 60.0,
        });
        EXPECT_TRUE(world) << (world ? "" : world.error().message);
        return std::move(*world);
    }

    // A dynamic body with one box shape, which is the minimum that actually falls.
    [[nodiscard]] Scene::EntityId addFallingBody(Scene::World& world, float x, float y)
    {
        Scene::LocalTransform local{};
        local.position = {x, y, 0.0F};
        const Scene::EntityId body = world.createEntity(local).value();
        EXPECT_TRUE(world.setPhysicsBody2D(body, Scene::PhysicsBody2D{
                                                     .kind = Scene::PhysicsBodyKind2D::Rigid,
                                                 }));
        EXPECT_TRUE(world.setPhysicsShape2D(body, Scene::PhysicsShape2D{}));
        return body;
    }

    std::filesystem::path catalogRoot_{};
    std::pmr::unsynchronized_pool_resource memory_{};
    std::optional<Asset::AssetSystem> assets_{};
    TestBindingResolver binding_{};
};

TEST_F(Scene2DRuntimeTest, InstantiatesEachResourceKindAndReleasesOnShutdown)
{
    Scene::World world = makeWorld();
    const Scene::EntityId fx = addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter);
    const Scene::EntityId nav =
        addResourceNode(world, NavigationSeed, Scene::ResourceBindingKind2D::NavigationRegion);
    const Scene::EntityId audio =
        addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer);
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    // No AudioEngine composed, so audio nodes count as unresolved rather than
    // failing the whole scene.
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.stats().fxCount, 1U);
    EXPECT_EQ(runtime.stats().navigationCount, 1U);
    EXPECT_EQ(runtime.stats().audioCount, 0U);
    EXPECT_EQ(runtime.stats().unresolvedCount, 1U);

    // The authored grid is reachable so a game can path against it without
    // rebuilding it from the asset.
    EXPECT_NE(runtime.navigationGrid(nav), nullptr);
    EXPECT_EQ(runtime.navigationGrid(fx), nullptr);

    // Without an engine, playback is refused rather than silently doing nothing.
    auto voice = runtime.playAudio(audio);
    ASSERT_FALSE(voice);
    EXPECT_EQ(voice.error().code, Core::CoreErrorCode::Unsupported);

    ASSERT_TRUE(runtime.shutdown());
    EXPECT_EQ(runtime.stats().fxCount, 0U);
    EXPECT_EQ(runtime.navigationGrid(nav), nullptr);
    // Idempotent, so a product may call it on an unwound path.
    ASSERT_TRUE(runtime.shutdown());
}

// Rebuilding without shutdown would leak every lease the first build acquired.
TEST_F(Scene2DRuntimeTest, RebuildWithoutShutdownIsRefused)
{
    Scene::World world = makeWorld();
    static_cast<void>(addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter));
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    auto again = runtime.build(world, *assets_, nullptr, nullptr);
    ASSERT_FALSE(again);
    EXPECT_EQ(again.error().code, Core::CoreErrorCode::AlreadyExists);
    ASSERT_TRUE(runtime.shutdown());
}

// A stale or wrong-kind reference is the common case in a scene edited over time.
// It must not make the scene unloadable.
TEST_F(Scene2DRuntimeTest, WrongKindAndMissingAssetsCountAsUnresolved)
{
    Scene::World world = makeWorld();
    // A real asset, bound to a node that declares a different kind.
    static_cast<void>(addResourceNode(world, SpriteSeed, Scene::ResourceBindingKind2D::FxEmitter));
    // An id that is not in the catalog at all.
    static_cast<void>(addResourceNode(world, 0x7EU, Scene::ResourceBindingKind2D::NavigationRegion));
    const Scene::EntityId good =
        addResourceNode(world, NavigationSeed, Scene::ResourceBindingKind2D::NavigationRegion);
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.stats().unresolvedCount, 2U);
    EXPECT_EQ(runtime.stats().navigationCount, 1U);
    EXPECT_NE(runtime.navigationGrid(good), nullptr);
    ASSERT_TRUE(runtime.shutdown());
}

// active=false keeps the leases so toggling back is a bool flip, not a reload,
// but must not simulate.
TEST_F(Scene2DRuntimeTest, InactiveNodesInstantiateButDoNotSimulate)
{
    Scene::World world = makeWorld();
    static_cast<void>(
        addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter, false));
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.stats().fxCount, 1U);
    // fixedUpdate must skip it rather than fail.
    ASSERT_TRUE(runtime.fixedUpdate(Core::Duration{1.0 / 60.0}));
    ASSERT_TRUE(runtime.shutdown());
}

// The authored node transform has to place the emitter, or dragging an
// FxEmitter2D in the Editor changes nothing at runtime.
TEST_F(Scene2DRuntimeTest, FxParticlesSpawnAtTheAuthoredNodeTransform)
{
    Scene::World world = makeWorld();
    const Scene::EntityId origin =
        addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter);
    const Scene::EntityId moved =
        addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter);
    setWorldPosition(world, moved, 40.0F, -25.0F);
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.fxOrigin(origin).x, 0.0F);
    EXPECT_EQ(runtime.fxOrigin(moved).x, 40.0F);
    EXPECT_EQ(runtime.fxOrigin(moved).y, -25.0F);

    Scene::Fx2DInstance* atOrigin = runtime.fxInstance(origin);
    Scene::Fx2DInstance* atMoved = runtime.fxInstance(moved);
    ASSERT_NE(atOrigin, nullptr);
    ASSERT_NE(atMoved, nullptr);
    const auto first = atOrigin->particles.particles();
    const auto second = atMoved->particles.particles();
    ASSERT_FALSE(first.empty());
    ASSERT_EQ(first.size(), second.size());
    // Both emitters share a seed, so the only difference must be the node offset.
    for (Core::usize index = 0; index < first.size(); ++index)
    {
        EXPECT_FLOAT_EQ(second[index].position.x, first[index].position.x + 40.0F);
        EXPECT_FLOAT_EQ(second[index].position.y, first[index].position.y - 25.0F);
    }
    ASSERT_TRUE(runtime.shutdown());
}

// active==false must make a node unreachable, not merely unsimulated: a game that
// could still path against an authored-off region would be blocked by geometry the
// author switched off.
TEST_F(Scene2DRuntimeTest, InactiveNavigationAndAudioNodesAreNotReachable)
{
    Scene::World world = makeWorld();
    const Scene::EntityId nav = addResourceNode(
        world, NavigationSeed, Scene::ResourceBindingKind2D::NavigationRegion, false);
    const Scene::EntityId audio =
        addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer, false);
    const Scene::EntityId fx =
        addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter, false);
    ASSERT_TRUE(world.updateWorldTransforms());

    Audio::AudioEngine engine = makeAudioEngine();
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr));
    // Instantiated, so re-activating stays a bool flip rather than a load.
    EXPECT_EQ(runtime.stats().navigationCount, 1U);
    EXPECT_EQ(runtime.stats().audioCount, 1U);

    EXPECT_EQ(runtime.navigationGrid(nav), nullptr);
    EXPECT_EQ(runtime.fxInstance(fx), nullptr);
    auto voice = runtime.playAudio(audio);
    ASSERT_FALSE(voice);
    EXPECT_EQ(voice.error().code, Core::CoreErrorCode::InvalidArgument);

    ASSERT_TRUE(runtime.shutdown());
    engine.shutdown();
}

// AudioPcmClipView is non-owning, so a voice still playing when its clip lease is
// released reads freed memory. shutdown() must stop and pump first.
TEST_F(Scene2DRuntimeTest, ShutdownStopsVoicesBeforeReleasingClipLeases)
{
    Scene::World world = makeWorld();
    const Scene::EntityId audio =
        addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer);
    ASSERT_TRUE(world.updateWorldTransforms());

    Audio::AudioEngine engine = makeAudioEngine();
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr));
    EXPECT_EQ(runtime.stats().audioCount, 1U);

    auto voice = runtime.playAudio(audio);
    ASSERT_TRUE(voice) << voice.error().message;
    ASSERT_TRUE(engine.pumpCompletions());
    auto live = engine.isVoiceLive(*voice);
    ASSERT_TRUE(live);
    ASSERT_TRUE(*live) << "the voice must still be live for this test to prove anything";

    ASSERT_TRUE(runtime.shutdown());
    // Retired by shutdown, so nothing is reading the payload the lease just freed.
    auto afterShutdown = engine.isVoiceLive(*voice);
    ASSERT_TRUE(afterShutdown);
    EXPECT_FALSE(*afterShutdown);
    engine.shutdown();
}

// Long-running scenes must not accumulate finished one-shots until the tracking
// table fills up.
TEST_F(Scene2DRuntimeTest, VoiceTrackingGrowsAndFinishedVoicesAreReleased)
{
    Scene::World world = makeWorld();
    const Scene::EntityId audio =
        addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer);
    ASSERT_TRUE(world.updateWorldTransforms());

    Audio::AudioEngine engine = makeAudioEngine();
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr));

    auto first = runtime.playAudio(audio);
    ASSERT_TRUE(first) << first.error().message;
    // One authored audio node can have multiple overlapping one-shots. Tracking
    // follows accepted playback rather than imposing a second voice budget.
    auto second = runtime.playAudio(audio);
    ASSERT_TRUE(second);
    EXPECT_EQ(runtime.trackedVoiceCount(), 2U);

    // Once the engine retires it, the slot is reclaimed.
    ASSERT_TRUE(engine.enqueueStop(*first));
    ASSERT_TRUE(engine.pumpCompletions());
    ASSERT_TRUE(runtime.releaseFinishedVoices());
    EXPECT_EQ(runtime.trackedVoiceCount(), 1U);
    auto third = runtime.playAudio(audio);
    ASSERT_TRUE(third) << third.error().message;
    EXPECT_EQ(runtime.trackedVoiceCount(), 2U);

    ASSERT_TRUE(runtime.shutdown());
    engine.shutdown();
}

TEST_F(Scene2DRuntimeTest, RejectedStopKeepsTheStoppingOwnerAndLeasesUntilRetry)
{
    Scene::World world = makeWorld();
    const auto audio = addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer);
    ASSERT_TRUE(world.updateWorldTransforms());
    Audio::AudioEngine engine = makeAudioEngine({.commandCapacity = 1});
    const auto clipHandle = assets_->find(assetId(AudioSeed));
    ASSERT_TRUE(clipHandle);
    const auto previousLeaseCount = assets_->store().leaseCount(*clipHandle);
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr));
    auto voice = runtime.playAudio(audio);
    ASSERT_TRUE(voice);

    // Play occupies the only command slot; the first Stop is refused. The one
    // bounded pump makes progress but does not turn an unaccepted Stop into success.
    auto stopping = runtime.shutdown();
    EXPECT_FALSE(stopping);
    if (!stopping) { EXPECT_EQ(stopping.error().code, Audio::AudioErrorCode::CapacityExceeded); }
    EXPECT_EQ(runtime.state(), Scene2DRuntimeState::Stopping);
    EXPECT_EQ(runtime.trackedVoiceCount(), 1U);
    EXPECT_EQ(runtime.stats().audioCount, 1U);
    EXPECT_EQ(assets_->store().leaseCount(*clipHandle), previousLeaseCount + 1);
    EXPECT_FALSE(assets_->canMove());
    EXPECT_FALSE(runtime.playAudio(audio));
    EXPECT_FALSE(runtime.commitReady());
    EXPECT_FALSE(runtime.fixedUpdate(Core::Duration{1.0 / 60.0}));
    auto live = engine.isVoiceLive(*voice);
    ASSERT_TRUE(live);
    EXPECT_TRUE(*live);

    ASSERT_TRUE(runtime.shutdown());
    EXPECT_EQ(runtime.state(), Scene2DRuntimeState::Empty);
    EXPECT_EQ(runtime.trackedVoiceCount(), 0U);
    EXPECT_EQ(assets_->store().leaseCount(*clipHandle), previousLeaseCount);
    EXPECT_TRUE(assets_->canMove());
    live = engine.isVoiceLive(*voice);
    ASSERT_TRUE(live);
    EXPECT_FALSE(*live);
    engine.shutdown();
}

TEST_F(Scene2DRuntimeTest, VoiceTrackingAllocationFailureDoesNotPublishAnUntrackedPlay)
{
    Scene::World world = makeWorld();
    const auto audio = addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer);
    ASSERT_TRUE(world.updateWorldTransforms());
    Audio::AudioEngine engine = makeAudioEngine();
    SealedMemoryResource memory;
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr,
                              {.initialTileSpriteReserve = 0, .memoryResource = &memory}));
    ASSERT_TRUE(runtime.playAudio(audio));
    auto before = engine.stats();
    ASSERT_TRUE(before);
    memory.seal();
    auto rejected = runtime.playAudio(audio);
    ASSERT_FALSE(rejected);
    EXPECT_EQ(rejected.error().code, Core::CoreErrorCode::OutOfMemory);
    EXPECT_EQ(runtime.trackedVoiceCount(), 1U);
    auto after = engine.stats();
    ASSERT_TRUE(after);
    EXPECT_EQ(after->liveVoices, before->liveVoices);
    EXPECT_EQ(after->pendingCommands, before->pendingCommands);
    ASSERT_TRUE(runtime.shutdown());
    engine.shutdown();
}

// The whole point of this owner: a TileMap node has to survive the real
// updateDemand -> pump -> commitReady -> extract sequence. Before this test the path
// returned an error on the very first frame and nothing noticed.
TEST_F(Scene2DRuntimeTest, TileMapStreamsEveryLayerAndEmitsOnlyVisibleOnes)
{
    Scene::World world = makeWorld();
    const Scene::EntityId map =
        addResourceNode(world, TileMapSeed, Scene::ResourceBindingKind2D::TileMap);
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.stats().tileMapCount, 1U);
    // Both layers are driven; the map has no field to select one.
    EXPECT_EQ(runtime.stats().tileLayerCount, 2U);

    const Render::RenderCamera2D camera{
        .stableCameraKey = 1,
        .centerX = 2.0F,
        .centerY = 1.0F,
        .worldWidth = 8.0F,
        .worldHeight = 6.0F,
        .actualPixelsPerMeter = 16.0F,
    };

    // extract before commitReady would draw a stale or partial map, and that is
    // invisible on screen, so it must be reported.
    Render::RenderFramePacket earlyFrame{};
    ASSERT_TRUE(earlyFrame.beginFrame(1));
    auto earlyBuilder = Render::RenderSceneBuilder::Create(
        Render::RenderSceneCapacity{.spriteCapacity = 64}, memory_);
    ASSERT_TRUE(earlyBuilder.has_value());
    ASSERT_TRUE(earlyBuilder->beginFrame({}));
    auto earlyWriter = earlyBuilder->writer();
    auto tooEarly = runtime.extract(world, earlyWriter, earlyFrame.resourceSink(),
                                    binding_.resolver());
    ASSERT_FALSE(tooEarly);
    EXPECT_EQ(tooEarly.error().code, Core::CoreErrorCode::InvalidArgument);

    ASSERT_TRUE(runtime.updateDemand(camera));
    // The runtime deliberately does not pump: AssetSystem serves the whole game.
    ASSERT_TRUE(assets_->pump(16));
    ASSERT_TRUE(runtime.commitReady());
    // One chunk per layer at this map size, so residency proves both streamed.
    EXPECT_EQ(runtime.stats().residentTileChunks, 2U);

    Render::RenderFramePacket frame{};
    ASSERT_TRUE(frame.beginFrame(2));
    auto builder = Render::RenderSceneBuilder::Create(
        Render::RenderSceneCapacity{.spriteCapacity = 64}, memory_);
    ASSERT_TRUE(builder.has_value());
    ASSERT_TRUE(builder->beginFrame({}));
    auto writer = builder->writer();
    ASSERT_TRUE(writer.setCamera2D(Render::RenderCamera2DInput{
        .stableCameraKey = 1,
        .centerX = 2.0F,
        .centerY = 1.0F,
        .worldWidth = 8.0F,
        .worldHeight = 6.0F,
        .actualPixelsPerMeter = 16.0F,
    }));
    ASSERT_TRUE(runtime.extract(world, writer, frame.resourceSink(), binding_.resolver()));

    // Visual layer authors 6 non-empty cells, collision authors 4. Only the visible
    // one may emit, or the collision mask would be drawn over the map.
    EXPECT_EQ(runtime.stats().tileSpritesEmitted, 6U);
    auto view = builder->commit();
    ASSERT_TRUE(view.has_value()) << view.error().message;
    EXPECT_EQ(view->sprites2D().size(), 6U);

    ASSERT_TRUE(runtime.shutdown());
}

// A node authored inactive must not stream: its chunks would occupy residency that
// active maps need.
TEST_F(Scene2DRuntimeTest, InactiveTileMapDoesNotStreamOrEmit)
{
    Scene::World world = makeWorld();
    static_cast<void>(
        addResourceNode(world, TileMapSeed, Scene::ResourceBindingKind2D::TileMap, false));
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    // Instantiated with its leases, so re-activating stays a bool flip.
    EXPECT_EQ(runtime.stats().tileMapCount, 1U);
    EXPECT_EQ(runtime.stats().tileLayerCount, 2U);

    ASSERT_TRUE(runtime.updateDemand(Render::RenderCamera2D{
        .stableCameraKey = 1,
        .centerX = 2.0F,
        .centerY = 1.0F,
        .worldWidth = 8.0F,
        .worldHeight = 6.0F,
        .actualPixelsPerMeter = 16.0F,
    }));
    ASSERT_TRUE(assets_->pump(16));
    ASSERT_TRUE(runtime.commitReady());
    EXPECT_EQ(runtime.stats().residentTileChunks, 0U);
    EXPECT_EQ(runtime.stats().tileSpritesEmitted, 0U);
    ASSERT_TRUE(runtime.shutdown());
}

// The five real TileMap consumers all take `const TileMapInstance&` and none can be
// reimplemented inside the runtime, so hiding the instance made the API unusable for
// any actual tilemap.
TEST_F(Scene2DRuntimeTest, ExposesTheResidentMapAndItsLayersToConsumers)
{
    Scene::World world = makeWorld();
    const Scene::EntityId map =
        addResourceNode(world, TileMapSeed, Scene::ResourceBindingKind2D::TileMap);
    const Scene::EntityId notAMap =
        addResourceNode(world, NavigationSeed, Scene::ResourceBindingKind2D::NavigationRegion);
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));

    const Asset::TileMapInstance* instance = runtime.tileMap(map);
    ASSERT_NE(instance, nullptr);
    EXPECT_EQ(runtime.tileMap(notAMap), nullptr);
    EXPECT_EQ(instance->widthCells(), 4U);
    EXPECT_EQ(instance->heightCells(), 2U);

    // Layer ids are authored in the asset, so a game has to read them rather than
    // hardcode them to know which layer carries collision.
    const auto layers = runtime.tileLayers(map);
    ASSERT_EQ(layers.size(), 2U);
    EXPECT_EQ(layers[0].layerId, VisualLayerId);
    EXPECT_TRUE(layers[0].visible);
    EXPECT_EQ(layers[1].layerId, CollisionLayerId);
    EXPECT_FALSE(layers[1].visible);
    EXPECT_TRUE(runtime.tileLayers(notAMap).empty());

    ASSERT_TRUE(runtime.updateDemand(Render::RenderCamera2D{
        .stableCameraKey = 1,
        .centerX = 2.0F,
        .centerY = 1.0F,
        .worldWidth = 8.0F,
        .worldHeight = 6.0F,
        .actualPixelsPerMeter = 16.0F,
    }));
    ASSERT_TRUE(assets_->pump(16));
    ASSERT_TRUE(runtime.commitReady());

    // The borrowing adapter that motivated the accessor: it holds the reference for
    // its whole life, which is why the runtime is immovable.
    const Asset::TileMapGridCollision collision{*instance, CollisionLayerId};
    EXPECT_EQ(collision.widthCells(), 4U);
    std::pmr::vector<Asset::TileMapSolidHit> hits{&memory_};
    auto found = collision.querySolidAabb(
        Asset::TileMapSolidQuery{.minX = 0.0F, .minY = 0.0F, .maxX = 4.0F, .maxY = 1.0F}, hits);
    ASSERT_TRUE(found.has_value()) << found.error().message;
    // The collision layer's bottom row is 4 solid cells.
    EXPECT_EQ(*found, 4U);

    ASSERT_TRUE(runtime.shutdown());
    EXPECT_EQ(runtime.tileMap(map), nullptr);
}

// ADR 0031 D5: the runtime drives the bridge, so step -> applyTo ->
// updateWorldTransforms is one guaranteed call instead of three the game must order.
TEST_F(Scene2DRuntimeTest, DrivesThePhysicsBridgeInTheCorrectOrder)
{
    Scene::World world = makeWorld();
    const Scene::EntityId body = addFallingBody(world, 0.0F, 10.0F);
    // A child proves updateWorldTransforms ran: its world position only tracks the
    // parent body if the hierarchy was republished after applyTo.
    Scene::LocalTransform childLocal{};
    childLocal.position = {1.0F, 0.0F, 0.0F};
    const Scene::EntityId child = world.createEntity(childLocal).value();
    ASSERT_TRUE(world.setParent(child, body, Scene::ReparentMode::KeepLocal));
    ASSERT_TRUE(world.updateWorldTransforms());

    Physics2D::PhysicsWorld2D physics = makePhysicsWorld();
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, &physics));
    ASSERT_NE(runtime.physicsBridge(), nullptr);
    EXPECT_EQ(runtime.physicsBridge()->stats().bodyCount, 1U);
    EXPECT_TRUE(runtime.physicsBridge()->bodyFor(body).hasValue());

    for (Core::u32 step = 0; step < 30U; ++step)
    {
        ASSERT_TRUE(runtime.fixedUpdatePhysics(world));
    }
    EXPECT_EQ(runtime.stats().physicsSteps, 30U);

    // Gravity is negative, so the body fell and the child came with it.
    const Scene::WorldTransform* bodyWorld = world.worldTransform(body);
    const Scene::WorldTransform* childWorld = world.worldTransform(child);
    ASSERT_NE(bodyWorld, nullptr);
    ASSERT_NE(childWorld, nullptr);
    EXPECT_LT(bodyWorld->position.y, 10.0F);
    EXPECT_FLOAT_EQ(childWorld->position.y, bodyWorld->position.y);
    EXPECT_FLOAT_EQ(childWorld->position.x, bodyWorld->position.x + 1.0F);

    // Must run before the physics world is destroyed.
    ASSERT_TRUE(runtime.shutdown());
    EXPECT_EQ(runtime.physicsBridge(), nullptr);
    ASSERT_TRUE(physics.shutdown());
}

TEST_F(Scene2DRuntimeTest, SharedSolverAdvancesExactlyOncePerTickForTwoScenes)
{
    auto firstWorld = makeWorld();
    auto secondWorld = makeWorld();
    const auto firstBody = addFallingBody(firstWorld, -2.0F, 10.0F);
    const auto secondBody = addFallingBody(secondWorld, 2.0F, 10.0F);
    ASSERT_TRUE(firstWorld.updateWorldTransforms());
    ASSERT_TRUE(secondWorld.updateWorldTransforms());
    auto physics = makePhysicsWorld();
    Scene2DRuntime first, second;
    ASSERT_TRUE(first.build(firstWorld, *assets_, nullptr, &physics));
    ASSERT_TRUE(second.build(secondWorld, *assets_, nullptr, &physics));
    using Participant = Scene2DRuntime::Participant;
    const std::array duplicated{Participant{first, firstWorld}, Participant{first, firstWorld}};
    EXPECT_FALSE(Scene2DRuntime::stepTogether(duplicated));
    EXPECT_EQ(physics.stats().completedStepCount, 0U);
    const std::array participants{Participant{first, firstWorld}, Participant{second, secondWorld}};
    for (int tick = 0; tick < 60; ++tick) ASSERT_TRUE(Scene2DRuntime::stepTogether(participants));
    EXPECT_EQ(physics.stats().completedStepCount, 60U);
    EXPECT_EQ(first.stats().physicsSteps, 60U);
    EXPECT_EQ(second.stats().physicsSteps, 60U);
    EXPECT_LT(firstWorld.worldTransform(firstBody)->position.y, 10.0F);
    EXPECT_LT(secondWorld.worldTransform(secondBody)->position.y, 10.0F);
    ASSERT_TRUE(first.shutdown());
    ASSERT_TRUE(second.shutdown());
    EXPECT_EQ(physics.stats().bodyCount, 0U);
    ASSERT_TRUE(physics.shutdown());
}

TEST_F(Scene2DRuntimeTest, SpriteUpdatesSurviveRemovingAnEarlierBindingAndReusingItsEntitySlot)
{
    auto world = makeWorld();
    const auto first = world.createEntity().value();
    const auto survivor = world.createEntity().value();
    const auto sprite = assets_->find(assetId(SpriteSeed));
    ASSERT_TRUE(sprite);
    const std::array frames{
        Scene::SpriteAnimationFrame2D{.sprite = {.sprite = *sprite}, .duration = Core::Duration{0.1}},
        Scene::SpriteAnimationFrame2D{.sprite = {.sprite = *sprite, .flipX = true}, .duration = Core::Duration{0.1}},
    };
    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr));
    for (const auto entity : {first, survivor}) {
        auto animator = Scene::SpriteAnimator2D::Create({.frames = frames});
        ASSERT_TRUE(animator);
        animator->play();
        ASSERT_TRUE(runtime.bindSpriteAnimator(world, entity, std::move(*animator)));
    }
    ASSERT_TRUE(runtime.fixedUpdate(world, Core::Duration{0.15}));
    ASSERT_NE(world.spriteRenderer2D(survivor), nullptr);
    EXPECT_TRUE(world.spriteRenderer2D(survivor)->flipX);
    ASSERT_TRUE(world.destroyEntity(first));
    ASSERT_TRUE(runtime.fixedUpdate(world, Core::Duration{0.01}));
    EXPECT_TRUE(world.spriteRenderer2D(survivor)->flipX);
    EXPECT_FALSE(runtime.advanceSpriteAnimator(world, first, Core::Duration{0.01}));
    const auto replacement = world.createEntity().value();
    EXPECT_EQ(replacement.index(), first.index());
    EXPECT_NE(replacement.generation(), first.generation());
    auto animator = Scene::SpriteAnimator2D::Create({.frames = frames});
    ASSERT_TRUE(animator);
    animator->play();
    ASSERT_TRUE(runtime.bindSpriteAnimator(world, replacement, std::move(*animator)));
    ASSERT_TRUE(runtime.fixedUpdate(world, Core::Duration{0.01}));
    ASSERT_NE(world.spriteRenderer2D(replacement), nullptr);
    EXPECT_FALSE(world.spriteRenderer2D(replacement)->flipX);
    EXPECT_TRUE(world.spriteRenderer2D(survivor)->flipX);
    ASSERT_TRUE(runtime.shutdown());
}

// A product with no authored physics, or one driving its own world, must not be
// forced to pass one -- and must not silently get a no-op step either.
TEST_F(Scene2DRuntimeTest, PhysicsStepIsUnsupportedWithoutAPhysicsWorld)
{
    Scene::World world = makeWorld();
    static_cast<void>(addFallingBody(world, 0.0F, 4.0F));
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr));
    EXPECT_EQ(runtime.physicsBridge(), nullptr);
    auto stepped = runtime.fixedUpdatePhysics(world);
    ASSERT_FALSE(stepped);
    EXPECT_EQ(stepped.error().code, Core::CoreErrorCode::Unsupported);
    EXPECT_EQ(runtime.stats().physicsSteps, 0U);
    ASSERT_TRUE(runtime.shutdown());
}

// A bridge failure has to unwind the resource leases acquired before it, or a failed
// build leaves a half-wired scene holding leases.
TEST_F(Scene2DRuntimeTest, PhysicsCapacityFailureRollsBackResourceLeases)
{
    Scene::World world = makeWorld();
    static_cast<void>(addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter));
    static_cast<void>(addFallingBody(world, 0.0F, 4.0F));
    static_cast<void>(addFallingBody(world, 2.0F, 4.0F));
    ASSERT_TRUE(world.updateWorldTransforms());

    Physics2D::PhysicsWorld2D physics = makePhysicsWorld();
    Scene2DRuntime runtime;
    auto overCapacity =
        runtime.build(world, *assets_, nullptr, &physics, {.physics = {.bodyCapacity = 1}});
    ASSERT_FALSE(overCapacity);
    EXPECT_EQ(overCapacity.error().code, Scene::SceneErrorCode::CapacityExceeded);
    // The Fx node was instantiated before the bridge failed; it must be gone.
    EXPECT_EQ(runtime.stats().fxCount, 0U);
    EXPECT_EQ(runtime.physicsBridge(), nullptr);

    // Reusable afterwards, which is what proves the rollback fully unwound.
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, &physics));
    EXPECT_EQ(runtime.stats().fxCount, 1U);
    EXPECT_EQ(runtime.physicsBridge()->stats().bodyCount, 2U);
    ASSERT_TRUE(runtime.shutdown());
    ASSERT_TRUE(physics.shutdown());
}

TEST_F(Scene2DRuntimeTest, AuthoredNodesAreNotLimitedByTheOldRuntimeCeilings)
{
    constexpr Core::usize nodeCount = 80;
    Scene::World world = makeWorld(nodeCount);
    for (Core::usize index = 0; index < nodeCount; ++index) {
        static_cast<void>(addResourceNode(world, Fx2DSeed, Scene::ResourceBindingKind2D::FxEmitter));
    }
    ASSERT_TRUE(world.updateWorldTransforms());

    Scene2DRuntime runtime;
    ASSERT_TRUE(runtime.build(world, *assets_, nullptr, nullptr, {.initialTileSpriteReserve = 0}));
    EXPECT_EQ(runtime.stats().fxCount, nodeCount);
    ASSERT_TRUE(runtime.shutdown());
}

TEST_F(Scene2DRuntimeTest, BuildAllocationFailureRollsBackLeasesAndRemainsReusable)
{
    Scene::World world = makeWorld();
    static_cast<void>(addResourceNode(world, AudioSeed, Scene::ResourceBindingKind2D::AudioPlayer));
    ASSERT_TRUE(world.updateWorldTransforms());
    Audio::AudioEngine engine = makeAudioEngine();
    const auto clip = assets_->find(assetId(AudioSeed));
    ASSERT_TRUE(clip);
    const auto previousLeaseCount = assets_->store().leaseCount(*clip);
    SealedMemoryResource memory;
    memory.seal();
    Scene2DRuntime runtime;
    auto failed = runtime.build(world, *assets_, &engine, nullptr, {.memoryResource = &memory});
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().code, Core::CoreErrorCode::OutOfMemory);
    EXPECT_EQ(runtime.state(), Scene2DRuntimeState::Empty);
    EXPECT_EQ(assets_->store().leaseCount(*clip), previousLeaseCount);
    EXPECT_TRUE(assets_->canMove());
    ASSERT_TRUE(runtime.build(world, *assets_, &engine, nullptr));
    ASSERT_TRUE(runtime.shutdown());
    engine.shutdown();
}

} // namespace
} // namespace Tina::Gameplay2D
