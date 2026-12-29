#include "EditorSourceImportIngress.hpp"
#include <tina/core/base/Types.hpp>

#include "EditorSourceImportSelection.hpp"

#include "asset/GltfSourceFiles.hpp"
#include "core/io/PathUtil.hpp"

#include <tina/asset/AssetErrors.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/text/Utf8.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace Tina::EditorApp::Detail {
namespace {

constexpr Core::u32 MaximumCollisionSuffix = 100'000U;
constexpr Tina::Core::usize FileComparisonBufferSize = 64U * 1024U;

struct PlannedCopy final {
    std::filesystem::path source{};
    std::filesystem::path destination{};
    EditorSourceFileStamp sourceStamp{};
    std::filesystem::path externalRoot{};
};

struct ContentVerification final {
    std::filesystem::path source{};
    std::filesystem::path destination{};
    EditorSourceFileStamp sourceStamp{};
    bool alreadyTracked = false;
    std::filesystem::path externalRoot{};
};

struct ExternalSourceMapping final {
    EditorSourceFileStamp stamp{};
    std::filesystem::path destination{};
};

struct ModelSourceFile final {
    std::filesystem::path relativePath;
    EditorSourceFileStamp stamp;
};

struct ModelCopyRange final {
    Core::usize begin;
    Core::usize count;
};

[[nodiscard]] Core::Status checkStopped(const std::stop_token stopToken)
{
    if (stopToken.stop_requested()) {
        return Core::failure(Asset::AssetErrorCode::SourceImportCancelled,
                             "Editor source import file transaction was cancelled");
    }
    return Core::success();
}

using Core::Detail::pathIsSameOrDescendant;
using Core::Detail::pathsReferToSameLocation;
using Core::Detail::pathToUtf8;

[[nodiscard]] Core::Error ioError(std::string_view message,
                                  const std::filesystem::path& path,
                                  const std::error_code& nativeError)
{
    Core::Error error{Core::CoreErrorCode::Io, message};
    if (nativeError) {
        error.setNativeCode(nativeError.value());
    }
    error.addContext("path", pathToUtf8(path));
    return error;
}

[[nodiscard]] Core::Status rejectWindowsReparsePoint(
    const std::filesystem::path& path,
    std::string_view message)
{
#if defined(_WIN32)
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return Core::failure(ioError(message, path,
                                     std::error_code{static_cast<int>(::GetLastError()),
                                                     std::system_category()}));
    }
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U) {
        Core::Error error{Core::CoreErrorCode::PermissionDenied, message};
        error.addContext("path", pathToUtf8(path));
        return Core::failure(std::move(error));
    }
#else
    static_cast<void>(path);
    static_cast<void>(message);
#endif
    return Core::success();
}

[[nodiscard]] Core::Status validateRegularPhysicalFile(
    const std::filesystem::path& path,
    std::string_view message)
{
    std::error_code statusError;
    const auto status = std::filesystem::symlink_status(path, statusError);
    if (statusError) {
        return Core::failure(ioError(message, path, statusError));
    }
    if (!std::filesystem::is_regular_file(status)) {
        Core::Error error{Core::CoreErrorCode::InvalidArgument, message};
        error.addContext("path", pathToUtf8(path));
        return Core::failure(std::move(error));
    }
    return rejectWindowsReparsePoint(path, message);
}

[[nodiscard]] Core::Status validatePhysicalDirectory(
    const std::filesystem::path& path,
    std::string_view message)
{
    std::error_code statusError;
    const auto status = std::filesystem::symlink_status(path, statusError);
    if (statusError) {
        return Core::failure(ioError(message, path, statusError));
    }
    if (!std::filesystem::is_directory(status)) {
        Core::Error error{Core::CoreErrorCode::InvalidArgument, message};
        error.addContext("path", pathToUtf8(path));
        return Core::failure(std::move(error));
    }
    return rejectWindowsReparsePoint(path, message);
}

[[nodiscard]] Core::Status validateDirectoryChain(
    const std::filesystem::path& root, const std::filesystem::path& directory)
{
    auto relative = Core::Detail::pathRelativeToAncestor(directory, root);
    if (!relative || Core::Detail::pathHasParentComponent(*relative)) {
        return Core::failure(Core::CoreErrorCode::PermissionDenied, "Import directory escapes its source root");
    }
    auto current = root;
    constexpr auto message = "Expected a physical directory in the import path";
    if (auto status = validatePhysicalDirectory(current, message); !status) return status;
    for (const auto& component : *relative) {
        current /= component;
        if (auto status = validatePhysicalDirectory(current, message); !status) return status;
    }
    return Core::success();
}

[[nodiscard]] Core::Status validateImportPathLength(const std::filesystem::path& path)
{
    const auto utf8 = pathToUtf8(path);
    if (utf8.empty() || utf8.size() > AssetFormat::SourceImportWire::MaxPathBytes ||
        !Core::isStrictUtf8WithoutNul(utf8)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Import file path exceeds the bounded UTF-8 path limit");
    }
    return Core::success();
}

