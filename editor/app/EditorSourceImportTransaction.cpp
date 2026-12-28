#include "EditorSourceImportTransaction.hpp"

#include "EditorSourceFile.hpp"
#include "EditorSourceImportService.hpp"
#include "core/io/PathUtil.hpp"

#include <tina/asset/CatalogPackage.hpp>
#include <tina/core/base/ScopeExit.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>

#include <algorithm>
#include <charconv>
#include <memory_resource>
#include <optional>
#include <string>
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
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Tina::EditorApp::Detail {
namespace {

namespace fs = std::filesystem;
using Core::Detail::pathFromUtf8Bytes;
using Core::Detail::pathToUtf8;
using Core::Detail::pathsReferToSameLocation;

constexpr auto JournalName = "pending-import";
constexpr auto StageReceipt = "pending-owner";
constexpr std::string_view JournalHeader = "Tina.SourceImport.2";

Core::Error conflict(const fs::path& path, std::string_view reason)
{
    Core::Error error{Core::CoreErrorCode::Io, reason};
    error.addContext("path", pathToUtf8(path));
    return error;
}

bool physicalDirectory(const fs::path& path)
{
    if (!fs::is_directory(fs::symlink_status(path))) return false;
#if defined(_WIN32)
    const auto attrs = ::GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
    return true;
}

bool physicalCache(const fs::path& root)
{
    return physicalDirectory(root.parent_path().parent_path()) && physicalDirectory(root.parent_path()) &&
        physicalDirectory(root);
}

bool physicalStage(const fs::path& stage)
{
    return physicalCache(stage.parent_path().parent_path()) &&
        physicalDirectory(stage.parent_path()) && physicalDirectory(stage);
}

} // namespace

// The lock file stays in the cache. Closing the handle, including on process
// termination, releases the lock without racing another opener on a new inode.
EditorProjectCatalogLock::~EditorProjectCatalogLock() noexcept
{
#if defined(_WIN32)
    if (handle_ && handle_ != INVALID_HANDLE_VALUE) ::CloseHandle(handle_);
#else
    if (fd_ >= 0) ::close(fd_);
#endif
}

Core::Status EditorProjectCatalogLock::lockCache(const fs::path& cache)
{
    if (!physicalCache(cache)) {
        return Core::failure(conflict(cache, "Expected a physical project import cache"));
    }
    const auto file = cache / "import.lock";
#if defined(_WIN32)
    handle_ = ::CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle_ != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (::GetFileInformationByHandle(handle_, &info) &&
            !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            return Core::success();
        }
    }
    const auto native = ::GetLastError();
#else
    fd_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    struct stat info{};
    if (fd_ >= 0 && ::fstat(fd_, &info) == 0 && S_ISREG(info.st_mode) &&
        ::flock(fd_, LOCK_EX | LOCK_NB) == 0) return Core::success();
    const auto native = errno;
#endif
    auto error = conflict(file, "Project Catalog is busy or its lock is unavailable");
    error.setNativeCode(native);
    return Core::failure(std::move(error));
}

Core::Status EditorProjectCatalogLock::acquire(const fs::path& cache)
try {
    if (auto status = lockCache(cache); !status) return status;
    const auto journal = cache / JournalName;
    if (fs::exists(fs::symlink_status(journal))) {
        return Core::failure(conflict(journal, "Import recovery is pending. Reopen the project"));
    }
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Catalog lock allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot lock project Catalog"}.setNativeCode(e.code().value()));
}

