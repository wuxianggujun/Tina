#include <tina/scene/World.hpp>

#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/id/GenerationPool.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace Tina::Scene {

struct World::EntityRecord final {
    EntityMetadata metadata{};
    LocalTransform local{};
    WorldTransform world{};
    EntityId parent{};
    EntityId firstChild{};
    EntityId nextSibling{};
    u32 pendingIndex = EntityId::InvalidIndex;
    Marker2D marker2D{};
    Camera2D camera2D{};
    SpriteRenderer2D spriteRenderer2D{};
    PointLight2D pointLight2D{};
    PhysicsBody2D physicsBody2D{};
    PhysicsShape2D physicsShape2D{};
    ResourceBinding2D resourceBinding2D{};
    ShadowOccluder2D shadowOccluder2D{};
    SpriteAnimationBinding2D spriteAnimationBinding2D{};
    PerspectiveCamera3D perspectiveCamera3D{};
    MeshRenderer3D meshRenderer3D{};
    SkinnedMeshRenderer3D skinnedMeshRenderer3D{};
    DirectionalLight3D directionalLight3D{};
    PointLight3D pointLight3D{};
    SpotLight3D spotLight3D{};
};

struct World::Impl final {
    using EntityPool = Core::GenerationPool<EntityRecord, Detail::EntityRegistryTag>;

    Impl(
        WorldConfig worldConfig,
        EntityPool entityPool,
        std::pmr::memory_resource& memoryResource)
        : config(worldConfig),
          resource(&memoryResource),
          entities(std::move(entityPool)),
          liveEntities(&memoryResource),
          liveIndexByEntityIndex(&memoryResource),
          componentBlocks(&memoryResource),
          pendingTransforms(&memoryResource),
          traversalStack(&memoryResource),
          destroyStack(&memoryResource),
          visitedByIndex(&memoryResource),
          worldScratch(&memoryResource),
          computedByIndex(&memoryResource)
    {
        prepareStorage(config.initialEntityReserve);
    }

    void prepareStorage(usize slots)
    {
        // Allocate every fallible buffer before extending the index tables. The
        // EntityPool itself grows last, so a published id always has all scratch.
        liveEntities.reserve(slots);
        liveIndexByEntityIndex.reserve(slots);
        const usize blocks = slots / 64U + (slots % 64U != 0U);
        componentBlocks.reserve(blocks);
        pendingTransforms.reserve(slots);
        traversalStack.reserve(slots);
        destroyStack.reserve(slots);
        visitedByIndex.reserve(slots);
        worldScratch.reserve(slots);
        computedByIndex.reserve(slots);
        liveIndexByEntityIndex.resize(slots, InvalidLiveIndex);
        componentBlocks.resize(blocks, ComponentBlock{});
        visitedByIndex.resize(slots, 0);
        worldScratch.resize(slots);
        computedByIndex.resize(slots, 0);
    }

    template <typename T>
    void setPresence(EntityId entity, bool present) noexcept
    {
        const u32 index = liveIndexByEntityIndex[entity.index()];
        const u64 mask = u64{1} << (index % 64U);
        auto& word = componentBlocks[index / 64U][Detail::WorldColumns::column<T>()];
        word = present ? word | mask : word & ~mask;
    }

    template <typename T>
    [[nodiscard]] bool hasComponent(EntityId entity) const noexcept
    {
        const u32 index = liveIndexByEntityIndex[entity.index()];
        const u64 word = componentBlocks[index / 64U][Detail::WorldColumns::column<T>()];
        return (word & (u64{1} << (index % 64U))) != 0;
    }

    void erasePresence(usize index, usize last) noexcept
    {
        auto& destination = componentBlocks[index / 64U];
        auto& source = componentBlocks[last / 64U];
        const u64 dst = u64{1} << (index % 64U);
        const u64 src = u64{1} << (last % 64U);
        for (usize i = 0; i < source.size(); ++i) {
            destination[i] = (destination[i] & ~dst) | ((source[i] & src) ? dst : 0U);
            source[i] &= ~src;
        }
    }

    void markDirty(EntityId entity, EntityRecord& entry) noexcept
    {
        if (entry.pendingIndex != EntityId::InvalidIndex) return;
        entry.pendingIndex = static_cast<u32>(pendingTransforms.size());
        pendingTransforms.push_back(entity);
    }

    [[nodiscard]] bool isOwnerThread() const noexcept
    {
        return ownerThread == std::this_thread::get_id();
    }

    WorldConfig config{};
    static constexpr u32 InvalidLiveIndex = (std::numeric_limits<u32>::max)();
    std::thread::id ownerThread = std::this_thread::get_id();
    std::pmr::memory_resource* resource = nullptr;
    EntityPool entities;
    u64 entityRevision = 0;
    u64 physicsRevision2D = 0;
    u64 transformRevision = 0;
    u64 renderRevision = 0;
    std::pmr::vector<EntityId> liveEntities;
    std::pmr::vector<u32> liveIndexByEntityIndex;
    std::pmr::vector<ComponentBlock> componentBlocks;
    std::pmr::vector<EntityId> pendingTransforms;
    std::pmr::vector<EntityId> traversalStack;
    std::pmr::vector<EntityId> destroyStack;
    std::pmr::vector<u8> visitedByIndex;
    std::pmr::vector<WorldTransform> worldScratch;
    std::pmr::vector<u8> computedByIndex;
};

