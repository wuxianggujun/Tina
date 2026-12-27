#pragma once

#include <tina/core/error/Result.hpp>
#include <tina/render/RenderSurface.hpp>

#include <optional>

namespace Tina::Render::Detail {

// Shared private protocol guard for backend-neutral render surface state.
class RenderSurfaceStateTracker final {
  public:
    RenderSurfaceStateTracker(const RenderSurfaceStateTracker&) = delete;
    RenderSurfaceStateTracker& operator=(const RenderSurfaceStateTracker&) = delete;
    RenderSurfaceStateTracker(RenderSurfaceStateTracker&&) noexcept = default;
    RenderSurfaceStateTracker& operator=(RenderSurfaceStateTracker&&) noexcept = default;

    [[nodiscard]] static Core::Result<RenderSurfaceStateTracker>
    create(const std::optional<RenderSurfaceState>& initialState);

    // Returns whether the validated state replaces the native window (ADR 0034).
    [[nodiscard]] Core::Result<bool> validate(const std::optional<RenderSurfaceState>& state) const;

    // Publish the same state after validation, with no intervening tracker commit.
    void commitValidated(const std::optional<RenderSurfaceState>& state) noexcept
    {
        committedState_ = state;
    }

    [[nodiscard]] const std::optional<RenderSurfaceState>& committedState() const noexcept
    {
        return committedState_;
    }

  private:
    explicit RenderSurfaceStateTracker(const std::optional<RenderSurfaceState>& initialState) noexcept;

    std::optional<RenderSurfaceState> committedState_{};
};

} // namespace Tina::Render::Detail
