#pragma once

#include "core/hash/ContentHashStream.hpp"

#include <tina/core/io/PackageFile.hpp>

namespace Tina::Core::Detail {

// Uses the reader's normal cache and pin. Never retain the caller's checkpoint.
struct PackageFileAccess final {
    [[nodiscard]] static Result<PackageFileView> viewFile(const PackageReader& reader,
        std::string_view path, u64 maxBytes, HashCheckpoint* checkpoint);
};

} // namespace Tina::Core::Detail
