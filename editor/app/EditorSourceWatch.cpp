#include "EditorSourceWatch.hpp"
#include "EditorSourceImportSelection.hpp"
#include "core/io/PathUtil.hpp"
#include <tina/core/io/ReadFile.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace Tina::EditorApp::Detail {
namespace {
namespace fs = std::filesystem;
using Core::Detail::pathComponentEquals;
using Core::Detail::pathFromUtf8Bytes;
using Core::Detail::pathToUtf8;
const fs::path ImportedDirectory{"Imported"};
const fs::path ModelPackageDirectory{"Models"};
using Snapshot = std::map<fs::path, EditorSourceFileStamp, EditorSourcePathLess>;
using Paths = std::set<fs::path, EditorSourcePathLess>;
using DirectoryChecks = std::map<fs::path, bool, EditorSourcePathLess>;

bool isDotEntry(const fs::path& name) noexcept
{
    return !name.empty() && name.native().front() == '.';
}

// Keep attribute failures distinct from entries deliberately excluded from the snapshot.
bool localEntry(const fs::path& path, fs::file_status status, fs::file_type expected)
{
    if (status.type() != expected) return false;
#if defined(_WIN32)
    const auto attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const std::error_code error{static_cast<int>(::GetLastError()), std::system_category()};
        throw fs::filesystem_error{"Cannot inspect Source attributes", path, error};
    }
    const bool isDirectory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return !(attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           isDirectory == (expected == fs::file_type::directory);
#else
    (void)path;
    return true;
#endif
}

bool disappeared(const std::error_code& error) noexcept
{
    if (error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory) return true;
#if defined(_WIN32)
    return error.category() == std::system_category() &&
           (error.value() == ERROR_FILE_NOT_FOUND || error.value() == ERROR_PATH_NOT_FOUND ||
            error.value() == ERROR_DIRECTORY);
#else
    return false;
#endif
}

fs::file_status knownInputStatus(const fs::path& path)
{
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (disappeared(error)) return fs::file_status{fs::file_type::not_found};
    if (error) throw fs::filesystem_error{"Cannot inspect registered Source path", path, error};
    return status;
}

Core::Result<bool> appendObservedFile(Snapshot& snapshot, const fs::path& path)
{
    auto stamp = sourceFileStamp(path);
    if (stamp) {
        snapshot.emplace(path, *stamp);
        return true;
    }
    auto& error = stamp.error();
    // sourceFileStamp reports GetLastError on Windows and errno elsewhere.
#if defined(_WIN32)
    const auto& category = std::system_category();
#else
    const auto& category = std::generic_category();
#endif
    if (error.nativeCode && disappeared({static_cast<int>(*error.nativeCode), category})) return false;
    return Core::failure(std::move(error));
}
} // namespace

struct EditorSourceWatch::Worker final {
    enum class CandidateState { Unobserved, Observed, MissingReported };

    Snapshot accepted, candidate;
    Paths inputs, pendingAdditions;
    DirectoryChecks skippedDirectories;
    std::vector<fs::path> skippedInputs;
    std::string statePath;
    std::optional<EditorSourceFileStamp> initialStateStamp;
    CandidateState candidateState{CandidateState::Unobserved};
    bool initialized{}, inputsChanged{}, fullScan{}, recheckPending{};
    bool recoveryPending{}; // set on a delivered error, cleared on a delivered stable result
    std::optional<EditorSourceChanges> result;
    std::optional<Core::Error> error;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::string requestedRoot, requestedState;
    bool requested{}, busy{};
    bool scanFailed{}; // workspace thread only
    std::atomic_bool done{false};
    std::jthread thread; // joins before any storage above can be destroyed