Core::Status checkCatalogPointer(const fs::path& pointer, std::string_view expected)
{
    // An absent per-stage marker is valid only if the stage itself still exists.
    const auto parent = pointer.parent_path();
    const bool stagePointer = pointer.filename() == "authoring-catalog.path";
    const bool validParent = stagePointer ? physicalStage(parent)
        : !fs::exists(fs::symlink_status(parent)) || physicalCache(parent);
    if (!validParent) {
        return Core::failure(conflict(parent, "Missing or redirected Catalog pointer directory"));
    }
    std::error_code error;
    const auto state = fs::symlink_status(pointer, error);
    const bool absent = error == std::errc::no_such_file_or_directory || (!error && !fs::exists(state));
    if (absent && expected.empty()) return Core::success();
    if (!error && isPhysicalImportFile(pointer, state) && !expected.empty()) {
        auto bytes = Core::readFile(pathToUtf8(pointer), {
            .maxBytes = 4096, .memoryResource = std::pmr::new_delete_resource()});
        if (!bytes) return Core::failure(std::move(bytes.error()));
        if (std::ranges::equal(*bytes, std::as_bytes(std::span{expected}))) return Core::success();
    }
    auto failure = conflict(pointer, "Project Catalog pointer changed or is unavailable. Reopen the project");
    if (error) failure.setNativeCode(error.value());
    return Core::failure(std::move(failure));
}

namespace {

Core::Result<std::string> readRecord(const fs::path& path)
{
    if (!isPhysicalImportFile(path, fs::symlink_status(path))) {
        return Core::failure(conflict(path, "Expected a regular project import record"));
    }
    auto bytes = Core::readFile(pathToUtf8(path), {.maxBytes = 4096, .memoryResource = std::pmr::new_delete_resource()});
    if (!bytes) return Core::failure(std::move(bytes.error()));
    if (bytes->empty()) return Core::failure(conflict(path, "Empty project import record"));
    return std::string{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
}

Core::Status writeRecord(const fs::path& path, std::string_view data)
{
    if (fs::exists(fs::symlink_status(path))) {
        return Core::failure(conflict(path, "Import recovery is pending. Reopen the project"));
    }
    return Core::writeFile(pathToUtf8(path), std::as_bytes(std::span{data}), {.createParents = false});
}

bool validStageName(std::string_view name)
{
    if (!name.starts_with("stage_") || name.size() > 64U) return false;
    name.remove_prefix(6);
    const auto split = name.find('_');
    return split != std::string_view::npos && split > 0 && split + 1 < name.size() &&
        name.substr(0, split).find_first_not_of("0123456789") == std::string_view::npos &&
        name.substr(split + 1).find_first_not_of("0123456789") == std::string_view::npos;
}

std::string stageName(std::string_view root)
{
    return root.empty() ? "-" : pathToUtf8(pathFromUtf8Bytes(root).parent_path().filename());
}

// Both markers belong to the same baseline. A snapshot resolved before
// acquiring the lock may already have lost either of its packages.
Core::Result<std::string> currentStage(const SourceImportBaseline& baseline)
{
    const bool initial = baseline.sourceCatalog == baseline.cookedCatalog;
    const auto source = initial ? std::string_view{} : baseline.sourceCatalog;
    if (auto status = checkCatalogPointer(baseline.cacheRoot / "active-catalog.path", source); !status)
        return Core::failure(std::move(status.error()));
    if (auto status = checkCatalogPointer(baseline.editingPointer, baseline.editingCatalog); !status)
        return Core::failure(std::move(status.error()));
    return stageName(source);
}

struct Rename final {
    fs::path original;
    fs::path destination;
    fs::path physicalParent;
    EditorSourceFileStamp stamp;

    Core::Status verify(const fs::path& path) const
    {
        if (!pathsReferToSameLocation(fs::canonical(path.parent_path()), physicalParent)) {
            return Core::failure(conflict(path, "Media source directory changed during rename"));
        }
        auto current = sourceFileStamp(path);
        if (!current) return Core::failure(std::move(current.error()));
        if (*current != stamp) return Core::failure(conflict(path, "Media file changed during rename"));
        return Core::success();
    }

    Core::Status restore() const
    {
        // A process can die on either side of the move, including after a
        // successful rollback but before removal of the journal.
        if (fs::exists(fs::symlink_status(original))) {
            if (auto status = verify(original); !status) return status;
#if defined(_WIN32)
            if (pathsReferToSameLocation(original, destination)) {
                WIN32_FIND_DATAW info{};
                const auto handle = ::FindFirstFileW(original.c_str(), &info);
                if (handle == INVALID_HANDLE_VALUE) return Core::failure(conflict(original, "Cannot verify media name"));
                ::FindClose(handle);
                if (destination.filename().native() == info.cFileName) return moveSourceFile(destination, original);
                if (original.filename().native() != info.cFileName)
                    return Core::failure(conflict(original, "Media name changed during rename"));
            }
#endif
            return Core::success();
        }
        if (auto status = verify(destination); !status) return status;
        return moveSourceFile(destination, original);
    }
};

bool validMediaName(std::string_view name)
{
    return name.size() <= 255U && Core::Detail::isSafeRelativeContentPath(name) &&
        name.find('/') == std::string_view::npos &&
        std::ranges::none_of(name, [](unsigned char value) { return value < 0x20U || value == 0x7fU; });
}

Core::Result<fs::path> mappedMediaPath(const SourceImportBaseline& baseline, Core::AssetId assetId)
{
    const auto unit = std::ranges::find_if(baseline.outputs, [&](const auto& mapping) {
        return std::ranges::any_of(mapping.outputs, [&](const auto& output) {
            return output.assetId == assetId && (output.assetKind == AssetFormat::AssetKind::Texture2D ||
                                                 output.assetKind == AssetFormat::AssetKind::AudioClip);
        });
    });
    if (unit == baseline.outputs.end()) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Missing media source mapping");
    }
    const auto primary = std::ranges::find(unit->outputs, assetId, &Asset::SourceImportPipelineOutput::assetId);
    const auto kind = primary->assetKind == AssetFormat::AssetKind::Texture2D
        ? EditorSourceImportUnitKind::Texture : EditorSourceImportUnitKind::Audio;
    if (std::ranges::none_of(baseline.units, [&](const auto& input) {
            return input.kind == kind && input.sourcePathUtf8 == unit->sourceUtf8Path;
        })) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Rename requires a standalone media source");
    }
    return pathFromUtf8Bytes(unit->sourceUtf8Path).lexically_normal();
}

