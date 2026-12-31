#include "EditorWorkspaceState.hpp"

#include <tina/asset_format/AssetFormat.hpp>
#include <tina/core/io/PackageFile.hpp>
#include <tina/core/io/ReadFile.hpp>
#include <tina/core/io/WriteFile.hpp>

#include <array>
#include <type_traits>
#include <utility>

namespace Tina::EditorApp::WorkspaceInternal {
namespace {

[[nodiscard]] constexpr Tina::Core::u64 autosaveMaximumBytes() noexcept
{
    return 16U * 1024U * 1024U;
}

void setAutosaveFailureFeedback(std::string& feedback, std::string_view message) noexcept
try {
    feedback.assign(message);
} catch (const std::bad_alloc&) {
    // Reporting an allocation failure must not terminate the editor.
}

[[nodiscard]] std::string autosaveStem(Tina::Editor::EditorDocumentKey key)
{
    const auto assetStem = [id = key.assetId](std::string_view prefix) -> std::string {
        if (!id) return {};
        const auto text = id.canonicalText();
        std::string stem{prefix};
        stem.append(text.data(), text.size());
        return stem;
    };
    switch (key.kind) {
    case Tina::Editor::EditorDocumentKind::World2D:
        return key.assetId ? assetStem("world2d-") : "world2d";
    case Tina::Editor::EditorDocumentKind::World3D:
        return key.assetId ? assetStem("world3d-") : "world3d";
    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D:
        return assetStem("anim-");
    case Tina::Editor::EditorDocumentKind::Fx2D:
        return assetStem("fx2d-");
    case Tina::Editor::EditorDocumentKind::TileMap2D:
        return assetStem("tilemap-");
    case Tina::Editor::EditorDocumentKind::AssetInspector:
    default:
        return {};
    }
}

[[nodiscard]] std::filesystem::path resolveAutosaveDirectory(
    const Tina::Editor::EditorProjectWorkspace& workspace, std::error_code& error)
{
    const auto projectRoot = Tina::Core::Detail::pathFromUtf8Bytes(workspace.projectRootUtf8());
    const auto physicalProject = std::filesystem::weakly_canonical(projectRoot, error);
    if (error) return {};
    const std::filesystem::path relativeDirectory = ".tina/cache/autosave";
    auto componentPath = physicalProject;
    for (const auto& component : relativeDirectory) {
        componentPath /= component;
        const auto entry = std::filesystem::symlink_status(componentPath, error);
        if (error == std::errc::no_such_file_or_directory ||
            (!error && entry.type() == std::filesystem::file_type::not_found)) {
            error.clear();
            break;
        }
        if (error) return {};
        // Check each existing component, including Windows junctions. Cache
        // creation must not follow a redirect into another directory.
        if (!validatePhysicalProjectDirectory(componentPath, "autosaveCache")) {
            error = std::make_error_code(std::errc::operation_not_permitted);
            return {};
        }
    }
    return physicalProject / relativeDirectory;
}

// Only ordinary files are backups. A missing entry is normal before a first
// write or when cleaning a document that has never been backed up.
[[nodiscard]] bool autosaveFileExists(const std::filesystem::path& path, std::error_code& error)
{
    const auto entry = std::filesystem::symlink_status(path, error);
    if (error == std::errc::no_such_file_or_directory) {
        error.clear();
        return false;
    }
    if (error || entry.type() == std::filesystem::file_type::not_found) return false;
    if (std::filesystem::is_regular_file(entry)) return true;
    error = std::make_error_code(std::errc::operation_not_permitted);
    return false;
}

[[nodiscard]] bool usesSingleEntryAutosavePackage(Tina::Editor::EditorDocumentKey key) noexcept
{
    using Tina::Editor::EditorDocumentKind;
    return key.assetId && (key.kind == EditorDocumentKind::World2D ||
                           key.kind == EditorDocumentKind::World3D ||
                           key.kind == EditorDocumentKind::Fx2D);
}

[[nodiscard]] Tina::Core::Result<Tina::Core::PackageReader> openAutosavePackage(
    const std::filesystem::path& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > autosaveMaximumBytes()) {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                  "Autosave package size could not be verified within the autosave limit");
    }
    return Tina::Core::PackageReader::Open(
        pathToUtf8(path), {.maxMetadataBytes = autosaveMaximumBytes()});
}

[[nodiscard]] Tina::Core::Status writeDocumentAutosavePackage(
    std::string_view path, std::string_view stem, std::span<const std::byte> bytes)
{
    using namespace Tina::Core::PackageWire;
    const auto overhead = HeaderBytes + EntryBytes + stem.size() + DataAlignment - 1U;
    if (bytes.size() > autosaveMaximumBytes() - overhead) {
        return Tina::Core::failure(Tina::Core::CoreErrorCode::CapacityExceeded,
                                  "Document backup exceeds the autosave size limit");
    }
    // Store the original authoring snapshot under its document key. Recovery can
    // reject a renamed package without cooking the document or copying its payload.
    const std::array entries{Tina::Core::PackageWriteEntry{.path = stem, .bytes = bytes}};
    return Tina::Core::writePackageFile(path, entries, {.createParents = false});
}

enum class AutosaveFreshness { Eligible, Stale, Unavailable };

[[nodiscard]] AutosaveFreshness checkAutosaveFreshness(
    const std::filesystem::path& backupPath, const WorkspaceSessionState& session) noexcept