[[nodiscard]] Core::Result<bool> filesHaveSameContent(
    const std::filesystem::path& left,
    const std::filesystem::path& right,
    std::vector<char>& comparisonStorage,
    const std::stop_token stopToken)
{
    if (const auto status = checkStopped(stopToken); !status) {
        return Core::failure(std::move(status.error()));
    }
    std::error_code sizeError;
    const std::uintmax_t leftSize = std::filesystem::file_size(left, sizeError);
    if (sizeError) {
        return Core::failure(ioError("Editor could not inspect an import source file size",
                                     left, sizeError));
    }
    const std::uintmax_t rightSize = std::filesystem::file_size(right, sizeError);
    if (sizeError) {
        return Core::failure(ioError("Editor could not inspect an import destination file size",
                                     right, sizeError));
    }
    if (leftSize != rightSize) {
        return false;
    }

    std::ifstream leftStream{left, std::ios::binary};
    if (!leftStream.is_open()) {
        return Core::failure(ioError("Editor could not open an import source file for comparison",
                                     left, {}));
    }
    std::ifstream rightStream{right, std::ios::binary};
    if (!rightStream.is_open()) {
        return Core::failure(ioError(
            "Editor could not open an import destination file for comparison", right, {}));
    }

    comparisonStorage.resize(FileComparisonBufferSize * 2U);
    std::span<char> leftBuffer{
        comparisonStorage.data(), FileComparisonBufferSize};
    std::span<char> rightBuffer{
        comparisonStorage.data() + FileComparisonBufferSize,
        FileComparisonBufferSize};
    for (;;) {
        if (const auto status = checkStopped(stopToken); !status) {
            return Core::failure(std::move(status.error()));
        }
        leftStream.read(leftBuffer.data(), static_cast<std::streamsize>(leftBuffer.size()));
        const std::streamsize leftRead = leftStream.gcount();
        rightStream.read(rightBuffer.data(), static_cast<std::streamsize>(rightBuffer.size()));
        const std::streamsize rightRead = rightStream.gcount();
        if (leftStream.bad()) {
            return Core::failure(ioError("Editor could not read an import source file",
                                         left, {}));
        }
        if (rightStream.bad()) {
            return Core::failure(ioError("Editor could not read an import destination file",
                                         right, {}));
        }
        if (leftRead != rightRead ||
            !std::equal(leftBuffer.begin(),
                        leftBuffer.begin() + static_cast<Tina::Core::isize>(leftRead),
                        rightBuffer.begin())) {
            return false;
        }
        if (leftRead == 0) return leftStream.eof() && rightStream.eof();
    }
}

// A partial copy never occupies the intended media name. The workspace owns
// the scratch file's parent and can reclaim the file after process termination.
[[nodiscard]] Core::Result<EditorSourceFileStamp> publishCopy(
    const PlannedCopy& copy, const std::filesystem::path& scratch,
    const std::filesystem::path& sourceRoot, std::vector<char>& buffer, std::stop_token stop)
{
    if (!copy.externalRoot.empty()) {
        if (auto status = validateDirectoryChain(copy.externalRoot, copy.source.parent_path()); !status)
            return Core::failure(std::move(status.error()));
    }
    auto before = sourceFileStamp(copy.source);
    if (!before) return Core::failure(std::move(before.error()));
    if (*before != copy.sourceStamp) {
        return Core::failure(ioError("Source changed after import preflight", copy.source, {}));
    }
    std::ifstream input{copy.source, std::ios::binary};
    if (!input) return Core::failure(ioError("Cannot open import source", copy.source, {}));
    buffer.resize(FileComparisonBufferSize * 2U);
    if (auto status = validatePhysicalDirectory(scratch.parent_path(), "Import scratch directory must be physical"); !status)
        return Core::failure(std::move(status.error()));
    std::ofstream output{scratch, std::ios::binary | std::ios::noreplace};
    if (!output) return Core::failure(ioError("Cannot reserve a private import copy", scratch, {}));
    auto cleanup = Core::makeScopeExit([&]() noexcept {
        if (output.is_open()) output.close();
        std::error_code ignored;
        std::filesystem::remove(scratch, ignored);
    });
    auto remaining = copy.sourceStamp.size;
    for (;;) {
        if (auto status = checkStopped(stop); !status) return Core::failure(std::move(status.error()));
        input.read(buffer.data(), static_cast<std::streamsize>(FileComparisonBufferSize));
        if (input.bad() || (input.fail() && !input.eof())) {
            return Core::failure(ioError("Cannot read import source", copy.source, {}));
        }
        const auto read = static_cast<Core::u64>(input.gcount());
        if (read > remaining) return Core::failure(ioError("Import source grew while copying", copy.source, {}));
        remaining -= read;
        if (read != 0 && !output.write(buffer.data(), input.gcount())) {
            return Core::failure(ioError("Cannot write import copy", scratch, {}));
        }
        if (input.eof()) break;
    }
    output.close();
    if (!output) return Core::failure(ioError("Cannot finish import copy", scratch, {}));
    auto same = filesHaveSameContent(copy.source, scratch, buffer, stop);
    if (!same) return Core::failure(std::move(same.error()));
    auto after = sourceFileStamp(copy.source);
    if (!after) return Core::failure(std::move(after.error()));
    auto stamp = sourceFileStamp(scratch);
    if (!stamp) return Core::failure(std::move(stamp.error()));
    if (!*same || *before != *after || stamp->size != before->size) {
        return Core::failure(ioError("Source changed during import copy", copy.source, {}));
    }
    if (auto status = checkStopped(stop); !status) return Core::failure(std::move(status.error()));
    if (auto status = validateDirectoryChain(sourceRoot, copy.destination.parent_path()); !status)
        return Core::failure(std::move(status.error()));
    if (auto status = moveSourceFile(scratch, copy.destination); !status) {
        return Core::failure(std::move(status.error()));
    }
    cleanup.release();
    return *stamp;
}

