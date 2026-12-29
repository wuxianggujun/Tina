#include "GltfFileSnapshot.hpp"
#include "SourceImportCook.hpp"
#include "core/hash/ContentHashStream.hpp"
#include <tina/core/base/Types.hpp>

#include <tina/asset/AssetErrors.hpp>

#include <algorithm>
#include <limits>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <fstream>
#endif

namespace Tina::Asset::GltfDetail {

std::filesystem::path snapshotContainmentPath(std::filesystem::path path)
{
#if defined(_WIN32)
    if (path.empty())
    {
        return path;
    }
    const std::wstring& native = path.native();
    if (native.starts_with(L"\\\\?\\"))
    {
        return path;
    }
    if (native.starts_with(L"\\\\"))
    {
        return std::filesystem::path{L"\\\\?\\UNC\\" + native.substr(2)};
    }
    return std::filesystem::path{L"\\\\?\\" + native};
#else
    return path;
#endif
}

namespace {

[[nodiscard]] bool samePathComponent(const std::filesystem::path& left,
                                     const std::filesystem::path& right)
{
#if defined(_WIN32)
    const std::wstring& leftText = left.native();
    const std::wstring& rightText = right.native();
    if (leftText.size() > static_cast<Tina::Core::usize>((std::numeric_limits<int>::max)()) ||
        rightText.size() > static_cast<Tina::Core::usize>((std::numeric_limits<int>::max)()))
    {
        return false;
    }
    // Final handle paths carry the filesystem's canonical component spelling. Exact comparison
    // also preserves containment on NTFS directories with case sensitivity enabled.
    return CompareStringOrdinal(leftText.data(), static_cast<int>(leftText.size()),
                                rightText.data(), static_cast<int>(rightText.size()), FALSE) == CSTR_EQUAL;
#else
    return left == right;
#endif
}

[[nodiscard]] bool isStrictlyContained(const std::filesystem::path& root,
                                       const std::filesystem::path& candidate)
{
    const std::filesystem::path normalizedRoot = root.lexically_normal();
    const std::filesystem::path normalizedCandidate = candidate.lexically_normal();
    auto rootIt = normalizedRoot.begin();
    auto candidateIt = normalizedCandidate.begin();
    while (rootIt != normalizedRoot.end())
    {
        if (candidateIt == normalizedCandidate.end() || !samePathComponent(*rootIt, *candidateIt))
        {
            return false;
        }
        ++rootIt;
        ++candidateIt;
    }
    return candidateIt != normalizedCandidate.end();
}

[[nodiscard]] Core::Result<Tina::Core::usize> bytesToRead(Tina::Core::u64 fileSize,
                                                    Tina::Core::u64 maxFileBytes,
                                                    Tina::Core::u64 requestedBytes,
                                                    bool allowShorterFile)
{
    if ((fileSize == 0 && !(allowShorterFile && requestedBytes > 0)) ||
        fileSize > maxFileBytes ||
        (!allowShorterFile && requestedBytes > fileSize))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "glTF source file size is outside the configured limit");
    }
    const Tina::Core::u64 readBytes =
        requestedBytes == 0 ? fileSize : (std::min)(requestedBytes, fileSize);
    if (readBytes > static_cast<Tina::Core::u64>((std::numeric_limits<Tina::Core::usize>::max)()))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "glTF source file size exceeds addressable memory");
    }
    return static_cast<Tina::Core::usize>(readBytes);
}

#if defined(_WIN32)

class UniqueHandle final {
public:
    explicit UniqueHandle(HANDLE value) noexcept : m_value(value) {}
    ~UniqueHandle()
    {
        if (m_value != INVALID_HANDLE_VALUE)
        {
            CloseHandle(m_value);
        }
    }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept { return m_value; }

private:
    HANDLE m_value = INVALID_HANDLE_VALUE;
};

[[nodiscard]] Core::Result<std::filesystem::path> finalPathForHandle(HANDLE handle)
{
    constexpr DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    const DWORD required = GetFinalPathNameByHandleW(handle, nullptr, 0, flags);
    if (required == 0)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to resolve opened glTF source path");
    }
    std::wstring path(static_cast<Tina::Core::usize>(required) + 1U, L'\0');
    const DWORD written = GetFinalPathNameByHandleW(handle, path.data(),
                                                    static_cast<DWORD>(path.size()), flags);
    if (written == 0 || static_cast<Tina::Core::usize>(written) >= path.size())
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to read opened glTF source path");
    }
    path.resize(written);
    return std::filesystem::path{std::move(path)}.lexically_normal();
}