try {
    if (!session.hasDocumentPath()) return AutosaveFreshness::Eligible;

    auto savedPath = Tina::Core::Detail::pathFromUtf8Bytes(session.documentPathUtf8);
    if (session.key.kind == Tina::Editor::EditorDocumentKind::TileMap2D) {
        // TileMap Save As selects a directory, with the root artifact written last.
        auto root = Tina::AssetFormat::makeCookedArtifactPath(
            Tina::AssetFormat::AssetKind::TileMap, session.key.assetId);
        if (!root) return AutosaveFreshness::Unavailable;
        savedPath /= root->view();
    }

    std::error_code error;
    const auto backupTime = std::filesystem::last_write_time(backupPath, error);
    if (error) return AutosaveFreshness::Unavailable;
    const auto savedTime = std::filesystem::last_write_time(savedPath, error);
    if (error == std::errc::no_such_file_or_directory) return AutosaveFreshness::Eligible;
    if (error) return AutosaveFreshness::Unavailable;
    return backupTime > savedTime ? AutosaveFreshness::Eligible : AutosaveFreshness::Stale;
} catch (const std::bad_alloc&) {
    return AutosaveFreshness::Unavailable;
} catch (const std::filesystem::filesystem_error&) {
    return AutosaveFreshness::Unavailable;
}

[[nodiscard]] Tina::Core::Status writeTileMapAutosave(
    std::string_view path, const Tina::Editor::TileMapAuthoringDocument& document,
    Tina::AssetFormat::TargetPlatform platform)
try {
    auto preview = document.cookPreview(platform);
    if (!preview) return Tina::Core::failure(std::move(preview.error()));

    std::vector<Tina::Core::PackageWriteEntry> entries;
    entries.reserve(preview->artifacts.size());
    // Account for the header, index, paths and worst-case alignment padding.
    using namespace Tina::Core::PackageWire;
    auto remaining = autosaveMaximumBytes() - HeaderBytes - (DataAlignment - 1U);
    for (const auto& artifact : preview->artifacts) {
        const auto entryOverhead = EntryBytes + artifact.path.view().size() + DataAlignment - 1U;
        if (entryOverhead > remaining || artifact.cookedBytes.size() > remaining - entryOverhead) {
            return Tina::Core::failure(Tina::Core::CoreErrorCode::CapacityExceeded,
                                      "TileMap backup exceeds the autosave size limit");
        }
        remaining -= entryOverhead + artifact.cookedBytes.size();
        entries.push_back({.path = artifact.path.view(), .bytes = artifact.cookedBytes});
    }
    return Tina::Core::writePackageFile(path, entries,
                                       Tina::Core::PackageWriteConfig{.createParents = false});
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                              "TileMap backup entry allocation failed");
}

// The view borrows the reader's immutable mapping. A reference check only
// needs the root dependency table, even for a large map with many chunks.
[[nodiscard]] Core::Result<AssetFormat::CookedAssetView> tileMapBackupRoot(
    const Core::PackageReader& package, Core::AssetId mapId)
{
    using namespace Tina::AssetFormat;
    auto path = makeCookedArtifactPath(AssetKind::TileMap, mapId);
    if (!path) return Core::failure(std::move(path.error()));
    auto bytes = package.viewFile(path->view(), autosaveMaximumBytes());
    if (!bytes) return Core::failure(std::move(bytes.error()));
    auto root = parseCookedAssetView(bytes->bytes());
    if (!root) return root;
    const auto& header = root->header();
    if (header.assetKind != AssetKind::TileMap || header.assetId != mapId ||
        header.assetTypeVersion != TileMapWire::SchemaVersion || header.dependencyCount == 0 ||
        package.fileCount() != header.dependencyCount) {
        return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
                             "TileMap backup has the wrong map identity, schema or entry count");
    }
    return root;
}

[[nodiscard]] Tina::Core::Status loadTileMapAutosave(
    const std::filesystem::path& path, Tina::Core::AssetId mapId,
    Tina::Editor::TileMapAuthoringDocument& document)
try {
    using namespace Tina::AssetFormat;
    const auto invalid = [](std::string_view message) {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation, message);
    };
    auto package = openAutosavePackage(path);
    if (!package) return Tina::Core::failure(std::move(package.error()));

    auto root = tileMapBackupRoot(*package, mapId);
    if (!root) return Tina::Core::failure(std::move(root.error()));
    const auto& header = root->header();
    if (header.dependencyCount - 1U > document.config().chunkCapacity) {
        return invalid("TileMap backup exceeds the chunk limit");
    }

    Tina::Core::AssetId tilesetId{};
    std::vector<Tina::Editor::TileMapAuthoringChunkSource> chunks;
    chunks.reserve(header.dependencyCount - 1U);
    for (Tina::Core::u32 index = 0; index < header.dependencyCount; ++index) {
        const auto dependency = root->dependency(index);
        if (!dependency) return invalid("TileMap backup is missing a dependency");
        if (dependency->expectedKind == AssetKind::Tileset && !tilesetId) {
            tilesetId = dependency->assetId;
            continue;
        }
        if (dependency->expectedKind != AssetKind::TileMapChunk) {
            return invalid("TileMap backup has an unexpected dependency kind");
        }
        auto chunkPath = makeCookedArtifactPath(AssetKind::TileMapChunk, dependency->assetId);
        if (!chunkPath) return Core::failure(std::move(chunkPath.error()));
        auto chunkBytes = package->viewFile(chunkPath->view(), autosaveMaximumBytes());
        if (!chunkBytes) return Tina::Core::failure(std::move(chunkBytes.error()));
        auto chunk = parseCookedAssetView(chunkBytes->bytes());
        if (!chunk) return Tina::Core::failure(std::move(chunk.error()));
        const auto& chunkHeader = chunk->header();
        if (chunkHeader.assetId != dependency->assetId ||
            chunkHeader.assetKind != AssetKind::TileMapChunk ||
            chunkHeader.assetTypeVersion != TileMapChunkWire::SchemaVersion ||
            chunkHeader.targetPlatform != header.targetPlatform || chunkHeader.dependencyCount != 0) {
            return invalid("TileMap backup contains a mismatched chunk");
        }
        // The package reader retains the immutable storage through loadPayloadFamily().
        chunks.push_back({.assetId = dependency->assetId, .payloadBytes = chunk->payload()});
    }
    if (!tilesetId) return invalid("TileMap backup is missing its Tileset identity");
    return document.loadPayloadFamily(mapId, tilesetId, root->payload(), chunks);
} catch (const std::bad_alloc&) {
    return Tina::Core::failure(Tina::Core::CoreErrorCode::OutOfMemory,
                              "TileMap backup recovery allocation failed");
}

