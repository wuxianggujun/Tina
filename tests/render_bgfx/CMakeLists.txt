add_library(tina_render_bgfx_ui_atlas_contract_test_object OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxUIAtlasTexture.cpp
)
target_compile_features(tina_render_bgfx_ui_atlas_contract_test_object PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_ui_atlas_contract_test_object PRIVATE
    bgfx=tina_test_bgfx
    createUISolidWhiteTexture=createUISolidWhiteTextureContractTest
    createUIGlyphAtlasTexture=createUIGlyphAtlasTextureContractTest
    updateUIGlyphAtlasTexture=updateUIGlyphAtlasTextureContractTest
)
target_include_directories(tina_render_bgfx_ui_atlas_contract_test_object BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_ui_atlas_contract_test_object PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_ui_atlas_contract_test_object PROPERTIES CXX_EXTENSIONS OFF)

add_library(tina_render_bgfx_csm_contract_test_object OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxCascadedDirectionalShadowResources.cpp
)
target_compile_features(tina_render_bgfx_csm_contract_test_object PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_csm_contract_test_object PRIVATE
    bgfx=tina_test_bgfx
    BgfxCascadedDirectionalShadowResources=BgfxCascadedDirectionalShadowResourcesContractTest
    createCascadedDirectionalShadowResources=createCascadedDirectionalShadowResourcesContractTest
    destroyCascadedDirectionalShadowResources=destroyCascadedDirectionalShadowResourcesContractTest
)
target_include_directories(tina_render_bgfx_csm_contract_test_object BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_csm_contract_test_object PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_csm_contract_test_object PROPERTIES
    CXX_EXTENSIONS OFF
)

add_library(tina_render_bgfx_spot_contract_obj OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxSpotLightShadowResources.cpp
)
target_compile_features(tina_render_bgfx_spot_contract_obj PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_spot_contract_obj PRIVATE
    bgfx=tina_test_bgfx
    BgfxSpotLightShadowResources=BgfxSpotLightShadowResourcesContractTest
    createSpotLightShadowResources=createSpotLightShadowResourcesContractTest
    destroySpotLightShadowResources=destroySpotLightShadowResourcesContractTest
)
target_include_directories(tina_render_bgfx_spot_contract_obj BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_spot_contract_obj PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_spot_contract_obj PROPERTIES
    CXX_EXTENSIONS OFF
)

add_library(tina_render_bgfx_point_contract_obj OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxPointLightShadowResources.cpp
)
target_compile_features(tina_render_bgfx_point_contract_obj PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_point_contract_obj PRIVATE
    bgfx=tina_test_bgfx
    BgfxPointLightShadowResources=BgfxPointLightShadowResourcesContractTest
    createPointLightShadowResources=createPointLightShadowResourcesContractTest
    destroyPointLightShadowResources=destroyPointLightShadowResourcesContractTest
)
target_include_directories(tina_render_bgfx_point_contract_obj BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_point_contract_obj PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_point_contract_obj PROPERTIES
    CXX_EXTENSIONS OFF
)

add_library(tina_render_bgfx_environment_map_contract_test_object OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxEnvironmentMapResources.cpp
)
target_compile_features(tina_render_bgfx_environment_map_contract_test_object PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_environment_map_contract_test_object PRIVATE
    bgfx=tina_test_bgfx
    BgfxEnvironmentMapResources=BgfxEnvironmentMapResourcesContractTest
    createEnvironmentMapResources=createEnvironmentMapResourcesContractTest
    destroyEnvironmentMapResources=destroyEnvironmentMapResourcesContractTest
)
target_include_directories(tina_render_bgfx_environment_map_contract_test_object BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_environment_map_contract_test_object PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_environment_map_contract_test_object PROPERTIES
    CXX_EXTENSIONS OFF
)

