// Isolated installed-SDK consumer. Allocation replacement belongs only to this
// executable, so fault injection never changes a game, the SDK, or another test.
#include <tina/asset_format/World2DSnapshot.hpp>
#include <tina/core/BuildInfo.hpp>
#include <tina/core/io/WriteFile.hpp>
#include <tina/core/text/JsonWriter.hpp>
#include <tina/scene/World.hpp>
#include <tina/scene/World2DSnapshot.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory_resource>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#if defined(_MSC_VER)
#include <crtdbg.h>
#endif
#endif

namespace AllocationProbe {
using Tina::Core::usize;
using Tina::Core::uintptr;

// MSVC iterator-debug proxies allocate inside noexcept STL constructors. Do not
// inject there. The size exclusion also applies to any payload of that size and
// is reported explicitly. These blocks still participate in leak accounting.
#if defined(_MSC_VER) && _ITERATOR_DEBUG_LEVEL != 0
constexpr usize ExcludedAllocationSize = sizeof(std::_Container_proxy);
#else
constexpr usize ExcludedAllocationSize = 0;
#endif

struct State final {
    const Tina::Scene::World* world = nullptr;
    usize failAt = 0, attempts = 0, failedBytes = 0, failedEntityCount = 0;
    usize liveBlocks = 0, liveBytes = 0, peakBytes = 0;
    usize excludedAllocations = 0;
    bool injected = false, idsOverflowed = false;
    std::array<Tina::Scene::EntityId, 128> idsAtFailure{};
    usize idCount = 0;
};
thread_local State* current = nullptr;

struct Header final {
    void* raw;
    State* state;
    usize bytes;
};

void* allocate(usize bytes, usize alignment)
{
    State* const state = current;
    const bool excluded = state != nullptr && ExcludedAllocationSize != 0 && bytes == ExcludedAllocationSize;
    if (excluded) ++state->excludedAllocations;
    if (state != nullptr && !excluded && ++state->attempts == state->failAt)
    {
        state->injected = true;
        state->failedBytes = bytes;
        const auto ids = state->world->liveEntities();
        state->failedEntityCount = ids.size();
        state->idsOverflowed = ids.size() > state->idsAtFailure.size();
        state->idCount = std::min(ids.size(), state->idsAtFailure.size());
        std::copy_n(ids.begin(), state->idCount, state->idsAtFailure.begin());
        // Fail just once. Error construction and rollback can then allocate.
        throw std::bad_alloc{};
    }
    alignment = std::max(alignment, alignof(Header));
    const usize payload = std::max(bytes, usize{1});
    if (payload > std::numeric_limits<usize>::max() - sizeof(Header) - (alignment - 1))
        throw std::bad_alloc{};
    void* raw = nullptr;
    while ((raw = std::malloc(payload + sizeof(Header) + alignment - 1)) == nullptr)
    {
        const auto handler = std::get_new_handler();
        if (handler == nullptr) throw std::bad_alloc{};
        handler();
    }
    const auto start = reinterpret_cast<uintptr>(raw) + sizeof(Header);
    const auto address = (start + alignment - 1) & ~(static_cast<uintptr>(alignment) - 1);
    auto* const header = ::new (reinterpret_cast<void*>(address - sizeof(Header))) Header{raw, state, bytes};
    if (state != nullptr)
    {
        ++state->liveBlocks;
        state->liveBytes += header->bytes;
        state->peakBytes = std::max(state->peakBytes, state->liveBytes);
    }
    return reinterpret_cast<void*>(address);
}

void release(void* pointer) noexcept
{
    if (pointer == nullptr) return;
    auto* const header = reinterpret_cast<Header*>(reinterpret_cast<uintptr>(pointer) - sizeof(Header));
    if (header->state != nullptr)
    {
        --header->state->liveBlocks;
        header->state->liveBytes -= header->bytes;
    }
    std::free(header->raw);
}

class Window final {
public:
    explicit Window(State& state) noexcept { current = &state; }
    ~Window() { current = nullptr; }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
};

// Route the public World allocator and file-buffer default PMR through exactly
// the same counter as ordinary STL allocations in the linked static archive.
class Resource final : public std::pmr::memory_resource {
    void* do_allocate(usize bytes, usize alignment) override { return AllocationProbe::allocate(bytes, alignment); }
    void do_deallocate(void* pointer, usize, usize) override { AllocationProbe::release(pointer); }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};
class DefaultResource final {
public:
    explicit DefaultResource(Resource& resource) : previous_(std::pmr::set_default_resource(&resource)) {}
    ~DefaultResource() { std::pmr::set_default_resource(previous_); }
    DefaultResource(const DefaultResource&) = delete;
    DefaultResource& operator=(const DefaultResource&) = delete;
private:
    std::pmr::memory_resource* previous_;
};
} // namespace AllocationProbe