Core::Result<Rename> resolveRename(const SourceImportBaseline& baseline, const SourceRenameRequest& request)
{
    if (!validMediaName(request.newName)) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Invalid media rename record");
    }
    auto mapped = mappedMediaPath(baseline, request.assetId);
    if (!mapped) return Core::failure(std::move(mapped.error()));
    const auto& original = *mapped;
    const auto name = pathFromUtf8Bytes(request.newName);
    const auto source = pathFromUtf8Bytes(baseline.sourceRoot);
    const auto parent = fs::canonical(original.parent_path());
    if (!original.is_absolute() || name == original.filename() || name.extension().empty() ||
        !physicalDirectory(source) || !Core::Detail::pathIsSameOrDescendant(parent, fs::canonical(source))) {
        return Core::failure(conflict(original, "Invalid media rename location"));
    }
    const auto extension = [](const fs::path& file) {
        auto value = pathToUtf8(file.extension());
        for (char& ch : value) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
        return value;
    };
    if (extension(name) != extension(original)) {
        return Core::failure(conflict(original, "Media rename must preserve the extension"));
    }
    return Rename{original, original.parent_path() / name, parent, {}};
}

std::string stampText(const EditorSourceFileStamp& stamp)
{
    return std::to_string(stamp.volume) + " " + std::to_string(stamp.file) + " " +
           std::to_string(stamp.size) + " " + std::to_string(stamp.modified);
}

bool parseStamp(std::string_view text, EditorSourceFileStamp& stamp)
{
    for (auto* field : {&stamp.volume, &stamp.file, &stamp.size, &stamp.modified}) {
        const auto* end = text.data() + text.size();
        const auto [next, error] = std::from_chars(text.data(), end, *field);
        if (error != std::errc{}) return false;
        if (field == &stamp.modified) return next == end;
        if (next == end || *next != ' ') return false;
        text.remove_prefix(static_cast<Tina::Core::usize>(next - text.data()) + 1U);
    }
    return false;
}

