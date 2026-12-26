#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>

#include <optional>
#include <span>

namespace Tina::Render::Bgfx {

struct BgfxTransientVertexRequest final {
    u32 count = 0;
    u16 stride = 0;
};

[[nodiscard]] Core::Result<u32> checkedTransientVertexBudget(std::span<const BgfxTransientVertexRequest> requests);

[[nodiscard]] Core::Result<u32> checkedTransientIndexBudget(std::span<const u32> indexCounts);

struct TransientBudgetOverrun final {
    bool vertex;
    u64 requiredBytes;
    u64 availableBytes;
};

// Vertex budget already includes per-request alignment. The index API still
// counts elements, so widen before converting a combined request to bytes.
[[nodiscard]] constexpr std::optional<TransientBudgetOverrun>
transientBudgetOverrun(u32 vertexBytes, u32 indexCount, u32 vertexLimit, u32 indexLimit) noexcept
{
    if (vertexBytes > vertexLimit) return TransientBudgetOverrun{true, vertexBytes, vertexLimit};
    const u64 indexBytes = static_cast<u64>(indexCount) * sizeof(u32);
    if (indexBytes > indexLimit) return TransientBudgetOverrun{false, indexBytes, indexLimit};
    return std::nullopt;
}

} // namespace Tina::Render::Bgfx