namespace {

[[nodiscard]] Core::Result<EntityName> makeEntityName(
    std::string_view name) noexcept
{
    if (name.size() > EntityNameMaximumBytes) {
        return Core::failure(
            SceneErrorCode::CapacityExceeded,
            "Scene runtime entity name exceeds fixed UTF-8 byte capacity");
    }
    if (!Core::isStrictUtf8WithoutNul(name)) {
        return Core::failure(
            SceneErrorCode::InvalidMetadata,
            "Scene runtime entity name must be strict UTF-8 without embedded NUL");
    }

    EntityName result{};
    std::copy(name.begin(), name.end(), result.bytes.begin());
    result.size = static_cast<u8>(name.size());
    return result;
}

[[nodiscard]] Core::Status invalidTransformStatus() noexcept
{
    return Core::failure(
        SceneErrorCode::InvalidTransform,
        "Scene transform contains non-finite values, overflow, or a zero quaternion");
}

[[nodiscard]] bool hasInvertibleScale(Math::Vec3 scale) noexcept
{
    constexpr float MinimumScaleMagnitude = 1.0e-12F;
    return std::abs(scale.x) > MinimumScaleMagnitude
        && std::abs(scale.y) > MinimumScaleMagnitude
        && std::abs(scale.z) > MinimumScaleMagnitude;
}

[[nodiscard]] bool nearlyEqual(float left, float right) noexcept
{
    const float scale = std::max({1.0F, std::abs(left), std::abs(right)});
    return std::abs(left - right) <= 2.0e-4F * scale;
}

[[nodiscard]] bool equivalent(WorldTransform left, WorldTransform right) noexcept
{
    const bool sameRotation = nearlyEqual(left.rotation.x, right.rotation.x)
        && nearlyEqual(left.rotation.y, right.rotation.y)
        && nearlyEqual(left.rotation.z, right.rotation.z)
        && nearlyEqual(left.rotation.w, right.rotation.w);
    const bool oppositeRotation = nearlyEqual(left.rotation.x, -right.rotation.x)
        && nearlyEqual(left.rotation.y, -right.rotation.y)
        && nearlyEqual(left.rotation.z, -right.rotation.z)
        && nearlyEqual(left.rotation.w, -right.rotation.w);
    return nearlyEqual(left.position.x, right.position.x)
        && nearlyEqual(left.position.y, right.position.y)
        && nearlyEqual(left.position.z, right.position.z)
        && (sameRotation || oppositeRotation)
        && nearlyEqual(left.scale.x, right.scale.x)
        && nearlyEqual(left.scale.y, right.scale.y)
        && nearlyEqual(left.scale.z, right.scale.z);
}

[[nodiscard]] Core::Result<LocalTransform> deriveLocalTransform(
    WorldTransform world,
    const WorldTransform* parent) noexcept
{
    if (!isValid(world)) {
        return Core::failure(
            SceneErrorCode::InvalidTransform,
            "Scene world transform is not finite or has a zero quaternion");
    }

    world.rotation = Math::normalized(world.rotation);
    if (parent == nullptr) {
        return LocalTransform{world.position, world.rotation, world.scale};
    }
    if (!isValid(*parent) || !hasInvertibleScale(parent->scale)) {
        return Core::failure(
            SceneErrorCode::InvalidTransform,
            "Scene parent transform cannot preserve a child world transform");
    }

    const Math::Vec3 relative = world.position - parent->position;
    const Math::Vec3 unrotated =
        Math::rotate(Math::conjugate(parent->rotation), relative);
    LocalTransform local{
        {unrotated.x / parent->scale.x,
            unrotated.y / parent->scale.y,
            unrotated.z / parent->scale.z},
        Math::normalized(Math::conjugate(parent->rotation) * world.rotation),
        {world.scale.x / parent->scale.x,
            world.scale.y / parent->scale.y,
            world.scale.z / parent->scale.z}};
    if (!isValid(local)) {
        return Core::failure(
            SceneErrorCode::InvalidTransform,
            "Scene reparent produced an invalid local transform");
    }
    if (!supportsTrsComposition(*parent, local)) {
        return Core::failure(
            SceneErrorCode::UnsupportedTransformComposition,
            "Scene reparent would require an affine transform for non-uniform scale and rotation");
    }
    WorldTransform recomposed{};
    if (!tryCompose(*parent, local, recomposed) || !equivalent(recomposed, world)) {
        return Core::failure(
            SceneErrorCode::UnsupportedTransformComposition,
            "Scene reparent cannot preserve the requested world transform as TRS");
    }
    return local;
}

} // namespace

Core::Status validateWorldConfig(const WorldConfig& config) noexcept
{
    if (config.initialEntityReserve > EntityId::InvalidIndex) {
        return Core::failure(
            SceneErrorCode::CapacityExceeded,
            "Scene World initial entity reserve exceeds the generation index range");
    }
    return Core::success();
}

Core::Result<World> World::Create(
    WorldConfig config,
    std::pmr::memory_resource& resource)
{
    if (const Core::Status status = validateWorldConfig(config); !status) {
        return Core::failure(status.error());
    }

    auto entityPoolResult = Impl::EntityPool::Create(config.initialEntityReserve, resource);
    if (!entityPoolResult) {
        return Core::failure(std::move(entityPoolResult.error()).withContext(
            "World::Create", "entity registry allocation"));
    }

    void* storage = nullptr;
    try {
        storage = resource.allocate(sizeof(Impl), alignof(Impl));
        auto* impl = std::construct_at(
            static_cast<Impl*>(storage),
            config,
            std::move(*entityPoolResult),
            resource);
        return World(impl);
    } catch (const std::bad_alloc&) {
        if (storage != nullptr) {
            resource.deallocate(storage, sizeof(Impl), alignof(Impl));
        }
        return Core::failure(
            Core::CoreErrorCode::OutOfMemory,
            "Scene World initial storage allocation failed");
    } catch (const std::exception& exception) {
        if (storage != nullptr) {
            resource.deallocate(storage, sizeof(Impl), alignof(Impl));
        }
        return Core::failure(Core::Error{
            SceneErrorCode::ConstructionFailed, exception.what()});
    } catch (...) {
        if (storage != nullptr) {
            resource.deallocate(storage, sizeof(Impl), alignof(Impl));
        }
        return Core::failure(Core::Error{
            SceneErrorCode::ConstructionFailed,
            "Scene World construction failed with an unknown exception"});
    }
}

World::World(Impl* impl) noexcept
    : m_impl(impl)
{
}

World::~World() noexcept
{
    if (m_impl == nullptr) {
        return;
    }
    if (!m_impl->isOwnerThread()) {
        std::terminate();
    }
    std::pmr::memory_resource* resource = m_impl->resource;
    std::destroy_at(m_impl);
    resource->deallocate(m_impl, sizeof(Impl), alignof(Impl));
    m_impl = nullptr;
}

