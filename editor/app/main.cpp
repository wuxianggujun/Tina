#include <tina/editor_app/EditorApplication.hpp>
#include <tina/core/base/Types.hpp>

#if defined(_WIN32)

#include "EditorDiagnosticReport.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <shellapi.h>

#include <cstdio>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace Diagnostics = Tina::EditorApp::WorkspaceInternal;

struct LocalFreeDeleter final {
    void operator()(wchar_t** value) const noexcept
    {
        if (value != nullptr) {
            ::LocalFree(value);
        }
    }
};

[[nodiscard]] DWORD utf8FromWide(const wchar_t* wide, std::string& utf8)
{
    if (wide == nullptr) {
        return ERROR_INVALID_PARAMETER;
    }
    const Tina::Core::usize wideLength = std::char_traits<wchar_t>::length(wide);
    if (wideLength > static_cast<Tina::Core::usize>((std::numeric_limits<int>::max)())) {
        return ERROR_INVALID_PARAMETER;
    }
    if (wideLength == 0U) {
        utf8.clear();
        return ERROR_SUCCESS;
    }

    const int sourceLength = static_cast<int>(wideLength);
    const int utf8Length = ::WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide, sourceLength, nullptr, 0, nullptr, nullptr);
    if (utf8Length <= 0) {
        return ::GetLastError();
    }
    utf8.resize(static_cast<Tina::Core::usize>(utf8Length));
    const int written = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, sourceLength,
                                              utf8.data(), utf8Length, nullptr, nullptr);
    if (written == 0) {
        return ::GetLastError();
    }
    return written == utf8Length ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}

void reportLaunchError(Tina::Core::ErrorCode code, const char* message,
                       DWORD nativeCode = ERROR_SUCCESS, int argumentIndex = -1,
                       Tina::Core::SourceLocation origin = Tina::Core::SourceLocation::current()) noexcept
{
    try {
        Tina::Core::Error error{code, message, origin};
        if (nativeCode != ERROR_SUCCESS) {
            error.setNativeCode(static_cast<Tina::Core::i64>(nativeCode));
        }
        if (argumentIndex >= 0) {
            error.addContext("Convert Windows argument to UTF-8", std::to_string(argumentIndex), origin);
        }
        Diagnostics::writeEditorError(Diagnostics::EditorErrorSeverity::Fatal, error, nullptr,
                                      "decode-command-line");
    } catch (...) {
        // Error construction itself can fail when argv allocation exhausted memory.
        (void)std::fputs("TinaEditor error [decode-command-line]: ", stderr);
        (void)std::fputs(message, stderr);
        (void)std::fputc('\n', stderr);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLineTail, int)
{
    Diagnostics::initializeEditorDiagnostics();
    int argumentCount = 0;
    auto* const splitArguments = ::CommandLineToArgvW(::GetCommandLineW(), &argumentCount);
    const DWORD splitError = splitArguments ? ERROR_SUCCESS : ::GetLastError();
    std::unique_ptr<wchar_t*, LocalFreeDeleter> wideArguments{splitArguments};
    const bool noArguments = wideArguments && argumentCount > 0
        ? argumentCount == 1 : commandLineTail != nullptr && *commandLineTail == L'\0';
    const auto finish = [noArguments](int exitCode) noexcept {
        if (exitCode != 0 && noArguments) {
            constexpr auto title = L"Tina Editor 启动或运行失败";
            try {
                const auto& logPath = Diagnostics::editorDiagnosticReportPath();
                std::error_code logError;
                if (!logPath.empty() && std::filesystem::is_regular_file(logPath, logError)) {
                    const std::wstring message =
                        L"Tina Editor 因错误退出。\n\n诊断日志位于以下路径：\n" + logPath.native();
                    ::MessageBoxW(nullptr, message.c_str(), title, MB_OK | MB_ICONERROR);
                    return exitCode;
                }
            } catch (...) {
                // The fixed message still works if formatting the path fails.
            }
            ::MessageBoxW(nullptr, L"Tina Editor 因错误退出，无法显示诊断日志路径。",
                          title, MB_OK | MB_ICONERROR);
        }
        return exitCode;
    };
    if (!wideArguments || argumentCount <= 0) {
        reportLaunchError(Tina::Core::CoreErrorCode::InvalidArgument,
                          "Could not split the Windows command line", splitError);
        return finish(2);
    }

    std::vector<std::string> utf8Arguments;
    std::vector<char*> argumentPointers;
    try {
        utf8Arguments.resize(static_cast<Tina::Core::usize>(argumentCount));
        argumentPointers.reserve(utf8Arguments.size() + 1U);
        for (int index = 0; index < argumentCount; ++index) {
            auto& argument = utf8Arguments[static_cast<Tina::Core::usize>(index)];
            const DWORD nativeCode = utf8FromWide(wideArguments.get()[index], argument);
            if (nativeCode != ERROR_SUCCESS) {
                reportLaunchError(Tina::Core::CoreErrorCode::InvalidArgument,
                                  "Could not convert a Windows argument to UTF-8", nativeCode, index);
                return finish(2);
            }
            argumentPointers.push_back(argument.data());
        }
        argumentPointers.push_back(nullptr);
    } catch (const std::bad_alloc&) {
        Diagnostics::writeEditorException(Tina::Core::CoreErrorCode::OutOfMemory,
                                          "Could not allocate Windows command-line arguments",
                                          "decode-command-line");
        return finish(1);
    }
    wideArguments.reset();
    return finish(Tina::EditorApp::runEditorApplication(argumentCount, argumentPointers.data()));
}

#else

int main(int argumentCount, char** arguments)
{
    return Tina::EditorApp::runEditorApplication(argumentCount, arguments);
}

#endif
