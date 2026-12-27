#include "BgfxTransientFrameBudget.hpp"

#include <algorithm>
#include <limits>

namespace Tina::Render::Bgfx {
namespace {

[[nodiscard]] bool accumulateBytes(u64& total, u64 bytes) noexcept
{
    if (bytes > (std::numeric_limits<u64>::max)() - total) { return false; }
    total += bytes;
    return true;
}

} // namespace

Core::Result<BgfxTransientGeometryBytes> measureTransientGeometry(
    std::span<const BgfxTransientVertexRequest> vertices, std::span<const u32> indices)
{
    BgfxTransientGeometryBytes bytes{};
    for (const auto request : vertices)
    {
        if (request.count == 0U) { continue; }
        if (request.stride == 0U)
        {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Non-empty transient vertex requests require a non-zero stride");
        }
        const u64 stride = request.stride;
        if (!accumulateBytes(bytes.vertex, static_cast<u64>(request.count) * stride + stride - 1U))
        {
            return Core::failure(RenderErrorCode::TransientBufferCapacityExceeded,
                                 "Transient vertex byte demand exceeds the u64 range");
        }
    }
    for (const u32 count : indices)
    {
        if (!accumulateBytes(bytes.index, static_cast<u64>(count) * sizeof(u32)))
        {
            return Core::failure(RenderErrorCode::TransientBufferCapacityExceeded,
                                 "Transient index byte demand exceeds the u64 range");
        }
    }
    return bytes;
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