World::World(World&& other) noexcept
    : m_impl(std::exchange(other.m_impl, nullptr))
{
    if (m_impl != nullptr) {
        m_impl->ownerThread = std::this_thread::get_id();
    }
}

Core::Status World::validateEntity(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !entity.hasValue()) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene entity id is empty");
    }
    if (entity.owner() != m_impl->entities.owner()) {
        return Core::failure(
            SceneErrorCode::WrongWorld,
            "Scene entity belongs to another World");
    }
    if (!m_impl->entities.contains(entity)) {
        return Core::failure(
            SceneErrorCode::StaleEntity,
            "Scene entity generation is stale or already destroyed");
    }
    return Core::success();
}

World::EntityRecord* World::record(EntityId entity) noexcept
{
    return m_impl == nullptr ? nullptr : m_impl->entities.tryGet(entity);
}

const World::EntityRecord* World::record(EntityId entity) const noexcept
{
    return m_impl == nullptr ? nullptr : m_impl->entities.tryGet(entity);
}

Core::Status World::detachFromParent(EntityId entity) noexcept
{
    EntityRecord* childRecord = record(entity);
    if (childRecord == nullptr || !childRecord->parent.hasValue()) {
        return Core::success();
    }

    EntityRecord* parentRecord = record(childRecord->parent);
    if (parentRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene child points at an invalid parent");
    }

    EntityId* link = &parentRecord->firstChild;
    usize steps = 0;
    while (link->hasValue() && *link != entity) {
        EntityRecord* siblingRecord = record(*link);
        if (siblingRecord == nullptr || ++steps > m_impl->entities.capacity()) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene sibling chain is invalid");
        }
        link = &siblingRecord->nextSibling;
    }
    if (!link->hasValue()) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene parent does not contain its child");
    }
    *link = childRecord->nextSibling;
    childRecord->parent = {};
    childRecord->nextSibling = {};
    return Core::success();
}

Core::Status World::eraseEntity(EntityId entity) noexcept
{
    if (m_impl == nullptr || entity.index() >= m_impl->liveIndexByEntityIndex.size()) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity index is outside the live registry");
    }
    const u32 liveIndex = m_impl->liveIndexByEntityIndex[entity.index()];
    if (liveIndex == Impl::InvalidLiveIndex
        || liveIndex >= m_impl->liveEntities.size()
        || m_impl->liveEntities[liveIndex] != entity) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene live registry lost an entity");
    }

    const auto* entry = record(entity);
    const u32 pendingIndex = entry ? entry->pendingIndex : EntityId::InvalidIndex;
    if (m_impl->entities.erase(entity) != Core::GenerationEraseResult::Erased) {
        return Core::failure(
            SceneErrorCode::StaleEntity,
            "Scene entity could not be erased");
    }

    // destroySubtree can run after a failed transform update. Remove queued
    // identities before the generation pool can hand out their slots again.
    if (pendingIndex != EntityId::InvalidIndex) {
        auto& pending = m_impl->pendingTransforms;
        if (pendingIndex != pending.size() - 1U) {
            pending[pendingIndex] = pending.back();
            record(pending[pendingIndex])->pendingIndex = pendingIndex;
        }
        pending.pop_back();
    }
    const EntityId moved = m_impl->liveEntities.back();
    m_impl->erasePresence(liveIndex, m_impl->liveEntities.size() - 1U);
    m_impl->liveEntities[liveIndex] = moved;
    m_impl->liveEntities.pop_back();
    ++m_impl->entityRevision;
    ++m_impl->physicsRevision2D;
    ++m_impl->renderRevision;
    m_impl->liveIndexByEntityIndex[entity.index()] = Impl::InvalidLiveIndex;
    if (moved != entity) {
        m_impl->liveIndexByEntityIndex[moved.index()] = liveIndex;
    }
    return Core::success();
}

Core::GenerationOwnerToken World::owner() const noexcept
{
    return m_impl ? m_impl->entities.owner() : Core::GenerationOwnerToken{};
}

u64 World::entityRevision() const noexcept
{
    return m_impl ? m_impl->entityRevision : 0;
}

u64 World::physicsRevision2D() const noexcept
{
    return m_impl ? m_impl->physicsRevision2D : 0;
}

u64 World::transformRevision() const noexcept
{
    return m_impl ? m_impl->transformRevision : 0;
}

u64 World::renderRevision() const noexcept
{
    return m_impl ? m_impl->renderRevision : 0;
}

bool World::isOwnerThread() const noexcept
{
    return m_impl != nullptr && m_impl->isOwnerThread();
}

Core::Status World::reserveAdditionalEntities(usize count)
{
    if (m_impl == nullptr) {
        return Core::failure(SceneErrorCode::InvalidEntity, "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(SceneErrorCode::WrongOwnerThread,
                             "Scene World reservation must run on its owner thread");
    }
    const usize available = m_impl->entities.availableCount();
    if (count <= available) { return Core::success(); }
    const usize capacity = m_impl->entities.capacity();
    const usize additional = count - available;
    constexpr usize MaximumSlots = EntityId::InvalidIndex;
    if (additional > MaximumSlots - capacity) {
        return Core::failure(SceneErrorCode::CapacityExceeded, "Scene entity index range is exhausted");
    }
    const usize grown = capacity > MaximumSlots / 2 ? MaximumSlots : capacity * 2;
    const usize required = (std::max)(grown, capacity + additional);
    try {
        m_impl->prepareStorage(required);
        return m_impl->entities.reserve(required);
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory, "Scene World growth allocation failed");
    } catch (const std::length_error&) {
        return Core::failure(SceneErrorCode::CapacityExceeded, "Scene World storage exceeds addressable size");
    } catch (const std::exception& exception) {
        return Core::failure(Core::Error{Core::CoreErrorCode::Internal, exception.what()}.withContext(
            "World::reserveAdditionalEntities", "memory resource"));
    } catch (...) {
        return Core::failure(Core::CoreErrorCode::Internal,
                             "Scene World growth threw an unknown exception");
    }
}