void* operator new(Tina::Core::usize bytes) { return AllocationProbe::allocate(bytes, alignof(std::max_align_t)); }
void* operator new[](Tina::Core::usize bytes) { return ::operator new(bytes); }
void* operator new(Tina::Core::usize bytes, std::align_val_t alignment)
{ return AllocationProbe::allocate(bytes, static_cast<Tina::Core::usize>(alignment)); }
void* operator new[](Tina::Core::usize bytes, std::align_val_t alignment) { return ::operator new(bytes, alignment); }
void* operator new(Tina::Core::usize bytes, const std::nothrow_t&) noexcept
{ try { return ::operator new(bytes); } catch (...) { return nullptr; } }
void* operator new[](Tina::Core::usize bytes, const std::nothrow_t& tag) noexcept { return ::operator new(bytes, tag); }
void* operator new(Tina::Core::usize bytes, std::align_val_t alignment, const std::nothrow_t&) noexcept
{ try { return ::operator new(bytes, alignment); } catch (...) { return nullptr; } }
void* operator new[](Tina::Core::usize bytes, std::align_val_t alignment, const std::nothrow_t& tag) noexcept
{ return ::operator new(bytes, alignment, tag); }
void operator delete(void* pointer) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer) noexcept { AllocationProbe::release(pointer); }
void operator delete(void* pointer, Tina::Core::usize) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer, Tina::Core::usize) noexcept { AllocationProbe::release(pointer); }
void operator delete(void* pointer, std::align_val_t) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer, std::align_val_t) noexcept { AllocationProbe::release(pointer); }
void operator delete(void* pointer, Tina::Core::usize, std::align_val_t) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer, Tina::Core::usize, std::align_val_t) noexcept { AllocationProbe::release(pointer); }
void operator delete(void* pointer, const std::nothrow_t&) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer, const std::nothrow_t&) noexcept { AllocationProbe::release(pointer); }
void operator delete(void* pointer, std::align_val_t, const std::nothrow_t&) noexcept { AllocationProbe::release(pointer); }
void operator delete[](void* pointer, std::align_val_t, const std::nothrow_t&) noexcept { AllocationProbe::release(pointer); }

namespace {
using namespace Tina;
using Core::usize;
using Core::u32;
using Scene::EntityId;
// Stay below MSVC's large-allocation alignment threshold so the exact gameplay
// buffer request is distinguishable from container alignment overhead.
constexpr usize AuthoredCount = 70, ExistingCount = 3, GameplaySize = 3071;
constexpr std::string_view SharedName = "duplicate-authored-name-long-enough-to-allocate";

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error{message};
}
template <class T> T take(Core::Result<T> result)
{
    if (!result) throw std::runtime_error{result.error().message};
    return std::move(*result);
}
void check(Core::Status status)
{
    if (!status) throw std::runtime_error{status.error().message};
}

struct Fixture final {
    std::vector<AssetFormat::World2DEntityDesc> entities;
    std::vector<AssetFormat::World2DEntityDesc> prefab;
    std::array<std::byte, GameplaySize> gameplay{};
    Core::AssetId prefabId = *Core::AssetId::parseCanonical("10000000000000000000000000000001");
    std::string path;
    bool expanded;

