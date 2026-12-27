#pragma once

#include <tina/render/RenderDevice.hpp>

namespace Tina::Render::Bgfx {

struct BgfxTransientGeometryBytes final {
    u64 vertex = 0;
    u64 index = 0;

    // Append in allocation order. Instances and indexed draws share a vertex
    // cursor. All index allocations are u32 and use a separate cursor.
    [[nodiscard]] Core::Status append(u32 vertexCount, u16 stride, u32 indexCount = 0);
};

// Returns whether the request fits the configured limit; the most recent
// request and high-water marks are recorded even on rejection.
[[nodiscard]] bool recordTransientGeometryCheck(RenderGeometryBudget& budget, u64 frameIndex,
                                                BgfxTransientGeometryBytes request) noexcept;

} // namespace Tina::Render::Bgfx
