#pragma once

#include <tina/core/io/ReadFile.hpp>

namespace Tina::Core::Detail {

// Same validation and exact-length read as readFile. A consumer that owns a
// std::vector can take the buffer directly without copying across allocators.
[[nodiscard]] Result<std::vector<std::byte>> readFileBytes(std::string_view utf8Path,
                                                          u64 maxBytes = MaxReadFileBytes);

} // namespace Tina::Core::Detail
