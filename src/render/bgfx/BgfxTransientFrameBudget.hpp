#pragma once

#include <tina/render/RenderDevice.hpp>

#include <span>

namespace Tina::Render::Bgfx {

struct BgfxTransientVertexRequest final {
    u32 count = 0;
    u16 stride = 0;
};

struct BgfxTransientGeometryBytes final {
    u64 vertex = 0;
    u64 index = 0;
};

[[nodiscard]] Core::Result<BgfxTransientGeometryBytes> measureTransientGeometry(
    std::span<const BgfxTransientVertexRequest> vertices, std::span<const u32> indices);

// Returns whether the request fits the configured limit; the most recent
// request and high-water marks are recorded even on rejection.
[[nodiscard]] bool recordTransientGeometryCheck(RenderGeometryBudget& budget, u64 frameIndex,
                                                BgfxTransientGeometryBytes request) noexcept;

} // namespace Tina::Render::Bgfx