template <class Snapshot, class ReadContents>
[[nodiscard]] Core::Result<Snapshot> readPlatformFileSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Tina::Core::u64 maxFileBytes,
    Tina::Core::u64 requestedBytes,
    bool allowShorterFile, const ReadContents& readContents)
{
    UniqueHandle file{CreateFileW(requestedPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.get() == INVALID_HANDLE_VALUE || GetFileType(file.get()) != FILE_TYPE_DISK)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to open regular glTF source file");
    }

    auto finalPath = finalPathForHandle(file.get());
    if (!finalPath)
    {
        return Core::failure(std::move(finalPath.error()));
    }
    if (containmentRoot != nullptr && !isStrictlyContained(*containmentRoot, *finalPath))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "opened glTF external file escapes authoring root");
    }

    BY_HANDLE_FILE_INFORMATION initialInfo{};
    if (!GetFileInformationByHandle(file.get(), &initialInfo))
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to query glTF source file identity");
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart < 0)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to query glTF source file size");
    }
    const Tina::Core::u64 fileSize = static_cast<Tina::Core::u64>(size.QuadPart);
    auto readSize = bytesToRead(fileSize, maxFileBytes, requestedBytes, allowShorterFile);
    if (!readSize)
    {
        return Core::failure(std::move(readSize.error()));
    }

    const auto readExact = [&file](std::span<std::byte> bytes) -> Core::Status {
        while (!bytes.empty())
        {
            const DWORD chunk = static_cast<DWORD>((std::min)(
                bytes.size(), static_cast<Core::usize>((std::numeric_limits<DWORD>::max)())));
            DWORD read = 0;
            if (!ReadFile(file.get(), bytes.data(), chunk, &read, nullptr) || read != chunk)
            {
                return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                     "failed to read complete glTF source file snapshot");
            }
            bytes = bytes.subspan(read);
        }
        return Core::success();
    };
    Snapshot result{.finalPath = std::move(*finalPath), .fileSize = fileSize};
    if (auto status = readContents(result, *readSize, readExact); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    BY_HANDLE_FILE_INFORMATION finalInfo{};
    if (!GetFileInformationByHandle(file.get(), &finalInfo) ||
        initialInfo.dwVolumeSerialNumber != finalInfo.dwVolumeSerialNumber ||
        initialInfo.nFileIndexHigh != finalInfo.nFileIndexHigh ||
        initialInfo.nFileIndexLow != finalInfo.nFileIndexLow ||
        initialInfo.nFileSizeHigh != finalInfo.nFileSizeHigh ||
        initialInfo.nFileSizeLow != finalInfo.nFileSizeLow ||
        initialInfo.ftLastWriteTime.dwHighDateTime != finalInfo.ftLastWriteTime.dwHighDateTime ||
        initialInfo.ftLastWriteTime.dwLowDateTime != finalInfo.ftLastWriteTime.dwLowDateTime)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "glTF source file changed while snapshot was read");
    }
    return result;
}

#elif defined(__linux__)

class UniqueFd final {
public:
    explicit UniqueFd(int value) noexcept : m_value(value) {}
    ~UniqueFd()
    {
        if (m_value >= 0)
        {
            ::close(m_value);
        }
    }

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    [[nodiscard]] int get() const noexcept { return m_value; }

private:
    int m_value = -1;
};

[[nodiscard]] Core::Result<std::filesystem::path> finalPathForFd(int fd)
{
    const std::string fdPath = "/proc/self/fd/" + std::to_string(fd);
    std::vector<char> path(256U);
    for (;;)
    {
        const ssize_t written = ::readlink(fdPath.c_str(), path.data(), path.size());
        if (written < 0)
        {
            return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                 "failed to resolve opened glTF source path");
        }
        if (static_cast<Tina::Core::usize>(written) < path.size())
        {
            const std::string_view finalText{path.data(), static_cast<Tina::Core::usize>(written)};
            if (finalText.ends_with(" (deleted)"))
            {
                return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                     "opened glTF source file was replaced during cook");
            }
            // Android bind-mounts /data/user/0 over /data/data. readlink(/proc/self/fd)
            // keeps the path the caller opened; std::filesystem::canonical of the
            // authoring root follows the other spelling. Compare canonical forms.
            std::filesystem::path resolved{finalText};
            resolved = resolved.lexically_normal();
            std::error_code errorCode;
            auto canonical = std::filesystem::canonical(resolved, errorCode);
            return errorCode ? resolved : canonical;
        }
        if (path.size() > 1024U * 1024U)
        {
            return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                 "opened glTF source path is too long");
        }
        path.resize(path.size() * 2U);
    }
}

