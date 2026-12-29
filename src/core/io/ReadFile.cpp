#include <tina/core/io/ReadFile.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/base/Types.hpp>

#include "PathUtil.hpp"
#include "ReadFileBytes.hpp"

#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#include <share.h>
#endif

namespace Tina::Core {
namespace {

[[nodiscard]] bool containsEmbeddedNul(std::string_view text) noexcept
{
    return text.find('\0') != std::string_view::npos;
}

[[nodiscard]] Error makeIoError(std::string_view message, std::error_code errorCode)
{
    Error error{CoreErrorCode::Io, message};
    if (errorCode)
    {
        error.setNativeCode(static_cast<i64>(errorCode.value()));
        error.addContext("native", errorCode.message());
    }
    return error;
}

struct FileToRead final {
    std::filesystem::path path;
    usize byteCount;
};

[[nodiscard]] Result<FileToRead> inspectFile(std::string_view utf8Path, u64 maxBytes)
{
    if (maxBytes == 0 || maxBytes > MaxReadFileBytes)
    {
        return failure(CoreErrorCode::InvalidArgument, "invalid read file config");
    }
    if (utf8Path.empty() || containsEmbeddedNul(utf8Path))
    {
        return failure(CoreErrorCode::InvalidArgument, "file path must be non-empty UTF-8 without embedded NUL");
    }
    if (!countStrictUtf8CodepointsWithoutNul(utf8Path))
    {
        return failure(CoreErrorCode::InvalidArgument, "file path is not strict UTF-8");
    }

    std::error_code errorCode;
    auto path = Detail::pathFromUtf8Bytes(utf8Path);
    const auto status = std::filesystem::status(path, errorCode);
    if (errorCode)
    {
        if (errorCode == std::errc::no_such_file_or_directory)
        {
            Error error{CoreErrorCode::NotFound, "file not found"};
            error.setNativeCode(static_cast<i64>(errorCode.value()));
            return failure(std::move(error));
        }
        if (errorCode == std::errc::permission_denied)
        {
            Error error{CoreErrorCode::PermissionDenied, "file permission denied"};
            error.setNativeCode(static_cast<i64>(errorCode.value()));
            return failure(std::move(error));
        }
        return failure(makeIoError("failed to query file status", errorCode));
    }
    if (!std::filesystem::exists(status))
    {
        return failure(CoreErrorCode::NotFound, "file not found");
    }
    if (!std::filesystem::is_regular_file(status))
    {
        return failure(CoreErrorCode::InvalidArgument, "path is not a regular file");
    }

    const auto fileSize = std::filesystem::file_size(path, errorCode);
    if (errorCode)
    {
        return failure(makeIoError("failed to query file size", errorCode));
    }
    if (fileSize > maxBytes)
    {
        return failure(CoreErrorCode::CapacityExceeded, "file exceeds maxBytes limit");
    }
    if (fileSize > static_cast<std::uintmax_t>((std::numeric_limits<Tina::Core::usize>::max)()))
    {
        return failure(CoreErrorCode::CapacityExceeded, "file size exceeds addressable size");
    }

    return FileToRead{std::move(path), static_cast<usize>(fileSize)};
}

template <class Allocator>
[[nodiscard]] Result<std::vector<std::byte, Allocator>> readFileImpl(
    std::string_view utf8Path, u64 maxBytes, const Allocator& allocator,
    Detail::ReadFileCheckpoint* checkpoint = nullptr)
{
    if (checkpoint)
    {
        if (auto status = (*checkpoint)("inspect"); !status) return failure(std::move(status.error()));
    }
    auto file = inspectFile(utf8Path, maxBytes);
    if (!file)
    {
        return failure(std::move(file.error()));
    }

    const auto byteCount = file->byteCount;
    try
    {
        std::vector<std::byte, Allocator> bytes(checkpoint ? 0U : byteCount, allocator);
        if (checkpoint)
        {
            if (auto status = (*checkpoint)("reserve"); !status) return failure(std::move(status.error()));
            bytes.reserve(byteCount);
            if (auto status = (*checkpoint)("open"); !status) return failure(std::move(status.error()));
        }
        if (byteCount == 0U)
        {
            return bytes;
        }

        // MSVC's filebuf splits even binary reads into 4095-byte fread calls.
        // Read each requested block directly, keeping the default sharing mode.
#if defined(_WIN32)
        auto* input = ::_wfsopen(file->path.c_str(), L"rb", _SH_DENYNO);
#else
        auto* input = std::fopen(file->path.c_str(), "rb");
#endif
        if (!input)
        {
            const auto openError = errno;
            Error error{CoreErrorCode::Io, "failed to open file for reading"};
            error.setNativeCode(static_cast<i64>(openError));
            return failure(std::move(error));
        }
        const auto closeInput = makeScopeExit([input]() noexcept { std::fclose(input); });
        usize offset = 0;
        while (offset < byteCount)
        {
            const auto count = checkpoint ? (std::min)(byteCount - offset, Detail::ReadFileChunkBytes) : byteCount;
            if (checkpoint)
            {
                // Initialize only the next chunk, even when the full capacity is already reserved.
                if (auto status = (*checkpoint)("initialize"); !status) return failure(std::move(status.error()));
                bytes.resize(offset + count);
                if (auto status = (*checkpoint)("read"); !status) return failure(std::move(status.error()));
            }
            if (std::fread(bytes.data() + offset, 1, count, input) != count)
            {
                return failure(CoreErrorCode::Io, "failed to read complete file contents");
            }
            offset += count;
        }
        if (checkpoint)
        {
            if (auto status = (*checkpoint)("readComplete"); !status) return failure(std::move(status.error()));
        }
        return bytes;
    } catch (const std::bad_alloc&)
    {
        return failure(CoreErrorCode::OutOfMemory, "file buffer allocation failed");
    }
}

} // namespace

Result<std::pmr::vector<std::byte>> readFile(std::string_view utf8Path, ReadFileConfig config)
{
    if (config.memoryResource == nullptr)
    {
        return failure(CoreErrorCode::InvalidArgument, "invalid read file config");
    }
    return readFileImpl(utf8Path, config.maxBytes,
                        std::pmr::polymorphic_allocator<std::byte>{config.memoryResource});
}

Result<std::vector<std::byte>> Detail::readFileBytes(std::string_view utf8Path, u64 maxBytes,
                                                    ReadFileCheckpoint* checkpoint)
{
    return readFileImpl(utf8Path, maxBytes, std::allocator<std::byte>{},
                        checkpoint && *checkpoint ? checkpoint : nullptr);
}

} // namespace Tina::Core
