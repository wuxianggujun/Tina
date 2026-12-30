$input v_color0, v_texcoord0, v_sourceRect

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

void main()
{
    // Not named `sample`: that is a reserved word in GLSL ES 3.0 (a multisample
    // interpolation qualifier), so the ESSL variant of this shader fails to compile
    // with "illegal use of reserved word". Desktop GLSL 330, SPIR-V and HLSL all
    // accepted it, which is why it survived until the OpenGLES profile was cooked.
    vec2 uv = v_texcoord0;
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    if (v_sourceRect.z > 0.0)
    {
        // Texture clamp stops at the page edge, not the icon or NineSlice cut.
        // Collapse single-texel strips to their center even with UV roundoff.
        vec2 halfTexel = vec2(0.5, 0.5) / vec2(textureSize(s_texColor, 0));
        vec2 center = 0.5 * (v_sourceRect.xy + v_sourceRect.zw);
        uv = clamp(uv, min(v_sourceRect.xy + halfTexel, center),
                       max(v_sourceRect.zw - halfTexel, center));
        // Coarser levels can already contain colors from adjacent atlas cells.
        dx = vec2(0.0, 0.0);
        dy = vec2(0.0, 0.0);
    }
    vec4 texel = texture2DGrad(s_texColor, uv, dx, dy);
    texel.rgb *= texel.a;
    gl_FragColor = texel * v_color0;
}
