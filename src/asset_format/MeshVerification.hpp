#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/SkinnedMeshPayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>

#include <algorithm>
#include <span>
#include <string_view>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Result<StaticMeshPayloadView> parseStaticMeshPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);
[[nodiscard]] Core::Result<SkinnedMeshPayloadView> parseSkinnedMeshPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);

// A range can address a single stream or the same vertices in both skin influence arrays.
template <Core::usize BlockSize, class Validate>
[[nodiscard]] Core::Status validateMeshRanges(Core::usize size, Core::Detail::HashCheckpoint* checkpoint,
                                              std::string_view phase, Validate validate)
{
    static_assert(BlockSize > 0);
    if (!checkpoint || !*checkpoint) return validate(0U, size);

    for (Core::usize first = 0; first < size;)
    {
        if (auto status = (*checkpoint)(phase); !status) return status;
        const auto count = (std::min)(size - first, BlockSize);
        if (auto status = validate(first, count); !status) return status;
        first += count;
    }
    return Core::success();
}

template <Core::usize Stride, class T, class Validate>
[[nodiscard]] Core::Status validateMeshBlocks(std::span<const T> values, Core::Detail::HashCheckpoint* checkpoint,
                                              std::string_view phase, Validate validate)
{
    // Round down to whole records so each tangent starts at the same offset in its vertex.
    constexpr auto blockSize = Core::Detail::HashChunkBytes / (Stride * sizeof(T)) * Stride;
    return validateMeshRanges<blockSize>(values.size(), checkpoint, phase, [&](Core::usize first, Core::usize count) {
        return validate(values.subspan(first, count));
    });
}

} // namespace Tina::AssetFormat::Detail