[[nodiscard]] Core::Status checkTilesetBackup(
    const std::filesystem::path& path, Core::AssetId mapId, Core::AssetId tilesetId)
{
    std::error_code error;
    if (!autosaveFileExists(path, error))
        return Core::failure(Core::CoreErrorCode::Io, "Cannot check a TileMap backup");
    auto package = openAutosavePackage(path);
    if (!package) return Core::failure(std::move(package.error()));
    auto root = tileMapBackupRoot(*package, mapId);
    if (!root) return Core::failure(std::move(root.error()));
    bool found = false;
    for (u32 i = 0; i < root->header().dependencyCount; ++i) {
        const auto dependency = root->dependency(i);
        if (!dependency) return Core::failure(Core::CoreErrorCode::Io, "Invalid TileMap backup dependency");
        if (dependency->expectedKind == AssetFormat::AssetKind::TileMapChunk) continue;
        if (found || dependency->expectedKind != AssetFormat::AssetKind::Tileset)
            return Core::failure(Core::CoreErrorCode::Io, "Unexpected TileMap backup dependency");
        if (dependency->assetId == tilesetId) return Core::failure(Editor::EditorErrorCode::InvalidAuthoringOperation,
            "A TileMap backup uses this grid. Resolve the backup first");
        found = true;
    }
    if (!found) return Core::failure(Core::CoreErrorCode::Io, "TileMap backup has no Tileset");
    return Core::success();
}

} // namespace

Core::Status EditorWorkspaceState::checkTilesetBackups(Core::AssetId id) const try
{
    std::error_code error;
    const auto directory = resolveAutosaveDirectory(*activeProjectWorkspace_, error);
    if (error) return Core::failure(Core::CoreErrorCode::Io, "Cannot check the project backup folder");
    const std::filesystem::directory_iterator backups(directory, error);
    if (error == std::errc::no_such_file_or_directory) return Core::success();
    if (error) return Core::failure(Core::CoreErrorCode::Io, "Cannot list the project backups");
    constexpr std::string_view prefix = "tilemap-";
    for (const auto& backup : backups) {
        const auto name = pathToUtf8(backup.path().filename());
        if (!name.starts_with(prefix)) continue;
        const auto mapId = Core::AssetId::parseCanonical(std::string_view{name}.substr(prefix.size()));
        if (!mapId) continue;
        if (auto status = checkTilesetBackup(backup.path(), *mapId, id); !status)
            return Core::failure(std::move(status.error()).withContext("TileMap backup", name));
    }
    return Core::success();
} catch (const std::filesystem::filesystem_error&) {
    return Core::failure(Core::CoreErrorCode::Io, "Could not check the TileMap backups");
} catch (const std::bad_alloc&) {
    return Core::failure(Core::CoreErrorCode::OutOfMemory, "Could not check the TileMap backups");
}

auto EditorWorkspaceState::autosaveRecoveryPending() const noexcept -> bool
{
    // A queued prompt can wait behind another dialog while the target tab is still clean.
    return pendingAutosaveRestoreKey_.has_value() || autosaveRestoreDialogVisible_;
}

auto EditorWorkspaceState::autosaveIdleFrameAvailable() const noexcept -> bool
{
    if (options_.autoDemo || playSessionActive() || !activeProjectWorkspace_.has_value() ||
        pendingProjectSwitch_.has_value()) {
        return false;
    }
    if (pendingEditorCommand_.has_value() || pendingDirtyCloseKey_.has_value() ||
        pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingProjectAssetRemoveConfirmation_.has_value() ||
        spriteAssetPickerVisible_ || tileSolids_ || preferencesOpen_ ||
        autosaveRecoveryPending()) {
        return false;
    }
    return sourceImportState() ==
           Tina::EditorApp::Detail::EditorSourceImportServiceState::Idle;
}

