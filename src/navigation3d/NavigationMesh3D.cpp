#include <tina/navigation3d/NavigationMesh3D.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <stdexcept>

namespace Tina::Navigation3D {
namespace {
float area(Math::Vec3 a, Math::Vec3 b, Math::Vec3 c) noexcept
{
    return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
}
}

Core::Result<NavigationMesh3D> NavigationMesh3D::Create(std::span<const Math::Vec3> vertices,
                                                        std::span<const Triangle> triangles)
try {
    if (triangles.empty()) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    NavigationMesh3D mesh;
    mesh.m_vertices.assign(vertices.begin(), vertices.end());
    mesh.m_faces.reserve(triangles.size());
    std::map<std::pair<Core::u32, Core::u32>, Core::usize> edges;
    for (auto triangle : triangles) {
        for (auto index : triangle) if (index >= vertices.size() || !Math::isFinite(vertices[index]))
            return Core::failure(Core::CoreErrorCode::InvalidArgument);
        const auto a = vertices[triangle[0]], b = vertices[triangle[1]], c = vertices[triangle[2]];
        const auto normal = area(a,b,c);
        if (!std::isfinite(normal) || std::abs(normal) < 1e-7F || !Math::isFinite(a + b + c))
            return Core::failure(Core::CoreErrorCode::InvalidArgument, "Invalid walkable triangle");
        const auto index = mesh.m_faces.size();
        mesh.m_faces.push_back({triangle, (a + b + c) / 3.F, {}});
        for (Core::usize i = 0; i < 3; ++i) {
            const auto [u,v] = std::minmax(triangle[i], triangle[(i + 1) % 3]);
            auto [it, added] = edges.emplace(std::pair{u,v}, index);
            if (added) continue;
            if (it->second == triangles.size()) return Core::failure(Core::CoreErrorCode::InvalidArgument, "Non-manifold edge");
            const auto midpoint = (vertices[u] + vertices[v]) * .5F;
            const auto width = std::hypot(vertices[u].x - vertices[v].x, vertices[u].z - vertices[v].z);
            if (!Math::isFinite(midpoint) || !std::isfinite(width)) return Core::failure(Core::CoreErrorCode::InvalidArgument);
            mesh.m_faces[index].edges.push_back({it->second, midpoint, width});
            mesh.m_faces[it->second].edges.push_back({index, midpoint, width});
            it->second = triangles.size();
        }
    }
    return mesh;
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::usize NavigationMesh3D::project(Math::Vec3& p, float height) const noexcept
{
    auto best = m_faces.size();
    float y = p.y;
    for (Core::usize i = 0; i < m_faces.size(); ++i) {
        const auto& ids = m_faces[i].indices;
        const auto a = m_vertices[ids[0]], b = m_vertices[ids[1]], c = m_vertices[ids[2]];
        const float divisor = area(a,b,c);
        const float u = area(p,b,c) / divisor, v = area(a,p,c) / divisor, w = 1.F - u - v;
        if (u < -1e-6F || v < -1e-6F || w < -1e-6F) continue;
        const float projected = a.y * u + b.y * v + c.y * w;
        const float offset = std::abs(projected - p.y);
        if (offset <= height) { best = i; height = offset; y = projected; }
    }
    p.y = y;
    return best;
}

Core::Result<std::vector<Math::Vec3>> NavigationMesh3D::path(Math::Vec3 start, Math::Vec3 goal,
                                                            float snapHeight, float radius) const
try {
    if (!Math::isFinite(start) || !Math::isFinite(goal) || !std::isfinite(snapHeight) || snapHeight < 0 ||
        !std::isfinite(radius) || radius < 0) return Core::failure(Core::CoreErrorCode::InvalidArgument);
    const auto source = project(start, snapHeight), target = project(goal, snapHeight);
    const auto count = m_faces.size();
    if (source == count || target == count) return Core::failure(Core::CoreErrorCode::NotFound);
    using Node = std::pair<float, Core::usize>;
    std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
    std::vector<float> cost(count, std::numeric_limits<float>::infinity());
    std::vector<Core::usize> parent(count, count);
    std::vector<Math::Vec3> via(count);
    open.emplace(0.F, source);
    cost[source] = 0;
    while (!open.empty()) {
        const auto [distance, current] = open.top(); open.pop();
        if (current == target) break;
        if (distance != cost[current]) continue;
        for (const auto& edge : m_faces[current].edges) {
            if (edge.width < radius * 2) continue;
            const float next = distance + Math::length(m_faces[current].center - edge.center) +
                               Math::length(m_faces[edge.to].center - edge.center);
            if (next >= cost[edge.to]) continue;
            cost[edge.to] = next;
            parent[edge.to] = current;
            via[edge.to] = edge.center;
            open.emplace(next, edge.to);
        }
    }
    if (!std::isfinite(cost[target])) return Core::failure(Core::CoreErrorCode::NotFound);
    std::vector<Math::Vec3> result{goal};
    for (auto i = target; i != source; i = parent[i]) result.push_back(via[i]);
    result.push_back(start);
    std::ranges::reverse(result);
    return result;
} catch (const std::bad_alloc&) { return Core::failure(Core::CoreErrorCode::OutOfMemory); }
  catch (const std::length_error&) { return Core::failure(Core::CoreErrorCode::CapacityExceeded); }

Core::Status NavigationAgent3D::route(const NavigationMesh3D& mesh, Math::Vec3 start, Math::Vec3 goal,
                                      float snapHeight, float radius)
{
    auto result = mesh.path(start, goal, snapHeight, radius);
    if (!result) return Core::failure(std::move(result.error()));
    m_path = std::move(*result);
    m_position = m_path.front();
    m_next = 1;
    return Core::success();
}
Core::Result<Math::Vec3> NavigationAgent3D::advance(float speed, float seconds)
{
    float remainingDistance = speed * seconds;
    if (m_path.empty() || speed < 0 || seconds < 0 || !std::isfinite(remainingDistance))
        return Core::failure(Core::CoreErrorCode::InvalidArgument);
    while (m_next < m_path.size()) {
        const auto delta = m_path[m_next] - m_position;
        const float distance = Math::length(delta);
        if (distance > remainingDistance) { m_position = m_position + delta * (remainingDistance / distance); break; }
        remainingDistance -= distance;
        m_position = m_path[m_next++];
    }
    return m_position;
}

Core::Result<Math::Vec3> avoidNeighbors3D(Math::Vec3 position, Math::Vec3 preferred,
                                         std::span<const SteeringNeighbor3D> neighbors,
                                         LocalAvoidanceConfig3D config) noexcept
{
    if (!Math::isFinite(position) || !Math::isFinite(preferred) ||
        !std::isfinite(config.neighborRadiusMeters) || config.neighborRadiusMeters <= 0 ||
        !std::isfinite(config.personalSpaceMeters) || config.personalSpaceMeters < 0 ||
        !std::isfinite(config.separationWeight) || config.separationWeight < 0 ||
        !std::isfinite(config.alignmentWeight) || config.alignmentWeight < 0 ||
        !std::isfinite(config.maximumSpeedMetersPerSecond) || config.maximumSpeedMetersPerSecond < 0)
        return Core::failure(Core::CoreErrorCode::InvalidArgument);
    Math::Vec3 separation{}, alignment{};
    Core::usize count = 0;
    for (const auto& neighbor : neighbors) {
        if (!Math::isFinite(neighbor.position) || !Math::isFinite(neighbor.velocity))
            return Core::failure(Core::CoreErrorCode::InvalidArgument);
        const auto away = position - neighbor.position;
        const auto distance = Math::length(away);
        if (distance >= config.neighborRadiusMeters) continue;
        ++count;
        if (config.personalSpaceMeters > 0 && distance < config.personalSpaceMeters && distance > 1e-5F)
            separation = separation + away / distance * ((config.personalSpaceMeters-distance) / config.personalSpaceMeters);
        else if (config.personalSpaceMeters > 0 && distance <= 1e-5F)
            separation.x += 1.F;
        alignment = alignment + neighbor.velocity;
    }
    if (count) alignment = alignment / static_cast<float>(count) - preferred;
    auto velocity = preferred + separation * config.separationWeight + alignment * config.alignmentWeight;
    const auto speed = Math::length(velocity);
    if (!Math::isFinite(velocity) || !std::isfinite(speed))
        return Core::failure(Core::CoreErrorCode::InvalidArgument);
    if (speed > config.maximumSpeedMetersPerSecond && speed > 0)
        velocity = velocity * (config.maximumSpeedMetersPerSecond/speed);
    return velocity;
}
} // namespace Tina::Navigation3D
