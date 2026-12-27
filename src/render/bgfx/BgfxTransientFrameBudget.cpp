#include "BgfxTransientFrameBudget.hpp"

#include <algorithm>
#include <limits>

namespace Tina::Render::Bgfx {

Core::Status BgfxTransientGeometryBytes::append(u32 vertexCount, u16 stride, u32 indexCount)
{
    if (vertexCount != 0 && stride == 0)
    {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Non-empty transient vertex requests require a non-zero stride");
    }
    // Match bx::strideAlign, including non-power-of-two layouts. Each Tina
    // frame starts at offset zero and fits in the configured minimum chunk
    // whenever the resulting byte demand is within the device budget.
    const u64 remainder = vertexCount == 0 ? 0 : vertex % stride;
    const u64 padding = remainder == 0 ? 0 : stride - remainder;
    const u64 vertexBytes = static_cast<u64>(vertexCount) * stride + padding;
    const u64 indexBytes = static_cast<u64>(indexCount) * sizeof(u32);
    constexpr u64 Maximum = (std::numeric_limits<u64>::max)();
    if (vertexBytes > Maximum - vertex || indexBytes > Maximum - index)
    {
        return Core::failure(RenderErrorCode::TransientBufferCapacityExceeded,
                             "Transient geometry byte demand exceeds the u64 range");
    }
    vertex += vertexBytes;
    index += indexBytes;
    return Core::success();
}

bool recordTransientGeometryCheck(RenderGeometryBudget& budget, u64 frameIndex,
                                  BgfxTransientGeometryBytes request) noexcept
{
    budget.lastCheckedFrameIndex = frameIndex;
    budget.requestedVertexBytes = request.vertex;
    budget.requestedIndexBytes = request.index;
    budget.peakRequestedVertexBytes = std::max(budget.peakRequestedVertexBytes, request.vertex);
    budget.peakRequestedIndexBytes = std::max(budget.peakRequestedIndexBytes, request.index);
    if (request.vertex > budget.vertexLimitBytes || request.index > budget.indexLimitBytes)
    {
        ++budget.rejectedByLimit;
        return false;
    }
    return true;
}

} // namespace Tina::Render::Bgfx