[[nodiscard]] Core::Result<std::optional<std::filesystem::file_status>>
existingStatus(const std::filesystem::path& path)
{
    std::error_code statusError;
    const auto status = std::filesystem::symlink_status(path, statusError);
    if (statusError && statusError != std::errc::no_such_file_or_directory) {
        return Core::failure(ioError("Editor could not inspect an import destination",
                                     path, statusError));
    }
    if (statusError || !std::filesystem::exists(status)) {
        return std::optional<std::filesystem::file_status>{};
    }
    return std::optional<std::filesystem::file_status>{status};
}

[[nodiscard]] Core::Result<std::filesystem::path> collisionCandidate(
    const std::filesystem::path& directory,
    const std::filesystem::path& source,
    Core::u32 suffix)
{
    std::filesystem::path fileName = source.filename();
    if (suffix > 1U) {
        fileName = source.stem();
        fileName += "_" + std::to_string(suffix);
        fileName += source.extension();
    }
    const auto candidate = (directory / fileName).lexically_normal();
    if (auto status = validateImportPathLength(candidate); !status) return Core::failure(std::move(status.error()));
    return candidate;
}

[[nodiscard]] Core::Status validateOptionalDestinationDirectory(
    const std::filesystem::path& directory)
{
    auto status = existingStatus(directory);
    if (!status) {
        return Core::failure(std::move(status.error()));
    }
    if (!status->has_value()) {
        return Core::success();
    }
    return validatePhysicalDirectory(
        directory, "Editor import destination must be a physical directory");
}

[[nodiscard]] Core::Result<std::vector<ModelSourceFile>> inspectModelSourceFiles(
    const std::filesystem::path& primary, EditorSourceFileStamp primaryStamp, std::stop_token stop)
{
    const auto root = primary.parent_path();
    Core::Detail::HashCheckpoint checkpoint = [stop](std::string_view) { return checkStopped(stop); };
    auto dependencies = Asset::GltfDetail::listExternalSourceFiles(primary, checkpoint);
    if (!dependencies) return Core::failure(std::move(dependencies.error()));
    auto currentPrimary = sourceFileStamp(primary);
    if (!currentPrimary) return Core::failure(std::move(currentPrimary.error()));
    if (*currentPrimary != primaryStamp) {
        return Core::failure(ioError("glTF primary changed during dependency discovery", primary, {}));
    }

    std::vector<ModelSourceFile> files{{primary.filename(), primaryStamp}};
    files.reserve(1 + dependencies->size());
    std::map<std::filesystem::path, Core::usize, EditorSourcePathLess> byPath;
    byPath.emplace(primary.filename(), 0);
    auto remainingBuffers = Asset::GltfDetail::MaxExternalBufferBytes;
    auto remainingImages = Asset::GltfDetail::MaxExternalImageBytes;
    for (auto& dependency : *dependencies) {
        if (auto status = checkStopped(stop); !status) return Core::failure(std::move(status.error()));
#if defined(_WIN32)
        // Win32 can collapse trailing dots/spaces, including variants of '..'.
        for (const auto& component : dependency.relativePath) {
            const auto& name = component.native();
            if (!name.empty() && (name.back() == L'.' || name.back() == L' ')) {
                return Core::failure(Asset::AssetErrorCode::InvalidCatalogConfig,
                                     "glTF external URI contains an ambiguous Windows path component");
            }
        }
#endif
        const auto source = root / dependency.relativePath;
        if (auto status = validateImportPathLength(source); !status)
            return Core::failure(std::move(status.error()));
        if (auto status = validateDirectoryChain(root, source.parent_path()); !status)
            return Core::failure(std::move(status.error()));
        auto stamp = sourceFileStamp(source);
        if (!stamp) return Core::failure(std::move(stamp.error()));
        auto& remaining = dependency.isBuffer ? remainingBuffers : remainingImages;
        if (stamp->size < dependency.minimumBytes || stamp->size > (std::min)(remaining, Asset::GltfDetail::MaxExternalFileBytes)) {
            Core::Error error{Asset::AssetErrorCode::InvalidCatalogConfig,
                              "glTF dependency size does not match the declaration or exceeds the import budget"};
            error.addContext("path", pathToUtf8(source));
            return Core::failure(std::move(error));
        }
        remaining -= stamp->size;
        const auto [entry, inserted] = byPath.try_emplace(dependency.relativePath, files.size());
        if (inserted) {
            files.push_back({std::move(dependency.relativePath), *stamp});
        } else if (*stamp != files[entry->second].stamp) {
            return Core::failure(ioError("glTF dependency changed during preflight", source, {}));
        }
    }
    return files;
}

