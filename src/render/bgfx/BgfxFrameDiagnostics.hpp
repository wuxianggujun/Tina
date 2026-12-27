#pragma once

#include <tina/render/RenderDevice.hpp>

#include <algorithm>
#include <chrono>

namespace Tina::Render::Bgfx {

// A small floor lets the backend adjust its buffers to observed peaks. The
// device's logical frame limits are enforced separately before any allocation.
struct BgfxTransientReservation final {
    u32 vertex = 0;
    u32 index = 0;

    [[nodiscard]] static constexpr BgfxTransientReservation forLimits(u32 vertexLimit, u32 indexLimit) noexcept
    {
        return {(std::min)(vertexLimit, 512U * 1024U), (std::min)(indexLimit, 128U * 1024U)};
    }
};

// Each shadow type ages independently. Failed attempts and suspended frames
// never call onPresent. Usage from any scene restarts the entire grace period.
struct BgfxShadowActivity final {
    static constexpr u32 IdlePresentLimit = 120;
    bool used = false;
    u32 idlePresents = 0;

    [[nodiscard]] bool onPresent(bool allocated) noexcept
    {
        if (!allocated || used)
        {
            idlePresents = 0;
            return false;
        }
        if (++idlePresents < IdlePresentLimit) return false;
        idlePresents = 0;
        return true;
    }
};

[[nodiscard]] inline std::optional<double> backendMilliseconds(i64 ticks, i64 frequency) noexcept
{
    if (ticks < 0 || frequency <= 0) return std::nullopt;
    return static_cast<double>(ticks) * 1000.0 / static_cast<double>(frequency);
}

using RenderClock = std::chrono::steady_clock;

[[nodiscard]] inline double millisecondsSince(RenderClock::time_point start) noexcept
{
    return std::chrono::duration<double, std::milli>(RenderClock::now() - start).count();
}

// Skinned uploads call the static mesh path. Account only the outer operation,
// including any failed work. The duration is CPU time, not a GPU transfer timer.
class BgfxUploadTimer final {
  public:
    BgfxUploadTimer(RenderFrameTiming& timing, bool& active) noexcept
        : timing_(timing), active_(active), outer_(!active)
    {
        if (outer_)
        {
            active_ = true;
            start_ = RenderClock::now();
        }
    }
    BgfxUploadTimer(const BgfxUploadTimer&) = delete;
    BgfxUploadTimer& operator=(const BgfxUploadTimer&) = delete;
    ~BgfxUploadTimer() noexcept
    {
        if (outer_)
        {
            timing_.uploadMilliseconds += millisecondsSince(start_);
            ++timing_.uploadCalls;
            active_ = false;
        }
    }

  private:
    RenderFrameTiming& timing_;
    bool& active_;
    bool outer_;
    RenderClock::time_point start_{};
};

} // namespace Tina::Render::Bgfx