add_library(tina_render_bgfx_texture2d_upload_contract_obj OBJECT
    ${PROJECT_SOURCE_DIR}/src/render/bgfx/BgfxTexture2DUpload.cpp
)
target_compile_features(tina_render_bgfx_texture2d_upload_contract_obj PRIVATE cxx_std_23)
target_compile_definitions(tina_render_bgfx_texture2d_upload_contract_obj PRIVATE
    bgfx=tina_test_bgfx
    toBgfxTextureFormat=toBgfxTextureFormatContractTest
    toBgfxTexture2DFlags=toBgfxTexture2DFlagsContractTest
    createTexture2DUpload=createTexture2DUploadContractTest
)
target_include_directories(tina_render_bgfx_texture2d_upload_contract_obj BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_texture2d_upload_contract_obj PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
)
set_target_properties(tina_render_bgfx_texture2d_upload_contract_obj PROPERTIES
    CXX_EXTENSIONS OFF
)

add_executable(tina_render_bgfx_tests
    BgfxClearColorTests.cpp
    BgfxLightingLimitsTests.cpp
    BgfxOpaque3DGeometryTests.cpp
    BgfxParticle3DGeometryTests.cpp
    BgfxCascadedDirectionalShadowResourcesContractTests.cpp
    BgfxSpotLightShadowResourcesContractTests.cpp
    BgfxPointLightShadowResourcesContractTests.cpp
    BgfxEnvironmentMapResourcesContractTests.cpp
    BgfxResourceSlotGenerationTests.cpp
    BgfxRetirementTimelineTests.cpp
    BgfxRenderDeviceFactoryTests.cpp
    BgfxSprite2DGeometryTests.cpp
    BgfxSurfaceFramePlannerTests.cpp
    BgfxTexture2DUploadContractTests.cpp
    BgfxTransientFrameBudgetTests.cpp
    BgfxUIAtlasTextureContractTests.cpp
    BgfxUIDisplayGeometryTests.cpp
    $<TARGET_OBJECTS:tina_render_bgfx_ui_atlas_contract_test_object>
    $<TARGET_OBJECTS:tina_render_bgfx_csm_contract_test_object>
    $<TARGET_OBJECTS:tina_render_bgfx_spot_contract_obj>
    $<TARGET_OBJECTS:tina_render_bgfx_point_contract_obj>
    $<TARGET_OBJECTS:tina_render_bgfx_environment_map_contract_test_object>
    $<TARGET_OBJECTS:tina_render_bgfx_texture2d_upload_contract_obj>
)

target_compile_features(tina_render_bgfx_tests PRIVATE cxx_std_23)
target_include_directories(tina_render_bgfx_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/integration
    ${PROJECT_SOURCE_DIR}/src/render/bgfx
)
target_link_libraries(tina_render_bgfx_tests PRIVATE
    Tina::ProjectOptions
    Tina::GameSDK
    tina_test_main
)
set_target_properties(tina_render_bgfx_tests PROPERTIES CXX_EXTENSIONS OFF)

# Opt in explicitly. The normal backend contract tests also run without a GPU.
if(WIN32)
    function(tina_add_ui_pixel_probe target source)
        add_executable(${target} EXCLUDE_FROM_ALL ${source} BgfxUIReadback.hpp)
        target_compile_features(${target} PRIVATE cxx_std_23)
        target_include_directories(${target} PRIVATE
            ${PROJECT_SOURCE_DIR}/src/integration
            ${PROJECT_SOURCE_DIR}/src/render/bgfx
        )
        target_link_libraries(${target} PRIVATE Tina::ProjectOptions Tina::GameSDK tina_test_main user32)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    endfunction()

    tina_add_ui_pixel_probe(tina_ui_image_color_probe BgfxUIImageColorProbe.cpp)
    tina_add_ui_pixel_probe(tina_ui_line_coverage_probe BgfxUILineCoverageProbe.cpp)
    if(TINA_BUILD_UI_FREETYPE)
        tina_add_ui_pixel_probe(tina_ui_glyph_coverage_probe BgfxUIGlyphCoverageProbe.cpp)
        tina_target_optional_ui_font(tina_ui_glyph_coverage_probe)
        # The CPU reference rasterizes the original outlines independently of Tina's MSDF atlas.
        target_link_libraries(tina_ui_glyph_coverage_probe PRIVATE Freetype::Freetype)
    endif()
endif()
