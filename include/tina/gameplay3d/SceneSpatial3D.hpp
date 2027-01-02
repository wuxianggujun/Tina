#pragma once

#include <tina/scene/World.hpp>
#include <tina/asset/AssetHandle.hpp>
#include <tina/math/Geometry3D.hpp>
#include <span>
#include <vector>

namespace Tina::Gameplay3D {
struct SpatialHit3D final {
    Scene::EntityId entity{};
    // Squared distance between the query and renderer bounds centers.
    double distanceSquared = 0;
};
struct MeshLodLevel3D final {
    float maximumDistanceMeters = 0;
    Asset::AssetHandle mesh{};
    Asset::AssetHandle material{};
    Core::u32 submeshIndex = 0;
};

// BVH of visible static and skinned mesh bounds. Rebuild publishes queued
// transforms before indexing. Query rejects a later transform/renderer mutation.
// Query AABBs are inclusive.
class SpatialIndex3D final {
  public:
    [[nodiscard]] Core::Status rebuild(Scene::World& world);
    [[nodiscard]] Core::Status query(const Scene::World& world, const Math::Aabb3& bounds,
                                      std::span<SpatialHit3D> output, Core::u32& written,
                                      Core::u32& remaining) const noexcept;
    [[nodiscard]] u64 revision() const noexcept { return m_renderRevision; }
  private:
    struct Node final { Math::Aabb3 bounds{}; Core::u32 first = 0, count = 0, left = 0, right = 0; };
    Core::GenerationOwnerToken m_owner{};
    u64 m_renderRevision = 0;
    std::vector<Scene::EntityId> m_ids;
    std::vector<Math::Aabb3> m_bounds;
    std::vector<Node> m_nodes;
    std::vector<u32> m_order;
};

// Hysteretic per-instance static mesh LOD. Bind applies level zero immediately.
// Clear restores the saved renderer. Each level's distance is the transition
// to the next level, with the last level extending to infinity.
class MeshLodController3D final {
  public:
    [[nodiscard]] Core::Status bind(Scene::World& world, Scene::EntityId entity,
                                    std::span<const MeshLodLevel3D> levels, float hysteresisMeters = 1);
    [[nodiscard]] Core::Status update(Scene::World& world, Scene::EntityId entity, Math::Vec3 cameraPosition);
    [[nodiscard]] Core::Status clear(Scene::World& world, Scene::EntityId entity);
    [[nodiscard]] Core::usize selected(Scene::EntityId entity) const noexcept;
  private:
    struct Entry final { Scene::EntityId entity{}; Scene::MeshRenderer3D base{}; std::vector<MeshLodLevel3D> levels;
                         Core::usize selected = 0; float hysteresis = 0; };
    std::vector<Entry> m_entries;
};
} // namespace Tina::Gameplay3D