auto EditorWorkspaceState::tickDocumentAutosave() noexcept -> void
{
    if (!autosaveIdleFrameAvailable()) {
        return;
    }
    const auto now = autosaveClock_.now();
    if (autosaveEpoch_ == Tina::Core::MonotonicTimePoint{}) {
        autosaveEpoch_ = now;
    }
    const double intervalSeconds =
        static_cast<double>(editorSettings_.autosaveMinutes) * 60.0;
    std::filesystem::path physicalDirectory;
    bool directoryChecked = false;
    // Resolve the cache on demand and reuse the result for this pass.
    const auto prepareDirectory = [&]() {
        if (directoryChecked) return !physicalDirectory.empty();
        std::error_code error;
        auto directory = resolveAutosaveDirectory(*activeProjectWorkspace_, error);
        if (error) {
            directoryChecked = true;
            authoringFeedback_ = "Autosave failed: cache path is redirected or inaccessible";
            return false;
        }
        const bool created = std::filesystem::create_directories(directory, error);
        if (error) {
            directoryChecked = true;
            authoringFeedback_ = "Autosave failed: cache directory could not be created";
            return false;
        }
        if (created) directory = resolveAutosaveDirectory(*activeProjectWorkspace_, error);
        if (error) {
            directoryChecked = true;
            authoringFeedback_ = "Autosave failed: cache path is redirected or inaccessible";
            return false;
        }
        physicalDirectory = std::move(directory);
        directoryChecked = true;
        return true;
    };
    const auto publishBackup = [&](Tina::Editor::EditorDocumentKey key, auto publish) {
        const std::string stem = autosaveStem(key);
        if (stem.empty() || !prepareDirectory()) return false;
        const auto path = physicalDirectory / stem;
        std::error_code error;
        (void)autosaveFileExists(path, error);
        if (error) {
            authoringFeedback_ = "Autosave failed: backup is not an accessible regular file";
            return false;
        }
        auto status = publish(pathToUtf8(path), stem);
        if (!status) {
            authoringFeedback_ = "Autosave failed: ";
            authoringFeedback_ += status.error().message;
            return false;
        }
        return true;
    };
    const auto writeBackup = [&](Tina::Editor::EditorDocumentKey key,
                                 std::span<const std::byte> bytes) {
        if (usesSingleEntryAutosavePackage(key)) {
            return publishBackup(key, [&](std::string_view path, std::string_view stem) {
                return writeDocumentAutosavePackage(path, stem, bytes);
            });
        }
        // Recovery uses the same limit. Leave any previous backup intact if
        // this revision cannot be read back.
        if (bytes.size() > autosaveMaximumBytes()) {
            authoringFeedback_ = "Autosave failed: backup exceeds the size limit";
            return false;
        }
        return publishBackup(key, [&](std::string_view path, std::string_view) {
            return Tina::Core::writeFile(
                path, bytes, Tina::Core::WriteFileConfig{.atomicReplace = true, .createParents = false});
        });
    };
    enum class BackupOutcome { Skipped, Failed, Written };
    const auto consider = [&](Tina::Editor::EditorDocumentKey key, auto attemptBackup) {
        auto* session = findDocumentSession(key);
        if (session == nullptr) return;
        if (session->autosaveCleanupLastFailure &&
            Tina::Core::durationBetween(*session->autosaveCleanupLastFailure, now).count() + 0.001 >=
                intervalSeconds) {
            const auto index = documentTabs_.find(key);
            const auto* tab = index ? documentTabs_.tab(*index) : nullptr;
            // If editing resumed, leave the old backup until a new one is published.
            if (tab && !tab->dirty && !tryCleanupDocumentAutosave(key)) {
                setAutosaveFailureFeedback(authoringFeedback_,
                                           "Autosave cleanup failed again. Backup may remain");
            }
        }
        if (!editorSettings_.autosaveEnabled) return;
        // A failed attempt throttles retries without claiming that a backup exists.
        const auto lastAttempt = session->autosaveLastFailure != Tina::Core::MonotonicTimePoint{}
            ? session->autosaveLastFailure : session->autosaveLastWrite;
        const auto elapsed = Tina::Core::durationBetween(
            lastAttempt != Tina::Core::MonotonicTimePoint{} ? lastAttempt : autosaveEpoch_, now);
        if (elapsed.count() + 0.001 < intervalSeconds) return;
        BackupOutcome outcome = BackupOutcome::Failed;
        try {
            outcome = attemptBackup(*session);
        } catch (const std::bad_alloc&) {
            setAutosaveFailureFeedback(authoringFeedback_, "Autosave failed: out of memory");
        } catch (const std::filesystem::filesystem_error&) {
            setAutosaveFailureFeedback(authoringFeedback_, "Autosave failed: could not access the backup path");
        }
        switch (outcome) {
        case BackupOutcome::Written:
            session->autosaveLastWrite = now;
            session->autosaveLastFailure = {};
            // A fresh backup replaces the stale one that was queued for deletion.
            session->autosaveCleanupLastFailure.reset();
            break;
        case BackupOutcome::Failed:
            session->autosaveLastFailure = now;
            break;
        case BackupOutcome::Skipped:
            break;
        }
    };
    const auto resolveDocument = [this](const auto& resident,
                                        Tina::Editor::EditorDocumentKey owner,
                                        Tina::Editor::EditorDocumentKey key) {
        if (owner == key) return &resident;
        const auto* suspended = std::as_const(*this).findSuspendedAuthoringDocument(key);
        using Document = std::remove_cvref_t<decltype(resident)>;
        return suspended ? std::get_if<Document>(&suspended->document) : nullptr;
    };
    const auto considerScene = [&](Tina::Editor::EditorDocumentKey key, const auto& resident,
                                   Tina::Editor::EditorDocumentKey owner, auto documentBytes) {
        consider(key, [&](WorkspaceSessionState& session) {
            const auto* document = resolveDocument(resident, owner, key);
            if (!document || session.autosaveProcessedRevision == document->revision()) {
                return BackupOutcome::Skipped;
            }
            const std::span<const std::byte> bytes = (document->*documentBytes)();
            if (bytes.empty()) return BackupOutcome::Skipped;
            if (savedBaselineMatches(session.savedBaseline, *document)) {
                session.autosaveProcessedRevision = document->revision();
                return BackupOutcome::Skipped;
            }
            if (!writeBackup(key, bytes)) return BackupOutcome::Failed;
            session.autosaveProcessedRevision = document->revision();
            return BackupOutcome::Written;
        });
    };

    using Tina::Editor::EditorDocumentKind;
    considerScene({.kind = EditorDocumentKind::World2D}, document_, world2DDocumentOwnerKey_,
                  &Tina::Editor::World2DAuthoringDocument::snapshotBytes);
    considerScene({.kind = EditorDocumentKind::World3D}, document3D_, world3DDocumentOwnerKey_,
                  &Tina::Editor::World3DAuthoringDocument::payloadBytes);
    for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (tab == nullptr || !tab->key.assetId) continue;
        const auto key = tab->key;
        if (key.kind == EditorDocumentKind::World2D) {
            considerScene(key, document_, world2DDocumentOwnerKey_,
                          &Tina::Editor::World2DAuthoringDocument::snapshotBytes);
        } else if (key.kind == EditorDocumentKind::World3D) {
            considerScene(key, document3D_, world3DDocumentOwnerKey_,
                          &Tina::Editor::World3DAuthoringDocument::payloadBytes);
        } else if (key.kind == EditorDocumentKind::Fx2D) {
            consider(key, [&](WorkspaceSessionState& session) {
                const auto* document = resolveDocument(fx2DDocument_, fx2DDocumentOwnerKey_, key);
                if (!document || session.autosaveProcessedRevision == document->revision()) {
                    return BackupOutcome::Skipped;
                }
                const auto bytes = document->payloadBytes();
                if (bytes.empty()) return BackupOutcome::Skipped;
                if (savedBaselineMatches(session.savedBaseline, *document)) {
                    session.autosaveProcessedRevision = document->revision();
                    return BackupOutcome::Skipped;
                }
                if (!writeBackup(key, bytes)) return BackupOutcome::Failed;
                session.autosaveProcessedRevision = document->revision();
                return BackupOutcome::Written;
            });
        } else if (key.kind == EditorDocumentKind::TileMap2D) {
            consider(key, [&](WorkspaceSessionState& session) {
                const auto* document = resolveDocument(tileMapDocument_, tileMapDocumentOwnerKey_, key);
                if (!document || session.autosaveProcessedRevision == document->revision() ||
                    (document == &tileMapDocument_ &&
                     (tileStroke_.captured || tileStroke_.commitRequested))) {
                    return BackupOutcome::Skipped;
                }
                if (savedBaselineMatches(session.savedBaseline, *document)) {
                    if (session.autosaveLastWrite != Tina::Core::MonotonicTimePoint{} &&
                        !session.autosaveCleanupLastFailure && !tryCleanupDocumentAutosave(key)) {
                        authoringFeedback_ = "Autosave cleanup failed. Backup may remain";
                    }
                    session.autosaveProcessedRevision = document->revision();
                    return BackupOutcome::Skipped;
                }
                if (!publishBackup(key, [&](std::string_view path, std::string_view) -> Tina::Core::Status {
                        if (document->tileMapId() != key.assetId) {
                            return Tina::Core::failure(
                                Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                "TileMap backup does not match the document key");
                        }
                        return writeTileMapAutosave(path, *document, session.targetPlatform);
                    })) {
                    return BackupOutcome::Failed;
                }
                session.autosaveProcessedRevision = document->revision();
                return BackupOutcome::Written;
            });
        } else if (key.kind == EditorDocumentKind::SpriteAnimation2D) {
            consider(key, [&](WorkspaceSessionState& session) {
                const auto* document = resolveDocument(
                    spriteAnimationDocument_, spriteAnimationDocumentOwnerKey_, key);
                if (!document || session.autosaveProcessedRevision == document->revision()) {
                    return BackupOutcome::Skipped;
                }
                if (savedBaselineMatches(session.savedBaseline, *document)) {
                    session.autosaveProcessedRevision = document->revision();
                    return BackupOutcome::Skipped;
                }
                // The payload's frame indices need the cooked Sprite dependency table.
                auto backup = document->cookPreview(session.targetPlatform);
                if (!backup) {
                    authoringFeedback_ = "Animation autosave failed: ";
                    authoringFeedback_ += backup.error().message;
                    return BackupOutcome::Failed;
                }
                if (backup->assetId != key.assetId) {
                    authoringFeedback_ = "Animation autosave failed: invalid clip ID";
                    return BackupOutcome::Failed;
                }
                if (!writeBackup(key, backup->cookedBytes)) return BackupOutcome::Failed;
                session.autosaveProcessedRevision = backup->documentRevision;
                return BackupOutcome::Written;
            });
        }
    }
}

