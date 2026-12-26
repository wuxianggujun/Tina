#include "BgfxOpaque3DShader.hpp"

#include <tina/render/RenderErrors.hpp>

#include "BgfxEmbeddedShader.hpp"

#if !defined(TINA_BGFX_D3D11_ONLY)

#include "fs_tina_opaque3d_mr_glsl.bin.h"
#include "fs_tina_opaque3d_mr_spv.bin.h"
#include "fs_tina_opaque3d_csm_depth_glsl.bin.h"
#include "fs_tina_opaque3d_csm_depth_spv.bin.h"
#include "vs_tina_opaque3d_mr_glsl.bin.h"
#include "vs_tina_opaque3d_mr_spv.bin.h"
#include "vs_tina_opaque3d_csm_depth_glsl.bin.h"
#include "vs_tina_opaque3d_csm_depth_spv.bin.h"
#include "vs_tina_opaque3d_skinned_glsl.bin.h"
#include "vs_tina_opaque3d_skinned_spv.bin.h"
#include "vs_tina_opaque3d_skinned_depth_glsl.bin.h"
#include "vs_tina_opaque3d_skinned_depth_spv.bin.h"

#endif

#if BX_PLATFORM_WINDOWS
#include "fs_tina_opaque3d_mr_dxbc.bin.h"
#include "fs_tina_opaque3d_csm_depth_dxbc.bin.h"
#include "vs_tina_opaque3d_mr_dxbc.bin.h"
#include "vs_tina_opaque3d_csm_depth_dxbc.bin.h"
#include "vs_tina_opaque3d_skinned_dxbc.bin.h"
#include "vs_tina_opaque3d_skinned_depth_dxbc.bin.h"
#endif

#if defined(TINA_RENDER_BGFX_MOBILE_SHADERS)
#include "fs_tina_opaque3d_mr_essl.bin.h"
#include "fs_tina_opaque3d_mr_mtl.bin.h"
#include "fs_tina_opaque3d_csm_depth_essl.bin.h"
#include "fs_tina_opaque3d_csm_depth_mtl.bin.h"
#include "vs_tina_opaque3d_mr_essl.bin.h"
#include "vs_tina_opaque3d_mr_mtl.bin.h"
#include "vs_tina_opaque3d_csm_depth_essl.bin.h"
#include "vs_tina_opaque3d_csm_depth_mtl.bin.h"
#include "vs_tina_opaque3d_skinned_essl.bin.h"
#include "vs_tina_opaque3d_skinned_mtl.bin.h"
#include "vs_tina_opaque3d_skinned_depth_essl.bin.h"
#include "vs_tina_opaque3d_skinned_depth_mtl.bin.h"
#endif

namespace Tina::Render::Bgfx::ShaderDetail {
namespace {

constexpr bgfx::EmbeddedShader EmbeddedShaders[] = {
    TINA_EMBEDDED_SHADER(vs_tina_opaque3d_mr),
    TINA_EMBEDDED_SHADER(fs_tina_opaque3d_mr),
    TINA_EMBEDDED_SHADER(vs_tina_opaque3d_skinned),
    TINA_EMBEDDED_SHADER(vs_tina_opaque3d_csm_depth),
    TINA_EMBEDDED_SHADER(vs_tina_opaque3d_skinned_depth),
    TINA_EMBEDDED_SHADER(fs_tina_opaque3d_csm_depth),
    BGFX_EMBEDDED_SHADER_END()
};

[[nodiscard]] Core::Error unsupportedShaderError(const char* context)
{
    Core::Error error{RenderErrorCode::DeviceInitializationFailed,
                      "The active bgfx renderer has no cooked Tina Opaque3D shader"};
    error.addContext(context);
    return error;
}

[[nodiscard]] Core::Result<bgfx::ProgramHandle> createEmbeddedProgram(const char* vertexName,
                                                                      const char* fragmentName,
                                                                      const char* context)
{
    const bgfx::RendererType::Enum renderer = bgfx::getRendererType();
    const bgfx::ShaderHandle vertexShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, vertexName);
    if (!bgfx::isValid(vertexShader))
    {
        return Core::failure(unsupportedShaderError(context));
    }

    const bgfx::ShaderHandle fragmentShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, fragmentName);
    if (!bgfx::isValid(fragmentShader))
    {
        bgfx::destroy(vertexShader);
        return Core::failure(unsupportedShaderError(context));
    }

    const bgfx::ProgramHandle program = bgfx::createProgram(vertexShader, fragmentShader, false);
    bgfx::destroy(vertexShader);
    bgfx::destroy(fragmentShader);
    if (!bgfx::isValid(program))
    {
        return Core::failure(RenderErrorCode::DeviceInitializationFailed,
                             "bgfx rejected the Tina Opaque3D shader program");
    }
    return program;
}

[[nodiscard]] Core::Result<bgfx::ShaderHandle> createEmbeddedVertexShader(const char* vertexName,
                                                                          const char* context)
{
    const bgfx::RendererType::Enum renderer = bgfx::getRendererType();
    const bgfx::ShaderHandle vertexShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, vertexName);
    if (!bgfx::isValid(vertexShader))
    {
        return Core::failure(unsupportedShaderError(context));
    }
    return vertexShader;
}

} // namespace

Core::Result<bgfx::ShaderHandle> createOpaque3DMrVertexShader()
{
    return createEmbeddedVertexShader("vs_tina_opaque3d_mr", "createOpaque3DMrVertexShader");
}

Core::Result<bgfx::ShaderHandle> createOpaque3DSkinnedVertexShader()
{
    return createEmbeddedVertexShader("vs_tina_opaque3d_skinned",
                                      "createOpaque3DSkinnedVertexShader");
}

Core::Result<bgfx::ProgramHandle> createOpaque3DMrProgram()
{
    return createEmbeddedProgram("vs_tina_opaque3d_mr", "fs_tina_opaque3d_mr",
                                 "createOpaque3DMrProgram");
}

Core::Result<bgfx::ProgramHandle> createOpaque3DSkinnedMrProgram()
{
    // Shares the fs_tina_opaque3d_mr fragment stage: skinned meshes receive the
    // full Cook-Torrance GGX + IBL + shadow shading path.
    return createEmbeddedProgram("vs_tina_opaque3d_skinned", "fs_tina_opaque3d_mr",
                                 "createOpaque3DSkinnedMrProgram");
}

Core::Result<bgfx::ProgramHandle> createOpaque3DCascadedShadowDepthProgram()
{
    return createEmbeddedProgram("vs_tina_opaque3d_csm_depth",
                                 "fs_tina_opaque3d_csm_depth",
                                 "createOpaque3DCascadedShadowDepthProgram");
}

Core::Result<bgfx::ProgramHandle> createOpaque3DSkinnedShadowDepthProgram()
{
    return createEmbeddedProgram("vs_tina_opaque3d_skinned_depth",
                                 "fs_tina_opaque3d_csm_depth",
                                 "createOpaque3DSkinnedShadowDepthProgram");
}

} // namespace Tina::Render::Bgfx::ShaderDetail
