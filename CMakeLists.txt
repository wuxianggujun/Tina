# ##############################################################################
#
# cmake settings
#
# ##############################################################################

cmake_minimum_required(VERSION 3.25...4.2)
project(Tina VERSION 0.6.0 LANGUAGES C CXX)

# Keep every MSVC translation unit on UTF-8, including bundled source dependencies.
# The C++ language standard remains target-scoped through Tina::ProjectOptions.
if (MSVC)
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:C>:/utf-8>"
        "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>"
    )
endif ()

if(POLICY CMP0175)
    cmake_policy(SET CMP0175 OLD)
endif()

# In-source builds are disabled.
if ("${CMAKE_CURRENT_SOURCE_DIR}" STREQUAL "${CMAKE_CURRENT_BINARY_DIR}")
    message(
            FATAL_ERROR
            "CMake generation is not possible within the source directory!"
            "\n Remove the CMakeCache.txt file and try again from another folder, "
            "e.g.:\n "
            "\n rm CMakeCache.txt"
            "\n mkdir build"
            "\n cd build"
            "\n cmake ..")
endif ()
# 统一可执行输出目录到构建目录/bin（强制覆盖缓存，避免沿用旧值指向源码根）
set(BIN_DIR ${CMAKE_BINARY_DIR}/bin CACHE PATH "Binary output directory path" FORCE)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${BIN_DIR})
if (CMAKE_CONFIGURATION_TYPES)
    foreach(cfg ${CMAKE_CONFIGURATION_TYPES})
        string(TOUPPER "${cfg}" cfg_up)
        # Debug/Release binaries and app-local DLLs are ABI-incompatible. Keep
        # every executable, including Tina and shaderc, in its own config dir.
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg_up} ${BIN_DIR}/${cfg})
    endforeach()
endif()
message(STATUS "BIN_DIR = ${BIN_DIR}")

# Functional options
option(TINA_BUILD_EXAMPLES "Whether or not to build examples with this stack" "${PROJECT_IS_TOP_LEVEL}")
option(TINA_BUILD_DOCS "Whether or not to generate documentation" "${PROJECT_IS_TOP_LEVEL}")
option(TINA_BUILD_TESTING "Build Tina tests" ON)
option(TINA_BUILD_SHADERS "Build cooked runtime shaders with the bundled shader compiler" ON)
option(TINA_BUILD_LEGACY "Build Legacy product (retired; must stay OFF)" OFF)
# The editor is a tool built on top of the engine, not part of it. Off for consumers who add this
# tree as a subdirectory -- Android otherwise cross-compiles ~9.5k lines of authoring code for a
# device that will never run an editor.
option(TINA_BUILD_EDITOR "Build the Tina editor (authoring library and TinaEditor desktop app)"
    "${PROJECT_IS_TOP_LEVEL}")
option(TINA_BUILD_PLATFORM_GLFW "Build the private vNext GLFW platform backend" OFF)
option(TINA_BUILD_RENDER_BGFX "Build the private vNext bgfx render backend" OFF)
option(TINA_BGFX_D3D11_ONLY "Windows distribution with Direct3D 11 and DXBC shaders only" OFF)
# Cooks the OpenGL ES variant of every embedded program. Required for Android/iOS, where
# bgfx reports RendererType::OpenGLES and the desktop-only tables would miss. Available
# on desktop so the branch is actually compiled by a toolchain someone runs.
option(TINA_RENDER_BGFX_MOBILE_SHADERS
    "Also cook OpenGL ES (essl) variants of the embedded bgfx shaders" OFF)
# shaderc runs on the build HOST: it cooks shaders into headers during the build, and nothing
# ever executes it on the target. A cross build therefore cannot use the in-tree one, which
# gets built for the target and refuses to run here -- point this at a shaderc from a host
# build tree instead. Required when cross-compiling with TINA_BUILD_RENDER_BGFX=ON; a native
# build leaves it empty and keeps using the in-tree bgfx::shaderc.
set(TINA_BGFX_SHADERC_EXECUTABLE "" CACHE FILEPATH
    "Host-built bgfx shaderc used to cook embedded shaders when cross-compiling")