auto EditorWorkspaceState::clearDocumentAutosave(
    Tina::Editor::EditorDocumentKey key) noexcept -> std::error_code
try {
    if (!activeProjectWorkspace_.has_value()) {
        return {};
    }
    const std::string stem = autosaveStem(key);
    if (stem.empty()) {
        return {};
    }
    std::error_code error;
    const auto directory = resolveAutosaveDirectory(*activeProjectWorkspace_, error);
    if (error) return error;
    const auto path = directory / stem;
    if (autosaveFileExists(path, error)) {
        (void)std::filesystem::remove(path, error);
    }
    if (error && error != std::errc::no_such_file_or_directory) return error;
    if (auto* session = findDocumentSession(key)) {
        session->autosaveLastWrite = {};
        session->autosaveLastFailure = {};
        session->autosaveCleanupLastFailure.reset();
        session->autosaveProcessedRevision.reset();
    }
    return {};
} catch (const std::bad_alloc&) {
    return std::make_error_code(std::errc::not_enough_memory);
} catch (const std::filesystem::filesystem_error& error) {
    return error.code();
}

auto EditorWorkspaceState::tryCleanupDocumentAutosave(
    Tina::Editor::EditorDocumentKey key) noexcept -> bool
{
    if (!clearDocumentAutosave(key)) return true;
    if (auto* session = findDocumentSession(key)) {
        session->autosaveCleanupLastFailure = autosaveClock_.now();
    }
    return false;
}

