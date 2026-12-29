#pragma once

#include "EditorSourceImportLimits.hpp"
#include "EditorSourceFile.hpp"

#include <tina/core/error/Result.hpp>

#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace Tina::EditorApp::Detail {

struct EditorSourceImportIngressProgress final {
    void* context = nullptr;
    void (*copyingStarted)(void* context) noexcept = nullptr;
    std::string_view stageCatalogRootUtf8{};

    void notifyCopyingStarted() const noexcept
    {
        if (copyingStarted != nullptr) {
            copyingStarted(context);
        }
    }
};

class EditorSourceImportIngress final {
public:
    ~EditorSourceImportIngress() noexcept;

    EditorSourceImportIngress(const EditorSourceImportIngress&) = delete;
    EditorSourceImportIngress& operator=(const EditorSourceImportIngress&) = delete;
    EditorSourceImportIngress(EditorSourceImportIngress&& other) noexcept;
    EditorSourceImportIngress& operator=(EditorSourceImportIngress&&) = delete;

    [[nodiscard]] std::span<const std::string> projectPathsUtf8() const noexcept;
    [[nodiscard]] Core::u32 copiedFileCount() const noexcept;
    [[nodiscard]] Core::u32 reusedFileCount() const noexcept;
    [[nodiscard]] Core::Status validateFiles(std::stop_token stop) const;
    // Originals and copies share one budget per safe frame.
    [[nodiscard]] Core::Result<bool> recheckFiles(Core::usize& cursor) const;

    // Once the live snapshot changes, edits to originals belong to the next
    // import. Only the external media copies still depend on publication.
    void catalogInstalled() noexcept;
    void commit() noexcept;

private:
    EditorSourceImportIngress() = default;

    void rollback() noexcept;

    enum class FileOrigin : Core::u8 { Original, ReusedCopy, CreatedCopy };
    struct ProjectFile final {
        std::filesystem::path path;
        EditorSourceFileStamp stamp;
        FileOrigin origin;
        [[nodiscard]] Core::Status validate(const std::filesystem::path& sourceRoot) const;
    };
    std::filesystem::path sourceRoot_{};
    std::vector<std::string> projectPathsUtf8_{};
    std::vector<ProjectFile> projectFiles_{};
    std::vector<std::filesystem::path> createdDirectories_{};
    Core::u32 copiedFileCount_ = 0;
    Core::u32 reusedFileCount_ = 0;
    bool committed_ = false;

    friend Core::Result<EditorSourceImportIngress>
    prepareEditorSourceImportIngress(
        std::string_view sourceRootUtf8,
        std::span<const std::string> selectedPathsUtf8,
        Core::u32 maxSelectedPaths,
        std::stop_token stopToken,
        EditorSourceImportIngressProgress progress);
};

// Worker-only ingress transaction. Resolves files already below Source directly and copies
// external images, audio, and glTF packages into Source/Imported. Cancellation and progress are explicit so the
// UI cannot accidentally invoke the former synchronous convenience path.
[[nodiscard]] Core::Result<EditorSourceImportIngress>
prepareEditorSourceImportIngress(
    std::string_view sourceRootUtf8,
    std::span<const std::string> selectedPathsUtf8,
    Core::u32 maxSelectedPaths,
    std::stop_token stopToken,
    EditorSourceImportIngressProgress progress);

} // namespace Tina::EditorApp::Detail