    void run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            std::unique_lock lock{mutex};
            if (!wake.wait(lock, stop, [this] { return requested; })) return;
            requested = false;
            lock.unlock();
            // A superseded batch may own a large list of paths. Release it here.
            result.reset();
            error.reset();
            try {
                auto status = scan(pathFromUtf8Bytes(requestedRoot).lexically_normal(), requestedState, stop);
                if (!status) error = std::move(status.error());
            } catch (const std::exception&) {
                error.emplace(Core::CoreErrorCode::Io, "Could not scan Source. Check directory permissions");
            }
            done.store(true, std::memory_order_release);
        }
    }

    Core::Status loadInputs(const fs::path& root, const std::string& state)
    {
        if (state == statePath) return Core::success();
        Paths known;
        DirectoryChecks knownSkippedDirectories;
        std::vector<fs::path> knownSkippedInputs;
        auto nextStatePath = state;
        const auto imported = root / ImportedDirectory;
        const auto modelPackages = imported / ModelPackageDirectory;
        const auto path = pathFromUtf8Bytes(state);
        std::optional<EditorSourceFileStamp> stamp;
        if (fs::exists(path)) {
            auto id = sourceFileStamp(path);
            if (!id) return Core::failure(std::move(id.error()));
            stamp = *id;
            auto bytes = Core::readFile(state, {.memoryResource = std::pmr::new_delete_resource()});
            if (!bytes) return Core::failure(std::move(bytes.error()));
            auto metadata = AssetFormat::parseSourceImportMetadataView(*bytes);
            if (!metadata) return Core::failure(std::move(metadata.error()));
            for (Core::u32 i = 0; i < metadata->header().sourceCount; ++i) {
                const auto source = metadata->sourcePath(i);
                if (!source) return Core::failure(Core::CoreErrorCode::InvalidArgument, "Invalid watched input");
                const auto relative = pathFromUtf8Bytes(*source);
                const auto [file, inserted] = known.insert((root / relative).lexically_normal());
                if (!inserted ||
                    (!Core::Detail::pathIsSameOrDescendant(*file, modelPackages) &&
                     !std::ranges::any_of(relative, isDotEntry))) continue;
                knownSkippedInputs.push_back(*file);
                for (auto dir = file->parent_path(); dir != root && Core::Detail::pathIsSameOrDescendant(dir, root);
                     dir = dir.parent_path()) {
                    if (!knownSkippedDirectories.try_emplace(dir, false).second) break;
                }
            }
        }
        inputs.swap(known);
        skippedDirectories.swap(knownSkippedDirectories);
        skippedInputs.swap(knownSkippedInputs);
        std::erase_if(pendingAdditions, [&](const auto& file) { return inputs.contains(file); });
        // A commit between the first two scans must not move the cutoff past
        // files that were already new when the watcher started.
        if (statePath.empty()) initialStateStamp = stamp;
        statePath.swap(nextStatePath);
        inputsChanged = true;
        candidateState = CandidateState::Unobserved;
        return Core::success();
    }

    // False means the observation was interrupted and cannot be used for debounce.
    Core::Result<bool> collectSnapshot(const fs::path& root, Snapshot& current, std::stop_token stop) try
    {
        for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
            if (stop.stop_requested()) return false;
            const auto& path = it->path();
            const auto name = path.filename();
            const bool isModelPackageRoot = it.depth() == 1 && pathComponentEquals(name, ModelPackageDirectory) &&
                                            pathComponentEquals(path.parent_path().filename(), ImportedDirectory);
            if (isModelPackageRoot || isDotEntry(name)) {
                it.disable_recursion_pending();
                continue;
            }
            const auto status = it->symlink_status();
            if (status.type() == fs::file_type::not_found) return false;
            if (!localEntry(path, status, fs::file_type::directory)) it.disable_recursion_pending();
            if (!fs::is_regular_file(status)) continue;
            if (!inputs.contains(path) && !classifyEditorSourceImportPath(path)) continue;
            if (!localEntry(path, status, fs::file_type::regular)) continue;
            if (auto observed = appendObservedFile(current, path); !observed || !*observed) return observed;
        }
        // Discovery ignores dot entries and model packages. Check only their
        // committed inputs, with ancestors ordered before descendants. Unlike
        // an enumerated entry, a known path can already be absent at scan start.
        // Never follow symlinks or reparse directories here.
        for (auto& [dir, isLocal] : skippedDirectories) {
            if (stop.stop_requested()) return false;
            const auto parent = skippedDirectories.find(dir.parent_path());
            isLocal = (parent == skippedDirectories.end() || parent->second) &&
                      localEntry(dir, knownInputStatus(dir), fs::file_type::directory);
        }
        for (const auto& path : skippedInputs) {
            if (stop.stop_requested()) return false;
            const auto parent = skippedDirectories.find(path.parent_path());
            if ((parent != skippedDirectories.end() && !parent->second) ||
                !localEntry(path, knownInputStatus(path), fs::file_type::regular)) continue;
            if (auto observed = appendObservedFile(current, path); !observed || !*observed) return observed;
        }
        return true;
    } catch (const fs::filesystem_error& error) {
        if (disappeared(error.code())) return false;
        throw;
    }

    Core::Status scan(const fs::path& root, const std::string& state, std::stop_token stop) try
    {
        if (!localEntry(root, fs::symlink_status(root), fs::file_type::directory)) {
            return Core::failure(Core::Error{Core::CoreErrorCode::Io, "Source must be a local project directory"}
                                     .withContext("path", pathToUtf8(root)));
        }
        if (auto s = loadInputs(root, state); !s) return s;
        Snapshot current;
        auto observed = collectSnapshot(root, current, stop);
        if (!observed) return Core::failure(std::move(observed.error()));
        if (!*observed) {
            // Keep delivered state and pending paths. An unconfirmed candidate
            // needs two fresh observations before it can be published.
            if (candidateState == CandidateState::Observed) candidateState = CandidateState::Unobserved;
            return Core::success();
        }
        // The last delivered snapshot is sufficient for the common idle case.
        // Drop the old map left by acknowledge() here, off the workspace thread.
        const bool unchanged = initialized && !inputsChanged && !fullScan && !recheckPending &&
                               current == accepted;
        if (unchanged && !recoveryPending) {
            candidate.clear();
            candidateState = CandidateState::Unobserved;
            return Core::success();
        }
        if (candidateState == CandidateState::Unobserved || current != candidate) {
            candidate.swap(current);
            candidateState = CandidateState::Observed;
            return Core::success();
        }
        if (unchanged) {
            // Report recovery without resubmitting an unchanged failed import.
            result.emplace();
            return Core::success();
        }
        // A missing-input snapshot cannot replace the last usable baseline.
        // Avoid rebuilding its warning and delta while the directory is unchanged.
        if (candidateState == CandidateState::MissingReported && !fullScan) return Core::success();

        EditorSourceChanges changes{.manual = fullScan};
        for (const auto& input : inputs) {
            if (!current.contains(input)) {
                const auto relative = Core::Detail::pathRelativeToAncestor(input, root);
                changes.missing = Core::Detail::pathToUtf8Generic(relative ? *relative : input);
                break;
            }
        }
        // A batch may have failed after discovery. Keep its other new files
        // until the committed metadata acknowledges them. An unchanged bad
        // batch stays idle until the next edit or an explicit rescan.
        if (std::erase_if(pendingAdditions, [&](const auto& file) { return !current.contains(file); })) {
            // Removing a malformed new file resolves that part of the batch.
            // Resubmit edits to known inputs which it may have held back.
            recheckPending = true;
        }
        for (const auto& [path, stamp] : current) {
            const auto old = accepted.find(path);
            const bool changed = old == accepted.end() || old->second != stamp;
            // Existing files absent from a saved import set may have been
            // deliberately removed. Only an explicit scan picks them up again.
            const bool recent = initialized || !initialStateStamp || stamp.modified > initialStateStamp->modified;
            if (inputs.contains(path)) {
                if (changed && recent) recheckPending = true;
            } else if (fullScan || pendingAdditions.contains(path) ||
                       (old == accepted.end() && recent)) {
                pendingAdditions.insert(path);
                // A missing input blocks publication. Keep the discoveries for
                // recovery without transferring their paths to the workspace.
                if (changes.missing.empty()) changes.added.push_back(pathToUtf8(path));
            }
        }
        changes.recheck = recheckPending || (fullScan && !inputs.empty());
        result = std::move(changes);
        return Core::success();
    } catch (const fs::filesystem_error& failure) {
        Core::Error scanError{Core::CoreErrorCode::Io, "Could not scan Source"};
        scanError.setNativeCode(failure.code().value());
        scanError.addContext("path", pathToUtf8(failure.path1().empty() ? root : failure.path1()));
        return Core::failure(std::move(scanError));
    }

    // Called only after acquiring done, before the next request. An import may
    // have replaced the metadata while this result waited for the workspace.
    void acknowledge() noexcept
    {
        fullScan = false;
        recoveryPending = false;
        if (!result->missing.empty()) {
            // A restore can put back the identical file, including its stamp.
            recheckPending = true;
            candidateState = CandidateState::MissingReported;
            return;
        }
        accepted.swap(candidate);
        candidateState = CandidateState::Unobserved;
        initialized = true;
        inputsChanged = false;
        recheckPending = false;
    }
};

