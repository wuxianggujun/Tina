#pragma once

#include "../core/hash/ContentHashStream.hpp"

#include <tina/core/base/CancellationSignal.hpp>
#include <tina/core/base/Types.hpp>
#include <tina/core/error/Result.hpp>
#include <tina/core/hash/ContentHash.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace Tina::Asset::GltfDetail {

struct FileSnapshot final {
    std::filesystem::path finalPath{};
    Tina::Core::u64 fileSize = 0;
    std::vector<std::byte> bytes{};
};

struct FileFingerprint final {
    std::filesystem::path finalPath{};
    Tina::Core::u64 fileSize = 0;
    Core::ContentHash contentHash{};
};

struct MediaFileSnapshot final {
    std::vector<std::byte> bytes{};
    Core::ContentHash contentHash{};
};

struct ExternalBufferSnapshot final {
    std::span<const std::byte> bytes{};
    Core::ContentHash contentHash{};
};

// GetFinalPathNameByHandleW returns extended-length paths (\\\\?\\C:\\... or
// \\\\?\\UNC\\server\\share\\...). Convert a canonical authoring root to that same
// representation before comparing it with a path obtained from the opened handle.
[[nodiscard]] std::filesystem::path snapshotContainmentPath(std::filesystem::path path);

// Opens once, validates the opened file's final path, then reads from that same handle.
// requestedBytes == 0 reads the complete file; otherwise the file may contain trailing bytes.
[[nodiscard]] Core::Result<FileSnapshot> readFileSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Tina::Core::u64 maxFileBytes,
    Tina::Core::u64 requestedBytes = 0) noexcept;

// Once the opened file and prefix are validated, prepare receives the full file size
// for budget accounting. The caller owns the returned storage even on read failure.
[[nodiscard]] Core::Result<ExternalBufferSnapshot> readExternalBufferSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::usize declaredBytes, bool capture,
    Core::MoveOnlyFunction<Core::Result<std::span<std::byte>>(Core::u64)> prepare,
    Core::Detail::HashCheckpoint& checkpoint) noexcept;

// Retain the complete encoded file for decoding and hash those same chunks as they arrive.
[[nodiscard]] Core::Result<MediaFileSnapshot> readMediaFileSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::CancellationToken cancellation) noexcept;

// Probe the same opened file without retaining its bytes. A size mismatch returns
// the observed file size and no digest. A prefix may have unconsumed trailing bytes.
[[nodiscard]] Core::Result<FileFingerprint> readFileFingerprint(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::u64 expectedBytes, bool prefix,
    Core::CancellationToken cancellation) noexcept;

} // namespace Tina::Asset::GltfDetail
