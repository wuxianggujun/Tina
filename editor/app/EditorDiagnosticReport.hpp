#pragma once

#include <tina/core/error/Error.hpp>

#include <filesystem>
#include <string_view>

namespace Tina::Render {
struct RenderStatistics;
}

namespace Tina::EditorApp::WorkspaceInternal {

enum class EditorErrorSeverity { Fatal, Recoverable };

// Arm the process handler before native argument processing. Safe to call again.
void initializeEditorDiagnostics() noexcept;

// Shared by the crash handler, fatal-error reporting and the desktop entry point.
// Empty when the process could not reserve its own diagnostic directory.
[[nodiscard]] const std::filesystem::path& editorDiagnosticReportPath() noexcept;

void writeEditorError(EditorErrorSeverity severity,
                      const Tina::Core::Error& error,
                      const Tina::Render::RenderStatistics* renderStatistics,
                      std::string_view phase) noexcept;

// Borrow the exception text for the duration of reporting. Constructing an owning
// Core::Error in a catch block could throw while the original error is being handled.
void writeEditorException(Tina::Core::ErrorCode code, std::string_view message,
                          std::string_view phase, std::string_view exceptionDetail = {},
                          Tina::Core::SourceLocation origin = Tina::Core::SourceLocation::current()) noexcept;

} // namespace Tina::EditorApp::WorkspaceInternal
