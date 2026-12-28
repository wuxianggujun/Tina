#include "EditorSourceImportIngress.hpp"
#include <tina/core/base/Types.hpp>

#include "EditorSourceImportSelection.hpp"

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
};

struct ContentVerification final {
    std::filesystem::path source{};
    std::filesystem::path destination{};
    EditorSourceFileStamp sourceStamp{};
    bool alreadyTracked = false;
};

struct ExternalSourceMapping final {
    EditorSourceFileStamp stamp{};
    std::filesystem::path destination{};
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
    std::vector<char>& buffer, std::stop_token stop)
{
    auto before = sourceFileStamp(copy.source);
    if (!before) return Core::failure(std::move(before.error()));
    if (*before != copy.sourceStamp) {
        return Core::failure(ioError("Source changed after import preflight", copy.source, {}));
    }
    std::ifstream input{copy.source, std::ios::binary};
    if (!input) return Core::failure(ioError("Cannot open import source", copy.source, {}));
    buffer.resize(FileComparisonBufferSize * 2U);
    std::ofstream output{scratch, std::ios::binary | std::ios::noreplace};
    if (!output) return Core::failure(ioError("Cannot reserve a private import copy", scratch, {}));
    auto cleanup = Core::makeScopeExit([&]() noexcept {
        if (output.is_open()) output.close();
        std::error_code ignored;
        std::filesystem::remove(scratch, ignored);
    });
    for (;;) {
        if (auto status = checkStopped(stop); !status) return Core::failure(std::move(status.error()));
        input.read(buffer.data(), static_cast<std::streamsize>(FileComparisonBufferSize));
        if (input.bad() || (input.fail() && !input.eof())) {
            return Core::failure(ioError("Cannot read import source", copy.source, {}));
        }
        if (input.gcount() != 0 && !output.write(buffer.data(), input.gcount())) {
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
    if (auto status = validatePhysicalDirectory(copy.destination.parent_path().parent_path(),
                                                "Import root changed during copy"); !status)
        return Core::failure(std::move(status.error()));
    if (auto status = validatePhysicalDirectory(copy.destination.parent_path(),
                                                "Import directory changed during copy"); !status)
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
    const std::string candidateUtf8 = pathToUtf8(candidate);
    if (candidateUtf8.empty() ||
        candidateUtf8.size() > AssetFormat::SourceImportWire::MaxPathBytes ||
        !Core::isStrictUtf8WithoutNul(candidateUtf8)) {
        return Core::failure(
            Core::CoreErrorCode::InvalidArgument,
            "Editor import destination path exceeds the bounded UTF-8 path limit");
    }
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

[[nodiscard]] Core::Result<bool> ensureDestinationDirectory(
    const std::filesystem::path& directory)
{
    std::error_code createError;
    const bool created = std::filesystem::create_directory(directory, createError);
    if (createError) {
        return Core::failure(ioError("Editor could not create an import destination directory",
                                     directory, createError));
    }
    if (auto status = validatePhysicalDirectory(
            directory, "Editor import destination must be a physical directory");
        !status) {
        return Core::failure(std::move(status.error()));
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
    : projectPathsUtf8_(std::move(other.projectPathsUtf8_)),
      projectFiles_(std::move(other.projectFiles_)),
      createdDirectoryPathsUtf8_(std::move(other.createdDirectoryPathsUtf8_)),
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

Core::Status EditorSourceImportIngress::ProjectFile::validate() const
{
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
        if (auto status = file.validate(); !status) return status;
    }
    return Core::success();
}

Core::Result<bool> EditorSourceImportIngress::recheckFiles(Core::usize& cursor) const
try {
    constexpr Core::usize FilesPerFrame = 64;
    const auto end = (std::min)(projectFiles_.size(), cursor + FilesPerFrame);
    for (; cursor < end; ++cursor) {
        if (auto status = projectFiles_[cursor].validate(); !status) return Core::failure(std::move(status.error()));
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
    createdDirectoryPathsUtf8_.clear();
}

void EditorSourceImportIngress::rollback() noexcept
{
    if (committed_) {
        return;
    }
    for (auto file = projectFiles_.rbegin(); file != projectFiles_.rend(); ++file) {
        if (file->origin != FileOrigin::CreatedCopy) continue;
        try {
            const auto directory = file->path.parent_path();
            if (!validatePhysicalDirectory(directory.parent_path(), "Cannot verify import root") ||
                !validatePhysicalDirectory(directory, "Cannot verify import directory") || !file->validate()) continue;
            std::error_code cleanupError;
            (void)std::filesystem::remove(file->path, cleanupError);
        } catch (...) {
        }
    }
    for (auto directory = createdDirectoryPathsUtf8_.rbegin();
         directory != createdDirectoryPathsUtf8_.rend(); ++directory) {
        try {
            std::error_code cleanupError;
            const auto path = Core::Detail::pathFromUtf8Bytes(*directory);
            if (validatePhysicalDirectory(path, "Cannot verify import directory")) {
                (void)std::filesystem::remove(path, cleanupError);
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

        EditorSourceImportIngress ingress;
        ingress.projectPathsUtf8_.reserve(selectedPathsUtf8.size());
        ingress.projectFiles_.reserve(selectedPathsUtf8.size());
        ingress.createdDirectoryPathsUtf8_.reserve(3U);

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
        copies.reserve(selectedPathsUtf8.size());
        verifications.reserve(selectedPathsUtf8.size());

        bool requiresImageDirectory = false;
        bool requiresAudioDirectory = false;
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
            if (*kind != EditorSourceImportUnitKind::Texture &&
                *kind != EditorSourceImportUnitKind::Audio) {
                Core::Error error{
                    Core::CoreErrorCode::PermissionDenied,
                    "External recipe and glTF sources cannot be copied safely; place their complete "
                    "dependency set below the project's Source directory before importing"};
                error.addContext("sourcePath", pathToUtf8(selected));
                return Core::failure(std::move(error));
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
            if (!requiresImageDirectory && !requiresAudioDirectory) {
                if (auto status = validateOptionalDestinationDirectory(importedRoot); !status)
                    return Core::failure(std::move(status.error()));
            }
            auto& required = *kind == EditorSourceImportUnitKind::Texture
                ? requiresImageDirectory : requiresAudioDirectory;
            if (!required) {
                if (auto status = validateOptionalDestinationDirectory(destinationRoot); !status)
                    return Core::failure(std::move(status.error()));
                required = true;
            }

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
            }
            externalMappings.emplace(identity, ExternalSourceMapping{*selectedStamp, *destination});
            ingress.projectPathsUtf8_.push_back(pathToUtf8(*destination));
        }

        plannedDestinations.clear();
        externalMappings.clear();

        std::string importedRootUtf8;
        std::string imageRootUtf8;
        std::string audioRootUtf8;
        if (!copies.empty()) {
            progress.notifyCopyingStarted();
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            importedRootUtf8 = pathToUtf8(importedRoot);
            if (requiresImageDirectory) {
                imageRootUtf8 = pathToUtf8(imageRoot);
            }
            if (requiresAudioDirectory) {
                audioRootUtf8 = pathToUtf8(audioRoot);
            }

            auto importedCreated = ensureDestinationDirectory(importedRoot);
            if (!importedCreated) {
                return Core::failure(std::move(importedCreated.error()));
            }
            if (*importedCreated) {
                ingress.createdDirectoryPathsUtf8_.push_back(std::move(importedRootUtf8));
            }
            if (requiresImageDirectory) {
                auto imagesCreated = ensureDestinationDirectory(imageRoot);
                if (!imagesCreated) {
                    return Core::failure(std::move(imagesCreated.error()));
                }
                if (*imagesCreated) {
                    ingress.createdDirectoryPathsUtf8_.push_back(std::move(imageRootUtf8));
                }
            }
            if (requiresAudioDirectory) {
                auto audioCreated = ensureDestinationDirectory(audioRoot);
                if (!audioCreated) {
                    return Core::failure(std::move(audioCreated.error()));
                }
                if (*audioCreated) {
                    ingress.createdDirectoryPathsUtf8_.push_back(std::move(audioRootUtf8));
                }
            }
        }

        const auto scratchRoot = progress.stageCatalogRootUtf8.empty() ? importedRoot :
            Core::Detail::pathFromUtf8Bytes(progress.stageCatalogRootUtf8).parent_path();
        const auto scratch = scratchRoot / "ingress.part";
        for (auto& copy : copies) {
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            if (auto status = validateRegularPhysicalFile(
                    copy.source, "Editor import source changed before it could be copied");
                !status) {
                return Core::failure(std::move(status.error()));
            }
            auto destinationStatus = existingStatus(copy.destination);
            if (!destinationStatus) {
                return Core::failure(std::move(destinationStatus.error()));
            }
            if (destinationStatus->has_value()) {
                Core::Error error{
                    Core::CoreErrorCode::AlreadyExists,
                    "Editor import destination changed while the selection was being prepared"};
                error.addContext("destinationPath", pathToUtf8(copy.destination));
                return Core::failure(std::move(error));
            }

            auto stamp = publishCopy(copy, scratch, buffer, stopToken);
            if (!stamp) return Core::failure(std::move(stamp.error()));
            // Storage was reserved before copying. From publication until this
            // registration, the only ownership transfer is a noexcept path move.
            ingress.projectFiles_.push_back({std::move(copy.destination), *stamp, FileOrigin::CreatedCopy});
            ++ingress.copiedFileCount_;
        }

        for (auto& verification : verifications) {
            if (const auto status = checkStopped(stopToken); !status) {
                return Core::failure(std::move(status.error()));
            }
            auto before = sourceFileStamp(verification.destination);
            if (!before) return Core::failure(std::move(before.error()));
            auto sameContent = filesHaveSameContent(
                verification.source, verification.destination, buffer, stopToken);
            if (!sameContent) {
                return Core::failure(std::move(sameContent.error()));
            }
            auto source = sourceFileStamp(verification.source);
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
