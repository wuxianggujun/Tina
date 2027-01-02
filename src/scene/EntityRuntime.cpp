#include <tina/scene/EntityRuntime.hpp>
#include <stdexcept>

namespace Tina::Scene {

Core::Result<EntityChanges> EntityObserver::poll(const World& world)
try {
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (m_owner && m_owner != world.owner()) return Core::failure(SceneErrorCode::WrongWorld);
    m_owner = world.owner();
    m_added.clear();
    m_removed.clear();
    if (m_revision == world.entityRevision()) return EntityChanges{};
    const auto live = world.liveEntities();
    m_next.assign(live.begin(), live.end());
    std::ranges::sort(m_next);
    std::ranges::set_difference(m_next, m_live, std::back_inserter(m_added));
    std::ranges::set_difference(m_live, m_next, std::back_inserter(m_removed));
    m_live.swap(m_next);
    m_revision = world.entityRevision();
    return EntityChanges{m_added, m_removed};
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::Status TransformHistory::capture(const World& world)
try {
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (m_owner && m_owner != world.owner()) return Core::failure(SceneErrorCode::WrongWorld);
    m_frames.resize(world.reservedEntitySlots());
    m_owner = world.owner();
    for (auto id : world.liveEntities()) {
        auto& frame = m_frames[id.index()];
        const auto& transform = *world.worldTransform(id);
        frame = {id, frame.entity == id ? frame.current : transform, transform};
    }
    return Core::success();
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::Result<WorldTransform> TransformHistory::sample(const World& world, EntityId id, float alpha) const
{
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (m_owner && world.owner() != m_owner) return Core::failure(SceneErrorCode::WrongWorld);
    if (!world.contains(id) || id.index() >= m_frames.size() || m_frames[id.index()].entity != id)
        return Core::failure(SceneErrorCode::StaleEntity);
    if (!(alpha >= 0 && alpha <= 1)) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    const auto& [entity, a, b] = m_frames[id.index()];
    return WorldTransform{a.position * (1 - alpha) + b.position * alpha,
                          Math::slerp(a.rotation, b.rotation, alpha), a.scale * (1 - alpha) + b.scale * alpha};
}

Core::Result<PrefabPool::Slot*> PrefabPool::prepare(World& world, usize count)
try {
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (world.owner() != m_owner) return Core::failure(SceneErrorCode::WrongWorld);
    if (m_spawning) return Core::failure(Core::CoreErrorCode::AlreadyExists, "Prefab spawn is in progress");
    if (!count) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    const auto unused = std::ranges::find(m_slots, EntityId{}, &Slot::key);
    auto& slot = unused == m_slots.end() ? m_slots.emplace_back() : *unused;
    slot.entities.reserve(count);
    return &slot;
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::Result<EntityId> PrefabPool::spawn(World& world, LocalTransform transform)
{
    auto slot = prepare(world, 1);
    if (!slot) return Core::failure(std::move(slot.error()));
    auto entity = world.createEntity(transform);
    if (!entity) return Core::failure(std::move(entity.error()));
    (*slot)->entities.push_back(*entity);
    (*slot)->key = *entity;
    ++m_active;
    return *entity;
}

Core::Result<EntityId> PrefabPool::spawn3D(World& world, const AssetFormat::PrefabPayloadView& prefab,
                                            PrefabMeshBinding mesh)
{
    auto slot = prepare(world, prefab.nodes.size());
    if (!slot) return Core::failure(std::move(slot.error()));
    m_spawning = true;
    const auto spawning = Core::makeScopeExit([this]() noexcept { m_spawning = false; });
    auto ids = instantiatePrefab(world, prefab, std::move(mesh));
    if (!ids) return Core::failure(std::move(ids.error()));
    auto adopted = adopt(**slot, *ids);
    if (!adopted) for (auto it = ids->rbegin(); it != ids->rend(); ++it)
        if (world.contains(*it)) (void)world.destroySubtree(*it);
    return adopted;
}

Core::Result<EntityId> PrefabPool::adopt(Slot& slot, std::span<const EntityId> entities)
try
{
    if (entities.empty()) return Core::failure(SceneErrorCode::InvalidEntity);
    slot.entities.assign(entities.begin(), entities.end());
    slot.key = entities.front();
    ++m_active;
    return slot.key;
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::Result<EntityId> PrefabPool::spawn2D(World& world, const AssetFormat::World2DSnapshotView& snapshot,
                                            const World2DSnapshotAssetResolver& assets) try
{
    auto slot = prepare(world, snapshot.entities.size());
    if (!slot) return Core::failure(std::move(slot.error()));
    m_spawning = true;
    const auto spawning = Core::makeScopeExit([this]() noexcept { m_spawning = false; });
    auto ids = instantiateWorld2DSnapshot(world, snapshot, assets);
    if (!ids) return Core::failure(std::move(ids.error()));
    if (ids->empty()) return Core::failure(SceneErrorCode::InvalidEntity);
    auto rollback = Core::makeScopeExit([&]() noexcept {
        for (auto it = ids->rbegin(); it != ids->rend(); ++it)
            if (world.contains(it->entity)) (void)world.destroySubtree(it->entity);
    });
    // Include generated nested-prefab descendants, while excluding entities
    // created by unrelated resolver code or already present in the World.
    const auto live = world.liveEntities();
    std::vector<EntityId> owned;
    owned.reserve(ids->size());
    for (const auto candidate : live) {
        auto ancestor = candidate;
        usize depth = 0;
        while (ancestor) {
            if (std::ranges::find(*ids, ancestor, &World2DEntityBinding::entity) != ids->end()) {
                owned.push_back(candidate);
                break;
            }
            if (++depth > live.size()) return Core::failure(SceneErrorCode::HierarchyCycle);
            ancestor = world.parent(ancestor);
        }
    }
    auto adopted = adopt(**slot, owned);
    if (adopted) rollback.release();
    return adopted;
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

std::span<const EntityId> PrefabPool::members(EntityId first) const noexcept
{
    const auto it = std::ranges::find(m_slots, first, &Slot::key);
    return first && it != m_slots.end() ? std::span<const EntityId>{it->entities} : std::span<const EntityId>{};
}

Core::Status PrefabPool::despawn(World& world, EntityId first)
{
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (world.owner() != m_owner) return Core::failure(SceneErrorCode::WrongWorld);
    if (m_spawning) return Core::failure(Core::CoreErrorCode::AlreadyExists, "Prefab spawn is in progress");
    const auto it = std::ranges::find(m_slots, first, &Slot::key);
    if (!first || it == m_slots.end()) return Core::failure(SceneErrorCode::StaleEntity);
    while (!it->entities.empty()) {
        const auto id = it->entities.back();
        if (world.contains(id)) if (auto status = world.destroyEntity(id); !status) return status;
        it->entities.pop_back();
    }
    it->key = {};
    --m_active;
    return Core::success();
}

Core::Status PrefabPool::clear(World& world)
{
    if (!world.isOwnerThread()) return Core::failure(SceneErrorCode::WrongOwnerThread);
    if (world.owner() != m_owner) return Core::failure(SceneErrorCode::WrongWorld);
    if (m_spawning) return Core::failure(Core::CoreErrorCode::AlreadyExists, "Prefab spawn is in progress");
    for (const auto& slot : m_slots) if (slot.key) if (auto status = despawn(world, slot.key); !status) return status;
    return Core::success();
}

} // namespace Tina::Scene
