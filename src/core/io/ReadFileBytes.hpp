#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/io/ReadFile.hpp>

namespace Tina::Core::Detail {

using ReadFileCheckpoint = MoveOnlyFunction<Status(std::string_view phase)>;
inline constexpr usize ReadFileChunkBytes = 1024U * 1024U;

// Same validation and exact-length read as readFile. A consumer that owns a
// std::vector can take the buffer directly without copying across allocators.
// A borrowed checkpoint opts into chunked reads. Failure discards all bytes.
[[nodiscard]] Result<std::vector<std::byte>> readFileBytes(std::string_view utf8Path,
                                                          u64 maxBytes = MaxReadFileBytes,
                                                          ReadFileCheckpoint* checkpoint = nullptr);

} // namespace Tina::Core::Detail
