#pragma once

#include <tina/scene/PrefabInstantiate.hpp>
#include <tina/scene/World2DSnapshot.hpp>
#include <tina/core/base/ScopeExit.hpp>

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <new>
#include <vector>

namespace Tina::Scene {

// Game-owned, owner-thread storage. World may move; all operations check the
// registry identity. References stay valid through insertion of other entries.
template<class T>
class GameComponents final {
  public:
    explicit GameComponents(const World& world) noexcept : m_owner(world.owner()) {}
    GameComponents(const GameComponents&) = delete;
    GameComponents& operator=(const GameComponents&) = delete;

    template<class... Args>
    [[nodiscard]] Core::Result<T*> emplace(const World& world, EntityId entity, Args&&... args)
    try {
        if (auto status = writable(world); !status) return Core::failure(std::move(status.error()));
        if (!world.contains(entity)) return Core::failure(SceneErrorCode::InvalidEntity);
        const auto [it, inserted] = m_values.try_emplace(entity, std::forward<Args>(args)...);
        if (!inserted) return Core::failure(Core::CoreErrorCode::AlreadyExists);
        return &it->second;
    } catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
      catch (...) { return Core::failure(SceneErrorCode::ConstructionFailed); }

    [[nodiscard]] T* get(const World& world, EntityId entity) noexcept
    {
        if (!world.isOwnerThread() || world.owner() != m_owner || !world.contains(entity)) return nullptr;
        const auto it = m_values.find(entity);
        return it == m_values.end() ? nullptr : &it->second;
    }
    [[nodiscard]] Core::Status erase(const World& world, EntityId entity)
    {
        if (auto status = writable(world); !status) return status;
        if (!m_values.erase(entity)) return Core::failure(Core::CoreErrorCode::NotFound);
        return Core::success();
    }
    [[nodiscard]] Core::Status collect(const World& world)
    {
        if (auto status = writable(world); !status) return status;
        if (m_revision != world.entityRevision()) {
            std::erase_if(m_values, [&](const auto& item) { return !world.contains(item.first); });
            m_revision = world.entityRevision();
        }
        return Core::success();
    }
    // May destroy entities in the callback. Structural changes to this table
    // are rejected until the traversal ends. Dead components are collected then.
    template<class Visitor>
    [[nodiscard]] Core::Status each(const World& world, Visitor&& visit)
    try {
        if (auto status = collect(world); !status) return status;
        m_visiting = true;
        auto guard = Core::makeScopeExit([&]() noexcept { m_visiting = false; });
        for (auto& [id, value] : m_values) if (world.contains(id)) std::invoke(visit, id, value);
        m_visiting = false;
        return collect(world);
    } catch (...) { return Core::failure(Core::CoreErrorCode::Internal, "Component visitor threw"); }
    [[nodiscard]] usize size() const noexcept { return m_values.size(); }
  private:
    [[nodiscard]] Core::Status writable(const World& world) const
    {
        if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
        if (world.owner() != m_owner) return Core::failure(SceneErrorCode::WrongWorld);
        if (m_visiting) return Core::failure(SceneErrorCode::InvalidComponent, "Component traversal in progress");
        return Core::success();
    }
    std::map<EntityId, T> m_values;
    Core::GenerationOwnerToken m_owner;
    u64 m_revision = 0;
    bool m_visiting = false;
};

struct EntityChanges final {
    std::span<const EntityId> spawned;
    std::span<const EntityId> despawned;
};

// Poll at the structural commit point. Changes within one tick coalesce. The
// first poll reports all live entities. Spans expire on the next poll.
class EntityObserver final {
  public:
    [[nodiscard]] Core::Result<EntityChanges> poll(const World& world);
  private:
    Core::GenerationOwnerToken m_owner{};
    u64 m_revision = 0;
    std::vector<EntityId> m_live, m_next, m_added, m_removed;
};

// One pair of published transforms per live generation. Capture after the
// fixed step and reset on teleport or floating-origin changes.
class TransformHistory final {
  public:
    [[nodiscard]] Core::Status capture(const World& world);
    void reset() noexcept { m_frames.clear(); m_owner = {}; }
    [[nodiscard]] Core::Result<WorldTransform> sample(const World& world, EntityId id, float alpha) const;
  private:
    struct Frame final { EntityId entity{}; WorldTransform previous{}, current{}; };
    Core::GenerationOwnerToken m_owner{};
    std::vector<Frame> m_frames;
};

// A spawn owns precisely the generations it created. External children survive
// despawn. Storage is reused, while each spawn gets fresh generation IDs.
class PrefabPool final {
  public:
    explicit PrefabPool(const World& world) : m_owner(world.owner()) {}
    PrefabPool(const PrefabPool&) = delete;
    PrefabPool& operator=(const PrefabPool&) = delete;
    [[nodiscard]] Core::Result<EntityId> spawn(World& world, LocalTransform transform = {});
    [[nodiscard]] Core::Result<EntityId> spawn3D(World& world, const AssetFormat::PrefabPayloadView& prefab,
                                                 PrefabMeshBinding mesh = {});
    [[nodiscard]] Core::Result<EntityId> spawn2D(World& world, const AssetFormat::World2DSnapshotView& snapshot,
                                                 const World2DSnapshotAssetResolver& assets = {});
    [[nodiscard]] std::span<const EntityId> members(EntityId first) const noexcept;
    [[nodiscard]] Core::Status despawn(World& world, EntityId first);
    [[nodiscard]] Core::Status clear(World& world);
    [[nodiscard]] usize activeCount() const noexcept { return m_active; }
  private:
    struct Slot final { EntityId key{}; std::vector<EntityId> entities; };
    [[nodiscard]] Core::Result<Slot*> prepare(World& world, usize count);
    [[nodiscard]] Core::Result<EntityId> adopt(Slot& slot, std::span<const EntityId> entities);
    Core::GenerationOwnerToken m_owner;
    usize m_active = 0;
    bool m_spawning = false;
    std::vector<Slot> m_slots;
};

} // namespace Tina::Scene