Core::Status verifyRecord(const fs::path& path, std::string_view expected)
{
    auto record = readRecord(path);
    if (!record) return Core::failure(std::move(record.error()));
    if (*record != expected) return Core::failure(conflict(path, "Project import ownership record changed"));
    return Core::success();
}

// Never recurse into a private stage. Unknown files can appear even in a
// directory we created. Only the fixed products of this operation are ours.
void removeProducts(const fs::path& stage, bool source)
{
    const auto removeFile = [](const fs::path& file) {
        if (isPhysicalImportFile(file, fs::symlink_status(file))) fs::remove(file);
    };
    const auto catalog = stage / "catalog";
    if (physicalDirectory(catalog)) {
        removeFile(catalog / Asset::DefaultCatalogPackageRelativePath);
        if (fs::is_empty(catalog)) fs::remove(catalog);
    }
    if (source) {
        removeFile(stage / "import-state.tmeta");
        removeFile(stage / "authoring-catalog.path");
        removeFile(stage / "ingress.part");
    }
}

void releaseReceipt(const fs::path& stage, std::string_view record) noexcept
try {
    if (stage.empty() || !physicalStage(stage)) return;
    const auto receipt = stage / StageReceipt;
    if (!verifyRecord(receipt, record)) return;
    fs::remove(receipt);
    if (fs::is_empty(stage)) fs::remove(stage);
} catch (...) {
    // The journal is already gone. An orphan receipt cannot request recovery.
}

} // namespace

void removeRetiredCatalogStage(const fs::path& stage, bool source) noexcept
try {
    if (stage.empty()) return;
    if (stage.parent_path().filename() == "stages") {
        if (!physicalStage(stage)) return;
    } else if (source || !pathToUtf8(stage.filename()).starts_with("tina_editor_catalog_") ||
               !physicalDirectory(stage)) {
        return;
    }
    if (fs::exists(fs::symlink_status(stage / StageReceipt))) return;
    removeProducts(stage, source);
    if (fs::is_empty(stage)) fs::remove(stage);
} catch (...) {
    // Retirement is best effort and must not invalidate the selected Catalog.
}

struct EditorSourceImportTransaction::Impl final {
    EditorProjectCatalogLock lock;
    fs::path journal;
    fs::path sourceStage;
    fs::path editingStage;
    std::string previousSource;
    fs::path previousEditingPointer;
    std::string previousEdits;
    std::string record;
    std::optional<Rename> rename;
    bool active = false;

    Core::Status verifyOwnership() const
    {
        for (const auto* stage : {&sourceStage, &editingStage}) {
            if (stage->empty()) continue;
            if (!physicalStage(*stage)) return Core::failure(conflict(*stage, "Missing physical import stage"));
            if (auto status = verifyRecord(*stage / StageReceipt, record); !status) return status;
        }
        return verifyRecord(journal, record);
    }

    // Callers have checked all receipts before touching either stage or the
    // media file. Keep them until the last replayable operation has succeeded.
    Core::Status finish(bool published, bool editsPublished)
    {
        if (!editsPublished && !editingStage.empty()) removeProducts(editingStage, false);
        if (!published) removeProducts(sourceStage, true);
        if (auto status = verifyRecord(journal, record); !status) return status;
        if (!fs::remove(journal)) return Core::failure(conflict(journal, "Import recovery record disappeared"));
        active = false;
        releaseReceipt(editingStage, record);
        releaseReceipt(sourceStage, record);
        return Core::success();
    }