Core::Result<EntityId> World::createEntity(LocalTransform local)
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (!isValid(local)) {
        return Core::failure(
            SceneErrorCode::InvalidTransform,
            "Scene transform contains non-finite values or a zero quaternion");
    }
    local.rotation = Math::normalized(local.rotation);

    if (auto status = reserveAdditionalEntities(1); !status) {
        return Core::failure(std::move(status.error()));
    }
    auto idResult = m_impl->entities.tryEmplace();
    if (!idResult) {
        Core::Error error = std::move(idResult.error()).withContext(
            "World::createEntity", "entity registry capacity");
        if (error.code == Core::CoreErrorCode::CapacityExceeded) {
            error.code = SceneErrorCode::CapacityExceeded;
        }
        return Core::failure(std::move(error));
    }
    const EntityId entity = *idResult;
    EntityRecord* entityRecord = m_impl->entities.tryGet(entity);
    if (entityRecord == nullptr || entity.index() >= m_impl->liveIndexByEntityIndex.size()) {
        (void)m_impl->entities.erase(entity);
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Newly created Scene entity could not be resolved");
    }
    entityRecord->local = local;
    entityRecord->world = toWorld(local);
    try {
        m_impl->liveEntities.push_back(entity);
    } catch (const std::bad_alloc&) {
        (void)m_impl->entities.erase(entity);
        return Core::failure(
            SceneErrorCode::CapacityExceeded,
            "Scene live entity storage is exhausted");
    }
    m_impl->liveIndexByEntityIndex[entity.index()] = static_cast<u32>(
        m_impl->liveEntities.size() - 1);
    ++m_impl->entityRevision;
    ++m_impl->renderRevision;
    return entity;
}

Core::Status World::setLocalTransform(
    EntityId entity,
    LocalTransform local) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(local)) {
        return invalidTransformStatus();
    }
    local.rotation = Math::normalized(local.rotation);
    auto* entry = record(entity);
    if (entry->local == local) { return Core::success(); }
    entry->local = local;
    m_impl->markDirty(entity, *entry);
    ++m_impl->transformRevision;
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::setParent(
    EntityId child,
    std::optional<EntityId> parentId,
    ReparentMode mode) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(child); !status) {
        return status;
    }
    EntityRecord* childRecord = record(child);
    if (childRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene child could not be resolved");
    }

    EntityRecord* newParentRecord = nullptr;
    if (parentId.has_value()) {
        if (const Core::Status status = validateEntity(*parentId); !status) {
            return status;
        }
        if (child == *parentId) {
            return Core::failure(
                SceneErrorCode::HierarchyCycle,
                "Scene entity cannot parent itself");
        }
        newParentRecord = record(*parentId);
        if (newParentRecord == nullptr) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene new parent could not be resolved");
        }

        // Search the candidate child's subtree instead of walking the new
        // parent's ancestors. The walk is iterative and bounded by the fixed
        // World capacity.
        m_impl->traversalStack.clear();
        m_impl->traversalStack.push_back(child);
        usize visited = 0;
        while (!m_impl->traversalStack.empty()) {
            const EntityId current = m_impl->traversalStack.back();
            m_impl->traversalStack.pop_back();
            if (current == *parentId) {
                return Core::failure(
                    SceneErrorCode::HierarchyCycle,
                    "Scene reparent would create a hierarchy cycle");
            }
            const EntityRecord* currentRecord = record(current);
            if (currentRecord == nullptr) {
                return Core::failure(
                    SceneErrorCode::CorruptHierarchy,
                    "Scene child subtree contains an invalid entity");
            }
            if (++visited > m_impl->entities.capacity()) {
                return Core::failure(
                    SceneErrorCode::CorruptHierarchy,
                    "Scene child subtree exceeded World capacity");
            }
            EntityId descendant = currentRecord->firstChild;
            usize siblingCount = 0;
            while (descendant.hasValue()) {
                if (++siblingCount > m_impl->entities.capacity()
                    || m_impl->traversalStack.size() >= m_impl->entities.capacity()) {
                    return Core::failure(
                        SceneErrorCode::CorruptHierarchy,
                        "Scene child subtree exceeded fixed storage");
                }
                const EntityRecord* descendantRecord = record(descendant);
                if (descendantRecord == nullptr || descendantRecord->parent != current) {
                    return Core::failure(
                        SceneErrorCode::CorruptHierarchy,
                        "Scene child subtree has an invalid sibling link");
                }
                m_impl->traversalStack.push_back(descendant);
                descendant = descendantRecord->nextSibling;
            }
        }
    }

    const EntityId oldParent = childRecord->parent;
    const EntityId newParent = parentId.value_or(EntityId{});
    if (oldParent == newParent) {
        return Core::success();
    }

    LocalTransform replacementLocal = childRecord->local;
    if (mode == ReparentMode::KeepWorld) {
        // Reparenting must preserve the current world pose, so publish pending
        // local edits before deriving the new local transform.
        if (!m_impl->pendingTransforms.empty()) {
            if (const Core::Status status = updateWorldTransforms(); !status) {
                return status;
            }
        }
        childRecord = record(child);
        auto localResult = deriveLocalTransform(
            childRecord->world,
            newParentRecord == nullptr ? nullptr : &newParentRecord->world);
        if (!localResult) {
            return Core::failure(std::move(localResult.error()));
        }
        replacementLocal = *localResult;
    }

    if (const Core::Status status = detachFromParent(child); !status) {
        return status;
    }

    childRecord->parent = newParent;
    ++m_impl->physicsRevision2D;
    ++m_impl->transformRevision;
    ++m_impl->renderRevision;
    childRecord->nextSibling = {};
    if (newParent.hasValue()) {
        childRecord->nextSibling = newParentRecord->firstChild;
        newParentRecord->firstChild = child;
    }
    childRecord->local = replacementLocal;
    if (mode == ReparentMode::KeepLocal) m_impl->markDirty(child, *childRecord);
    return Core::success();
}

