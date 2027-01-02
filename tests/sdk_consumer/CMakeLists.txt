cmake_minimum_required(VERSION 3.25)
project(TinaSdkConsumer LANGUAGES CXX)
find_package(Tina 0.6.0 EXACT CONFIG REQUIRED COMPONENTS GameSDK)

include("${CMAKE_CURRENT_LIST_DIR}/VerifyInstalledTargets.cmake")
tina_verify_installed_targets(${Tina_PACKAGE_TARGETS})
tina_verify_single_library_sdk()
include("${CMAKE_CURRENT_LIST_DIR}/VerifyArchitectures.cmake")
tina_verify_architectures()
if("RenderBgfx" IN_LIST Tina_FEATURES)
    tina_verify_installed_shader_include_dirs(TRUE)
else()
    tina_verify_installed_shader_include_dirs(FALSE)
endif()

add_executable(tina_sdk_consumer main.cpp)
target_compile_features(tina_sdk_consumer PRIVATE cxx_std_23)
target_link_libraries(tina_sdk_consumer PRIVATE Tina::GameSDK)
set_target_properties(tina_sdk_consumer PROPERTIES CXX_EXTENSIONS OFF)

add_executable(tina_sdk_bc1_import_probe EXCLUDE_FROM_ALL Bc1TextureImportProbe.cpp)
target_compile_features(tina_sdk_bc1_import_probe PRIVATE cxx_std_23)
target_link_libraries(tina_sdk_bc1_import_probe PRIVATE Tina::GameSDK)
set_target_properties(tina_sdk_bc1_import_probe PROPERTIES CXX_EXTENSIONS OFF)

add_executable(tina_sdk_scene_load_rollback_probe EXCLUDE_FROM_ALL SceneLoadRollbackProbe.cpp)
target_compile_features(tina_sdk_scene_load_rollback_probe PRIVATE cxx_std_23)
target_link_libraries(tina_sdk_scene_load_rollback_probe PRIVATE Tina::GameSDK)
target_compile_definitions(tina_sdk_scene_load_rollback_probe PRIVATE
    "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
    "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
set_target_properties(tina_sdk_scene_load_rollback_probe PROPERTIES CXX_EXTENSIONS OFF)

if("Desktop" IN_LIST Tina_FEATURES AND "RenderBgfx" IN_LIST Tina_FEATURES)
    add_executable(tina_sdk_bc_texture_gpu_probe EXCLUDE_FROM_ALL BcTextureGpuProbe.cpp)
    target_compile_features(tina_sdk_bc_texture_gpu_probe PRIVATE cxx_std_23)
    target_link_libraries(tina_sdk_bc_texture_gpu_probe PRIVATE Tina::GameSDK)
    target_compile_definitions(tina_sdk_bc_texture_gpu_probe PRIVATE
        "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
        "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
    set_target_properties(tina_sdk_bc_texture_gpu_probe PROPERTIES CXX_EXTENSIONS OFF)
    add_executable(tina_sdk_direct_color_gpu_probe EXCLUDE_FROM_ALL DirectColorGpuProbe.cpp)
    target_compile_features(tina_sdk_direct_color_gpu_probe PRIVATE cxx_std_23)
    target_link_libraries(tina_sdk_direct_color_gpu_probe PRIVATE Tina::GameSDK)
    target_compile_definitions(tina_sdk_direct_color_gpu_probe PRIVATE
        "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
        "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
    set_target_properties(tina_sdk_direct_color_gpu_probe PROPERTIES CXX_EXTENSIONS OFF)
    add_executable(tina_sdk_mesh_srgb_gpu_probe EXCLUDE_FROM_ALL MeshSrgbGpuProbe.cpp)
    target_compile_features(tina_sdk_mesh_srgb_gpu_probe PRIVATE cxx_std_23)
    target_link_libraries(tina_sdk_mesh_srgb_gpu_probe PRIVATE Tina::GameSDK)
    target_compile_definitions(tina_sdk_mesh_srgb_gpu_probe PRIVATE
        "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
        "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
    set_target_properties(tina_sdk_mesh_srgb_gpu_probe PROPERTIES CXX_EXTENSIONS OFF)
    add_executable(tina_sdk_transient_budget_gpu_probe EXCLUDE_FROM_ALL TransientBudgetGpuProbe.cpp)
    target_compile_features(tina_sdk_transient_budget_gpu_probe PRIVATE cxx_std_23)
    target_link_libraries(tina_sdk_transient_budget_gpu_probe PRIVATE Tina::GameSDK)
    target_compile_definitions(tina_sdk_transient_budget_gpu_probe PRIVATE
        "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
        "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
    set_target_properties(tina_sdk_transient_budget_gpu_probe PROPERTIES
        CXX_EXTENSIONS OFF RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/transient")
    if(WIN32)
        # Stage the installed package's full PE closure (including FreeType ->
        # PNG -> zlib). A machine-wide vcpkg integration may select other DLLs.
        set_property(TARGET tina_sdk_transient_budget_gpu_probe PROPERTY VS_GLOBAL_VcpkgApplocalDeps false)
        tina_install_product(tina_sdk_transient_budget_gpu_probe)
    endif()
endif()

# This tiny real consumer proves that selecting the complete archive does not
# force all renderer, UI, physics and cooker code into the executable.
add_executable(tina_sdk_archive_probe BuildInfoProbe.cpp)
target_link_libraries(tina_sdk_archive_probe PRIVATE Tina::GameSDK)
string(JOIN "," tina_architectures ${Tina_ARCHITECTURES})
target_compile_definitions(tina_sdk_archive_probe PRIVATE
    "TINA_EXPECTED_ARCHITECTURES=\"${tina_architectures}\""
    "TINA_EXPECTED_SDK_VERSION=\"${Tina_VERSION}\""
    "TINA_EXPECTED_SDK_BUILD_ID=\"${Tina_BUILD_ID}\"")
if(WIN32)
    set(runtime_consumers tina_sdk_consumer tina_sdk_archive_probe tina_sdk_bc1_import_probe
        tina_sdk_scene_load_rollback_probe)
    if(TARGET tina_sdk_bc_texture_gpu_probe)
        list(APPEND runtime_consumers tina_sdk_bc_texture_gpu_probe)
    endif()
    if(TARGET tina_sdk_direct_color_gpu_probe)
        list(APPEND runtime_consumers tina_sdk_direct_color_gpu_probe)
    endif()
    if(TARGET tina_sdk_mesh_srgb_gpu_probe)
        list(APPEND runtime_consumers tina_sdk_mesh_srgb_gpu_probe)
    endif()
    foreach(consumer IN LISTS runtime_consumers)
        add_custom_command(TARGET ${consumer} POST_BUILD
            COMMAND "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${consumer}>>:${CMAKE_COMMAND}>"
                "$<$<BOOL:$<TARGET_RUNTIME_DLLS:${consumer}>>:-E;copy_if_different;$<TARGET_RUNTIME_DLLS:${consumer}>;$<TARGET_FILE_DIR:${consumer}>>"
            COMMAND_EXPAND_LISTS VERBATIM)
    endforeach()
endif()