option(TINA_BUILD_UI_FREETYPE "Build the private vNext FreeType UI text adapter" OFF)
option(TINA_BUILD_UI_UIA "Build the private Windows UIA accessibility adapter" OFF)
option(TINA_BUILD_PHYSICS2D "Build the optional vNext Box2D physics module" OFF)
option(TINA_BUILD_PHYSICS3D "Build the optional Jolt 3D physics module" OFF)
option(TINA_BUILD_NETWORK_TLS "Build the private Tina TLS transport adapter (mbedTLS)" OFF)
option(TINA_BUILD_AUDIO_MINIAUDIO "Build the optional miniaudio audio device adapter (decoding is always available)" OFF)
# The asset cooker and catalog validator, which the SDK package installs. Separate from
# TINA_BUILD_EXAMPLES because tina_assetc is part of the SDK, not part of the samples: tying the two
# together meant the only way to get a cooker into an installed package was to also build twenty
# sample executables, and a package built without them shipped no cooker at all.
#
# Defaulted off when cross-compiling, since these are build-HOST executables: built for Android or
# wasm they are binaries the build machine cannot run. That is why the Android and wasm
# configurations turn examples off, and it is the same reason TINA_BGFX_SHADERC_EXECUTABLE exists --
# a cross build that needs a cooker points TINA_ASSETC_EXECUTABLE at a host build instead.
#
# Computed rather than written as a literal, because the default has to follow the toolchain: a
# hard ON would make every Android and wasm configure build two executables for the wrong
# architecture, and a hard OFF would take the cooker away from every desktop build that never asks.
if(CMAKE_CROSSCOMPILING)
    set(TINA_BUILD_TOOLS_DEFAULT OFF)
else()
    set(TINA_BUILD_TOOLS_DEFAULT ON)
endif()
option(TINA_BUILD_TOOLS "Build Tina host tools (tina_assetc, tina_catalog_validate)"
    ${TINA_BUILD_TOOLS_DEFAULT})
