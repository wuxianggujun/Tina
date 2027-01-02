tina_add_runtime_module(tina_render
    ${PROJECT_SOURCE_DIR}/include/tina/render/Camera2DPick.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/Camera2DProjection.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/IsometricProjection2D.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/Sprite2DGeometry.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderDevice.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderErrors.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/FramePin.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/FrameResource.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/Texture2DFrameResourceResolver.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderFrame.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderFrameCapture.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderFramePacket.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderPassScheduler.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderPostProcess.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderScene.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/RenderSurface.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/ShadowMapExtentConfig.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/UIDisplayList.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/UploadTicket.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/WorldPointerSample.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/WaterWaveUniforms.hpp
    ${PROJECT_SOURCE_DIR}/include/tina/render/null/NullRenderDeviceFactory.hpp
    RenderResourceStorage.hpp
    Camera2DPick.cpp
    Camera2DProjection.cpp
    EnvironmentMapUpload.cpp
    Mesh3DLighting.cpp
    shadow/CascadedDirectionalShadowMath.cpp
    shadow/CascadedDirectionalShadowMath.hpp
    shadow/PointLightShadowMath.cpp
    shadow/PointLightShadowMath.hpp
    shadow/SpotLightShadowMath.cpp
    shadow/SpotLightShadowMath.hpp
    shadow/ShadowProjectionMath.hpp
    RenderPassScheduler.cpp
    RenderPostProcess.cpp
    RenderPostProcessValidation.hpp
    RenderSurfaceStateTracker.cpp
    RenderSurfaceStateTracker.hpp
    RenderScene.cpp
    Sprite2DLighting.cpp
    Sprite2DShadowMath.hpp
    ShaderUpload.cpp
    ShadowMapExtentConfig.cpp
    Texture2DUpload.cpp
    UIDisplayList.cpp
    UploadTicket.cpp
    VideoDecode.cpp
    null/NullRenderDevice.cpp
)
add_library(Tina::Render ALIAS tina_render)

