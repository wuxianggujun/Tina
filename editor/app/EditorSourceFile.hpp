#pragma once

#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>

#include <filesystem>

namespace Tina::EditorApp::Detail {

// A path can name a different file by the time a background import is cancelled.
struct EditorSourceFileStamp final {
    Core::u64 volume{};
    Core::u64 file{};
    Core::u64 size{};
    Core::u64 modified{};
    bool operator==(const EditorSourceFileStamp&) const = default;
};

// Both operands must be normalized native paths. On Windows use the same
// ordinal case folding as the component checks in PathUtil.
struct EditorSourcePathLess final {
    bool operator()(const std::filesystem::path& left, const std::filesystem::path& right) const noexcept;
};

// status must come from symlink_status. Win32 has more reparse types than symlinks.
[[nodiscard]] bool isPhysicalImportFile(const std::filesystem::path& path,
                                        std::filesystem::file_status status) noexcept;
[[nodiscard]] Core::Result<EditorSourceFileStamp> sourceFileStamp(const std::filesystem::path& path);

// Used for both publishing a completed copy and undoing an uncommitted rename.
// A file created after preflight must win the destination name.
[[nodiscard]] Core::Status moveSourceFile(const std::filesystem::path& from,
                                         const std::filesystem::path& to);

} // namespace Tina::EditorApp::Detail
