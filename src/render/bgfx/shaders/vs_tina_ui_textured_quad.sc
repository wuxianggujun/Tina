$input a_position, a_color0, a_texcoord0, a_texcoord1, a_texcoord2
$output v_color0, v_texcoord0, v_shapeParams, v_cornerRadii

#include <bgfx_shader.sh>

void main()
{
    // Exact fractional glyph edges; only the shared run origin may be snapped.
    gl_Position = mul(u_modelViewProj, vec4(a_position, 0.0, 1.0));
    v_color0 = a_color0;
    v_texcoord0 = a_texcoord0;
    v_shapeParams = a_texcoord1;
    v_cornerRadii = a_texcoord2;

    // Noncircular ellipses have no corner radii. Reuse that varying for
    // the two hole limits, the axis switch and the conservative inner disk.
    if (a_texcoord1.z <= -1.0 && a_texcoord1.x != a_texcoord1.y)
    {
        vec2 r = a_texcoord1.xy * 0.5;
        float stroke = -a_texcoord1.z - 1.0;
        float minorRadius = min(r.x, r.y);
        v_cornerRadii = vec4(0.0, 0.0, 0.0, 0.0);
        if (stroke > 0.0 && stroke < minorRadius)
        {
            // Beyond the tip's curvature radius the two offsets meet
            // before the nominal endpoint. Only the longer axis can cusp.
            vec2 limits = r - stroke;
            float majorRadius = max(r.x, r.y);
            float ratio = minorRadius / majorRadius;
            float fraction = stroke / minorRadius;
            if (fraction > ratio)
            {
                float cusp = majorRadius * sqrt((1.0 - ratio * ratio) * (1.0 - fraction * fraction));
                limits = r.x > r.y ? vec2(cusp, limits.y) : vec2(limits.x, cusp);
            }
            // At the 45 degree normal the inset cancels in x - y.
            float turn = (r.x * r.x - r.y * r.y) / length(r);
            float scale = 1.0 - fraction;
            v_cornerRadii = vec4(limits, turn, scale * scale);
        }
    }
}
