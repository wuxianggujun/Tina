#include <tina/gameplay3d/SceneSpatial3D.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <numeric>

namespace Tina::Gameplay3D {
namespace {
Math::Aabb3 sphereBounds(const Render::RenderBoundingSphereInput& sphere,
                         const Scene::WorldTransform& transform) noexcept
{
    const auto center = transform.position + Math::rotate(transform.rotation,
        Math::Vec3{sphere.centerX, sphere.centerY, sphere.centerZ} * transform.scale);
    const auto radius = sphere.radius * Math::largestComponent(Math::absolute(transform.scale));
    return {{center.x-radius, center.y-radius, center.z-radius}, {center.x+radius, center.y+radius, center.z+radius}};
}
bool intersects(const Math::Aabb3& a, const Math::Aabb3& b) noexcept
{
    return a.lower.x <= b.upper.x && a.upper.x >= b.lower.x &&
           a.lower.y <= b.upper.y && a.upper.y >= b.lower.y &&
           a.lower.z <= b.upper.z && a.upper.z >= b.lower.z;
}
Math::Aabb3 merge(Math::Aabb3 a, Math::Aabb3 b) noexcept
{
    return {{std::min(a.lower.x,b.lower.x),std::min(a.lower.y,b.lower.y),std::min(a.lower.z,b.lower.z)},
            {std::max(a.upper.x,b.upper.x),std::max(a.upper.y,b.upper.y),std::max(a.upper.z,b.upper.z)}};
}
Math::Vec3 center(const Math::Aabb3& bounds) noexcept
{
    return {std::midpoint(bounds.lower.x, bounds.upper.x), std::midpoint(bounds.lower.y, bounds.upper.y),
            std::midpoint(bounds.lower.z, bounds.upper.z)};
}
double distanceSquared(Math::Vec3 a, Math::Vec3 b) noexcept
{
    const double x = static_cast<double>(a.x) - b.x;
    const double y = static_cast<double>(a.y) - b.y;
    const double z = static_cast<double>(a.z) - b.z;
    return x * x + y * y + z * z;
}
Scene::MeshRenderer3D selectMesh(Scene::MeshRenderer3D mesh, const MeshLodLevel3D& level) noexcept
{
    mesh.mesh = level.mesh;
    mesh.material = level.material;
    mesh.submeshIndex = level.submeshIndex;
    return mesh;
}
}

Core::Status SpatialIndex3D::rebuild(Scene::World& world)
try {
    if (!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (auto status = world.updateWorldTransforms(); !status) return status;
    std::vector<Scene::EntityId> ids;
    std::vector<Math::Aabb3> boxes;
    const auto collect = [&]<typename Renderer>() -> Core::Status {
        for (const auto entity : world.view<Renderer>()) {
            const auto* mesh = world.component<Renderer>(entity);
            const auto* transform = world.worldTransform(entity);
            if (!mesh || !transform || !mesh->visible) continue;
            const auto bounds = sphereBounds(mesh->localBounds, *transform);
            if (!Math::isFinite(bounds.lower) || !Math::isFinite(bounds.upper))
                return Core::failure(Scene::SceneErrorCode::InvalidTransform);
            ids.push_back(entity);
            boxes.push_back(bounds);
        }
        return Core::success();
    };
    if (auto status = collect.operator()<Scene::MeshRenderer3D>(); !status) return status;
    if (auto status = collect.operator()<Scene::SkinnedMeshRenderer3D>(); !status) return status;
    if (ids.size() > (std::numeric_limits<u32>::max)() / 2U)
        return Core::failure(Core::CoreErrorCode::CapacityExceeded);
    std::vector<Core::u32> order(ids.size());
    for (Core::u32 i=0; i<order.size(); ++i) order[i]=i;
    std::vector<Node> nodes;
    if (!ids.empty()) nodes.reserve(ids.size()*2);
    auto build = [&](auto&& self, Core::u32 first, Core::u32 count) -> Core::u32 {
        Math::Aabb3 bounds = boxes[order[first]];
        for (Core::u32 i=1; i<count; ++i) bounds=merge(bounds,boxes[order[first+i]]);
        const Core::u32 index=static_cast<Core::u32>(nodes.size());
        nodes.push_back({.bounds=bounds,.first=first,.count=count});
        if(count<=4) return index;
        const auto extent=bounds.upper-bounds.lower;
        const int axis=extent.x>=extent.y && extent.x>=extent.z ? 0 : (extent.y>=extent.z ? 1 : 2);
        auto coordinate = [&](u32 item) {
            const auto position = center(boxes[item]);
            return axis == 0 ? position.x : (axis == 1 ? position.y : position.z);
        };
        const Core::u32 half=count/2;
        std::nth_element(order.begin()+first,order.begin()+first+half,order.begin()+first+count,
                         [&](u32 a, u32 b) {
                             const float ca = coordinate(a), cb = coordinate(b);
                             return ca == cb ? ids[a] < ids[b] : ca < cb;
                         });
        nodes[index].left=self(self,first,half);
        nodes[index].right=self(self,first+half,count-half);
        nodes[index].count=0;
        return index;
    };
    if(!ids.empty()) build(build,0,static_cast<Core::u32>(ids.size()));
    m_ids.swap(ids);m_bounds.swap(boxes);m_order.swap(order);m_nodes.swap(nodes);
    m_owner = world.owner();
    m_renderRevision = world.renderRevision();
    return Core::success();
} catch(const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }

Core::Status SpatialIndex3D::query(const Scene::World& world,const Math::Aabb3& bounds,
                                    std::span<SpatialHit3D> output,Core::u32& written,Core::u32& remaining) const noexcept
{
    written=remaining=0;
    if(!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if(world.owner()!=m_owner) return Core::failure(Scene::SceneErrorCode::WrongWorld);
    if (world.renderRevision() != m_renderRevision)
        return Core::failure(Scene::SceneErrorCode::InvalidComponent,"Spatial index must be rebuilt after scene mutation");
    if(!Math::isFinite(bounds.lower)||!Math::isFinite(bounds.upper)||bounds.lower.x>bounds.upper.x||
       bounds.lower.y>bounds.upper.y||bounds.lower.z>bounds.upper.z) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if(m_nodes.empty()) return Core::success();
    const auto origin = center(bounds);
    auto visit=[&](auto&& self,Core::u32 index)->void {
        const auto& node=m_nodes[index];
        if(!intersects(node.bounds,bounds)) return;
        if(node.count) for(Core::u32 i=0;i<node.count;++i) {
            const auto item=m_order[node.first+i];if(!intersects(m_bounds[item],bounds)) continue;
            if (written < output.size()) output[written++] = {m_ids[item], distanceSquared(origin, center(m_bounds[item]))};
            else ++remaining;
        } else { self(self,node.left);self(self,node.right); }
    };
    visit(visit,0);
    std::ranges::sort(output.begin(),output.begin()+written,{},&SpatialHit3D::entity);
    return Core::success();
}

Core::Status MeshLodController3D::bind(Scene::World& world,Scene::EntityId entity,
                                       std::span<const MeshLodLevel3D> levels,float hysteresis)
try {
    if(!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (entity.owner() != world.owner()) return Core::failure(Scene::SceneErrorCode::WrongWorld);
    const auto* mesh=world.meshRenderer3D(entity);
    if(!mesh||levels.empty()||!std::isfinite(hysteresis)||hysteresis<0) return Core::failure(Scene::SceneErrorCode::InvalidComponent);
    float previous=0;
    for(const auto& level:levels) {
        if(!std::isfinite(level.maximumDistanceMeters)||level.maximumDistanceMeters<=previous||!level.mesh||!level.material)
            return Core::failure(Scene::SceneErrorCode::InvalidComponent);
        previous=level.maximumDistanceMeters;
    }
    Entry entry{.entity=entity,.base=*mesh,.levels={levels.begin(),levels.end()},.hysteresis=hysteresis};
    auto it=std::ranges::lower_bound(m_entries,entity,{},&Entry::entity);
    if(it!=m_entries.end()&&it->entity==entity) return Core::failure(Core::CoreErrorCode::AlreadyExists);
    it = m_entries.insert(it, std::move(entry));
    if (auto status = world.setMeshRenderer3D(entity, selectMesh(it->base, it->levels.front())); !status) {
        m_entries.erase(it);
        return status;
    }
    return Core::success();
} catch(const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }

Core::Status MeshLodController3D::update(Scene::World& world,Scene::EntityId entity,Math::Vec3 camera)
{
    if(!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (entity.owner() != world.owner()) return Core::failure(Scene::SceneErrorCode::WrongWorld);
    auto it=std::ranges::lower_bound(m_entries,entity,{},&Entry::entity);
    if(it==m_entries.end()||it->entity!=entity||!world.contains(entity)||!Math::isFinite(camera))
        return Core::failure(Scene::SceneErrorCode::InvalidEntity);
    const auto* mesh = world.meshRenderer3D(entity);
    if (!mesh) return Core::failure(Scene::SceneErrorCode::InvalidComponent);
    const auto* transform=world.worldTransform(entity);
    if(!transform) return Core::failure(Scene::SceneErrorCode::InvalidTransform);
    const auto d = std::sqrt(distanceSquared(transform->position, camera));
    auto selected=it->selected;
    while (selected + 1 < it->levels.size() &&
           d > static_cast<double>(it->levels[selected].maximumDistanceMeters) + it->hysteresis) ++selected;
    while (selected > 0 &&
           d < static_cast<double>(it->levels[selected - 1].maximumDistanceMeters) - it->hysteresis) --selected;
    if(selected==it->selected) return Core::success();
    if (auto status = world.setMeshRenderer3D(entity, selectMesh(*mesh, it->levels[selected])); !status) return status;
    it->selected=selected;return Core::success();
}
Core::Status MeshLodController3D::clear(Scene::World& world,Scene::EntityId entity)
{
    if(!world.isOwnerThread()) return Core::failure(Scene::SceneErrorCode::WrongOwnerThread);
    if (entity.owner() != world.owner()) return Core::failure(Scene::SceneErrorCode::WrongWorld);
    auto it=std::ranges::lower_bound(m_entries,entity,{},&Entry::entity);
    if(it==m_entries.end()||it->entity!=entity) return Core::failure(Core::CoreErrorCode::NotFound);
    if(world.contains(entity)) if(auto status=world.setMeshRenderer3D(entity,it->base);!status) return status;
    m_entries.erase(it);return Core::success();
}
Core::usize MeshLodController3D::selected(Scene::EntityId entity) const noexcept
{
    const auto it=std::ranges::lower_bound(m_entries,entity,{},&Entry::entity);
    return it!=m_entries.end()&&it->entity==entity?it->selected:0;
}
} // namespace Tina::Gameplay3D