template <class Snapshot, class ReadContents>
[[nodiscard]] Core::Result<Snapshot> readPlatformFileSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Tina::Core::u64 maxFileBytes,
    Tina::Core::u64 requestedBytes,
    bool allowShorterFile, const ReadContents& readContents)
{
    UniqueFd file{::open(requestedPath.c_str(), O_RDONLY | O_CLOEXEC)};
    if (file.get() < 0)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to open regular glTF source file");
    }

    struct stat info {};
    if (::fstat(file.get(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "opened glTF source is not a regular file");
    }
    auto finalPath = finalPathForFd(file.get());
    if (!finalPath)
    {
        return Core::failure(std::move(finalPath.error()));
    }
    if (containmentRoot != nullptr && !isStrictlyContained(*containmentRoot, *finalPath))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "opened glTF external file escapes authoring root");
    }

    const Tina::Core::u64 fileSize = static_cast<Tina::Core::u64>(info.st_size);
    auto readSize = bytesToRead(fileSize, maxFileBytes, requestedBytes, allowShorterFile);
    if (!readSize)
    {
        return Core::failure(std::move(readSize.error()));
    }

    const auto readExact = [&file](std::span<std::byte> bytes) -> Core::Status {
        while (!bytes.empty())
        {
            const ssize_t read = ::read(file.get(), bytes.data(), bytes.size());
            if (read < 0 && errno == EINTR)
            {
                continue;
            }
            if (read <= 0)
            {
                return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                     "failed to read complete glTF source file snapshot");
            }
            bytes = bytes.subspan(static_cast<Core::usize>(read));
        }
        return Core::success();
    };
    Snapshot result{.finalPath = std::move(*finalPath), .fileSize = fileSize};
    if (auto status = readContents(result, *readSize, readExact); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    struct stat finalInfo {};
    if (::fstat(file.get(), &finalInfo) != 0 || info.st_dev != finalInfo.st_dev ||
        info.st_ino != finalInfo.st_ino || info.st_size != finalInfo.st_size ||
        info.st_mtim.tv_sec != finalInfo.st_mtim.tv_sec ||
        info.st_mtim.tv_nsec != finalInfo.st_mtim.tv_nsec ||
        info.st_ctim.tv_sec != finalInfo.st_ctim.tv_sec ||
        info.st_ctim.tv_nsec != finalInfo.st_ctim.tv_nsec)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "glTF source file changed while snapshot was read");
    }
    return result;
}

#else

template <class Snapshot, class ReadContents>
[[nodiscard]] Core::Result<Snapshot> readPlatformFileSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Tina::Core::u64 maxFileBytes,
    Tina::Core::u64 requestedBytes,
    bool allowShorterFile, const ReadContents& readContents)
{
    std::error_code ec;
    const std::filesystem::path finalPath = std::filesystem::canonical(requestedPath, ec);
    if (ec || (containmentRoot != nullptr && !isStrictlyContained(*containmentRoot, finalPath)))
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "glTF source path is outside authoring root");
    }
    const Tina::Core::u64 fileSize = std::filesystem::file_size(finalPath, ec);
    if (ec)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to query glTF source file size");
    }
    auto readSize = bytesToRead(fileSize, maxFileBytes, requestedBytes, allowShorterFile);
    if (!readSize)
    {
        return Core::failure(std::move(readSize.error()));
    }
    std::ifstream input(finalPath, std::ios::binary);
    if (!input)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "failed to open glTF source file");
    }
    const auto readExact = [&input](std::span<std::byte> bytes) -> Core::Status {
        input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!input || static_cast<Core::usize>(input.gcount()) != bytes.size())
        {
            return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                                 "failed to read complete glTF source file snapshot");
        }
        return Core::success();
    };
    Snapshot result{.finalPath = finalPath, .fileSize = fileSize};
    if (auto status = readContents(result, *readSize, readExact); !status)
    {
        return Core::failure(std::move(status.error()));
    }
    return result;
}

#endif

