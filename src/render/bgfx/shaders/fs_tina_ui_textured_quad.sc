$input v_color0, v_texcoord0, v_shapeParams, v_cornerRadii

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

float medianDistance(vec3 distance)
{
    return max(min(distance.r, distance.g), min(max(distance.r, distance.g), distance.b));
}

float glyphCoverage(vec2 uv, float rangePx, vec4 limits)
{
    vec2 safeUv = clamp(uv, limits.xy, limits.zw);
    vec3 distances = texture2DLod(s_texColor, safeUv, 0.0).rgb;
    return clamp(rangePx * (medianDistance(distances) - 0.5) + 0.5, 0.0, 1.0);
}

float msdfCoverage(vec2 uv, vec2 unitRange, vec4 limits)
{
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    vec2 screenTexSize = vec2(1.0, 1.0) / max(abs(dx) + abs(dy), vec2(0.00000001, 0.00000001));
    float rangePx = 0.5 * dot(unitRange, screenTexSize);
    // Interpolated UV derivatives can straddle a cutoff within one glyph.
    // Skip the extra taps when their smoothstep weight is below 0.000003.
    const float rangeTolerance = 0.0005;
    if (rangePx >= 2.0 - rangeTolerance)
    {
        return glyphCoverage(uv, rangePx, limits);
    }

    // A center sample can miss a thin stem. Integrate four subpixels when
    // the MSDF range spans less than two pixels. Keep the quadrants disjoint:
    // moving them toward the center would double-count the middle of a stem.
    float subRange = max(2.0 * rangePx, 1.0);
    vec2 a = (dx + dy) * 0.25;
    vec2 b = (dx - dy) * 0.25;
    float coverage = 0.25 * (glyphCoverage(uv - a, subRange, limits) +
                             glyphCoverage(uv + a, subRange, limits) +
                             glyphCoverage(uv - b, subRange, limits) +
                             glyphCoverage(uv + b, subRange, limits));
    if (rangePx <= 1.5 + rangeTolerance)
    {
        return coverage;
    }
    return mix(coverage, glyphCoverage(uv, rangePx, limits), smoothstep(1.5, 2.0, rangePx));
}

float ellipseSignedDistance(vec2 localPoint, vec2 halfExtent)
{
    vec2 safeHalfExtent = max(halfExtent, vec2(0.0001, 0.0001));
    vec2 normalized = localPoint / safeHalfExtent;
    float normalizedLength = length(normalized);
    float gradientLength = length(
        localPoint / (safeHalfExtent * safeHalfExtent));
    float minimumExtent = min(safeHalfExtent.x, safeHalfExtent.y);
    float approximateDistance = -minimumExtent;
    if (gradientLength > 0.0001)
    {
        approximateDistance = normalizedLength *
                              (normalizedLength - 1.0) /
                              gradientLength;
    }
    return max(approximateDistance, -minimumExtent);
}

// Integral of a square pixel cut by a straight edge. The projected pixel
// density is trapezoidal (triangular at 45 degrees, flat on axis).
vec2 lineEdgeCoverage(vec2 distance, vec2 major, vec2 minor)
{
    vec2 depth = max(0.5 * (major + minor) - abs(distance), vec2(0.0, 0.0));
    vec2 ramp = min(depth, minor);
    vec2 tail = (depth - ramp + 0.5 * ramp * ramp / minor) / major;
    return 0.5 + sign(distance) * (0.5 - tail);
}

void main()
{
    if (v_shapeParams.z < 0.0 && v_shapeParams.z > -1.0)
    {
        // UVs measure perpendicular distances, including under nonuniform DPI.
        vec2 dx = abs(dFdx(v_texcoord0));
        vec2 dy = abs(dFdy(v_texcoord0));
        vec2 epsilon = vec2(0.00001, 0.00001);
        vec2 major = max(max(dx, dy), epsilon);
        vec2 minor = max(min(dx, dy), epsilon);
        vec2 nearEdge = lineEdgeCoverage(v_texcoord0, major, minor);
        vec2 farEdge = lineEdgeCoverage(v_texcoord0 - v_shapeParams.xy, major, minor);
        vec2 overlap = nearEdge - farEdge;
        gl_FragColor = v_color0 * (overlap.x * overlap.y);
        return;
    }
    if (v_shapeParams.w > 0.5 && v_shapeParams.w < 1.5)
    {
        gl_FragColor = v_color0 * msdfCoverage(v_texcoord0, v_shapeParams.xy, v_cornerRadii);
        return;
    }
    vec4 sampled = texture2D(s_texColor, v_texcoord0);
    if (v_shapeParams.w > 3.5)
    {
        // Authored color bitmaps support tint. Both inputs are premultiplied.
        gl_FragColor = sampled * v_color0;
        return;
    }
    if (v_shapeParams.w > 2.5)
    {
        gl_FragColor = v_color0 * sampled.a;
        return;
    }
    if (v_shapeParams.w > 1.5)
    {
        // Color glyphs are already premultiplied. Text tint changes opacity
        // only; black text must not turn an Emoji black.
        gl_FragColor = sampled * v_color0.a;
        return;
    }
    float coverage = sampled.r;
    float shapeParameter = v_shapeParams.z;
    if (shapeParameter < 0.0)
    {
        vec2 halfExtent = v_shapeParams.xy * 0.5;
        vec2 localPoint = (v_texcoord0 - vec2(0.5, 0.5)) * v_shapeParams.xy;
        float signedDistance = ellipseSignedDistance(localPoint, halfExtent);
        float outerCoverage = clamp(0.5 - signedDistance, 0.0, 1.0);
        float strokeWidth = max(-shapeParameter - 1.0, 0.0);
        if (strokeWidth > 0.0 &&
            strokeWidth < min(halfExtent.x, halfExtent.y))
        {
            // Offset the outer screen-space signed distance instead of shrinking
            // both ellipse axes. This keeps the inward band width uniform for
            // non-circular ellipses and anisotropic logical-to-pixel projection.
            float innerCoverage = clamp(
                0.5 - (signedDistance + strokeWidth), 0.0, 1.0);
            outerCoverage = clamp(outerCoverage - innerCoverage, 0.0, 1.0);
        }
        coverage *= outerCoverage;
    }
    else if (shapeParameter > 0.0)
    {
        vec2 halfExtent = v_shapeParams.xy * 0.5;
        vec2 localPoint = (v_texcoord0 - vec2(0.5, 0.5)) * v_shapeParams.xy;
        float radius = localPoint.x > 0.0
            ? (localPoint.y > 0.0 ? v_cornerRadii.z : v_cornerRadii.y)
            : (localPoint.y > 0.0 ? v_cornerRadii.w : v_cornerRadii.x);
        vec2 outside = abs(localPoint) - (halfExtent - vec2(radius, radius));
        float distance = length(max(outside, vec2(0.0, 0.0)))
                       + min(max(outside.x, outside.y), 0.0) - radius;
        coverage *= clamp(0.5 - distance, 0.0, 1.0);
    }
    gl_FragColor = v_color0 * coverage;
}
