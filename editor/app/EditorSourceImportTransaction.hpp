#pragma once

#include "EditorSourceImportService.hpp"

#include <tina/asset/SourceImportPipeline.hpp>
#include <tina/core/error/Result.hpp>

#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace Tina::EditorApp::Detail {

struct SourceRenameRequest final {
    Core::AssetId assetId{};
    std::string_view newName{};
};

// Views are borrowed only during Begin/Recover. The old source path for a rename
// always comes from the committed metadata, never from a persisted path string.
struct SourceImportBaseline final {
    std::filesystem::path cacheRoot;
    std::filesystem::path editingPointer;
    std::string_view sourceRoot;
    std::string_view cookedCatalog;
    std::string_view sourceCatalog;
    std::string_view editingCatalog;
    std::span<const EditorSourceImportUnit> units;
    std::span<const Asset::SourceImportPipelineUnitOutput> outputs;
};

// Serializes both kinds of Catalog publication, including pointer rollback.
class EditorProjectCatalogLock final {
public:
    EditorProjectCatalogLock() = default;
    EditorProjectCatalogLock(const EditorProjectCatalogLock&) = delete;
    EditorProjectCatalogLock& operator=(const EditorProjectCatalogLock&) = delete;
    ~EditorProjectCatalogLock() noexcept;
    [[nodiscard]] Core::Status acquire(const std::filesystem::path& cache);

private:
    friend class EditorSourceImportTransaction;
    [[nodiscard]] Core::Status lockCache(const std::filesystem::path& cache);
#if defined(_WIN32)
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

// For a private, already retired stage. Never traverses unknown directories.
void removeRetiredCatalogStage(const std::filesystem::path& stage, bool source) noexcept;
[[nodiscard]] Core::Status checkCatalogPointer(const std::filesystem::path& pointer, std::string_view expected);

class EditorSourceImportTransaction final {
public:
    [[nodiscard]] static Core::Result<EditorSourceImportTransaction> Begin(
        const SourceImportBaseline& baseline, std::string_view newCatalog,
        std::string_view newEditingCatalog, const SourceRenameRequest& rename);
    // Returns true when an interrupted batch was reconciled with its pointer.
    [[nodiscard]] static Core::Result<bool> Recover(const SourceImportBaseline& baseline);

    EditorSourceImportTransaction(EditorSourceImportTransaction&&) noexcept;
    ~EditorSourceImportTransaction() noexcept;

    [[nodiscard]] bool hasRename() const noexcept;
    [[nodiscard]] Core::Status validate() const;
    [[nodiscard]] Core::Status checkBaselinePointers() const;
    [[nodiscard]] Core::Status rollback() noexcept;
    // Only after publication and ingress commit. The caller keeps the lock
    // alive until the journal and any superseded stages have been handled.
    [[nodiscard]] Core::Status commit(bool stagePublished, bool editsPublished) noexcept;

private:
    struct Impl;
    explicit EditorSourceImportTransaction(std::unique_ptr<Impl> state) noexcept;
    std::unique_ptr<Impl> state_;
};

} // namespace Tina::EditorApp::Detail
