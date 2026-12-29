#pragma once

#include "../core/hash/ContentHashStream.hpp"

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>

#include <filesystem>
#include <vector>

namespace Tina::Asset::GltfDetail {

inline constexpr Core::u64 MaxExternalFileBytes = 64ULL * 1024U * 1024U;
inline constexpr Core::u64 MaxExternalBufferBytes = 256ULL * 1024U * 1024U;
inline constexpr Core::u64 MaxExternalImageBytes = 256ULL * 1024U * 1024U;

struct ExternalSourceFile final {
    std::filesystem::path relativePath;
    Core::u64 minimumBytes = 0;
    bool isBuffer = false;
};

// Reads only the primary document. The caller owns checking and copying physical dependencies.
[[nodiscard]] Core::Result<std::vector<ExternalSourceFile>> listExternalSourceFiles(
    const std::filesystem::path& primary, Core::Detail::HashCheckpoint& checkpoint);

} // namespace Tina::Asset::GltfDetail
