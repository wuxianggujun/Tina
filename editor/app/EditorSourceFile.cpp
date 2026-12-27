#include "EditorSourceFile.hpp"

#include "core/io/PathUtil.hpp"

#include <cerrno>
#include <cstdio>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace Tina::EditorApp::Detail {
namespace {

Core::Error fileError(const std::filesystem::path& path, std::string_view reason, int nativeCode)
{
    Core::Error error{Core::CoreErrorCode::Io, reason};
    error.addContext("file", Core::Detail::pathToUtf8(path));
    if (nativeCode) error.setNativeCode(nativeCode);
    return error;
}

} // namespace

bool EditorSourcePathLess::operator()(const std::filesystem::path& left,
                                      const std::filesystem::path& right) const noexcept
{
#if defined(_WIN32)
    return ::CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
#else
    return left.native() < right.native();
#endif
}

bool isPhysicalImportFile(const std::filesystem::path& path, std::filesystem::file_status status) noexcept
{
    if (!std::filesystem::is_regular_file(status)) return false;
#if defined(_WIN32)
    const auto attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
#else
    (void)path;
    return true;
#endif
}

Core::Result<EditorSourceFileStamp> sourceFileStamp(const std::filesystem::path& path)
{
#if defined(_WIN32)
    const auto handle = ::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return Core::failure(fileError(path, "Cannot open source file", static_cast<int>(::GetLastError())));
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const auto success = ::GetFileInformationByHandle(handle, &info);
    const auto native = success ? 0 : static_cast<int>(::GetLastError());
    ::CloseHandle(handle);
    if (!success || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        (info.nFileIndexHigh == 0 && info.nFileIndexLow == 0)) {
        return Core::failure(fileError(path, "Expected a physical source file", native));
    }
    const auto combine = [](DWORD high, DWORD low) { return (Core::u64{high} << 32U) | low; };
    return EditorSourceFileStamp{info.dwVolumeSerialNumber, combine(info.nFileIndexHigh, info.nFileIndexLow),
        combine(info.nFileSizeHigh, info.nFileSizeLow),
        combine(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)};
#else
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) {
        return Core::failure(fileError(path, "Cannot inspect source file", errno));
    }
    if (!S_ISREG(info.st_mode)) return Core::failure(fileError(path, "Expected a physical source file", 0));
#if defined(__APPLE__)
    const auto modified = info.st_mtimespec;
#else
    const auto modified = info.st_mtim;
#endif
    return EditorSourceFileStamp{static_cast<Core::u64>(info.st_dev), static_cast<Core::u64>(info.st_ino),
        static_cast<Core::u64>(info.st_size), static_cast<Core::u64>(modified.tv_sec) * 1'000'000'000ULL +
            static_cast<Core::u64>(modified.tv_nsec)};
#endif
}

Core::Status moveSourceFile(const std::filesystem::path& from, const std::filesystem::path& to)
{
#if defined(_WIN32)
    if (::MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return Core::success();
    const auto native = static_cast<int>(::GetLastError());
    const bool occupied = native == ERROR_ALREADY_EXISTS || native == ERROR_FILE_EXISTS;
#elif defined(__linux__) || defined(__APPLE__)
#if defined(__linux__)
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return Core::success();
#else
    if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) return Core::success();
#endif
    const int native = errno;
    const bool occupied = native == EEXIST;
#else
    const int native = ENOTSUP;
    const bool occupied = false;
#endif
    auto failure = fileError(from, "Could not move the source file without replacing an existing file", native);
    if (occupied) failure.code = Core::CoreErrorCode::AlreadyExists;
    failure.addContext("destination", Core::Detail::pathToUtf8(to));
    return Core::failure(std::move(failure));
}

} // namespace Tina::EditorApp::Detail