option(TINA_BUILD_BENCHMARKS "Build Tina benchmark executables" OFF)
option(TINA_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(TINA_AUTOUPDATE_SUBMODULE "Check out the pinned Git submodules during configure" OFF)
option(TINA_BUILD_WAYLAND "Build Wayland" OFF)
option(TINA_ENABLE_CPU_SIMD "Use vectorized Core kernels when supported by this target" ON)
option(TINA_ENABLE_AVX2 "Build the optional runtime-dispatched x86_64 AVX2 kernel" ON)
option(TINA_WASM_SIMD128 "Require WebAssembly SIMD128 also for non-bgfx modules" OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/TinaArchitecture.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/TinaSimd.cmake")
tina_target_architectures(TINA_TARGET_ARCHITECTURES)
message(STATUS "Tina target architectures: ${TINA_TARGET_ARCHITECTURES}")
if(NOT TINA_TARGET_ARCHITECTURES)
    message(FATAL_ERROR
        "Tina cannot identify the target (processor=${CMAKE_SYSTEM_PROCESSOR}, target=${CMAKE_CXX_COMPILER_TARGET}, "
        "id=${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}). Set CMAKE_OSX_ARCHITECTURES, "
        "CMAKE_ANDROID_ARCH_ABI or the toolchain's target architecture explicitly.")
endif()

# Record whether the isolated AVX2 translation unit is actually part of this
# build. The build ID, tests and Core target must agree even when the user enabled
# the option on a target or compiler that cannot provide the kernel.
set(TINA_CORE_AVX2_KERNEL_BUILT OFF)
if(TINA_ENABLE_CPU_SIMD AND TINA_ENABLE_AVX2
   AND "x86_64" IN_LIST TINA_TARGET_ARCHITECTURES
   AND CMAKE_CXX_COMPILER_ID MATCHES "^(MSVC|GNU|Clang|AppleClang)$")
    set(TINA_CORE_AVX2_KERNEL_BUILT ON)
endif()

# SIMD128 is a module-level requirement. Keep the existing bgfx requirement and
# allow a separate scalar Web build for browsers without SIMD.
set(TINA_WASM_SIMD128_KERNEL_BUILT OFF)
if(EMSCRIPTEN AND (TINA_BUILD_RENDER_BGFX OR TINA_WASM_SIMD128))
    set(TINA_WASM_SIMD128_KERNEL_BUILT ON)
    add_compile_options(-msimd128)
    add_link_options(-msimd128)
    message(STATUS "Tina WebAssembly build enables -msimd128 (browser SIMD required)")
endif()

set(TINA_TRACE_BACKEND "none" CACHE STRING "Compile-time Tina trace backend")
set_property(CACHE TINA_TRACE_BACKEND PROPERTY STRINGS "none" "tracy")
if (NOT TINA_TRACE_BACKEND STREQUAL "none" AND
    NOT TINA_TRACE_BACKEND STREQUAL "tracy")
    message(FATAL_ERROR
        "Unsupported TINA_TRACE_BACKEND='${TINA_TRACE_BACKEND}'. "
        "Supported backends are 'none' and 'tracy'.")
endif ()

if (TINA_TRACE_BACKEND STREQUAL "tracy")
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "profile-tracy" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_TRACE_BACKEND=tracy requires the vcpkg manifest feature 'profile-tracy'.")
    endif ()
endif ()

if (TINA_BUILD_PLATFORM_GLFW)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "platform-glfw" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_PLATFORM_GLFW requires the vcpkg manifest feature 'platform-glfw'.")
    endif ()
endif ()

if (TINA_BUILD_UI_FREETYPE)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "ui-freetype" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_UI_FREETYPE requires the vcpkg manifest feature 'ui-freetype'.")
    endif ()
endif ()

if (TINA_BUILD_UI_UIA AND NOT WIN32)
    message(FATAL_ERROR "TINA_BUILD_UI_UIA is Windows-only.")
endif ()

if (TINA_BUILD_PHYSICS2D)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "physics2d" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_PHYSICS2D requires the vcpkg manifest feature 'physics2d'.")
    endif ()
endif ()

if (TINA_BUILD_PHYSICS3D)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "physics3d" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_PHYSICS3D requires the vcpkg manifest feature 'physics3d'.")
    endif ()
endif ()

if (TINA_BUILD_NETWORK_TLS)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "network-tls" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_NETWORK_TLS requires the vcpkg manifest feature 'network-tls'.")
    endif ()
endif ()

if (TINA_BUILD_WAYLAND)
    if (NOT DEFINED VCPKG_MANIFEST_FEATURES OR
        NOT "wayland" IN_LIST VCPKG_MANIFEST_FEATURES)
        message(FATAL_ERROR
            "TINA_BUILD_WAYLAND requires the vcpkg manifest feature 'wayland'. "
            "Use the linux-wayland preset or set VCPKG_MANIFEST_FEATURES=wayland.")
    endif ()
endif ()

list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)

# ##############################################################################
#
# project settings
#
# ##############################################################################

if (NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    message(STATUS "Setting build type to 'Release' as none was specified.")
    set(CMAKE_BUILD_TYPE
            Release
            CACHE STRING "Choose the type of build." FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release")
endif ()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Tina does not publish or consume C++ modules yet. CMake 4.x otherwise enables
# dependency scanning for some Clang C++23 toolchains and requires an optional
# clang-scan-deps executable even though this source graph contains no modules.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

add_library(tina_project_options INTERFACE)
add_library(Tina::ProjectOptions ALIAS tina_project_options)
target_compile_features(tina_project_options INTERFACE cxx_std_23)

if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(tina_project_options INTERFACE
        -Wall
        -Wextra
        "$<$<CONFIG:Release>:-O3>"
    )
    # Keep installed static libraries free of absolute producer checkout paths so
    # cross-distro SDK consumers can reject source/build path leakage in .a files.
    if(NOT PROJECT_SOURCE_DIR STREQUAL "")
        target_compile_options(tina_project_options INTERFACE
            "SHELL:-ffile-prefix-map=${PROJECT_SOURCE_DIR}=."
            "SHELL:-fdebug-prefix-map=${PROJECT_SOURCE_DIR}=."
        )
    endif()
    if(NOT CMAKE_BINARY_DIR STREQUAL "" AND NOT CMAKE_BINARY_DIR STREQUAL PROJECT_SOURCE_DIR)
        target_compile_options(tina_project_options INTERFACE
            "SHELL:-ffile-prefix-map=${CMAKE_BINARY_DIR}=./out/build"
            "SHELL:-fdebug-prefix-map=${CMAKE_BINARY_DIR}=./out/build"
        )
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    # Bound compiler-level parallelism so it does not multiply the MSBuild /m value from presets.
    target_compile_options(tina_project_options INTERFACE /MP2 /Zc:__cplusplus)
endif()

if (BUILD_SHARED_LIBS)
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
endif ()


if(TINA_AUTOUPDATE_SUBMODULE)
    find_package(Git REQUIRED)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" submodule update --init --recursive
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()

# TINA_BUILD_LEGACY is a permanent reject switch; the product graph is gone.
# vNext samples stage cooked assets themselves; do not scan/copy source resources/.
if(TINA_BUILD_LEGACY)
    message(FATAL_ERROR
        "TINA_BUILD_LEGACY is retired and must stay OFF. "
        "Build vNext presets only (windows-msvc-vnext* / linux-*). "
        "There is no Legacy Tina.exe, old UI product graph, or recoverable Legacy dependency set.")
endif()

if(TINA_ENABLE_SANITIZERS)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
        target_compile_options(tina_project_options INTERFACE
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
        )
        target_link_options(tina_project_options INTERFACE
            -fsanitize=address,undefined
        )
    else()
        message(FATAL_ERROR
            "TINA_ENABLE_SANITIZERS currently requires GCC or Clang on a Unix-like target")
    endif()
endif()

include(Dependencies)
if(TINA_BUILD_TESTING)
    # Defined before Editor/bench tests as well as the main tests/ subtree.
    add_subdirectory(tests/support)
endif()
# Before TinaUiFont, which stages the font through tina_product_data_file().
include(TinaProductInstall)
include(TinaUiFont)
# Content/frontend split helpers for games and samples. Defines functions only.
include(TinaGameProject)
include(TinaRuntimeLibrary)
tina_initialize_runtime_library()

if(TINA_TRACE_BACKEND STREQUAL "tracy")
    add_subdirectory(src/trace/tracy)
endif()

if(TINA_BUILD_RENDER_BGFX OR TINA_BUILD_SHADERS)
    if(TINA_BGFX_D3D11_ONLY AND (NOT WIN32 OR TINA_RENDER_BGFX_MOBILE_SHADERS))
        message(FATAL_ERROR "TINA_BGFX_D3D11_ONLY requires Windows and desktop-only shaders")
    endif()
    # Use the same pinned sources for the SDK and shaderc, including offline.
    foreach(dep IN ITEMS bgfx bx bimg)
        string(TOUPPER "${dep}" dep_upper)
        set("${dep_upper}_DIR" "${PROJECT_SOURCE_DIR}/thirdparty/${dep}")
        if(NOT EXISTS "${PROJECT_SOURCE_DIR}/thirdparty/${dep}/include/${dep}/${dep}.h")
            message(FATAL_ERROR "Missing ${dep}. Run git submodule update --init --recursive")
        endif()
    endforeach()
    add_subdirectory(thirdparty)
endif()

add_subdirectory(src/core)
add_subdirectory(src/serialization)
add_subdirectory(src/text)
add_subdirectory(src/math)
add_subdirectory(src/integration)
add_subdirectory(src/platform)
add_subdirectory(src/task)
add_subdirectory(src/save)
add_subdirectory(src/gameplay)
add_subdirectory(src/ai)
add_subdirectory(src/network)
if (TINA_BUILD_NETWORK_TLS)
    add_subdirectory(src/network/tls)
endif ()
add_subdirectory(src/render)
add_subdirectory(src/scene)
add_subdirectory(src/animation3d)
add_subdirectory(src/navigation2d)
add_subdirectory(src/navigation3d)
add_subdirectory(src/localization)
if (TINA_BUILD_PHYSICS2D)
    add_subdirectory(src/physics2d)
endif ()
if (TINA_BUILD_PHYSICS3D)
    add_subdirectory(src/physics3d)
endif ()
# Always built. Physics is an optional backend of Scene2DRuntime, not a
# prerequisite for instantiating authored TileMap/Fx/Navigation/Audio nodes.
add_subdirectory(src/gameplay2d)
add_subdirectory(src/asset_format)
add_subdirectory(src/asset)
add_subdirectory(src/gameplay3d)
add_subdirectory(src/ui)
add_subdirectory(src/audio)
if (TINA_BUILD_AUDIO_MINIAUDIO)
    add_subdirectory(src/audio/miniaudio)
endif ()
add_subdirectory(src/runtime)
if(TINA_BUILD_PLATFORM_GLFW AND TINA_BUILD_RENDER_BGFX)
    add_subdirectory(src/desktop)
endif()
if(ANDROID AND TINA_BUILD_RENDER_BGFX)
    add_subdirectory(src/android)
endif()

tina_finalize_runtime_library()

# Outside src/ because the editor consumes the engine rather than being part of it: it is allowed to
# depend on product modules (Asset, Runtime, Scene), which a module under src/ is not.
if(TINA_BUILD_EDITOR)
    add_subdirectory(editor)
endif()

# Host tools, before the SDK package: tina_assetc is the asset cooker, and the package installs
# it so a game built against an installed SDK can cook at build time instead of at startup.
# tina_configure_game_sdk_package() only sees targets that already exist, so adding this after it
# silently produces a package with no cooker in it.
#
# Gated on TINA_BUILD_TOOLS alone. Native configures default that option ON, so a desktop
# examples build still gets the cooker the samples call tina_find_assetc() for. Cross
# configures default it OFF, so Android and wasm do not compile two host executables for the
# wrong ABI -- even if someone turns examples on. A cross build that needs a cooker points
# TINA_ASSETC_EXECUTABLE at a host binary instead.
if (TINA_BUILD_TOOLS)
    add_subdirectory(tools)
endif ()

include(TinaGameSdkPackage)
tina_configure_game_sdk_package()

# The sample gallery's scene library, added outside TINA_BUILD_EXAMPLES on purpose.
#
# The Android APK links it while building with TINA_BUILD_EXAMPLES=OFF, and turning that option on for
# Android is not an option: it would also pull in the twenty gate samples, and most of those cannot
# cross-compile at all -- eight link GLFW. Host tools are a separate option (TINA_BUILD_TOOLS),
# defaulted off when cross-compiling, so they are no longer the reason examples stay off. So the one
# library that has to be reachable from two very different hosts is added directly, while
# samples/gallery/platforms/desktop/CMakeLists.txt keeps its desktop executable behind the usual
# GLFW guard.
#
# Guarded on the render backend because a scene needs UI, which needs a render device.
if (TINA_BUILD_RENDER_BGFX)
    add_subdirectory(samples/gallery)
endif ()

# Examples. The host tools they use are added above, ahead of the SDK package.
if (TINA_BUILD_EXAMPLES)
    add_subdirectory(samples)
endif ()

# Tests
if (TINA_BUILD_TESTING)
    add_subdirectory(tests)
    include(TinaValidationTargets)
    tina_configure_validation_targets()
endif ()
