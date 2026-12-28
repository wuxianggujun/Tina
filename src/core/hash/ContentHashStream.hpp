#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

namespace Tina::Core::Detail {

// Hash a logical byte sequence in order. readExact returns exactly the requested
// bytes, valid until the next call. It can reuse scratch or fill a retained snapshot.
[[nodiscard]] Result<ContentHash> digestContentHashStreamV1(
    usize byteCount, usize chunkBytes,
    MoveOnlyFunction<Result<std::span<const std::byte>>(usize)> readExact);

} // namespace Tina::Core::Detail