    // The transaction still holds the project lock. Recheck the selected
    // pair after the handoff, before touching either of the old snapshots.
    void retirePreviousStages(bool editsPublished) const noexcept
    try {
        if (previousSource.empty() && previousEdits.empty()) return;
        const auto cache = journal.parent_path();
        if (!checkCatalogPointer(cache / "active-catalog.path", pathToUtf8(sourceStage / "catalog")) ||
            !checkCatalogPointer(sourceStage / "authoring-catalog.path",
                                 editsPublished ? pathToUtf8(editingStage / "catalog") : std::string{})) return;

        const auto project = fs::canonical(cache.parent_path().parent_path().parent_path());
        const auto owned = [&](const fs::path& stage, const fs::path& stages, const fs::path& replacement) {
            if (!physicalStage(stage) || !physicalDirectory(stages) ||
                fs::exists(fs::symlink_status(stage / StageReceipt))) return false;
            const auto physicalStages = fs::canonical(stages);
            const auto physical = fs::canonical(stage);
            return Core::Detail::pathIsSameOrDescendant(physicalStages, project) &&
                pathsReferToSameLocation(physical.parent_path(), physicalStages) &&
                (replacement.empty() || !pathsReferToSameLocation(physical, fs::canonical(replacement)));
        };
        // An empty previousSource denotes the project's fixed Cooked root.
        // Its editing pointer is global, but the root itself is never retired.
        const auto source = pathFromUtf8Bytes(previousSource).parent_path().lexically_normal();
        if (!previousSource.empty() && !owned(source, cache / "stages", sourceStage)) return;
        if (!checkCatalogPointer(previousEditingPointer, previousEdits)) return;
        if (!previousEdits.empty()) {
            const auto editing = pathFromUtf8Bytes(previousEdits).parent_path().lexically_normal();
            if (!owned(editing, cache.parent_path() / "authoring" / "stages",
                       editsPublished ? editingStage : fs::path{})) return;
            if (!fs::remove(previousEditingPointer)) return;
            removeRetiredCatalogStage(editing, false);
        }
        if (!previousSource.empty()) removeRetiredCatalogStage(source, true);
    } catch (...) {
        // Uncertain ownership leaves old files in place, never undo publication.
    }
};

EditorSourceImportTransaction::EditorSourceImportTransaction(std::unique_ptr<Impl> state) noexcept
    : state_(std::move(state)) {}
EditorSourceImportTransaction::EditorSourceImportTransaction(EditorSourceImportTransaction&&) noexcept = default;

EditorSourceImportTransaction::~EditorSourceImportTransaction() noexcept
{
    if (state_ && state_->active) (void)rollback();
}

Core::Result<EditorSourceImportTransaction> EditorSourceImportTransaction::Begin(
    const SourceImportBaseline& baseline, std::string_view newCatalog,
    std::string_view newEditingCatalog, const SourceRenameRequest& request)