[[nodiscard]] Core::Result<bool> modelFileMatches(
    const std::filesystem::path& sourceRoot, const ModelSourceFile& file,
    const std::filesystem::path& candidate, std::vector<char>& buffer, std::stop_token stop)
{
    const auto source = sourceRoot / file.relativePath;
    if (auto status = validateDirectoryChain(sourceRoot, source.parent_path()); !status)
        return Core::failure(std::move(status.error()));
    auto current = sourceFileStamp(source);
    if (!current) return Core::failure(std::move(current.error()));
    if (*current != file.stamp)
        return Core::failure(ioError("glTF dependency changed during preflight", source, {}));
    auto directory = candidate;
    for (const auto& component : file.relativePath.parent_path()) {
        directory /= component;
        auto status = existingStatus(directory);
        if (!status) return Core::failure(std::move(status.error()));
        if (!*status || !std::filesystem::is_directory(**status)) return false;
        if (auto physical = rejectWindowsReparsePoint(directory, "glTF copy directory must be physical"); !physical)
            return Core::failure(std::move(physical.error()));
    }
    const auto path = candidate / file.relativePath;
    auto status = existingStatus(path);
    if (!status) return Core::failure(std::move(status.error()));
    if (!*status || !std::filesystem::is_regular_file(**status)) return false;
    if (auto physical = rejectWindowsReparsePoint(path, "glTF copy must be a physical file"); !physical)
        return Core::failure(std::move(physical.error()));
    return filesHaveSameContent(source, path, buffer, stop);
}

[[nodiscard]] Core::Result<bool> ensureDestinationDirectory(
    const std::filesystem::path& directory)
{
    std::error_code createError;
    const bool created = std::filesystem::create_directory(directory, createError);
    if (createError) {
        return Core::failure(ioError("Editor could not create an import destination directory",
                                     directory, createError));
    }
    if (!created) {
        if (auto status = validatePhysicalDirectory(
            directory, "Editor import destination must be a physical directory");
            !status) return Core::failure(std::move(status.error()));
    }
    return created;
}

} // namespace

EditorSourceImportIngress::~EditorSourceImportIngress() noexcept
{
    rollback();
}

EditorSourceImportIngress::EditorSourceImportIngress(
    EditorSourceImportIngress&& other) noexcept
    : sourceRoot_(std::move(other.sourceRoot_)),
      projectPathsUtf8_(std::move(other.projectPathsUtf8_)),
      projectFiles_(std::move(other.projectFiles_)),
      createdDirectories_(std::move(other.createdDirectories_)),
      copiedFileCount_(other.copiedFileCount_),
      reusedFileCount_(other.reusedFileCount_),
      committed_(other.committed_)
{
    other.committed_ = true;
    other.copiedFileCount_ = 0;
    other.reusedFileCount_ = 0;
}

std::span<const std::string> EditorSourceImportIngress::projectPathsUtf8() const noexcept
{
    return projectPathsUtf8_;
}

Core::u32 EditorSourceImportIngress::copiedFileCount() const noexcept
{
    return copiedFileCount_;
}

Core::u32 EditorSourceImportIngress::reusedFileCount() const noexcept
{
    return reusedFileCount_;
}

Core::Status EditorSourceImportIngress::ProjectFile::validate(const std::filesystem::path& sourceRoot) const
{
    if (origin != FileOrigin::Original) {
        if (auto status = validateDirectoryChain(sourceRoot, path.parent_path()); !status) return status;
    }
    auto actual = sourceFileStamp(path);
    if (!actual) return Core::failure(std::move(actual.error()));
    if (*actual != stamp) {
        return Core::failure(ioError(origin == FileOrigin::Original
            ? "Selected source file changed during import" : "Project copy changed during import", path, {}));
    }
    return Core::success();
}

Core::Status EditorSourceImportIngress::validateFiles(std::stop_token stop) const
{
    for (const auto& file : projectFiles_) {
        if (auto status = checkStopped(stop); !status) return status;
        if (auto status = file.validate(sourceRoot_); !status) return status;
    }
    return Core::success();
}

Core::Result<bool> EditorSourceImportIngress::recheckFiles(Core::usize& cursor) const
try {
    constexpr Core::usize FilesPerFrame = 64;
    const auto end = (std::min)(projectFiles_.size(), cursor + FilesPerFrame);
    for (; cursor < end; ++cursor) {
        if (auto status = projectFiles_[cursor].validate(sourceRoot_); !status) return Core::failure(std::move(status.error()));
    }
    return cursor == projectFiles_.size();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import file validation allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot inspect project files"}.setNativeCode(e.code().value()));
}

void EditorSourceImportIngress::catalogInstalled() noexcept
{
    std::erase_if(projectFiles_, [](const ProjectFile& file) { return file.origin == FileOrigin::Original; });
}

void EditorSourceImportIngress::commit() noexcept
{
    committed_ = true;
    projectFiles_.clear();
    createdDirectories_.clear();
}

