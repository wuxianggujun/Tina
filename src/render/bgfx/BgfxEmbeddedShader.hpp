#pragma once

#include <bgfx/embedded_shader.h>

// Private profile table shared by every embedded program. Keep it in sync
// with tina_bgfx_shader_profiles. Both Windows APIs accept the SM5 DXBC path.
#define TINA_SHADER_DATA(api, name, suffix) {bgfx::RendererType::api, name##suffix, sizeof(name##suffix)},
#if defined(TINA_BGFX_D3D11_ONLY)
#define TINA_WINDOWS_SHADERS(name) TINA_SHADER_DATA(Direct3D11, name, _dxbc)
#define TINA_PORTABLE_SHADERS(name)
#else
#if BX_PLATFORM_WINDOWS
#define TINA_WINDOWS_SHADERS(name) TINA_SHADER_DATA(Direct3D11, name, _dxbc) TINA_SHADER_DATA(Direct3D12, name, _dxbc)
#else
#define TINA_WINDOWS_SHADERS(name)
#endif
#define TINA_PORTABLE_SHADERS(name) TINA_SHADER_DATA(OpenGL, name, _glsl) TINA_SHADER_DATA(Vulkan, name, _spv)
#endif
#if defined(TINA_RENDER_BGFX_MOBILE_SHADERS)
#define TINA_MOBILE_SHADERS(name) TINA_SHADER_DATA(OpenGLES, name, _essl) TINA_SHADER_DATA(Metal, name, _mtl)
#else
#define TINA_MOBILE_SHADERS(name)
#endif

#define TINA_EMBEDDED_SHADER(name) \
    {#name, {TINA_WINDOWS_SHADERS(name) TINA_PORTABLE_SHADERS(name) TINA_MOBILE_SHADERS(name) \
             {bgfx::RendererType::Count, nullptr, 0}}}
