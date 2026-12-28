#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/hash/ContentHashDigest.hpp>

namespace Tina::Core::Detail {

// Hash one logical byte sequence, reusing scratch. readExact must fill the entire
// borrowed span or return an error. Neither the reader nor its buffer is retained.
[[nodiscard]] Result<ContentHash> digestContentHashStreamV1(
    usize byteCount, std::span<std::byte> scratch,
    MoveOnlyFunction<Status(std::span<std::byte>)> readExact);

} // namespace Tina::Core::Detail
