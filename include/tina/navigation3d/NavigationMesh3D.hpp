#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/math/Vec.hpp>
#include <array>
#include <span>
#include <vector>

namespace Tina::Navigation3D {

// Indexed walkable triangles in Y-up world space. Shared edge indices define
// portals. Paths use portal midpoints so each leg stays in one convex triangle.
class NavigationMesh3D final {
  public:
    using Triangle = std::array<Core::u32, 3>;
    [[nodiscard]] static Core::Result<NavigationMesh3D> Create(std::span<const Math::Vec3> vertices,
                                                                std::span<const Triangle> triangles);
    [[nodiscard]] Core::Result<std::vector<Math::Vec3>> path(Math::Vec3 start, Math::Vec3 goal,
                                                             float snapHeight = 0.5F, float radius = 0) const;
  private:
    struct Portal final { Core::usize to; Math::Vec3 center; float width; };
    struct Face final { Triangle indices; Math::Vec3 center; std::vector<Portal> edges; };
    [[nodiscard]] Core::usize project(Math::Vec3& point, float snapHeight) const noexcept;
    std::vector<Math::Vec3> m_vertices;
    std::vector<Face> m_faces;
};

class NavigationAgent3D final {
  public:
    [[nodiscard]] Core::Status route(const NavigationMesh3D& mesh, Math::Vec3 start, Math::Vec3 goal,
                                     float snapHeight = 0.5F, float radius = 0);
    [[nodiscard]] Core::Result<Math::Vec3> advance(float speed, float seconds);
    [[nodiscard]] bool arrived() const noexcept { return !m_path.empty() && m_next == m_path.size(); }
    [[nodiscard]] Math::Vec3 position() const noexcept { return m_position; }
    [[nodiscard]] std::span<const Math::Vec3> remaining() const noexcept { return std::span(m_path).subspan(m_next); }
  private:
    std::vector<Math::Vec3> m_path;
    Math::Vec3 m_position{};
    Core::usize m_next = 0;
};

struct SteeringNeighbor3D final { Math::Vec3 position{}, velocity{}; };
struct LocalAvoidanceConfig3D final {
    float neighborRadiusMeters = 3;
    float personalSpaceMeters = 1;
    float separationWeight = 1;
    float alignmentWeight = 0.15F;
    float maximumSpeedMetersPerSecond = 5;
};
// Stateless velocity steering for a caller-owned neighbor set. It never moves
// an agent into the Scene or Physics world and has no global registry.
[[nodiscard]] Core::Result<Math::Vec3> avoidNeighbors3D(
    Math::Vec3 position, Math::Vec3 preferredVelocity,
    std::span<const SteeringNeighbor3D> neighbors, LocalAvoidanceConfig3D config = {}) noexcept;
} // namespace Tina::Navigation3D