template <class Snapshot, class ReadContents>
[[nodiscard]] Core::Result<Snapshot> readSnapshot(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path* containmentRoot,
    Core::u64 maxFileBytes, Core::u64 requestedBytes,
    bool allowShorterFile, const ReadContents& readContents) noexcept
{
    if (requestedPath.empty() || maxFileBytes == 0 || requestedBytes > maxFileBytes)
    {
        return Core::failure(AssetErrorCode::InvalidCatalogConfig,
                             "invalid glTF source snapshot request");
    }
    try
    {
        return readPlatformFileSnapshot<Snapshot>(requestedPath, containmentRoot, maxFileBytes,
                                                  requestedBytes, allowShorterFile, readContents);
    }
    catch (const std::bad_alloc&)
    {
        return Core::failure(AssetErrorCode::AllocationFailed,
                             "glTF source snapshot allocation failed");
    }
    catch (const std::filesystem::filesystem_error&)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "glTF source snapshot filesystem operation failed");
    }
    catch (...)
    {
        return Core::failure(AssetErrorCode::CatalogFileLoadFailed,
                             "unexpected glTF source snapshot failure");
    }
}

constexpr Core::usize SourceChunkBytes = 1024U * 1024U;

template <class ReadExact>
[[nodiscard]] Core::Result<std::span<const std::byte>> readSourceChunk(
    std::span<std::byte> chunk, const ReadExact& readExact, Core::CancellationToken cancellation)
{
    if (auto stopped = Detail::checkStopped(cancellation); !stopped)
        return Core::failure(std::move(stopped.error()));
    if (auto status = readExact(chunk); !status)
        return Core::failure(std::move(status.error()));
    if (auto stopped = Detail::checkStopped(cancellation); !stopped)
        return Core::failure(std::move(stopped.error()));
    return std::span<const std::byte>{chunk};
}

} // namespace

Core::Result<FileSnapshot> readFileSnapshot(const std::filesystem::path& requestedPath,
                                            const std::filesystem::path* containmentRoot,
                                            Core::u64 maxFileBytes,
                                            Core::Detail::HashCheckpoint* checkpoint) noexcept
{
    return readSnapshot<FileSnapshot>(requestedPath, containmentRoot, maxFileBytes, 0,
        false, [&](FileSnapshot& result, Core::usize size, const auto& readExact) -> Core::Status {
            if (checkpoint == nullptr || !*checkpoint)
            {
                result.bytes.resize(size);
                return readExact(std::span{result.bytes});
            }
            if (auto status = (*checkpoint)("primaryReserve"); !status) return status;
            result.bytes.reserve(size);
            while (result.bytes.size() < size)
            {
                if (auto status = (*checkpoint)("primaryRead"); !status) return status;
                const auto count = (std::min)(size - result.bytes.size(), SourceChunkBytes);
                result.bytes.resize(result.bytes.size() + count);
                if (auto status = readExact(std::span{result.bytes}.last(count)); !status) return status;
            }
            return (*checkpoint)("primaryComplete");
        });
}

Core::Result<ExternalBufferSnapshot> readExternalBufferSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::usize declaredBytes, bool capture,
    Core::MoveOnlyFunction<Core::Result<std::span<std::byte>>(Core::u64)> prepare,
    Core::Detail::HashCheckpoint& checkpoint) noexcept
{
    if (!prepare || declaredBytes == 0)
        return Core::failure(AssetErrorCode::InvalidCatalogConfig, "invalid glTF external buffer request");

    const auto check = [&](std::string_view phase) {
        return checkpoint ? checkpoint(phase) : Core::success();
    };
    std::span<const std::byte> bytes;
    auto fingerprint = readSnapshot<FileFingerprint>(requestedPath, &containmentRoot, maxFileBytes,
        declaredBytes, false, [&](FileFingerprint& result, Core::usize size, const auto& readExact) -> Core::Status {
            if (auto status = check("bufferAllocate"); !status)
                return status;
            auto storage = prepare(result.fileSize);
            if (!storage)
                return Core::failure(std::move(storage.error()));
            if (storage->size() != size)
                return Core::failure(AssetErrorCode::InvalidCatalogConfig, "glTF external buffer size mismatch");
            bytes = *storage;
            auto remaining = *storage;
            const auto readChunk = [&](Core::usize count) -> Core::Result<std::span<const std::byte>> {
                if (auto status = check("bufferRead"); !status)
                    return Core::failure(std::move(status.error()));
                const auto chunk = remaining.first(count);
                if (auto status = readExact(chunk); !status)
                    return Core::failure(std::move(status.error()));
                remaining = remaining.subspan(count);
                if (capture)
                {
                    if (auto status = check("bufferHash"); !status)
                        return Core::failure(std::move(status.error()));
                }
                return std::span<const std::byte>{chunk};
            };
            if (capture)
            {
                auto digest = Core::Detail::digestContentHashStreamV1(size, SourceChunkBytes, readChunk);
                if (!digest)
                    return Core::failure(std::move(digest.error()));
                result.contentHash = *digest;
            }
            else
            {
                while (!remaining.empty())
                {
                    if (auto chunk = readChunk((std::min)(remaining.size(), SourceChunkBytes)); !chunk)
                        return Core::failure(std::move(chunk.error()));
                }
            }
            return check("bufferComplete");
        });
    if (!fingerprint)
        return Core::failure(std::move(fingerprint.error()));
    return ExternalBufferSnapshot{bytes, fingerprint->contentHash};
}