try {
    auto state = std::make_unique<Impl>();
    if (auto status = state->lock.acquire(baseline.cacheRoot); !status) return Core::failure(std::move(status.error()));
    auto previous = currentStage(baseline);
    if (!previous) return Core::failure(std::move(previous.error()));
    const auto previousEdits = stageName(baseline.editingCatalog);
    const auto next = stageName(newCatalog);
    const auto edits = stageName(newEditingCatalog);
    if (!validStageName(next) || (*previous != "-" && !validStageName(*previous)) ||
        (previousEdits != "-" && !validStageName(previousEdits)) ||
        (edits != "-" && !validStageName(edits)) || (previousEdits == "-") != (edits == "-") || next == *previous) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Unexpected import stage name");
    }
    state->journal = baseline.cacheRoot / JournalName;
    if (*previous != "-") state->previousSource = baseline.sourceCatalog;
    state->previousEditingPointer = baseline.editingPointer;
    state->previousEdits = baseline.editingCatalog;
    state->sourceStage = pathFromUtf8Bytes(newCatalog).parent_path();
    if (!newEditingCatalog.empty()) state->editingStage = pathFromUtf8Bytes(newEditingCatalog).parent_path();
    if (state->sourceStage != baseline.cacheRoot / "stages" / pathFromUtf8Bytes(next) ||
        (!state->editingStage.empty() && (edits == previousEdits ||
         state->editingStage != baseline.cacheRoot.parent_path() / "authoring" / "stages" / pathFromUtf8Bytes(edits)))) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Unexpected import stage location");
    }
    state->record = std::string{JournalHeader} + "\n" + *previous + "\n" + previousEdits + "\n" +
                    next + "\n" + edits + "\n";
    if (request.assetId) {
        auto rename = resolveRename(baseline, request);
        if (!rename) return Core::failure(std::move(rename.error()));
        auto stamp = sourceFileStamp(rename->original);
        if (!stamp) return Core::failure(std::move(stamp.error()));
        rename->stamp = *stamp;
        const auto id = request.assetId.canonicalText();
        state->record.append(id.data(), id.size());
        state->record += "\n" + stampText(*stamp) + "\n";
        state->record += request.newName;
        state->rename.emplace(std::move(*rename));
    }
    bool sourceOwned = false;
    bool editingOwned = false;
    auto undoReceipts = Core::makeScopeExit([&]() noexcept {
        if (editingOwned) releaseReceipt(state->editingStage, state->record);
        if (sourceOwned) releaseReceipt(state->sourceStage, state->record);
    });
    for (const auto* stage : {&state->sourceStage, &state->editingStage}) {
        if (stage->empty()) continue;
        if (!physicalStage(*stage) || !fs::is_empty(*stage))
            return Core::failure(conflict(*stage, "Expected an empty private import stage"));
        if (auto status = writeRecord(*stage / StageReceipt, state->record); !status)
            return Core::failure(std::move(status.error()));
        if (stage == &state->sourceStage) sourceOwned = true;
        else editingOwned = true;
    }
    if (auto status = writeRecord(state->journal, state->record); !status) return Core::failure(std::move(status.error()));
    undoReceipts.release();
    EditorSourceImportTransaction transaction{std::move(state)};
    auto& pending = *transaction.state_;
    pending.active = true;
    if (pending.rename) {
        if (auto status = pending.rename->verify(pending.rename->original); !status) {
            pending.rename.reset();
            return Core::failure(std::move(status.error()));
        }
        if (auto status = moveSourceFile(pending.rename->original, pending.rename->destination); !status) {
            pending.rename.reset();
            return Core::failure(std::move(status.error()));
        }
    }
    return transaction;
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import transaction allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot start project import transaction"}.setNativeCode(e.code().value()));
}

bool EditorSourceImportTransaction::hasRename() const noexcept { return state_->rename.has_value(); }

Core::Status EditorSourceImportTransaction::validate() const
try {
    if (auto status = state_->verifyOwnership(); !status) return status;
    if (state_->rename) return state_->rename->verify(state_->rename->destination);
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import validation allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot validate project import"}.setNativeCode(e.code().value()));
}

Core::Status EditorSourceImportTransaction::checkBaselinePointers() const
{
    if (auto status = checkCatalogPointer(state_->journal.parent_path() / "active-catalog.path",
                                          state_->previousSource); !status) return status;
    return checkCatalogPointer(state_->previousEditingPointer, state_->previousEdits);
}

Core::Status EditorSourceImportTransaction::rollback() noexcept
try {
    if (!state_->active) return Core::success();
    if (auto status = state_->verifyOwnership(); !status) return status;
    if (auto status = checkBaselinePointers(); !status) return status;
    if (state_->rename) {
        if (auto status = state_->rename->restore(); !status) return status;
    }
    return state_->finish(false, false);
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import rollback allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot finish import rollback"}.setNativeCode(e.code().value()));
}

Core::Status EditorSourceImportTransaction::commit(bool stagePublished, bool editsPublished) noexcept
try {
    // The marker is final. Even failed housekeeping must never undo the media rename.
    state_->active = false;
    if (auto status = state_->verifyOwnership(); !status) return status;
    if (auto status = state_->finish(stagePublished, editsPublished); !status) return status;
    if (stagePublished) state_->retirePreviousStages(editsPublished);
    return Core::success();
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import cleanup allocation failed");
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Cannot finish project import cleanup"}.setNativeCode(e.code().value()));
}