    Fixture(const std::filesystem::path& directory, bool expand) : expanded(expand)
    {
        for (usize i = 0; i < gameplay.size(); ++i) gameplay[i] = static_cast<std::byte>((i * 37) & 255);
        for (u32 i = 0; i < AuthoredCount; ++i)
            entities.push_back({.stableEntityId = (i + 1) * 10, .parentStableEntityId = i == 0 ? 0U : 10U,
                .name = i < 2 ? std::string{SharedName} : "authored-node-with-a-non-SSO-name-" + std::to_string(i),
                .positionX = static_cast<float>(i) * 0.25F});
        entities[1].nodeKind = AssetFormat::World2DNodeKind::Marker2D;
        entities[2].nodeKind = AssetFormat::World2DNodeKind::Camera2D;
        entities[2].camera = AssetFormat::World2DCameraDesc{};
        if (expanded)
        {
            entities.back().nodeKind = AssetFormat::World2DNodeKind::PrefabInstance2D;
            entities.back().resource = AssetFormat::World2DResourceNodeDesc{.assetId = prefabId};
            prefab = {
                {.stableEntityId = 1, .name = "prefab-root", .positionX = 7.0F},
                {.stableEntityId = 2, .parentStableEntityId = 1,
                 .nodeKind = AssetFormat::World2DNodeKind::Marker2D, .name = "prefab-child"},
                {.stableEntityId = 3, .parentStableEntityId = 2, .name = "prefab-grandchild"}};
        }
        auto bytes = take(AssetFormat::writeWorld2DSnapshotBytes({.entities = entities,
            .gameplaySchema = 900, .gameplayVersion = 2, .gameplayBytes = gameplay}));
        path = (directory / (expanded ? "prefab.tworld" : "plain.tworld")).string();
        check(Core::writeFile(path, bytes));
    }

    Scene::World2DSnapshotAssetResolver resolver() const
    {
        Scene::World2DSnapshotAssetResolver assets;
        assets.resolvePrefab2D = [this](Core::AssetId id)
            -> Core::Result<std::vector<AssetFormat::World2DEntityDesc>> {
            if (id != prefabId) return Core::failure(Core::CoreErrorCode::NotFound, "unexpected prefab");
            return prefab;
        };
        return assets;
    }
    usize newCount() const { return entities.size() + prefab.size(); }
};

struct Existing final {
    std::array<EntityId, ExistingCount> ids{};
    EntityId stale{};
    std::array<Scene::EntityMetadata, ExistingCount> metadata{};
    std::array<Scene::LocalTransform, ExistingCount> local{};
    std::array<Scene::WorldTransform, ExistingCount> published{};
    std::array<const Scene::EntityMetadata*, ExistingCount> metadataAddresses{};
    std::array<const Scene::LocalTransform*, ExistingCount> localAddresses{};
    std::array<const Scene::WorldTransform*, ExistingCount> publishedAddresses{};
    const Scene::Camera2D* cameraAddress = nullptr;
    Scene::Camera2D camera{};
    std::vector<std::byte> snapshot;