Core::Status World::destroyEntity(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    // Keep-world destruction needs a current snapshot. The update is
    // transactional, so a malformed hierarchy or overflow leaves the World
    // unchanged and prevents a partial detach.
    if (!m_impl->pendingTransforms.empty()) {
        if (const Core::Status status = updateWorldTransforms(); !status) {
            return status;
        }
    }

    EntityRecord* target = record(entity);
    if (target == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene destroy target could not be resolved");
    }

    // Validate every direct child and derive its root-local transform before
    // changing any links. The children remain alive and keep their world pose.
    EntityId child = target->firstChild;
    usize siblingCount = 0;
    while (child.hasValue()) {
        if (++siblingCount > m_impl->entities.capacity()) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene destroy target has an invalid child chain");
        }
        const EntityRecord* childRecord = record(child);
        if (childRecord == nullptr || childRecord->parent != entity) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene destroy target has an invalid child link");
        }
        if (!deriveLocalTransform(childRecord->world, nullptr)) {
            return Core::failure(
                SceneErrorCode::InvalidTransform,
                "Scene child world transform cannot be preserved");
        }
        child = childRecord->nextSibling;
    }

    if (const Core::Status status = detachFromParent(entity); !status) {
        return status;
    }
    child = target->firstChild;
    target->firstChild = {};
    while (child.hasValue()) {
        EntityRecord* childRecord = record(child);
        const EntityId nextSibling = childRecord->nextSibling;
        childRecord->parent = {};
        childRecord->nextSibling = {};
        childRecord->local = *deriveLocalTransform(childRecord->world, nullptr);
        child = nextSibling;
    }

    return eraseEntity(entity);
}

Core::Status World::destroySubtree(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }

    // Only the processed prefix has validated indices and set visit marks.
    // Reset those marks on every exit, even if hierarchy validation fails.
    usize marked = 0;
    const auto clearTraversal = Core::makeScopeExit([this, &marked]() noexcept {
        for (usize i = 0; i < marked; ++i) {
            m_impl->visitedByIndex[m_impl->destroyStack[i].index()] = 0;
        }
        m_impl->destroyStack.clear();
    });
    m_impl->destroyStack.push_back(entity);
    for (usize cursor = 0; cursor < m_impl->destroyStack.size(); ++cursor) {
        const EntityId current = m_impl->destroyStack[cursor];
        if (current.index() >= m_impl->visitedByIndex.size()
            || m_impl->visitedByIndex[current.index()] != 0) {
            return Core::failure(
                SceneErrorCode::HierarchyCycle,
                "Scene destroy traversal visited an entity twice");
        }
        m_impl->visitedByIndex[current.index()] = 1;
        ++marked;
        const EntityRecord* currentRecord = record(current);
        if (currentRecord == nullptr) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene destroy traversal found a stale entity");
        }

        EntityId child = currentRecord->firstChild;
        usize siblingCount = 0;
        while (child.hasValue()) {
            if (++siblingCount > m_impl->entities.capacity()
                || m_impl->destroyStack.size() >= m_impl->entities.capacity()) {
                return Core::failure(
                    SceneErrorCode::CorruptHierarchy,
                    "Scene destroy traversal exceeded fixed storage");
            }
            const EntityRecord* childRecord = record(child);
            if (childRecord == nullptr || childRecord->parent != current) {
                return Core::failure(
                    SceneErrorCode::CorruptHierarchy,
                    "Scene destroy traversal found an invalid sibling");
            }
            m_impl->destroyStack.push_back(child);
            child = childRecord->nextSibling;
        }
    }

    // Every link and live-index entry is validated before the first erase;
    // the commit loop therefore has no fallible lookup in the normal path.
    for (const EntityId current : m_impl->destroyStack) {
        const EntityRecord* currentRecord = record(current);
        if (currentRecord == nullptr
            || current.index() >= m_impl->liveIndexByEntityIndex.size()
            || m_impl->liveIndexByEntityIndex[current.index()] == Impl::InvalidLiveIndex) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene destroy traversal found an entity outside the live registry");
        }
        if (currentRecord->parent.hasValue() && record(currentRecord->parent) == nullptr) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene destroy traversal found a stale parent");
        }
    }

    // Only the subtree root has an external link. Detaching every descendant
    // would repeatedly scan sibling chains and turn a wide destroy into O(N^2).
    if (const Core::Status status = detachFromParent(entity); !status) {
        return status;
    }
    for (usize index = m_impl->destroyStack.size(); index > 0; --index) {
        if (const Core::Status status = eraseEntity(m_impl->destroyStack[index - 1]); !status) {
            return status;
        }
    }
    return Core::success();
}