Core::Result<bool> EditorSourceImportTransaction::Recover(const SourceImportBaseline& baseline)
try {
    const auto journal = baseline.cacheRoot / JournalName;
    if (!fs::exists(fs::symlink_status(journal)) &&
        !fs::exists(fs::symlink_status(baseline.cacheRoot / "import.lock"))) return false;
    Impl pending;
    if (auto status = pending.lock.lockCache(baseline.cacheRoot); !status) return Core::failure(std::move(status.error()));
    auto current = currentStage(baseline);
    if (!current) return Core::failure(std::move(current.error()));
    if (!fs::exists(fs::symlink_status(journal))) return false;
    auto record = readRecord(journal);
    if (!record) return Core::failure(std::move(record.error()));
    pending.journal = journal;
    pending.record = std::move(*record);
    std::string_view rest = pending.record;
    const auto takeLine = [&]() -> std::string_view {
        const auto end = rest.find('\n');
        if (end == std::string_view::npos) return {};
        const auto line = rest.substr(0, end);
        rest.remove_prefix(end + 1U);
        return line;
    };
    const auto header = takeLine();
    const auto old = takeLine();
    const auto oldEdits = takeLine();
    const auto next = takeLine();
    const auto edits = takeLine();
    if (header != JournalHeader || (old != "-" && !validStageName(old)) || !validStageName(next) ||
        (oldEdits != "-" && !validStageName(oldEdits)) || (oldEdits == "-") != (edits == "-") ||
        (edits != "-" && (!validStageName(edits) || edits == oldEdits)) ||
        old == next || (*current != old && *current != next)) {
        return Core::failure(conflict(journal, "Import recovery record does not match the active Catalog"));
    }
    const bool published = *current == next;
    if (!published && stageName(baseline.editingCatalog) != oldEdits) {
        return Core::failure(conflict(journal, "Editing Catalog changed before import recovery"));
    }
    pending.sourceStage = baseline.cacheRoot / "stages" / pathFromUtf8Bytes(next);
    if (edits != "-") {
        pending.editingStage = baseline.cacheRoot.parent_path() / "authoring" / "stages" / pathFromUtf8Bytes(edits);
    }
    // Missing receipts are ambiguous. Both remain until after the journal is
    // removed, including across a second interruption while recovering.
    if (auto status = pending.verifyOwnership(); !status) return Core::failure(std::move(status.error()));
    const bool editsPublished = published && !baseline.editingCatalog.empty();
    if (!baseline.editingCatalog.empty()) {
        const bool pendingSelected = !pending.editingStage.empty() &&
            fs::equivalent(pending.editingStage, pathFromUtf8Bytes(baseline.editingCatalog).parent_path());
        if (pendingSelected != published) {
            return Core::failure(conflict(journal, "Import recovery does not match the active editing Catalog"));
        }
    } else if (published && !pending.editingStage.empty() &&
               fs::exists(fs::symlink_status(pending.editingStage / "catalog"))) {
        return Core::failure(conflict(journal, "Missing editing pointer for a published import"));
    }
    if (!rest.empty()) {
        const auto id = Core::AssetId::parseCanonical(takeLine());
        EditorSourceFileStamp stamp;
        if (!id || !parseStamp(takeLine(), stamp) || !validMediaName(rest)) {
            return Core::failure(conflict(journal, "Invalid media rename recovery record"));
        }
        if (published) {
            auto path = mappedMediaPath(baseline, *id);
            if (!path) return Core::failure(std::move(path.error()));
            if (path->filename() != pathFromUtf8Bytes(rest))
                return Core::failure(conflict(journal, "Committed rename does not match import metadata"));
        } else {
            auto rename = resolveRename(baseline, {*id, rest});
            if (!rename) return Core::failure(std::move(rename.error()));
            rename->stamp = stamp;
            if (auto status = rename->restore(); !status) return Core::failure(std::move(status.error()));
        }
    }
    if (auto status = pending.finish(published, editsPublished); !status) return Core::failure(std::move(status.error()));
    return true;
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Import recovery allocation failed");
} catch (const fs::filesystem_error& e) {
    auto error = conflict(e.path1(), "Could not recover the interrupted project import");
    error.setNativeCode(e.code().value());
    return Core::failure(std::move(error));
} catch (const std::system_error& e) {
    return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Invalid import recovery path"}.setNativeCode(e.code().value()));
}

} // namespace Tina::EditorApp::Detail
