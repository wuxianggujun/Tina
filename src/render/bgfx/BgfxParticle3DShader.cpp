#include "BgfxParticle3DShader.hpp"

#include <tina/render/RenderErrors.hpp>

#include "BgfxEmbeddedShader.hpp"

#if !defined(TINA_BGFX_D3D11_ONLY)

#include "fs_tina_particle3d_glsl.bin.h"
#include "fs_tina_particle3d_spv.bin.h"
#include "vs_tina_particle3d_glsl.bin.h"
#include "vs_tina_particle3d_spv.bin.h"

#endif

#if BX_PLATFORM_WINDOWS
#include "fs_tina_particle3d_dxbc.bin.h"
#include "vs_tina_particle3d_dxbc.bin.h"
#endif

#if defined(TINA_RENDER_BGFX_MOBILE_SHADERS)
#include "fs_tina_particle3d_essl.bin.h"
#include "fs_tina_particle3d_mtl.bin.h"
#include "vs_tina_particle3d_essl.bin.h"
#include "vs_tina_particle3d_mtl.bin.h"
#endif

namespace Tina::Render::Bgfx::ShaderDetail {
namespace {

constexpr bgfx::EmbeddedShader EmbeddedShaders[] = {
    TINA_EMBEDDED_SHADER(vs_tina_particle3d),
    TINA_EMBEDDED_SHADER(fs_tina_particle3d),
    BGFX_EMBEDDED_SHADER_END()
};

[[nodiscard]] Core::Error unsupportedShaderError()
{
    Core::Error error{RenderErrorCode::DeviceInitializationFailed,
                      "The active bgfx renderer has no cooked Tina 3D particle shader"};
    error.addContext("createParticle3DProgram");
    return error;
}

} // namespace

Core::Result<bgfx::ProgramHandle> createParticle3DProgram()
{
    const bgfx::RendererType::Enum renderer = bgfx::getRendererType();
    const bgfx::ShaderHandle vertexShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, "vs_tina_particle3d");
    if (!bgfx::isValid(vertexShader))
    {
        return Core::failure(unsupportedShaderError());
    }

    const bgfx::ShaderHandle fragmentShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, "fs_tina_particle3d");
    if (!bgfx::isValid(fragmentShader))
    {
        bgfx::destroy(vertexShader);
        return Core::failure(unsupportedShaderError());
    }

    const bgfx::ProgramHandle program = bgfx::createProgram(vertexShader, fragmentShader, false);
    bgfx::destroy(vertexShader);
    bgfx::destroy(fragmentShader);
    if (!bgfx::isValid(program))
    {
        return Core::failure(RenderErrorCode::DeviceInitializationFailed,
                             "bgfx rejected the Tina 3D particle shader program");
    }
    return program;
}

} // namespace Tina::Render::Bgfx::ShaderDetail