Core::Result<FileSnapshot> readCapturedFileSnapshot(
    const std::filesystem::path& requestedPath, const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, CapturedFileKind kind, Core::Detail::HashCheckpoint& checkpoint) noexcept
{
    const bool image = kind == CapturedFileKind::ExternalImage;
    const auto check = [&](std::string_view phase) {
        return checkpoint ? checkpoint(phase) : Core::success();
    };
    return readSnapshot<FileSnapshot>(requestedPath, &containmentRoot, maxFileBytes, 0,
        false, [&](FileSnapshot& result, Core::usize size, const auto& readExact) -> Core::Status {
            if (auto status = check(image ? "imageReserve" : "primaryReserve"); !status)
                return status;
            auto& bytes = result.bytes;
            bytes.reserve(size);
            auto digest = Core::Detail::digestContentHashStreamV1(size, SourceChunkBytes,
                [&](Core::usize count) -> Core::Result<std::span<const std::byte>> {
                    if (auto status = check(image ? "imageResize" : "primaryResize"); !status)
                        return Core::failure(std::move(status.error()));
                    bytes.resize(bytes.size() + count);
                    if (auto status = check(image ? "imageRead" : "primaryRead"); !status)
                        return Core::failure(std::move(status.error()));
                    const auto chunk = std::span{bytes}.last(count);
                    if (auto status = readExact(chunk); !status)
                        return Core::failure(std::move(status.error()));
                    if (auto status = check(image ? "imageHash" : "primaryHash"); !status)
                        return Core::failure(std::move(status.error()));
                    return std::span<const std::byte>{chunk};
                });
            if (!digest)
                return Core::failure(std::move(digest.error()));
            result.contentHash = *digest;
            return check(image ? "imageComplete" : "primaryComplete");
        });
}

Core::Result<FileFingerprint> readFileFingerprint(
    const std::filesystem::path& requestedPath,
    const std::filesystem::path& containmentRoot,
    Core::u64 maxFileBytes, Core::u64 expectedBytes, bool prefix,
    Core::CancellationToken cancellation) noexcept
{
    return readSnapshot<FileFingerprint>(requestedPath, &containmentRoot, maxFileBytes,
        prefix ? expectedBytes : 0U, prefix,
        [=](FileFingerprint& result, Core::usize size, const auto& readExact) -> Core::Status {
            if (auto stopped = Detail::checkStopped(cancellation); !stopped)
                return stopped;

            std::vector<std::byte> buffer((std::min)(size, SourceChunkBytes));
            const auto readChunk = [&](Core::usize count) {
                return readSourceChunk(std::span{buffer}.first(count), readExact, cancellation);
            };

            // Preserve read errors and the final identity check even on size drift.
            if (result.fileSize < expectedBytes || (!prefix && result.fileSize != expectedBytes))
            {
                while (size != 0)
                {
                    const auto count = (std::min)(size, buffer.size());
                    if (auto chunk = readChunk(count); !chunk)
                        return Core::failure(std::move(chunk.error()));
                    size -= count;
                }
                return Core::success();
            }
            auto digest = Core::Detail::digestContentHashStreamV1(size, buffer.size(), readChunk);
            if (!digest)
                return Core::failure(std::move(digest.error()));
            result.contentHash = *digest;
            return Core::success();
        });
}

} // namespace Tina::Asset::GltfDetail