    Scene::World2DSnapshotCaptureConfig capture() const
    {
        return {.stableEntityId = [this](EntityId id) -> u32 {
            for (usize i = 0; i < ids.size(); ++i)
                if (id == ids[i]) return static_cast<u32>(101 + i);
            return 0;
        }};
    }
    explicit Existing(Scene::World& world)
    {
        for (usize i = 0; i < ids.size(); ++i)
        {
            ids[i] = take(world.createEntity({.position = {2.0F + static_cast<float>(i), -3.5F, 0.0F}}));
            check(world.setMetadata(ids[i], {.name = i == 0 ? "existing-root" : "existing-child",
                .tag = static_cast<u32>(41 + i), .layer = 7, .group = 99}));
            if (i != 0) check(world.setParent(ids[i], ids[i - 1], Scene::ReparentMode::KeepLocal));
        }
        check(world.setMarker2D(ids[1]));
        check(world.setCamera2D(ids[2], {.projection = Render::FixedWorldHeight2D{23.5F}}));
        stale = take(world.createEntity());
        check(world.destroySubtree(stale));
        check(world.updateWorldTransforms());
        for (usize i = 0; i < ids.size(); ++i)
        {
            metadataAddresses[i] = world.metadata(ids[i]); metadata[i] = *metadataAddresses[i];
            localAddresses[i] = world.localTransform(ids[i]); local[i] = *localAddresses[i];
            publishedAddresses[i] = world.worldTransform(ids[i]); published[i] = *publishedAddresses[i];
        }
        cameraAddress = world.camera2D(ids[2]); camera = *cameraAddress;
        snapshot = take(Scene::captureWorld2DSnapshotBytes(world, capture()));
    }
    bool owns(EntityId id) const { return std::ranges::find(ids, id) != ids.end(); }
    void verify(const Scene::World& world, bool exclusive) const
    {
        if (exclusive) require(world.entityCount() == ids.size(), "new entities survived rollback");
        require(!world.contains(stale), "old stale identity became live");
        for (usize i = 0; i < ids.size(); ++i)
        {
            require(world.contains(ids[i]), "existing identity was destroyed");
            require(world.metadata(ids[i]) == metadataAddresses[i] && *metadataAddresses[i] == metadata[i],
                    "existing metadata or its address changed");
            require(world.localTransform(ids[i]) == localAddresses[i] && *localAddresses[i] == local[i],
                    "existing local transform or its address changed");
            require(world.worldTransform(ids[i]) == publishedAddresses[i] && *publishedAddresses[i] == published[i],
                    "existing world transform or its address changed");
            require(world.parent(ids[i]) == (i == 0 ? EntityId{} : ids[i - 1]), "existing parent changed");
        }
        require(world.marker2D(ids[1]) != nullptr, "existing marker was cleared");
        require(world.camera2D(ids[2]) == cameraAddress && *cameraAddress == camera, "existing camera changed");
        if (exclusive) require(take(Scene::captureWorld2DSnapshotBytes(world, capture())) == snapshot,
                               "existing serialized values changed");
    }
};

void verifyLoaded(Scene::World& world, const Fixture& fixture, const Scene::World2DSceneLoadResult& loaded)
{
    require(world.entityCount() == ExistingCount + fixture.newCount(), "loaded entity count mismatch");
    require(loaded.bindings.size() == AuthoredCount && loaded.index.entityCount() == AuthoredCount,
            "loaded index or binding count mismatch");
    require(loaded.gameplaySchema == 900 && loaded.gameplayVersion == 2 &&
            std::ranges::equal(loaded.gameplayBytes, fixture.gameplay), "gameplay bytes were not copied intact");
    const auto root = loaded.index.entityForStableId(10);
    require(loaded.index.entityForName(SharedName) == root && loaded.index.entityCountForName(SharedName) == 2,
            "duplicate authored name lookup mismatch");
    for (const auto& binding : loaded.bindings)
    {
        require(world.contains(binding.entity), "loaded binding points to a dead entity");
        require(loaded.index.stableIdForEntity(binding.entity) == binding.stableEntityId, "index identity mismatch");
        require(world.parent(binding.entity) == (binding.stableEntityId == 10 ? EntityId{} : root),
                "loaded parent mismatch");
    }
    if (fixture.expanded)
    {
        const auto instance = loaded.index.entityForStableId(static_cast<u32>(AuthoredCount * 10));
        usize descendants = 0;
        for (const auto id : world.liveEntities())
            if (id != instance)
                for (auto parent = world.parent(id); parent; parent = world.parent(parent))
                    if (parent == instance) { ++descendants; break; }
        require(descendants == fixture.prefab.size(), "prefab descendants missing");
    }
}

void unload(Scene::World& world, const Scene::World2DSceneLoadResult& loaded)
{
    for (auto it = loaded.bindings.rbegin(); it != loaded.bindings.rend(); ++it)
        if (world.contains(it->entity)) check(world.destroySubtree(it->entity));
    check(world.updateWorldTransforms());
}

struct Trial final {
    usize attempts = 0, failedBytes = 0, liveAtFailure = 0, peakBytes = 0, removedIds = 0;
    usize excludedAllocations = 0;
    bool indexFailure = false, gameplayFailure = false;
};