auto EditorWorkspaceState::queueAutosaveRestoreScan() noexcept -> void
{
    // The preference controls new writes. Existing crash backups can still be recovered.
    if (pendingAutosaveRestoreKey_ || !activeProjectWorkspace_.has_value() || options_.autoDemo) {
        return;
    }
    std::filesystem::path directory;
    bool directoryChecked = false;
    const auto inspectBackup = [&](Tina::Editor::EditorDocumentKey key) {
        auto* session = findDocumentSession(key);
        if (session == nullptr || session->autosaveRestoreChecked) return false;
        const auto index = documentTabs_.find(key);
        const auto* tab = index ? documentTabs_.tab(*index) : nullptr;
        // Retrying a failed scan must not replace edits or offer this session's own backup.
        if (!tab || tab->dirty || session->autosaveLastWrite != Tina::Core::MonotonicTimePoint{}) return false;
        const std::string stem = autosaveStem(key);
        if (stem.empty()) return false;
        if (!directoryChecked) {
            std::error_code error;
            directory = resolveAutosaveDirectory(*activeProjectWorkspace_, error);
            directoryChecked = true;
            if (error) setAutosaveFailureFeedback(
                authoringFeedback_, "Autosave scan skipped: cache path is redirected or inaccessible");
        }
        if (directory.empty()) return false;
        const auto autosavePath = directory / stem;
        std::error_code existsError;
        if (!autosaveFileExists(autosavePath, existsError)) {
            if (existsError) {
                setAutosaveFailureFeedback(
                    authoringFeedback_, "Autosave scan skipped: backup is not an accessible regular file");
            } else {
                session->autosaveRestoreChecked = true;
            }
            return false;
        }
        const auto freshness = checkAutosaveFreshness(autosavePath, *session);
        if (freshness == AutosaveFreshness::Unavailable) {
            setAutosaveFailureFeedback(
                authoringFeedback_, "Autosave scan skipped: could not compare backup and saved file times");
            return false;
        }
        session->autosaveRestoreChecked = true;
        if (freshness == AutosaveFreshness::Stale) return false;
        pendingAutosaveRestoreKey_ = key;
        return true;
    };
    const auto consider = [&](Tina::Editor::EditorDocumentKey key) noexcept {
        try {
            return inspectBackup(key);
        } catch (const std::bad_alloc&) {
            setAutosaveFailureFeedback(authoringFeedback_, "Autosave scan skipped: out of memory");
        } catch (const std::filesystem::filesystem_error&) {
            setAutosaveFailureFeedback(authoringFeedback_, "Autosave scan skipped: could not access the backup path");
        }
        return false;
    };
    using Tina::Editor::EditorDocumentKind;
    if (consider({.kind = EditorDocumentKind::World2D}) ||
        consider({.kind = EditorDocumentKind::World3D})) {
        return;
    }
    for (Tina::Core::usize index = 0; index < documentTabs_.tabCount(); ++index) {
        const auto* tab = documentTabs_.tab(index);
        if (tab && tab->key.assetId && consider(tab->key)) {
            return;
        }
    }
}

auto EditorWorkspaceState::autosaveRestoreTargetDirty(
    const Tina::Editor::EditorDocumentTabDesc& tab) const noexcept -> bool
{
    // Tab switches synchronize the outgoing document. The active document
    // may have changed since its tab badge was last updated.
    return &tab == documentTabs_.activeTab() ? activeTabDocumentDirty() : tab.dirty;
}

auto EditorWorkspaceState::processPendingAutosaveRestore(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingAutosaveRestoreKey_.has_value() || autosaveRestoreDialogVisible_) {
        return Tina::Core::success();
    }
    const auto index = documentTabs_.find(*pendingAutosaveRestoreKey_);
    const auto* tab = index ? documentTabs_.tab(*index) : nullptr;
    if (!tab) {
        pendingAutosaveRestoreKey_.reset();
        queueAutosaveRestoreScan();
        return Tina::Core::success();
    }
    if (pendingDirtyCloseKey_.has_value() || pendingSceneAddRequest_.has_value() ||
        pendingSceneDeleteConfirmation_.has_value() ||
        pendingProjectAssetRemoveConfirmation_.has_value() ||
        spriteAssetPickerVisible_ || preferencesOpen_) {
        return Tina::Core::success();
    }
    auto dialogOpen = hasOpenWorkspaceDialog(tree);
    if (!dialogOpen) return Tina::Core::failure(std::move(dialogOpen.error()));
    if (*dialogOpen) return Tina::Core::success();
    if (autosaveRestoreTargetDirty(*tab)) {
        authoringFeedback_ = "Autosave kept because the document has unsaved changes";
        pendingAutosaveRestoreKey_.reset();
        queueAutosaveRestoreScan();
        return Tina::Core::success();
    }
    return showAutosaveRestoreModal(tree);
}

auto EditorWorkspaceState::showAutosaveRestoreModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (!pendingAutosaveRestoreKey_.has_value()) {
        return Tina::Core::success();
    }
    const auto index = documentTabs_.find(*pendingAutosaveRestoreKey_);
    const auto* tab = index ? documentTabs_.tab(*index) : nullptr;
    std::string message = "A newer autosave exists for ";
    if (tab != nullptr) message += tab->title;
    else message += "the document";
    message += ". Restore, discard, or keep the backup for later.";
    if (auto status = tree.setText(autosaveRestoreMessage_, message); !status) {
        return status;
    }
    if (auto status = tree.openDialog(autosaveRestoreDialog_.modal); !status) {
        return status;
    }
    autosaveRestoreDialogVisible_ = true;
    pendingAutosaveRestoreDialogFocus_ = true;
    return Tina::Core::success();
}

