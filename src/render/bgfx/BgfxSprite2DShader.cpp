#include "BgfxSprite2DShader.hpp"

#include <tina/render/RenderErrors.hpp>

#include "BgfxEmbeddedShader.hpp"

#if !defined(TINA_BGFX_D3D11_ONLY)

#include "fs_tina_sprite2d_fixture_glsl.bin.h"
#include "fs_tina_sprite2d_fixture_spv.bin.h"
#include "vs_tina_sprite2d_fixture_glsl.bin.h"
#include "vs_tina_sprite2d_fixture_spv.bin.h"

#endif

#if BX_PLATFORM_WINDOWS
#include "fs_tina_sprite2d_fixture_dxbc.bin.h"
#include "vs_tina_sprite2d_fixture_dxbc.bin.h"
#endif

#if defined(TINA_RENDER_BGFX_MOBILE_SHADERS)
#include "fs_tina_sprite2d_fixture_essl.bin.h"
#include "fs_tina_sprite2d_fixture_mtl.bin.h"
#include "vs_tina_sprite2d_fixture_essl.bin.h"
#include "vs_tina_sprite2d_fixture_mtl.bin.h"
#endif

namespace Tina::Render::Bgfx::ShaderDetail {
namespace {

constexpr bgfx::EmbeddedShader EmbeddedShaders[] = {
    TINA_EMBEDDED_SHADER(vs_tina_sprite2d_fixture),
    TINA_EMBEDDED_SHADER(fs_tina_sprite2d_fixture),
    BGFX_EMBEDDED_SHADER_END()
};

[[nodiscard]] Core::Error unsupportedShaderError()
{
    Core::Error error{RenderErrorCode::DeviceInitializationFailed,
                      "The active bgfx renderer has no cooked Tina Sprite2D fixture shader"};
    error.addContext("createSprite2DFixtureProgram");
    return error;
}

} // namespace

Core::Result<bgfx::ShaderHandle> createSprite2DVertexShader()
{
    const bgfx::ShaderHandle vertexShader = bgfx::createEmbeddedShader(
        EmbeddedShaders, bgfx::getRendererType(), "vs_tina_sprite2d_fixture");
    if (!bgfx::isValid(vertexShader))
    {
        return Core::failure(unsupportedShaderError());
    }
    return vertexShader;
}

Core::Result<bgfx::ProgramHandle> createSprite2DFixtureProgram()
{
    const bgfx::RendererType::Enum renderer = bgfx::getRendererType();
    const bgfx::ShaderHandle vertexShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, "vs_tina_sprite2d_fixture");
    if (!bgfx::isValid(vertexShader))
    {
        return Core::failure(unsupportedShaderError());
    }

    const bgfx::ShaderHandle fragmentShader =
        bgfx::createEmbeddedShader(EmbeddedShaders, renderer, "fs_tina_sprite2d_fixture");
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
                             "bgfx rejected the Tina Sprite2D fixture shader program");
    }
    return program;
}

} // namespace Tina::Render::Bgfx::ShaderDetail