Core::Status World::updateWorldTransforms() noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }

    auto& pending = m_impl->pendingTransforms;
    if (pending.empty()) return Core::success();

    // Expand in place, once per affected node. A child may be edited before
    // its parent. Deduplicating here also bounds retries after a failed update.
    for (usize i = 0; i < pending.size(); ++i) {
        const EntityId entity = pending[i];
        const auto* entry = record(entity);
        if (entry == nullptr || entry->pendingIndex != i) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene transform queue lost an entity");
        }
        m_impl->computedByIndex[entity.index()] = 0;
        usize siblings = 0;
        for (EntityId child = entry->firstChild; child.hasValue();) {
            auto* childRecord = record(child);
            if (!childRecord || childRecord->parent != entity || ++siblings > m_impl->liveEntities.size()) {
                return Core::failure(SceneErrorCode::CorruptHierarchy,
                                     "Scene child link is inconsistent with its parent");
            }
            m_impl->markDirty(child, *childRecord);
            child = childRecord->nextSibling;
        }
    }

    // Only roots of the affected forest inherit a previously published pose.
    m_impl->traversalStack.clear();
    for (const EntityId entity : pending) {
        const EntityId parent = record(entity)->parent;
        const auto* parentRecord = parent ? record(parent) : nullptr;
        if (parent && !parentRecord) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene entity parent is stale");
        }
        if (!parentRecord || parentRecord->pendingIndex == EntityId::InvalidIndex) {
            m_impl->traversalStack.push_back(entity);
        }
    }

    usize visitedCount = 0;
    while (!m_impl->traversalStack.empty()) {
        const EntityId current = m_impl->traversalStack.back();
        m_impl->traversalStack.pop_back();
        const EntityRecord* currentRecord = record(current);
        if (currentRecord == nullptr || currentRecord->pendingIndex == EntityId::InvalidIndex) {
            return Core::failure(
                SceneErrorCode::CorruptHierarchy,
                "Scene transform traversal found an invalid entity");
        }
        if (m_impl->computedByIndex[current.index()] != 0) {
            return Core::failure(
                SceneErrorCode::HierarchyCycle,
                "Scene transform traversal visited an entity twice");
        }
        ++visitedCount;

        WorldTransform computedWorld{};
        if (currentRecord->parent.hasValue()) {
            const EntityRecord* parentRecord = record(currentRecord->parent);
            const bool pendingParent = parentRecord && parentRecord->pendingIndex != EntityId::InvalidIndex;
            if (!parentRecord || (pendingParent && m_impl->computedByIndex[currentRecord->parent.index()] == 0)) {
                return Core::failure(
                    SceneErrorCode::CorruptHierarchy,
                    "Scene transform traversal found an uncomputed parent");
            }
            const WorldTransform& parentWorld = pendingParent
                ? m_impl->worldScratch[currentRecord->parent.index()] : parentRecord->world;
            if (!isValid(currentRecord->local) || !isValid(parentWorld)) {
                return Core::failure(
                    SceneErrorCode::InvalidTransform,
                    "Scene transform traversal encountered invalid input");
            }
            if (!supportsTrsComposition(parentWorld, currentRecord->local)) {
                return Core::failure(
                    SceneErrorCode::UnsupportedTransformComposition,
                    "Scene hierarchy requires an affine transform for non-uniform scale and rotation");
            }
            if (!tryCompose(parentWorld, currentRecord->local, computedWorld)) {
                return Core::failure(
                    SceneErrorCode::TransformOverflow,
                    "Scene world transform overflowed during composition");
            }
        } else {
            computedWorld = toWorld(currentRecord->local);
            if (!isValid(computedWorld)) {
                return Core::failure(
                    SceneErrorCode::TransformOverflow,
                    "Scene root world transform is invalid");
            }
        }
        m_impl->worldScratch[current.index()] = computedWorld;
        m_impl->computedByIndex[current.index()] = 1;

        EntityId child = currentRecord->firstChild;
        while (child.hasValue()) {
            // The expansion pass checked every link on this owner thread.
            m_impl->traversalStack.push_back(child);
            child = record(child)->nextSibling;
        }
    }

    if (visitedCount != pending.size()) {
        return Core::failure(
            SceneErrorCode::HierarchyCycle,
            "Scene hierarchy contains a cycle or unreachable entity");
    }

    // Publish only after every node was validated. A bad transform or broken
    // hierarchy therefore cannot leave a partially updated World snapshot.
    for (const EntityId entity : pending) {
        EntityRecord* entityRecord = record(entity);
        entityRecord->world = m_impl->worldScratch[entity.index()];
        entityRecord->pendingIndex = EntityId::InvalidIndex;
    }
    pending.clear();
    ++m_impl->transformRevision;
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::setMetadata(
    EntityId entity,
    EntityMetadataDesc metadataDesc) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }

    auto entityName = makeEntityName(metadataDesc.name);
    if (!entityName) {
        return Core::failure(std::move(entityName.error()));
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for metadata replacement");
    }

    entityRecord->metadata = EntityMetadata{
        .name = *entityName,
        .tag = metadataDesc.tag,
        .layer = metadataDesc.layer,
        .group = metadataDesc.group,
    };
    return Core::success();
}

Core::Status World::setRuntimeName(
    EntityId entity,
    std::string_view name) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }

    auto entityName = makeEntityName(name);
    if (!entityName) {
        return Core::failure(std::move(entityName.error()));
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for runtime name update");
    }
    entityRecord->metadata.name = *entityName;
    return Core::success();
}

Core::Status World::clearRuntimeName(EntityId entity) noexcept
{
    return setRuntimeName(entity, {});
}

Core::Status World::setTag(EntityId entity, EntityTag tagValue) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    record(entity)->metadata.tag = tagValue;
    return Core::success();
}

Core::Status World::setLayer(EntityId entity, EntityLayer layerValue) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    record(entity)->metadata.layer = layerValue;
    return Core::success();
}

Core::Status World::setGroup(EntityId entity, EntityGroup groupValue) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    record(entity)->metadata.group = groupValue;
    return Core::success();
}

bool World::contains(EntityId entity) const noexcept
{
    return m_impl != nullptr && m_impl->isOwnerThread()
        && m_impl->entities.contains(entity);
}

usize World::entityCount() const noexcept
{
    return m_impl == nullptr || !m_impl->isOwnerThread() ? 0 : m_impl->liveEntities.size();
}

usize World::reservedEntitySlots() const noexcept
{
    return m_impl == nullptr || !m_impl->isOwnerThread() ? 0 : m_impl->entities.capacity();
}

EntityId World::parent(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return {};
    }
    const EntityRecord* entityRecord = record(entity);
    return entityRecord == nullptr ? EntityId{} : entityRecord->parent;
}

const LocalTransform* World::localTransform(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    return entityRecord == nullptr ? nullptr : &entityRecord->local;
}

const WorldTransform* World::worldTransform(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    return entityRecord == nullptr ? nullptr : &entityRecord->world;
}

Core::Status World::setMarker2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for Marker2D");
    }
    m_impl->setPresence<Marker2D>(entity, true);
    return Core::success();
}

Core::Status World::clearMarker2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for Marker2D clear");
    }
    m_impl->setPresence<Marker2D>(entity, false);
    return Core::success();
}

Core::Status World::setCamera2D(EntityId entity, Camera2D camera) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(camera)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene Camera2D contains invalid projection or viewport values");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for Camera2D");
    }
    entityRecord->camera2D = camera;
    m_impl->setPresence<Camera2D>(entity, true);
    return Core::success();
}

Core::Status World::clearCamera2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for Camera2D clear");
    }
    m_impl->setPresence<Camera2D>(entity, false);
    entityRecord->camera2D = {};
    return Core::success();
}

