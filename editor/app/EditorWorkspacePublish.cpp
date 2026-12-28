#include "EditorWorkspaceState.hpp"

#include "EditorPublishedCatalog.hpp"

namespace Tina::EditorApp::WorkspaceInternal {
namespace {
// Own the lock through the atomic replacement. The reader pins the revision
// selected by the user without retaining references to the live workspace.
Core::Result<std::string> exportCatalog(Core::PackageReader selected, std::string catalogRoot,
    std::string projectRoot, PublishedCatalogTarget target,
    std::unique_ptr<Detail::EditorProjectCatalogLock> /*publicationLock*/) try
{
    using Core::Detail::pathFromUtf8Bytes;
    namespace fs = std::filesystem;
    auto validation = Detail::makeEditorSourceImportStageConfig(*std::pmr::new_delete_resource()).validation;
    validation.objectValidation = Asset::CatalogObjectValidation::OnOpen;
    auto source = Asset::openCatalogPackage(catalogRoot, validation);
    if (!source) return Core::failure(std::move(source.error()));
    const auto& package = source->packageReader();
    if (source->targetPlatform() != target.platform || package.fileCount() != selected.fileCount() ||
        package.fileCount() != static_cast<Core::usize>(source->entryCount()) + 1U) {
        return Core::failure(Core::CoreErrorCode::InvalidArgument, "Catalog platform or object set changed before publication");
    }
    std::vector<Core::PackageWriteEntry> entries;
    entries.reserve(package.fileCount());
    for (Core::usize i = 0; i < package.fileCount(); ++i) {
        const auto actual = package.entry(i), expected = selected.entry(i);
        if (!actual || !expected || actual->path != expected->path || actual->size != expected->size ||
            actual->contentHash != expected->contentHash) {
            return Core::failure(Core::CoreErrorCode::Io, "Catalog changed on disk. Refresh before publishing");
        }
        auto view = package.viewFile(actual->path);
        if (!view) return Core::failure(std::move(view.error()));
        entries.push_back({actual->path, view->bytes()});
    }
    const auto root = fs::canonical(pathFromUtf8Bytes(projectRoot));
    const auto destination = target.packagePath(root);
    const auto platformDirectory = destination.parent_path();
    for (const auto& directory : {platformDirectory.parent_path(), platformDirectory}) {
        if (auto s = ensurePhysicalDirectory(directory, root, "Publish"); !s) return Core::failure(std::move(s.error()));
    }
    auto path = pathToUtf8(destination);
    if (auto s = Core::writePackageFile(path, entries, {.createParents = false}); !s) return Core::failure(std::move(s.error()));
    return path;
} catch (const std::exception&) {
    return Core::failure(Core::CoreErrorCode::Io, "Could not prepare the project Publish directory");
}
} // namespace

Core::Status EditorWorkspaceState::publishProjectCatalog() try
{
    const auto* catalog = assetResources_.system ? assetResources_.system->catalog() : nullptr;
    if (!activeProjectWorkspace_ || temporaryProjectActive() || !catalog || !catalog->entryCount() ||
        !authoringEnabled() || projectCatalogOperationPending()) {
        authoringFeedback_ = "Save the project and finish importing assets before publishing";
        return Core::success();
    }
    auto dirty = hasDirtyCatalogDocument();
    if (!dirty) return Core::failure(std::move(dirty.error()));
    if (*dirty || sourceImportLastFailed_) {
        authoringFeedback_ = "Save resource edits and resolve failed imports before publishing";
        return Core::success();
    }
    const auto target = std::ranges::find(PublishedCatalogTargets, activeProjectWorkspace_->targetPlatform(),
                                          &PublishedCatalogTarget::platform);
    if (target == PublishedCatalogTargets.end()) {
        authoringFeedback_ = "Publish requires a desktop project platform";
        return Core::success();
    }
    auto cache = ensureSourceImportCache(*activeProjectWorkspace_);
    if (!cache) return reportAuthoringFailure("Cannot publish. ", cache.error());
    auto publicationLock = std::make_unique<Detail::EditorProjectCatalogLock>();
    if (auto s = publicationLock->acquire(cache->root); !s)
        return reportAuthoringFailure("Cannot publish. ", s.error());
    if (auto s = checkProjectCatalogPointers(assetResources_.sourceImportCatalogRootUtf8,
                                             assetResources_.authoringCatalogRootUtf8); !s)
        return reportAuthoringFailure("Cannot publish. ", s.error());
    catalogExport_ = std::async(std::launch::async, exportCatalog, catalog->packageReader(),
                                assetResources_.catalogRootUtf8, std::string{activeProjectWorkspace_->projectRootUtf8()},
                                *target, std::move(publicationLock));
    authoringFeedback_ = "Checking saved assets and publishing the project Catalog";
    sourceImportUiRefreshPending_ = true;
    return Core::success();
} catch (const std::exception&) {
    authoringFeedback_ = "Could not start the Catalog publisher";
    return Core::success();
}

Core::Status EditorWorkspaceState::pollCatalogExport()
{
    if (!catalogExport_.valid() || catalogExport_.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
        return Core::success();
    auto result = catalogExport_.get();
    sourceImportUiRefreshPending_ = true;
    if (!result) return reportAuthoringFailure("Publish failed. ", result.error());
    authoringFeedback_ = "Published " + *result;
    return Core::success();
}
} // namespace Tina::EditorApp::WorkspaceInternal