Trial runTrial(const Fixture& fixture, usize reserve, usize failAt, std::ostream& log)
{
    AllocationProbe::State state{.failAt = failAt};
    Trial trial;
    {
        AllocationProbe::Resource resource;
        AllocationProbe::DefaultResource defaultResource(resource);
        auto world = take(Scene::World::Create({.initialEntityReserve = reserve}, resource));
        Existing existing(world);
        const auto assets = fixture.resolver();
        state.world = &world;
        auto loaded = [&] {
            AllocationProbe::Window window(state);
            return Scene::loadWorld2DSceneFromFile(world, fixture.path, assets);
        }();
        trial.attempts = state.attempts; trial.failedBytes = state.failedBytes;
        trial.liveAtFailure = state.failedEntityCount; trial.peakBytes = state.peakBytes;
        trial.excludedAllocations = state.excludedAllocations;
        require(!state.idsOverflowed, "failure identity observation overflowed");
        if (failAt == 0)
        {
            if (!loaded) throw std::runtime_error{"baseline load failed " + loaded.error().message};
            verifyLoaded(world, fixture, *loaded);
            existing.verify(world, false);
            unload(world, *loaded);
            existing.verify(world, true);
        }
        else
        {
            require(state.injected, "requested allocation failure was not reached");
            require(!loaded, "injected allocation failure was accepted as success");
            existing.verify(world, true);
            trial.indexFailure = loaded.error().message == "World2D scene index allocation failed";
            trial.gameplayFailure = state.failedBytes == GameplaySize &&
                state.failedEntityCount == ExistingCount + fixture.newCount() &&
                loaded.error().message == "World2D scene load allocation failed";
            if (trial.indexFailure || trial.gameplayFailure)
                require(loaded.error().code == Core::CoreErrorCode::OutOfMemory, "late OOM error was lost");
            for (usize i = 0; i < state.idCount; ++i)
                if (!existing.owns(state.idsAtFailure[i]))
                {
                    require(!world.contains(state.idsAtFailure[i]), "failed load identity survived");
                    ++trial.removedIds;
                }
            auto retry = take(Scene::loadWorld2DSceneFromFile(world, fixture.path, assets));
            verifyLoaded(world, fixture, retry);
            existing.verify(world, false);
            for (usize i = 0; i < state.idCount; ++i)
                if (!existing.owns(state.idsAtFailure[i]))
                    require(!world.contains(state.idsAtFailure[i]), "retry revived a failed load identity");
            unload(world, retry);
            existing.verify(world, true);
            Core::JsonWriter json(log);
            json.beginObject(); json.member("prefab", fixture.expanded); json.member("reserve", reserve);
            json.member("failAt", failAt); json.member("failedBytes", trial.failedBytes);
            json.member("liveAtFailure", trial.liveAtFailure); json.member("removedIds", trial.removedIds);
            json.member("errorDomain", static_cast<u32>(loaded.error().code.domain));
            json.member("errorCode", loaded.error().code.value); json.member("message", loaded.error().message);
            json.member("indexFailure", trial.indexFailure); json.member("gameplayFailure", trial.gameplayFailure);
            json.endObject(); log << '\n';
            require(!json.failed() && log.good(), "failed to write trial report");
        }
    }
    // The World may retain prepared capacity after failure. All allocations made
    // in the instrumented call must be gone once its owners have been destroyed.
    require(state.liveBlocks == 0 && state.liveBytes == 0, "instrumented allocation leak after owner destruction");
    return trial;
}