Core::Status World::setSpriteRenderer2D(
    EntityId entity,
    SpriteRenderer2D sprite) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(sprite)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene SpriteRenderer2D has invalid render properties");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpriteRenderer2D");
    }
    entityRecord->spriteRenderer2D = sprite;
    m_impl->setPresence<SpriteRenderer2D>(entity, true);
    return Core::success();
}

Core::Status World::clearSpriteRenderer2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpriteRenderer2D clear");
    }
    m_impl->setPresence<SpriteRenderer2D>(entity, false);
    entityRecord->spriteRenderer2D = {};
    return Core::success();
}

Core::Status World::setPointLight2D(EntityId entity, PointLight2D light) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(light)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene PointLight2D has invalid color, intensity, influence radius, or source radius");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PointLight2D");
    }
    entityRecord->pointLight2D = light;
    m_impl->setPresence<PointLight2D>(entity, true);
    return Core::success();
}

Core::Status World::clearPointLight2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PointLight2D clear");
    }
    m_impl->setPresence<PointLight2D>(entity, false);
    entityRecord->pointLight2D = {};
    return Core::success();
}

Core::Status World::setPhysicsBody2D(EntityId entity, PhysicsBody2D body) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(body)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene PhysicsBody2D has an invalid kind, non-finite value, or negative damping");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PhysicsBody2D");
    }
    entityRecord->physicsBody2D = body;
    ++m_impl->physicsRevision2D;
    m_impl->setPresence<PhysicsBody2D>(entity, true);
    return Core::success();
}

Core::Status World::clearPhysicsBody2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PhysicsBody2D clear");
    }
    m_impl->setPresence<PhysicsBody2D>(entity, false);
    entityRecord->physicsBody2D = {};
    ++m_impl->physicsRevision2D;
    return Core::success();
}

Core::Status World::setPhysicsShape2D(EntityId entity, PhysicsShape2D shape) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(shape)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene PhysicsShape2D has an invalid kind, non-finite value, or non-positive extent for its kind");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PhysicsShape2D");
    }
    entityRecord->physicsShape2D = shape;
    ++m_impl->physicsRevision2D;
    m_impl->setPresence<PhysicsShape2D>(entity, true);
    return Core::success();
}

Core::Status World::clearPhysicsShape2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PhysicsShape2D clear");
    }
    m_impl->setPresence<PhysicsShape2D>(entity, false);
    entityRecord->physicsShape2D = {};
    ++m_impl->physicsRevision2D;
    return Core::success();
}

Core::Status World::setResourceBinding2D(EntityId entity, ResourceBinding2D binding) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(binding)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene ResourceBinding2D requires a non-zero AssetId and a known kind");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for ResourceBinding2D");
    }
    entityRecord->resourceBinding2D = binding;
    m_impl->setPresence<ResourceBinding2D>(entity, true);
    return Core::success();
}

Core::Status World::clearResourceBinding2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for ResourceBinding2D clear");
    }
    m_impl->setPresence<ResourceBinding2D>(entity, false);
    entityRecord->resourceBinding2D = {};
    return Core::success();
}

Core::Status World::setShadowOccluder2D(
    EntityId entity,
    ShadowOccluder2D occluder) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(occluder)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene ShadowOccluder2D endpoints must be finite and non-degenerate");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for ShadowOccluder2D");
    }
    entityRecord->shadowOccluder2D = occluder;
    m_impl->setPresence<ShadowOccluder2D>(entity, true);
    return Core::success();
}

Core::Status World::clearShadowOccluder2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for ShadowOccluder2D clear");
    }
    m_impl->setPresence<ShadowOccluder2D>(entity, false);
    entityRecord->shadowOccluder2D = {};
    return Core::success();
}

const Marker2D* World::marker2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<Marker2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->marker2D;
}

const Camera2D* World::camera2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<Camera2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->camera2D;
}

const SpriteRenderer2D* World::spriteRenderer2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<SpriteRenderer2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->spriteRenderer2D;
}

const PointLight2D* World::pointLight2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<PointLight2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->pointLight2D;
}

const PhysicsBody2D* World::physicsBody2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<PhysicsBody2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->physicsBody2D;
}

const PhysicsShape2D* World::physicsShape2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<PhysicsShape2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->physicsShape2D;
}

const ResourceBinding2D* World::resourceBinding2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<ResourceBinding2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->resourceBinding2D;
}

const ShadowOccluder2D* World::shadowOccluder2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<ShadowOccluder2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->shadowOccluder2D;
}

Core::Status World::setSpriteAnimationBinding2D(
    EntityId entity,
    SpriteAnimationBinding2D binding) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(binding)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene SpriteAnimationBinding2D requires a clip handle and positive finite speed");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpriteAnimationBinding2D");
    }
    entityRecord->spriteAnimationBinding2D = binding;
    m_impl->setPresence<SpriteAnimationBinding2D>(entity, true);
    return Core::success();
}

Core::Status World::clearSpriteAnimationBinding2D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on the owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpriteAnimationBinding2D clear");
    }
    m_impl->setPresence<SpriteAnimationBinding2D>(entity, false);
    entityRecord->spriteAnimationBinding2D = {};
    return Core::success();
}

const SpriteAnimationBinding2D* World::spriteAnimationBinding2D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<SpriteAnimationBinding2D>(entity)) {
        return nullptr;
    }
    return &entityRecord->spriteAnimationBinding2D;
}

Core::Status World::setPerspectiveCamera3D(EntityId entity, PerspectiveCamera3D camera) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(camera)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene PerspectiveCamera3D contains invalid projection or viewport values");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PerspectiveCamera3D");
    }
    entityRecord->perspectiveCamera3D = camera;
    m_impl->setPresence<PerspectiveCamera3D>(entity, true);
    return Core::success();
}

Core::Status World::clearPerspectiveCamera3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PerspectiveCamera3D clear");
    }
    m_impl->setPresence<PerspectiveCamera3D>(entity, false);
    entityRecord->perspectiveCamera3D = {};
    return Core::success();
}

