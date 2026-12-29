#pragma once

#include "../core/hash/ContentHashStream.hpp"
#include <tina/asset_format/SkinnedMeshPayload.hpp>
#include <tina/asset_format/StaticMeshPayload.hpp>

#include <algorithm>
#include <bit>
#include <span>
#include <string_view>
#include <vector>

namespace Tina::AssetFormat::Detail {

[[nodiscard]] Core::Result<std::vector<std::byte>> writeStaticMeshPayloadBytes(
    const StaticMeshPayloadDesc& desc, Core::Detail::HashCheckpoint* checkpoint);
[[nodiscard]] Core::Result<std::vector<std::byte>> writeSkinnedMeshPayloadBytes(
    const SkinnedMeshPayloadDesc& desc, Core::Detail::HashCheckpoint* checkpoint);

[[nodiscard]] Core::Result<StaticMeshPayloadView> parseStaticMeshPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);
[[nodiscard]] Core::Result<SkinnedMeshPayloadView> parseSkinnedMeshPayload(
    std::span<const std::byte> payload, Core::Detail::HashCheckpoint* checkpoint);

// A range can address a single stream or the same vertices in both skin influence arrays.
template <Core::usize BlockSize, class Process>
[[nodiscard]] Core::Status processMeshRanges(Core::usize size, Core::Detail::HashCheckpoint* checkpoint,
                                             std::string_view phase, Process process)
{
    static_assert(BlockSize > 0);
    if (!checkpoint || !*checkpoint) return process(0U, size);

    for (Core::usize first = 0; first < size;)
    {
        if (auto status = (*checkpoint)(phase); !status) return status;
        const auto count = (std::min)(size - first, BlockSize);
        if (auto status = process(first, count); !status) return status;
        first += count;
    }
    return Core::success();
}

// The caller reserves the checked final size. Append only complete scalars, so
// cancellation never requires touching the rest of a large output allocation.
template <class T, class WriteScalar>
[[nodiscard]] Core::Status appendMeshStream(std::vector<std::byte>& bytes, std::span<const T> values,
                                            Core::Detail::HashCheckpoint* checkpoint, std::string_view phase,
                                            WriteScalar writeScalar)
{
    constexpr auto blockSize = Core::Detail::HashChunkBytes / sizeof(T);
    return processMeshRanges<blockSize>(values.size(), checkpoint, phase, [&](Core::usize first, Core::usize count) {
        const auto block = values.subspan(first, count);
        if constexpr (std::endian::native == std::endian::little)
        {
            const auto raw = std::as_bytes(block);
            bytes.insert(bytes.end(), raw.data(), raw.data() + raw.size());
        }
        else
        {
            auto offset = bytes.size();
            bytes.resize(offset + block.size_bytes());
            for (const auto value : block)
            {
                writeScalar(bytes, offset, value);
                offset += sizeof(T);
            }
        }
        return Core::success();
    });
}

template <Core::usize Stride, class T, class Validate>
[[nodiscard]] Core::Status validateMeshBlocks(std::span<const T> values, Core::Detail::HashCheckpoint* checkpoint,
                                              std::string_view phase, Validate validate)
{
    // Round down to whole records so each tangent starts at the same offset in its vertex.
    constexpr auto blockSize = Core::Detail::HashChunkBytes / (Stride * sizeof(T)) * Stride;
    return processMeshRanges<blockSize>(values.size(), checkpoint, phase, [&](Core::usize first, Core::usize count) {
        return validate(values.subspan(first, count));
    });
}

} // namespace Tina::AssetFormat::Detail
