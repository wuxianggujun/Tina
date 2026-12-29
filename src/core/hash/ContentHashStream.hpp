#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

#include <string_view>

namespace Tina::Core::Detail {

// Hash a logical byte sequence in order. readExact returns exactly the requested
// bytes, valid until the next call. It can reuse scratch or fill a retained snapshot.
[[nodiscard]] Result<ContentHash> digestContentHashStreamV1(
    usize byteCount, usize chunkBytes,
    MoveOnlyFunction<Result<std::span<const std::byte>>(usize)> readExact);

// Borrowed for one synchronous scan. Without a checkpoint, keep the one-shot digest.
using HashCheckpoint = MoveOnlyFunction<Status(std::string_view phase)>;
inline constexpr usize HashChunkBytes = 1024U * 1024U;

[[nodiscard]] Result<ContentHash> digestContentHashCheckedV1(
    std::span<const std::byte> bytes, HashCheckpoint* checkpoint, std::string_view phase,
    usize* processedBytes = nullptr);

// One digest over prefix followed by bytes, with no padding or scratch copy at the split.
[[nodiscard]] Result<ContentHash> digestContentHashPartsV1(
    std::span<const std::byte> prefix, std::span<const std::byte> bytes,
    HashCheckpoint* checkpoint, std::string_view phase);

} // namespace Tina::Core::Detail
