#pragma once

#include <tina/core/base/Types.hpp>

#include <string_view>

namespace Tina::Core {

enum class OperatingSystem : u8 {
    Windows,
    Linux,
    MacOS,
    Unknown,
    Android,
    IOS,
    Web,
};

enum class Compiler : u8 {
    Msvc,
    Clang,
    Gcc,
    Unknown,
};

enum class Architecture : u8 {
    X86,
    X64,
    Arm32,
    Arm64,
    Unknown,
    Wasm32,
    Arm64EC,
};

#if defined(__EMSCRIPTEN__) || defined(__wasm__)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::Web;
#elif defined(__ANDROID__)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::Android;
#elif defined(_WIN32)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::Windows;
#elif defined(__APPLE__) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::IOS;
#elif defined(__APPLE__)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::MacOS;
#elif defined(__linux__)
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::Linux;
#else
inline constexpr OperatingSystem CurrentOperatingSystem = OperatingSystem::Unknown;
#endif

#if defined(_MSC_VER) && !defined(__clang__)
inline constexpr Compiler CurrentCompiler = Compiler::Msvc;
#elif defined(__clang__)
inline constexpr Compiler CurrentCompiler = Compiler::Clang;
#elif defined(__GNUC__)
inline constexpr Compiler CurrentCompiler = Compiler::Gcc;
#else
inline constexpr Compiler CurrentCompiler = Compiler::Unknown;
#endif

// Identify the compiled slice. ARM64EC also defines x64 compatibility macros.
#if defined(__wasm32__)
inline constexpr Architecture CurrentArchitecture = Architecture::Wasm32;
#elif defined(_M_ARM64EC) || defined(__arm64ec__)
inline constexpr Architecture CurrentArchitecture = Architecture::Arm64EC;
#elif defined(_M_ARM64) || defined(__aarch64__) || defined(__arm64__)
inline constexpr Architecture CurrentArchitecture = Architecture::Arm64;
#elif defined(_M_X64) || defined(__x86_64__)
inline constexpr Architecture CurrentArchitecture = Architecture::X64;
#elif defined(_M_IX86) || defined(__i386__)
inline constexpr Architecture CurrentArchitecture = Architecture::X86;
#elif defined(_M_ARM) || defined(__arm__)
inline constexpr Architecture CurrentArchitecture = Architecture::Arm32;
#else
inline constexpr Architecture CurrentArchitecture = Architecture::Unknown;
#endif

inline constexpr u32 ProcessBitCount = static_cast<u32>(sizeof(void*) * 8U);
inline constexpr bool IsWindows = CurrentOperatingSystem == OperatingSystem::Windows;
inline constexpr bool IsLinux = CurrentOperatingSystem == OperatingSystem::Linux;
inline constexpr bool IsMacOS = CurrentOperatingSystem == OperatingSystem::MacOS;
inline constexpr bool IsAndroid = CurrentOperatingSystem == OperatingSystem::Android;
inline constexpr bool IsIOS = CurrentOperatingSystem == OperatingSystem::IOS;
inline constexpr bool IsWeb = CurrentOperatingSystem == OperatingSystem::Web;

[[nodiscard]] constexpr std::string_view architectureName(Architecture architecture) noexcept
{
    switch (architecture)
    {
    case Architecture::X64: return "x86_64";
    case Architecture::Arm64: return "arm64";
    case Architecture::Wasm32: return "wasm32";
    case Architecture::Arm64EC: return "arm64ec";
    case Architecture::X86: return "x86";
    case Architecture::Arm32: return "arm32";
    case Architecture::Unknown: return "unknown";
    }
    return "unknown";
}

} // namespace Tina::Core