int run(int argc, char** argv)
{
    require(argc == 2, "usage: tina_sdk_scene_load_rollback_probe <new-output-directory>");
    const auto& build = Core::buildInfo();
    require(build.version == TINA_EXPECTED_SDK_VERSION && build.buildId == TINA_EXPECTED_SDK_BUILD_ID,
            "linked SDK identity differs from the configured package");
    const std::filesystem::path output(argv[1]);
    require(std::filesystem::create_directory(output), "output directory must be new and have an existing parent");
    std::ofstream trials(output / "trials.jsonl", std::ios::binary);
    require(trials.good(), "cannot create trial report");
    usize failures = 0, indexFailures = 0, gameplayFailures = 0, afterCreation = 0, peakBytes = 0;
    std::ofstream summary(output / "summary.json", std::ios::binary);
    Core::JsonWriter json(summary);
    json.beginObject(); json.member("sdkVersion", build.version); json.member("sdkBuildId", build.buildId);
    json.member("sdkConfiguration", build.configuration); json.member("compiler", build.compiler);
    json.member("compilerVersion", build.compilerVersion); json.beginArrayMember("cases");
    for (const bool expanded : {false, true})
    {
        const Fixture fixture(output, expanded);
        for (const usize reserve : {usize{0}, usize{128}})
        {
            const Trial baseline = runTrial(fixture, reserve, 0, trials);
            require(baseline.attempts != 0 && baseline.attempts < 4096, "unexpected allocation count");
            usize caseIndexFailures = 0, caseGameplayFailures = 0, caseAfterCreation = 0;
            for (usize failAt = 1; failAt <= baseline.attempts; ++failAt)
            {
                Trial trial;
                try { trial = runTrial(fixture, reserve, failAt, trials); }
                catch (...) {
                    std::cerr << "prefab=" << expanded << " reserve=" << reserve << " failAt=" << failAt << '\n';
                    throw;
                }
                ++failures;
                caseIndexFailures += trial.indexFailure; caseGameplayFailures += trial.gameplayFailure;
                caseAfterCreation += trial.liveAtFailure > ExistingCount;
                peakBytes = std::max(peakBytes, trial.peakBytes);
            }
            require(caseIndexFailures != 0, "no index failure was observed");
            require(caseGameplayFailures == 1, "gameplay-copy allocation was not independently observed");
            require(caseAfterCreation >= caseIndexFailures + caseGameplayFailures,
                    "late failures were not observed after entity creation");
            if (expanded) require(caseAfterCreation > caseIndexFailures + caseGameplayFailures,
                                  "no prefab expansion allocation failure was observed");
            indexFailures += caseIndexFailures; gameplayFailures += caseGameplayFailures; afterCreation += caseAfterCreation;
            json.beginObjectElement(); json.member("prefab", expanded); json.member("initialReserve", reserve);
            json.member("authoredEntities", AuthoredCount); json.member("prefabEntities", fixture.prefab.size());
            json.member("allocations", baseline.attempts); json.member("indexFailures", caseIndexFailures);
            json.member("excludedAllocations", baseline.excludedAllocations);
            json.member("gameplayFailures", caseGameplayFailures); json.member("afterCreationFailures", caseAfterCreation);
            json.endObject();
        }
    }
    json.endArray(); json.member("failures", failures); json.member("indexFailures", indexFailures);
    json.member("gameplayFailures", gameplayFailures); json.member("afterCreationFailures", afterCreation);
    json.member("successfulRetries", failures); json.member("peakInstrumentedBytes", peakBytes);
    json.member("excludedAllocationSize", AllocationProbe::ExcludedAllocationSize);
    json.member("remainingInstrumentedBlocks", usize{0}); json.member("remainingInstrumentedBytes", usize{0});
    json.member("status", "ok"); json.endObject();
    summary << '\n'; summary.close(); trials.close();
    require(!json.failed() && summary.good() && trials.good(), "incomplete evidence output");
    std::cout << "scene_load_rollback=ok configuration=" << build.configuration << " failures=" << failures
              << " index=" << indexFailures << " gameplay=" << gameplayFailures << '\n';
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
#if defined(_WIN32)
    const auto mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetErrorMode(mode | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#if defined(_MSC_VER)
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(_WRITE_ABORT_MSG, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
#endif
#endif
    std::set_terminate([] {
        const auto* state = AllocationProbe::current;
        AllocationProbe::current = nullptr;
        if (state != nullptr)
            std::fprintf(stderr, "terminate failAt=%zu attempts=%zu failedBytes=%zu liveEntities=%zu\n",
                         state->failAt, state->attempts, state->failedBytes, state->failedEntityCount);
        if (const auto error = std::current_exception()) {
            try { std::rethrow_exception(error); }
            catch (const std::exception& exception) { std::fprintf(stderr, "exception %s\n", exception.what()); }
            catch (...) { std::fputs("unknown exception\n", stderr); }
        }
        std::_Exit(3);
    });
    try { return run(argc, argv); }
    catch (const std::exception& error)
    {
        AllocationProbe::current = nullptr;
        std::cerr << "scene_load_rollback=failed " << error.what() << '\n';
        return 1;
    }
    catch (...)
    {
        AllocationProbe::current = nullptr;
        std::cerr << "scene_load_rollback=failed unknown exception\n";
        return 1;
    }
}