void EditorSourceImportIngress::rollback() noexcept
{
    if (committed_) {
        return;
    }
    for (auto file = projectFiles_.rbegin(); file != projectFiles_.rend(); ++file) {
        if (file->origin != FileOrigin::CreatedCopy) continue;
        try {
            if (!file->validate(sourceRoot_)) continue;
            std::error_code cleanupError;
            (void)std::filesystem::remove(file->path, cleanupError);
        } catch (...) {
        }
    }
    for (auto directory = createdDirectories_.rbegin();
         directory != createdDirectories_.rend(); ++directory) {
        try {
            std::error_code cleanupError;
            if (validateDirectoryChain(sourceRoot_, *directory)) {
                (void)std::filesystem::remove(*directory, cleanupError);
            }
        } catch (...) {
        }
    }
    committed_ = true;
}

Core::Result<EditorSourceImportIngress>
prepareEditorSourceImportIngress(
    std::string_view sourceRootUtf8,
    std::span<const std::string> selectedPathsUtf8,
    Core::u32 maxSelectedPaths,
    std::stop_token stopToken,
    EditorSourceImportIngressProgress progress)
{
    if (maxSelectedPaths == 0U || maxSelectedPaths > EditorSourceImportUnitCapacity) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor import selection capacity is invalid");
    }
    if (selectedPathsUtf8.empty()) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor import selection must not be empty");
    }
    if (selectedPathsUtf8.size() > maxSelectedPaths) {
        return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                             "Editor import selection capacity exceeded");
    }
    if (sourceRootUtf8.empty() || !Core::isStrictUtf8WithoutNul(sourceRootUtf8)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument,
                             "Editor project Source path must be strict UTF-8 without NUL");
    }
    if (const auto status = checkStopped(stopToken); !status) {
        return Core::failure(std::move(status.error()));
    }

    try {
        const auto sourceRootInput = Core::Detail::pathFromUtf8Bytes(sourceRootUtf8);
        if (!sourceRootInput.is_absolute()) {
            return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                 "Editor project Source path must be absolute");
        }
        if (auto status = validatePhysicalDirectory(
                sourceRootInput, "Editor project Source path must be a physical directory");
            !status) {
            return Core::failure(std::move(status.error()));
        }
        std::error_code canonicalError;
        const auto sourceRoot =
            std::filesystem::weakly_canonical(sourceRootInput, canonicalError);
        if (canonicalError) {
            return Core::failure(ioError("Editor could not resolve the project Source directory",
                                         sourceRootInput, canonicalError));
        }

        const auto importedRoot = sourceRoot / "Imported";
        const auto imageRoot = importedRoot / "Images";
        const auto audioRoot = importedRoot / "Audio";
        const auto modelRoot = importedRoot / "Models";

        EditorSourceImportIngress ingress;
        ingress.sourceRoot_ = sourceRoot;
        ingress.projectPathsUtf8_.reserve(selectedPathsUtf8.size());
        ingress.projectFiles_.reserve(selectedPathsUtf8.size());

        // A local selection can also be the identical destination of an
        // external selection. Check it once, retaining copy checks on retry.
        using FileOrigin = EditorSourceImportIngress::FileOrigin;
        std::map<std::filesystem::path, Core::usize, EditorSourcePathLess> existingFiles;
        const auto trackExisting = [&](const std::filesystem::path& path,
                                       EditorSourceFileStamp stamp, FileOrigin origin) -> Core::Status {
            const auto [entry, inserted] = existingFiles.try_emplace(path, ingress.projectFiles_.size());
            if (inserted) {
                ingress.projectFiles_.push_back({path, stamp, origin});
            } else {
                auto& tracked = ingress.projectFiles_[entry->second];
                if (tracked.stamp != stamp) {
                    return Core::failure(ioError("Project file changed during preflight", path, {}));
                }
                if (origin == FileOrigin::ReusedCopy) tracked.origin = origin;
            }
            return Core::success();
        };

        std::vector<char> buffer;
        std::vector<PlannedCopy> copies;
        std::map<std::filesystem::path, Core::usize, EditorSourcePathLess> plannedDestinations;
        std::vector<ContentVerification> verifications;
        std::map<std::pair<Core::u64, Core::u64>, ExternalSourceMapping> externalMappings;
        std::map<std::filesystem::path, ExternalSourceMapping, EditorSourcePathLess> modelMappings;
        std::map<std::filesystem::path, ModelCopyRange, EditorSourcePathLess> plannedModels;
        std::set<std::filesystem::path, EditorSourcePathLess> checkedRoots;
        copies.reserve(selectedPathsUtf8.size());
        verifications.reserve(selectedPathsUtf8.size());

        const auto checkDestinationRoot = [&](const std::filesystem::path& root) -> Core::Status {
            for (const auto* directory : {&importedRoot, &root}) {
                if (checkedRoots.insert(*directory).second) {
                    if (auto status = validateOptionalDestinationDirectory(*directory); !status) return status;
                }
            }
            return Core::success();
        };
        for (const std::string& selectedPathUtf8 : selectedPathsUtf8) {
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            if (selectedPathUtf8.empty() ||
                selectedPathUtf8.size() > AssetFormat::SourceImportWire::MaxPathBytes ||
                !Core::isStrictUtf8WithoutNul(selectedPathUtf8)) {
                return Core::failure(
                    Core::CoreErrorCode::InvalidArgument,
                    "Editor import path must be bounded strict UTF-8 without NUL");
            }
            const auto selectedInput = Core::Detail::pathFromUtf8Bytes(selectedPathUtf8);
            if (!selectedInput.is_absolute()) {
                return Core::failure(Core::CoreErrorCode::InvalidArgument,
                                     "Editor import path must be absolute");
            }
            if (auto status = validateRegularPhysicalFile(
                    selectedInput, "Editor import path must name an existing physical file");
                !status) {
                return Core::failure(std::move(status.error()));
            }
            const auto selected =
                std::filesystem::weakly_canonical(selectedInput, canonicalError);
            if (canonicalError) {
                return Core::failure(ioError("Editor could not resolve a selected import file",
                                             selectedInput, canonicalError));
            }
            auto kind = editorSourceImportUnitKindForPath(pathToUtf8(selected));
            if (!kind) {
                return Core::failure(std::move(kind.error()));
            }

            auto selectedStamp = sourceFileStamp(selected);
            if (!selectedStamp) return Core::failure(std::move(selectedStamp.error()));
            if (pathIsSameOrDescendant(selected, sourceRoot) &&
                !pathsReferToSameLocation(selected, sourceRoot)) {
                if (auto status = trackExisting(selected, *selectedStamp, FileOrigin::Original); !status) {
                    return Core::failure(std::move(status.error()));
                }
                ingress.projectPathsUtf8_.push_back(pathToUtf8(selected.lexically_normal()));
                continue;
            }
            if (*kind == EditorSourceImportUnitKind::CatalogRecipe) {
                Core::Error error{
                    Core::CoreErrorCode::PermissionDenied,
                    "External recipes are not supported; place the recipe and its complete "
                    "dependency set below the project's Source directory before importing"};
                error.addContext("sourcePath", pathToUtf8(selected));
                return Core::failure(std::move(error));
            }
            if (*kind == EditorSourceImportUnitKind::Gltf) {
                // Relative dependencies belong to the selected path, including for hard links.
                if (const auto duplicate = modelMappings.find(selected); duplicate != modelMappings.end()) {
                    if (duplicate->second.stamp != *selectedStamp) {
                        return Core::failure(ioError("Import selection changed during preflight", selected, {}));
                    }
                    ingress.projectPathsUtf8_.push_back(pathToUtf8(duplicate->second.destination));
                    continue;
                }
                if (auto status = checkDestinationRoot(modelRoot); !status)
                    return Core::failure(std::move(status.error()));
                auto files = inspectModelSourceFiles(selected, *selectedStamp, stopToken);
                if (!files) {
                    auto error = std::move(files.error());
                    error.addContext("model", pathToUtf8(selected));
                    return Core::failure(std::move(error));
                }
                const auto externalRoot = selected.parent_path();
                std::optional<std::filesystem::path> modelDestination;
                for (Core::u32 suffix = 1U; suffix <= MaximumCollisionSuffix; ++suffix) {
                    if (auto status = checkStopped(stopToken); !status)
                        return Core::failure(std::move(status.error()));
                    // Keep the extension so trailing dots or spaces in a Windows
                    // source stem do not alias a different package directory.
                    auto candidatePath = collisionCandidate(modelRoot, selected, suffix);
                    if (!candidatePath) return Core::failure(std::move(candidatePath.error()));
                    const auto& candidate = *candidatePath;
                    for (const auto& file : *files) {
                        if (auto status = validateImportPathLength(candidate / file.relativePath); !status)
                            return Core::failure(std::move(status.error()));
                    }

                    const auto planned = plannedModels.find(candidate);
                    if (planned != plannedModels.end()) {
                        const auto range = planned->second;
                        if (range.count != files->size()) continue;
                        bool matches = true;
                        // Equal primary bytes imply the same ordered URI list.
                        for (Core::usize i = 0; i < range.count && matches; ++i) {
                            const auto& copy = copies[range.begin + i];
                            const auto& file = (*files)[i];
                            if (!pathsReferToSameLocation(copy.destination, candidate / file.relativePath)) {
                                matches = false;
                                break;
                            }
                            if (auto status = validateDirectoryChain(copy.externalRoot, copy.source.parent_path()); !status)
                                return Core::failure(std::move(status.error()));
                            const auto source = externalRoot / file.relativePath;
                            if (auto status = validateDirectoryChain(externalRoot, source.parent_path()); !status)
                                return Core::failure(std::move(status.error()));
                            auto original = sourceFileStamp(copy.source);
                            if (!original) return Core::failure(std::move(original.error()));
                            auto current = sourceFileStamp(source);
                            if (!current) return Core::failure(std::move(current.error()));
                            if (*original != copy.sourceStamp || *current != file.stamp)
                                return Core::failure(ioError("glTF dependency changed during preflight", source, {}));
                            auto same = filesHaveSameContent(source, copy.source, buffer, stopToken);
                            if (!same) return Core::failure(std::move(same.error()));
                            matches = *same;
                        }
                        if (!matches) continue;
                        for (Core::usize i = 0; i < range.count; ++i) {
                            const auto& file = (*files)[i];
                            verifications.push_back({externalRoot / file.relativePath,
                                copies[range.begin + i].destination, file.stamp, true, externalRoot});
                        }
                        ++ingress.reusedFileCount_;
                    } else {
                        auto existing = existingStatus(candidate);
                        if (!existing) return Core::failure(std::move(existing.error()));
                        if (*existing) {
                            if (!std::filesystem::is_directory(**existing)) continue;
                            if (auto status = rejectWindowsReparsePoint(candidate, "glTF package directory must be physical"); !status)
                                return Core::failure(std::move(status.error()));
                            bool matches = true;
                            for (const auto& file : *files) {
                                auto same = modelFileMatches(externalRoot, file, candidate, buffer, stopToken);
                                if (!same) return Core::failure(std::move(same.error()));
                                if (!*same) { matches = false; break; }
                            }
                            if (!matches) continue;
                            for (const auto& file : *files) {
                                verifications.push_back({externalRoot / file.relativePath,
                                    candidate / file.relativePath, file.stamp, false, externalRoot});
                            }
                            ++ingress.reusedFileCount_;
                        } else {
                            plannedModels.emplace(candidate, ModelCopyRange{copies.size(), files->size()});
                            for (const auto& file : *files) {
                                copies.push_back({externalRoot / file.relativePath,
                                    candidate / file.relativePath, file.stamp, externalRoot});
                            }
                            ++ingress.copiedFileCount_;
                        }
                    }
                    modelDestination = candidate / selected.filename();
                    break;
                }
                if (!modelDestination) {
                    return Core::failure(Core::CoreErrorCode::CapacityExceeded,
                                         "Editor could not allocate a non-conflicting glTF package directory");
                }
                modelMappings.emplace(selected, ExternalSourceMapping{*selectedStamp, *modelDestination});
                ingress.projectPathsUtf8_.push_back(pathToUtf8(*modelDestination));
                continue;
            }

            // Compare physical identities once per selection, even for hard links.
            const auto identity = std::pair{selectedStamp->volume, selectedStamp->file};
            if (const auto duplicate = externalMappings.find(identity); duplicate != externalMappings.end()) {
                if (duplicate->second.stamp != *selectedStamp) {
                    return Core::failure(ioError("Import selection changed during preflight", selected, {}));
                }
                ingress.projectPathsUtf8_.push_back(pathToUtf8(duplicate->second.destination));
                continue;
            }

            const auto& destinationRoot =
                *kind == EditorSourceImportUnitKind::Texture ? imageRoot : audioRoot;
            // Validate each parent before looking up or comparing any existing
            // candidate below it, including batches that reuse every file.
            if (auto status = checkDestinationRoot(destinationRoot); !status)
                return Core::failure(std::move(status.error()));

            std::optional<std::filesystem::path> destination;
            bool destinationNeedsCopy = false;
            for (Core::u32 suffix = 1U; suffix <= MaximumCollisionSuffix; ++suffix) {
                if (auto status = checkStopped(stopToken); !status) return Core::failure(std::move(status.error()));
                auto candidate = collisionCandidate(destinationRoot, selected, suffix);
                if (!candidate) {
                    return Core::failure(std::move(candidate.error()));
                }

                if (const auto found = plannedDestinations.find(*candidate); found != plannedDestinations.end()) {
                    const auto& planned = copies[found->second];
                    auto sameContent = filesHaveSameContent(
                        selected, planned.source, buffer, stopToken);
                    if (!sameContent) {
                        return Core::failure(std::move(sameContent.error()));
                    }
                    if (*sameContent) {
                        destination = planned.destination;
                        verifications.push_back({selected, planned.destination, *selectedStamp, true});
                        ++ingress.reusedFileCount_;
                        break;
                    }
                    continue;
                }

                auto candidateStatus = existingStatus(*candidate);
                if (!candidateStatus) {
                    return Core::failure(std::move(candidateStatus.error()));
                }
                if (!candidateStatus->has_value()) {
                    destination = *candidate;
                    destinationNeedsCopy = true;
                    break;
                }
                if (!std::filesystem::is_regular_file(**candidateStatus)) {
                    continue;
                }
                if (auto status = rejectWindowsReparsePoint(
                        *candidate, "Editor import destination must not be a reparse point");
                    !status) {
                    return Core::failure(std::move(status.error()));
                }
                auto sameContent = filesHaveSameContent(
                    selected, *candidate, buffer, stopToken);
                if (!sameContent) {
                    return Core::failure(std::move(sameContent.error()));
                }
                if (*sameContent) {
                    destination = *candidate;
                    verifications.push_back({selected, *candidate, *selectedStamp, false});
                    ++ingress.reusedFileCount_;
                    break;
                }
            }
            if (!destination.has_value()) {
                return Core::failure(
                    Core::CoreErrorCode::CapacityExceeded,
                    "Editor could not allocate a bounded non-conflicting import file name");
            }
            if (destinationNeedsCopy) {
                plannedDestinations.emplace(*destination, copies.size());
                copies.push_back({selected, *destination, *selectedStamp});
                ++ingress.copiedFileCount_;
            }
            externalMappings.emplace(identity, ExternalSourceMapping{*selectedStamp, *destination});
            ingress.projectPathsUtf8_.push_back(pathToUtf8(*destination));
        }

        // Prepare rollback storage and the complete parent list before writing.
        std::set<std::filesystem::path, EditorSourcePathLess> knownDirectories;
        std::vector<std::filesystem::path> destinationDirectories;
        for (const auto& copy : copies) {
            if (auto status = checkStopped(stopToken); !status) return Core::failure(std::move(status.error()));
            const auto relative = Core::Detail::pathRelativeToAncestor(copy.destination.parent_path(), sourceRoot);
            if (!relative || Core::Detail::pathHasParentComponent(*relative)) {
                return Core::failure(Core::CoreErrorCode::PermissionDenied, "Import destination escapes project Source");
            }
            auto directory = sourceRoot;
            for (const auto& component : *relative) {
                directory /= component;
                if (knownDirectories.insert(directory).second) destinationDirectories.push_back(directory);
            }
        }
        ingress.createdDirectories_.reserve(destinationDirectories.size());
        ingress.projectFiles_.reserve(ingress.projectFiles_.size() + copies.size() + verifications.size());
        const auto scratchRoot = progress.stageCatalogRootUtf8.empty() ? importedRoot :
            Core::Detail::pathFromUtf8Bytes(progress.stageCatalogRootUtf8).parent_path();
        const auto scratch = scratchRoot / "ingress.part";
        if (!copies.empty()) {
            progress.notifyCopyingStarted();
        }
        for (auto& directory : destinationDirectories) {
            if (auto status = checkStopped(stopToken); !status) return Core::failure(std::move(status.error()));
            if (auto status = validateDirectoryChain(sourceRoot, directory.parent_path()); !status)
                return Core::failure(std::move(status.error()));
            auto created = ensureDestinationDirectory(directory);
            if (!created) return Core::failure(std::move(created.error()));
            if (*created) {
                ingress.createdDirectories_.push_back(std::move(directory));
            } else if (plannedModels.contains(directory)) {
                return Core::failure(Core::CoreErrorCode::AlreadyExists,
                                     "glTF package destination appeared after import preflight");
            }
        }
        for (auto& copy : copies) {
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            if (auto status = validateRegularPhysicalFile(
                    copy.source, "Editor import source changed before it could be copied");
                !status) {
                return Core::failure(std::move(status.error()));
            }
            auto stamp = publishCopy(copy, scratch, sourceRoot, buffer, stopToken);
            if (!stamp) return Core::failure(std::move(stamp.error()));
            // Storage was reserved before copying. From publication until this
            // registration, the only ownership transfer is a noexcept path move.
            ingress.projectFiles_.push_back({std::move(copy.destination), *stamp, FileOrigin::CreatedCopy});
        }

        for (auto& verification : verifications) {
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            if (!verification.externalRoot.empty()) {
                if (auto status = validateDirectoryChain(verification.externalRoot, verification.source.parent_path()); !status)
                    return Core::failure(std::move(status.error()));
            }
            if (auto status = validateDirectoryChain(sourceRoot, verification.destination.parent_path()); !status)
                return Core::failure(std::move(status.error()));
            auto source = sourceFileStamp(verification.source);
            if (!source) return Core::failure(std::move(source.error()));
            if (*source != verification.sourceStamp)
                return Core::failure(ioError("Import source changed before verifying a copy", verification.source, {}));
            auto before = sourceFileStamp(verification.destination);
            if (!before) return Core::failure(std::move(before.error()));
            auto sameContent = filesHaveSameContent(
                verification.source, verification.destination, buffer, stopToken);
            if (!sameContent) {
                return Core::failure(std::move(sameContent.error()));
            }
            source = sourceFileStamp(verification.source);
            if (!source) return Core::failure(std::move(source.error()));
            auto after = sourceFileStamp(verification.destination);
            if (!after) return Core::failure(std::move(after.error()));
            if (!*sameContent || *source != verification.sourceStamp || *after != *before) {
                return Core::failure(
                    Core::CoreErrorCode::Io,
                    "Editor import source changed while a reusable project copy was selected");
            }
            if (!verification.alreadyTracked) {
                if (auto status = trackExisting(verification.destination, *after, FileOrigin::ReusedCopy); !status) {
                    return Core::failure(std::move(status.error()));
                }
            }
        }

        return ingress;
    } catch (const std::bad_alloc&) {
        return Core::failure(Core::CoreErrorCode::OutOfMemory,
                             "Editor could not prepare the import file transaction");
    } catch (const std::filesystem::filesystem_error& exception) {
        Core::Error error{Core::CoreErrorCode::Io,
                          "Editor import file transaction failed"};
        error.setNativeCode(exception.code().value());
        return Core::failure(std::move(error));
    }
}

} // namespace Tina::EditorApp::Detail
