#pragma once

#include <tina/core/base/MoveOnlyFunction.hpp>
#include <tina/core/io/PackageFile.hpp>
#include <tina/core/io/WriteFile.hpp>

namespace Tina::Core::Detail {

// A synchronous publisher may stop before replacement and return its own error.
// The phase is diagnostic only. No callback runs after the commit point.
using AtomicWriteCheckpoint = MoveOnlyFunction<Status(std::string_view phase)>;
inline constexpr usize AtomicWriteChunkBytes = 1024U * 1024U;

[[nodiscard]] Status writePackageFile(std::string_view utf8Path,
                                      std::span<const PackageWriteEntry> entries,
                                      PackageWriteConfig config, AtomicWriteCheckpoint checkpoint);

[[nodiscard]] Status writeFileParts(std::string_view utf8Path,
                                    std::span<const std::span<const std::byte>> parts,
                                    WriteFileConfig config, AtomicWriteCheckpoint checkpoint);

} // namespace Tina::Core::Detail
