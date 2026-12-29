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
    Core::ContentHash contentHash{};
};

struct FileFingerprint final {
    std::filesystem::path finalPath{};
    Tina::Core::u64 fileSize = 0;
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

// Read the complete file from the validated handle without computing a digest.
[[nodiscard]] Core::Result<FileSnapshot> readFileSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Tina::Core::u64 maxFileBytes,
    Core::Detail::HashCheckpoint* checkpoint = nullptr) noexcept;

enum class CapturedFileKind { Primary, ExternalImage };

// Retain the whole file for parsing or decoding and hash each chunk as it arrives.
[[nodiscard]] Core::Result<FileSnapshot> readCapturedFileSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, CapturedFileKind kind, Core::Detail::HashCheckpoint& checkpoint) noexcept;

// Once the opened file and prefix are validated, prepare receives the full file size
// for budget accounting. The caller owns the returned storage even on read failure.
[[nodiscard]] Core::Result<ExternalBufferSnapshot> readExternalBufferSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::usize declaredBytes, bool capture,
    Core::MoveOnlyFunction<Core::Result<std::span<std::byte>>(Core::u64)> prepare,
    Core::Detail::HashCheckpoint& checkpoint) noexcept;

// Probe the same opened file without retaining its bytes. A size mismatch returns
// the observed file size and no digest. A prefix may have unconsumed trailing bytes.
[[nodiscard]] Core::Result<FileFingerprint> readFileFingerprint(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::u64 expectedBytes, bool prefix,
    Core::CancellationToken cancellation) noexcept;

} // namespace Tina::Asset::GltfDetail