EditorSourceWatch::EditorSourceWatch() = default;
EditorSourceWatch::~EditorSourceWatch() = default;
void EditorSourceWatch::reset() noexcept
{
    worker_.reset();
    next_ = {};
    manual_ = false;
    automaticPausePending_ = false;
}

void EditorSourceWatch::rescan() noexcept
{
    // Repeated clicks join the current manual scan, including the interval
    // between its two observations. A reported failure can be retried now.
    if (!worker_ || !worker_->fullScan || worker_->scanFailed) manual_ = true;
}

bool EditorSourceWatch::needsPoll(std::chrono::steady_clock::time_point now, bool enabled) const noexcept
{
    if (!worker_) return enabled || manual_;
    const auto& w = *worker_;
    if (w.busy) return w.done.load(std::memory_order_acquire);
    return manual_ || automaticPausePending_ || ((enabled || w.fullScan) && now >= next_);
}

Core::Result<std::optional<EditorSourceChanges>> EditorSourceWatch::poll(
    std::string_view root, std::string_view state, bool enabled) try
{
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now();
    if (!worker_) {
        if (!enabled && !manual_) return std::nullopt;
        worker_ = std::make_unique<Worker>();
    }
    auto& w = *worker_;
    if (w.busy && !w.done.load(std::memory_order_acquire)) return std::nullopt;
    const bool paused = std::exchange(automaticPausePending_, false);
    const bool superseded = (w.busy && w.requestedState != state) ||
                            (!w.fullScan && (paused || !enabled || manual_));
    if (superseded) {
        // Keep discovered paths, but require fresh observations before delivery.
        w.candidateState = Worker::CandidateState::Unobserved;
        next_ = {};
    }
    if (w.busy) {
        w.busy = false;
        if (!superseded && w.error) {
            // The retry needs two successful observations.
            w.candidateState = Worker::CandidateState::Unobserved;
            w.scanFailed = true;
            w.recoveryPending = true;
            next_ = now + std::chrono::seconds{5};
            return Core::failure(std::move(*std::exchange(w.error, std::nullopt)));
        } else if (!superseded && w.result) {
            w.acknowledge();
            return std::exchange(w.result, std::nullopt);
        }
    }
    if (manual_) {
        w.fullScan = true;
        manual_ = false;
    } else if ((!enabled && !w.fullScan) || now < next_) return std::nullopt;
    next_ = now + std::chrono::milliseconds{w.fullScan ? 350 : 1100};
    if (!w.thread.joinable()) w.thread = std::jthread([&w](std::stop_token stop) { w.run(stop); });
    {
        std::lock_guard lock{w.mutex};
        w.requestedRoot = root;
        w.requestedState = state;
        w.done.store(false, std::memory_order_relaxed);
        w.busy = w.requested = true;
    }
    w.scanFailed = false;
    w.wake.notify_one();
    return std::nullopt;
} catch (const std::exception&) {
    if (worker_) {
        worker_->candidateState = Worker::CandidateState::Unobserved;
        worker_->scanFailed = true;
        worker_->recoveryPending = true;
    }
    next_ = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    return Core::failure(Core::CoreErrorCode::Io, "Could not start Source scan");
}
} // namespace Tina::EditorApp::Detail