Core::Status World::setMeshRenderer3D(EntityId entity, MeshRenderer3D mesh) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(mesh)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene MeshRenderer3D has invalid bounds or material color");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for MeshRenderer3D");
    }
    entityRecord->meshRenderer3D = mesh;
    m_impl->setPresence<MeshRenderer3D>(entity, true);
    m_impl->setPresence<SkinnedMeshRenderer3D>(entity, false);
    entityRecord->skinnedMeshRenderer3D = {};
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::clearMeshRenderer3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for MeshRenderer3D clear");
    }
    m_impl->setPresence<MeshRenderer3D>(entity, false);
    entityRecord->meshRenderer3D = {};
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::setSkinnedMeshRenderer3D(
    EntityId entity,
    SkinnedMeshRenderer3D mesh) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(mesh)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene SkinnedMeshRenderer3D has invalid bounds or material color");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SkinnedMeshRenderer3D");
    }
    entityRecord->skinnedMeshRenderer3D = mesh;
    m_impl->setPresence<SkinnedMeshRenderer3D>(entity, true);
    m_impl->setPresence<MeshRenderer3D>(entity, false);
    entityRecord->meshRenderer3D = {};
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::clearSkinnedMeshRenderer3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SkinnedMeshRenderer3D clear");
    }
    m_impl->setPresence<SkinnedMeshRenderer3D>(entity, false);
    entityRecord->skinnedMeshRenderer3D = {};
    ++m_impl->renderRevision;
    return Core::success();
}

Core::Status World::setDirectionalLight3D(
    EntityId entity,
    DirectionalLight3D light) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(light)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene DirectionalLight3D has invalid color or intensity");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for DirectionalLight3D");
    }
    entityRecord->directionalLight3D = light;
    m_impl->setPresence<DirectionalLight3D>(entity, true);
    return Core::success();
}

Core::Status World::clearDirectionalLight3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for DirectionalLight3D clear");
    }
    m_impl->setPresence<DirectionalLight3D>(entity, false);
    entityRecord->directionalLight3D = {};
    return Core::success();
}

Core::Status World::setPointLight3D(EntityId entity, PointLight3D light) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(light)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene PointLight3D has invalid color, intensity, or influence radius");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PointLight3D");
    }
    entityRecord->pointLight3D = light;
    m_impl->setPresence<PointLight3D>(entity, true);
    return Core::success();
}

Core::Status World::clearPointLight3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for PointLight3D clear");
    }
    m_impl->setPresence<PointLight3D>(entity, false);
    entityRecord->pointLight3D = {};
    return Core::success();
}

Core::Status World::setSpotLight3D(EntityId entity, SpotLight3D light) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    if (!isValid(light)) {
        return Core::failure(
            SceneErrorCode::InvalidComponent,
            "Scene SpotLight3D has invalid color, intensity, influence radius, cone angles, or shadow");
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpotLight3D");
    }
    entityRecord->spotLight3D = light;
    m_impl->setPresence<SpotLight3D>(entity, true);
    return Core::success();
}

Core::Status World::clearSpotLight3D(EntityId entity) noexcept
{
    if (m_impl == nullptr) {
        return Core::failure(
            SceneErrorCode::InvalidEntity,
            "Scene World is not initialized");
    }
    if (!m_impl->isOwnerThread()) {
        return Core::failure(
            SceneErrorCode::WrongOwnerThread,
            "Scene World mutation must run on its owner thread");
    }
    if (const Core::Status status = validateEntity(entity); !status) {
        return status;
    }
    EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr) {
        return Core::failure(
            SceneErrorCode::CorruptHierarchy,
            "Scene entity could not be resolved for SpotLight3D clear");
    }
    m_impl->setPresence<SpotLight3D>(entity, false);
    entityRecord->spotLight3D = {};
    return Core::success();
}

const PerspectiveCamera3D* World::perspectiveCamera3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<PerspectiveCamera3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->perspectiveCamera3D;
}

const MeshRenderer3D* World::meshRenderer3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<MeshRenderer3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->meshRenderer3D;
}

const SkinnedMeshRenderer3D* World::skinnedMeshRenderer3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<SkinnedMeshRenderer3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->skinnedMeshRenderer3D;
}

const DirectionalLight3D* World::directionalLight3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<DirectionalLight3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->directionalLight3D;
}

const PointLight3D* World::pointLight3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<PointLight3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->pointLight3D;
}

const SpotLight3D* World::spotLight3D(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    if (entityRecord == nullptr || !m_impl->hasComponent<SpotLight3D>(entity)) {
        return nullptr;
    }
    return &entityRecord->spotLight3D;
}

const EntityMetadata* World::metadata(EntityId entity) const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return nullptr;
    }
    const EntityRecord* entityRecord = record(entity);
    return entityRecord == nullptr ? nullptr : &entityRecord->metadata;
}

std::string_view World::runtimeName(EntityId entity) const noexcept
{
    const EntityMetadata* entityMetadata = metadata(entity);
    return entityMetadata == nullptr ? std::string_view{} : entityMetadata->name.view();
}

EntityTag World::tag(EntityId entity) const noexcept
{
    const EntityMetadata* entityMetadata = metadata(entity);
    return entityMetadata == nullptr ? NoEntityTag : entityMetadata->tag;
}

EntityLayer World::layer(EntityId entity) const noexcept
{
    const EntityMetadata* entityMetadata = metadata(entity);
    return entityMetadata == nullptr ? DefaultEntityLayer : entityMetadata->layer;
}

EntityGroup World::group(EntityId entity) const noexcept
{
    const EntityMetadata* entityMetadata = metadata(entity);
    return entityMetadata == nullptr ? NoEntityGroup : entityMetadata->group;
}

const World::ComponentBlock* World::componentBlock(usize index) const noexcept
{
    if (!isOwnerThread() || index >= m_impl->componentBlocks.size()) return nullptr;
    return &m_impl->componentBlocks[index];
}

std::span<const EntityId> World::liveEntities() const noexcept
{
    if (m_impl == nullptr || !m_impl->isOwnerThread()) {
        return {};
    }
    return std::span<const EntityId>{
        m_impl->liveEntities.data(), m_impl->liveEntities.size()};
}

} // namespace Tina::Scene