target_compile_features(tina_render PUBLIC cxx_std_23)
target_include_directories(tina_render PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(tina_render PUBLIC Tina::Core)
# Math is PRIVATE because Render's public headers still publish flat float fields;
# it appears only inside RenderScene.cpp. Making it PUBLIC would advertise a
# dependency the published contract does not actually have.
target_link_libraries(tina_render PRIVATE
    "$<BUILD_INTERFACE:Tina::ProjectOptions>"
    Tina::Math
)
set_target_properties(tina_render PROPERTIES CXX_EXTENSIONS OFF)

if(TINA_BUILD_RENDER_BGFX)
    # bx exports an SSE4.2 compile option on x86. The CPU check must run in a
    # translation unit that receives neither its flags nor its inline headers.
    tina_add_runtime_module(tina_render_bgfx_entry bgfx/BgfxDeviceFactory.cpp)
    target_link_libraries(tina_render_bgfx_entry PRIVATE
        "$<BUILD_INTERFACE:Tina::ProjectOptions>" Tina::Render Tina::WindowSurfaceIntegration)
    set_target_properties(tina_render_bgfx_entry PROPERTIES CXX_EXTENSIONS OFF)

    tina_add_runtime_module(tina_render_bgfx
        bgfx/BgfxDeviceImplementation.hpp
        bgfx/BgfxRenderDevice.cpp
        bgfx/BgfxRenderDevice.hpp
        bgfx/BgfxRenderTextureResources.cpp
        bgfx/BgfxRenderTextureResources.hpp
        bgfx/BgfxPostProcess.cpp
        bgfx/BgfxPostProcess.hpp
        bgfx/BgfxClearColor.cpp
        bgfx/BgfxClearColor.hpp
        bgfx/BgfxCustomShader.cpp
        bgfx/BgfxCustomShader.hpp
        bgfx/BgfxEmbeddedShader.hpp
        bgfx/BgfxFrameDiagnostics.hpp
        bgfx/BgfxEnvironmentMapResources.cpp
        bgfx/BgfxEnvironmentMapResources.hpp
        bgfx/BgfxOpaque3DGeometry.cpp
        bgfx/BgfxOpaque3DGeometry.hpp
        bgfx/BgfxCascadedDirectionalShadowResources.cpp
        bgfx/BgfxCascadedDirectionalShadowResources.hpp
        bgfx/BgfxSpotLightShadowResources.cpp
        bgfx/BgfxSpotLightShadowResources.hpp
        bgfx/BgfxPointLightShadowResources.cpp
        bgfx/BgfxPointLightShadowResources.hpp
        bgfx/BgfxOpaque3DShader.cpp
        bgfx/BgfxOpaque3DShader.hpp
        bgfx/BgfxParticle3DGeometry.cpp
        bgfx/BgfxParticle3DGeometry.hpp
        bgfx/BgfxParticle3DShader.cpp
        bgfx/BgfxParticle3DShader.hpp
        bgfx/BgfxResourceSlotGeneration.hpp
        bgfx/BgfxSprite2DGeometry.cpp
        bgfx/BgfxSprite2DGeometry.hpp
        bgfx/BgfxSprite2DShader.cpp
        bgfx/BgfxSprite2DShader.hpp
        bgfx/BgfxSurfaceFramePlanner.cpp
        bgfx/BgfxSurfaceFramePlanner.hpp
        bgfx/BgfxTransientFrameBudget.cpp
        bgfx/BgfxTransientFrameBudget.hpp
        bgfx/BgfxTexture2DUpload.cpp
        bgfx/BgfxTexture2DUpload.hpp
        bgfx/BgfxVideoDecode.cpp
        bgfx/BgfxVideoDecode.hpp
        bgfx/BgfxUIAtlasTexture.cpp
        bgfx/BgfxUIAtlasTexture.hpp
        bgfx/BgfxUIDisplayGeometry.cpp
        bgfx/BgfxUIDisplayGeometry.hpp
        bgfx/BgfxUIImageShader.cpp
        bgfx/BgfxUIImageShader.hpp
        bgfx/BgfxUITexturedShader.cpp
        bgfx/BgfxUITexturedShader.hpp
    )
    add_library(Tina::RenderBgfx ALIAS tina_render_bgfx)

    target_compile_features(tina_render_bgfx PUBLIC cxx_std_23)
    if(TINA_BGFX_D3D11_ONLY)
        target_compile_definitions(tina_render_bgfx PRIVATE TINA_BGFX_D3D11_ONLY=1)
    endif()
    target_include_directories(tina_render_bgfx PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/src/integration
    )
    target_link_libraries(tina_render_bgfx
        PUBLIC
            Tina::Render
        PRIVATE
            "$<BUILD_INTERFACE:Tina::ProjectOptions>"
            Tina::WindowSurfaceIntegration
            TinaBgfxRuntime::bgfx
            TinaBgfxRuntime::bx
    )
    set_target_properties(tina_render_bgfx PROPERTIES
        CXX_EXTENSIONS OFF
        EXPORT_NAME RenderBgfx
    )
    include(TinaBgfxEmbeddedShaders)
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_postprocess
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_postprocess.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_postprocess.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_postprocess.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_postprocess.sh"
    )
    if(TINA_RENDER_BGFX_MOBILE_SHADERS)
        # The shader tables include the essl headers behind this macro. Keeping the
        # option and the macro in one place means a table can never reference a header
        # the cook step did not produce.
        target_compile_definitions(tina_render_bgfx PRIVATE TINA_RENDER_BGFX_MOBILE_SHADERS=1)
    endif()
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_ui_textured_quad
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_ui_textured_quad.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_ui_textured_quad.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_ui_textured_quad.def.sc"
    )
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_ui_image_quad
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_ui_image_quad.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_ui_image_quad.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_ui_image_quad.def.sc"
    )
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_opaque3d_mr
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_opaque3d_mr.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_opaque3d_mr.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_opaque3d_mr.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_mesh3d.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_lighting_limits.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_alpha_mask.sh"
    )
    tina_add_bgfx_embedded_vertex_shader(
        tina_render_bgfx
        tina_opaque3d_skinned
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_opaque3d_skinned.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_opaque3d_skinned.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_skin_palette.sh"
    )
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_opaque3d_csm_depth
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_opaque3d_csm_depth.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_opaque3d_csm_depth.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_opaque3d_csm_depth.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_alpha_mask.sh"
    )
    tina_add_bgfx_embedded_vertex_shader(
        tina_render_bgfx
        tina_opaque3d_skinned_depth
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_opaque3d_skinned_depth.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_opaque3d_csm_depth.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_skin_palette.sh"
    )
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_sprite2d_fixture
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_sprite2d_fixture.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_sprite2d_fixture.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_sprite2d_fixture.def.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_sprite2d.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_lighting_limits.sh"
    )
    tina_add_bgfx_embedded_shader(
        tina_render_bgfx
        tina_particle3d
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/vs_tina_particle3d.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/fs_tina_particle3d.sc"
        "${CMAKE_CURRENT_SOURCE_DIR}/bgfx/shaders/tina_particle3d.def.sc"
    )
endif()