auto EditorWorkspaceState::hideAutosaveRestoreModal(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (auto status = tree.dismissDialog(autosaveRestoreDialog_.modal); !status) {
        return status;
    }
    pendingAutosaveRestoreDialogFocus_ = false;
    autosaveRestoreDialogVisible_ = false;
    pendingAutosaveRestoreKey_.reset();
    return Tina::Core::success();
}

auto EditorWorkspaceState::confirmAutosaveRestore(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    const auto finishRestore = [&]() {
        auto status = hideAutosaveRestoreModal(tree);
        if (status) queueAutosaveRestoreScan();
        return status;
    };
    if (!pendingAutosaveRestoreKey_.has_value() ||
        !activeProjectWorkspace_.has_value()) {
        return finishRestore();
    }
    const auto key = *pendingAutosaveRestoreKey_;
    const auto tabIndex = documentTabs_.find(key);
    const auto* tab = tabIndex ? documentTabs_.tab(*tabIndex) : nullptr;
    auto* session = findDocumentSession(key);
    const std::string stem = autosaveStem(key);
    if (!tab || !session || stem.empty()) {
        authoringFeedback_ = "Autosave restore skipped: document tab is no longer open";
        return finishRestore();
    }
    if (autosaveRestoreTargetDirty(*tab)) {
        authoringFeedback_ = "Autosave kept because the document has unsaved changes";
        return finishRestore();
    }
    std::error_code pathError;
    const auto directory = resolveAutosaveDirectory(*activeProjectWorkspace_, pathError);
    if (pathError) {
        authoringFeedback_ = "Autosave restore failed: cache path is redirected or inaccessible";
        return finishRestore();
    }
    const auto path = directory / stem;
    if (!autosaveFileExists(path, pathError)) {
        authoringFeedback_ = "Autosave restore failed: backup is missing or is not an accessible regular file";
        return finishRestore();
    }
    const auto freshness = checkAutosaveFreshness(path, *session);
    if (freshness != AutosaveFreshness::Eligible) {
        authoringFeedback_ = freshness == AutosaveFreshness::Stale
            ? "Autosave kept because the saved file is at least as recent"
            : "Autosave kept because the backup and saved file times could not be compared";
        return finishRestore();
    }
    using Tina::Editor::EditorDocumentKind;
    std::pmr::vector<std::byte> fileBytes{std::pmr::new_delete_resource()};
    Tina::Core::PackageFileView documentBackup;
    std::span<const std::byte> bytes{};
    if (usesSingleEntryAutosavePackage(key)) {
        auto package = openAutosavePackage(path);
        if (!package) {
            authoringFeedback_ = "Autosave restore failed: ";
            authoringFeedback_ += package.error().message;
            return finishRestore();
        }
        if (package->fileCount() != 1U || !package->hasFile(stem)) {
            authoringFeedback_ = "Autosave restore rejected: backup belongs to another document";
            return finishRestore();
        }
        auto entry = package->viewFile(stem, autosaveMaximumBytes());
        if (!entry) {
            authoringFeedback_ = "Autosave restore failed: ";
            authoringFeedback_ += entry.error().message;
            return finishRestore();
        }
        documentBackup = std::move(*entry);
        bytes = documentBackup.bytes();
    } else if (key.kind != EditorDocumentKind::TileMap2D) {
        auto file = Tina::Core::readFile(
            pathToUtf8(path), Tina::Core::ReadFileConfig{.maxBytes = autosaveMaximumBytes(),
                                                        .memoryResource = std::pmr::new_delete_resource()});
        if (!file) {
            authoringFeedback_ = "Autosave restore failed: ";
            authoringFeedback_ += file.error().message;
            return finishRestore();
        }
        fileBytes = std::move(*file);
        bytes = fileBytes;
    }
    const auto resolveDocument = [&](auto& resident, Tina::Editor::EditorDocumentKey owner) {
        if (owner == key) return &resident;
        auto* suspended = findSuspendedAuthoringDocument(key);
        using Document = std::remove_reference_t<decltype(resident)>;
        return suspended ? std::get_if<Document>(&suspended->document) : nullptr;
    };
    const auto missingDocument = [] {
        return Tina::Core::failure(Tina::Editor::EditorErrorCode::DocumentTabNotFound,
                                   "Autosave target has no matching authoring document");
    };
    Tina::Core::Status loaded = Tina::Core::success();
    bool refreshPreview = false;
    bool refreshAnimation = false;
    bool dirty = false;
    switch (key.kind) {
    case Tina::Editor::EditorDocumentKind::World2D: {
        auto* target = resolveDocument(document_, world2DDocumentOwnerKey_);
        loaded = target ? target->loadSnapshot(bytes) : missingDocument();
        if (loaded) {
            session->autosaveProcessedRevision = target->revision();
            dirty = !savedBaselineMatches(session->savedBaseline, *target);
        }
        refreshPreview = target == &document_ && workspaceMode_ == WorkspaceMode::World2D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::World3D: {
        auto* target = resolveDocument(document3D_, world3DDocumentOwnerKey_);
        loaded = target ? target->loadPayload(bytes) : missingDocument();
        if (loaded) {
            session->autosaveProcessedRevision = target->revision();
            dirty = !savedBaselineMatches(session->savedBaseline, *target);
        }
        refreshPreview = target == &document3D_ && workspaceMode_ == WorkspaceMode::World3D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::TileMap2D: {
        auto* target = resolveDocument(tileMapDocument_, tileMapDocumentOwnerKey_);
        if (!target) {
            loaded = missingDocument();
            break;
        }
        loaded = loadTileMapAutosave(path, key.assetId, *target);
        if (!loaded) break;
        session->autosaveProcessedRevision = target->revision();
        dirty = !savedBaselineMatches(session->savedBaseline, *target);
        if (target == &tileMapDocument_) {
            tileLayers_ = {};
            tileLayerRowsRevision_ = 0;
            pendingTilePickFeedback_ = {};
            tileStroke_ = {};
            tileRegion_ = {};
            hoveredTileCell_.reset();
            lastPaintedTile_.reset();
            refreshPreview = workspaceMode_ == WorkspaceMode::World2D;
            if (!refreshPreview) previewAssetBindingsRefreshPending_ = true;
        } else if (auto* suspended = findSuspendedAuthoringDocument(key)) {
            suspended->tileLayers = {};
        }
        break;
    }
    case Tina::Editor::EditorDocumentKind::SpriteAnimation2D: {
        auto* target = resolveDocument(spriteAnimationDocument_, spriteAnimationDocumentOwnerKey_);
        if (!target) {
            loaded = missingDocument();
            break;
        }
        auto cooked = Tina::AssetFormat::parseCookedAssetView(bytes);
        if (!cooked) {
            loaded = Tina::Core::failure(std::move(cooked.error()));
            break;
        }
        if (cooked->header().assetId != key.assetId) {
            loaded = Tina::Core::failure(Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
                                         "Animation autosave belongs to another clip");
            break;
        }
        loaded = target->loadCookedAsset(bytes);
        if (!loaded) break;
        session->autosaveProcessedRevision = target->revision();
        dirty = !savedBaselineMatches(session->savedBaseline, *target);
        refreshAnimation = target == &spriteAnimationDocument_;
        refreshPreview = refreshAnimation && workspaceMode_ == WorkspaceMode::World2D;
        break;
    }
    case Tina::Editor::EditorDocumentKind::Fx2D: {
        auto* target = resolveDocument(fx2DDocument_, fx2DDocumentOwnerKey_);
        if (!target) {
            loaded = missingDocument();
            break;
        }
        auto parsed = Tina::AssetFormat::parseFx2DPayloadBytes(bytes);
        if (!parsed) {
            loaded = Tina::Core::failure(std::move(parsed.error()));
            break;
        }
        auto restored = Tina::Editor::Fx2DAuthoringDocument::Create(
            *parsed, target->config());
        if (!restored) {
            loaded = Tina::Core::failure(std::move(restored.error()));
            break;
        }
        *target = std::move(*restored);
        // Recovery replaces the document with a new history and revision counter.
        session->autosaveProcessedRevision = target->revision();
        dirty = !savedBaselineMatches(session->savedBaseline, *target);
        if (target == &fx2DDocument_) {
            fxPreview_.reset();
            fxPreviewRevision_ = 0;
            refreshPreview = fxEditingContext();
        }
        break;
    }
    default:
        loaded = Tina::Core::failure(
            Tina::Editor::EditorErrorCode::InvalidAuthoringOperation,
            "Autosave restore is not available for this document kind");
        break;
    }
    // The restored documents own their data. Release the package mapping before cleanup.
    bytes = {};
    documentBackup = {};
    if (!loaded) {
        authoringFeedback_ = "Autosave restore rejected: ";
        authoringFeedback_ += loaded.error().message;
        return finishRestore();
    }
    if (dirty) {
        // Track the restored backup so a later return to the baseline can clear it too.
        session->autosaveLastWrite = autosaveClock_.now();
        session->autosaveLastFailure = {};
        session->autosaveCleanupLastFailure.reset();
    }
    if (auto status = documentTabs_.setDirty(*tabIndex, dirty); !status) return status;
    authoringFeedback_ = dirty ? "Autosave restored; save the document to keep the recovery"
                               : "Autosave matches the saved document";
    if (!dirty && !tryCleanupDocumentAutosave(key)) {
        authoringFeedback_ += " | Autosave cleanup failed. Backup may remain";
    }
    if (auto status = finishRestore(); !status) {
        return status;
    }
    if (refreshAnimation) {
        animationPreview_.resetAnimator();
        animationPreview_.clampSelection(static_cast<u32>(spriteAnimationDocument_.frameCount()));
        animationSelectedEventIndex_ = 0U;
        counters_.animationCookPreviewBytes = fileBytes.size();
        if (auto status = rebuildAnimationAnimator(); !status) {
            animationPreview_.resetAnimator();
            previewAssetBindingsRefreshPending_ = true;
            authoringFeedback_ += " | Animation preview rebuild pending";
        }
    }
    if (refreshPreview) {
        if (auto preview = validateRuntimePreview(); !preview) {
            previewAssetBindingsRefreshPending_ = true;
            authoringFeedback_ += " | Preview rebuild pending";
        }
        hierarchyRefreshPending_ = true;
    }
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::confirmAutosaveDiscard(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    if (pendingAutosaveRestoreKey_.has_value()) {
        if (clearDocumentAutosave(*pendingAutosaveRestoreKey_)) {
            authoringFeedback_ = "Autosave discard failed. Check file access, then retry or keep the backup.";
            return tree.setText(autosaveRestoreMessage_, authoringFeedback_);
        }
        authoringFeedback_ = "Autosave discarded";
    }
    if (auto status = hideAutosaveRestoreModal(tree); !status) {
        return status;
    }
    queueAutosaveRestoreScan();
    return refreshAuthoringUi(tree);
}

auto EditorWorkspaceState::keepAutosaveBackup(
    Tina::PrimaryWindowUITreeUpdater& tree) -> Tina::Core::Status
{
    authoringFeedback_ = "Autosave kept. Reopen the document or project to check it again.";
    if (auto status = hideAutosaveRestoreModal(tree); !status) return status;
    queueAutosaveRestoreScan();
    return refreshAuthoringUi(tree);
}

} // namespace Tina::EditorApp::WorkspaceInternal
