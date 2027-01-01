#pragma once

#if defined(_WIN32)

#include <tina/core/text/Utf8.hpp>

#include <new>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Tina::Tools {

namespace Detail {

inline void writeArgumentDiagnostic(std::ostream& diagnostics, std::string_view tool,
                                    int index, std::string_view reason) noexcept
{
    try
    {
        diagnostics << tool << " command-line argument " << index << ' ' << reason << '\n';
        diagnostics.flush();
    }
    catch (...)
    {
        // An unusable diagnostic stream must not turn rejected input into success.
    }
}

} // namespace Detail

// The Windows CRT's narrow argv uses the active code page even with /utf-8.
// Decode wmain's UTF-16 arguments once before the shared UTF-8 parser runs.
// The callback borrows stable, mutable strings and an argv[argc] null sentinel.
template <typename Run>
[[nodiscard]] int runWithUtf8Arguments(int argc, wchar_t* const* wideArguments, Run&& run,
                                      std::ostream& diagnostics, std::string_view tool)
{
    static_assert(sizeof(wchar_t) == sizeof(char16_t));
    std::vector<std::string> storage;
    std::vector<char*> arguments;
    int index = 0;
    try
    {
        storage.reserve(static_cast<Core::usize>(argc));
        arguments.reserve(static_cast<Core::usize>(argc) + 1U);
        for (; index < argc; ++index)
        {
            const std::wstring_view wide(wideArguments[index]);
            std::u16string utf16;
            utf16.reserve(wide.size());
            for (const wchar_t unit : wide)
            {
                utf16.push_back(static_cast<char16_t>(unit));
            }
            // A Windows command line contains at most 32,767 UTF-16 units.
            std::string utf8(utf16.size() * 3U, '\0');
            const auto bytes = Core::convertUtf16ToStrictUtf8(utf16, std::span<char>(utf8));
            if (!bytes)
            {
                Detail::writeArgumentDiagnostic(diagnostics, tool, index, "contains invalid UTF-16");
                return 2;
            }
            utf8.resize(*bytes);
            storage.push_back(std::move(utf8));
        }
        for (auto& argument : storage)
        {
            arguments.push_back(argument.data());
        }
        arguments.push_back(nullptr);
    }
    catch (const std::bad_alloc&)
    {
        Detail::writeArgumentDiagnostic(diagnostics, tool, index, "conversion allocation failed");
        return 1;
    }
    catch (const std::length_error&)
    {
        Detail::writeArgumentDiagnostic(diagnostics, tool, index, "conversion storage is too large");
        return 1;
    }

    // Application exceptions retain their existing boundary and are not recast as input errors.
    return std::forward<Run>(run)(argc, arguments.data());
}

} // namespace Tina::Tools

#endif
