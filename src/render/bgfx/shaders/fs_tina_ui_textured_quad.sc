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
    // At 2:1 minification each pixel still spans two atlas texels per axis.
    // Decode their quadrants before averaging: a single bilinear sample can
    // mix different MSDF edges before the median, thinning stroke junctions.
    const float fourTapEnd = 2.0;
    const float singleTapStart = 2.5;
    // Interpolated UV derivatives can straddle a cutoff within one glyph.
    // Skip the extra taps when their smoothstep weight is below 0.000003.
    const float rangeTolerance = 0.0005;
    // A single initialized result avoids FXC's X4000 on early returns.
    float coverage = 0.0;
    if (rangePx >= singleTapStart - rangeTolerance)
    {
        coverage = glyphCoverage(uv, rangePx, limits);
    }
    else
    {
        // Keep the quadrants disjoint to avoid counting thin stems twice.
        float subRange = max(2.0 * rangePx, 1.0);
        vec2 a = (dx + dy) * 0.25;
        vec2 b = (dx - dy) * 0.25;
        coverage = 0.25 * (glyphCoverage(uv - a, subRange, limits) +
                           glyphCoverage(uv + a, subRange, limits) +
                           glyphCoverage(uv - b, subRange, limits) +
                           glyphCoverage(uv + b, subRange, limits));
        if (rangePx > fourTapEnd + rangeTolerance)
        {
            coverage = mix(coverage, glyphCoverage(uv, rangePx, limits),
                           smoothstep(fourTapEnd, singleTapStart, rangePx));
        }
    }
    return coverage;
}

// Integrate a boundary pixel folded into one quadrant, along the shallower axis.
float diskEdgeCoverage(vec2 lo, vec2 hi, float radius)
{
    if (lo.x == 0.0 && lo.y == 0.0 && radius <= min(hi.x, hi.y))
    {
        // The whole quadrant fits in this pixel, including subpixel holes.
        return 0.7853981634 * radius * radius / (hi.x * hi.y);
    }

    // Split into a full strip, the arc between the two horizontal edges,
    // and an empty strip. Only the arc needs two-point Gauss quadrature.
    vec2 heights = vec2(hi.y, lo.y);
    vec2 ends = sqrt(max((radius - heights) * (radius + heights), vec2(0.0, 0.0)));
    ends = clamp(ends, vec2(lo.x, lo.x), vec2(hi.x, hi.x));
    float span = ends.y - ends.x;
    vec2 taps = ends.x + span * vec2(0.2113248654, 0.7886751346);
    vec2 arc = sqrt(max((radius - taps) * (radius + taps), vec2(0.0, 0.0)));
    vec2 size = hi - lo;
    float area = (ends.x - lo.x) * size.y + span * (0.5 * (arc.x + arc.y) - lo.y);
    return clamp(area / (size.x * size.y), 0.0, 1.0);
}

float circleCoverage(vec2 uv, float radius, float strokeWidth)
{
    vec2 center = abs(floor(uv * (2.0 * radius)) + 0.5 - radius);
    vec2 p = vec2(min(center.x, center.y), max(center.x, center.y));
    // Geometry clamps the stroke to the projected radius.
    float inner = strokeWidth > 0.0 ? radius - strokeWidth : 0.0;
    if (radius >= 2.0 && (inner == 0.0 || inner >= 2.0))
    {
        // Approximate both arcs by parallel lines. The mean sag over a
        // unit interval is 1/(24*r). Scale distances and the pixel projection
        // by r so both edges share a single reciprocal. The center pixel is
        // far from either edge, so a half-pixel minimum avoids a zero normal.
        float r2 = max(dot(p, p), 0.25);
        vec2 d = vec2(radius, inner) * sqrt(r2) - (r2 + 1.0 / 24.0);
        vec2 extent = max(p, vec2(0.01, 0.5));
        vec2 depth = max(0.5 * (extent.x + extent.y) - abs(d), vec2(0.0, 0.0));
        vec2 ramp = min(depth, extent.xx);
        vec2 tail = ((depth - ramp) * extent.x + 0.5 * ramp * ramp) / (extent.x * extent.y);
        float outerArea = d.x < 0.0 ? tail.x : 1.0 - tail.x;
        float innerArea = d.y < 0.0 ? tail.y : 1.0 - tail.y;
        return clamp(outerArea - innerArea, 0.0, 1.0);
    }

    // Small disks and holes can cross both sides of the same pixel. Fold
    // the center row/column at the axis and normalize by the folded area.
    vec2 lo = max(p - 0.5, vec2(0.0, 0.0));
    vec2 hi = p + 0.5;
    float nearSq = dot(lo, lo);
    float farSq = dot(hi, hi);
    float outerSq = radius * radius;
    float innerSq = inner * inner;
    if (nearSq >= outerSq || farSq <= innerSq)
    {
        return 0.0;
    }
    float area = farSq <= outerSq ? 1.0 : diskEdgeCoverage(lo, hi, radius);
    if (nearSq < innerSq)
    {
        area -= diskEdgeCoverage(lo, hi, inner);
    }
    return max(area, 0.0);
}

// Map a folded pixel to the unit disk. Nonuniform scaling preserves the area fraction.
float filledEllipseCoverage(vec2 p, vec2 radius)
{
    vec2 hi = (p + 0.5) / radius;
    if (dot(hi, hi) <= 1.0)
    {
        return 1.0;
    }
    vec2 lo = max(p - 0.5, vec2(0.0, 0.0)) / radius;
    if (dot(lo, lo) >= 1.0)
    {
        return 0.0;
    }
    // Choose the integration axis at the near corner. The far corner
    // can touch both axes' limits even for a very narrow ellipse.
    bool swapAxes = lo.x > lo.y || (lo.x == lo.y && hi.x > hi.y);
    return diskEdgeCoverage(swapAxes ? lo.yx : lo, swapAxes ? hi.yx : hi, 1.0);
}

// Fraction of the folded pixel inside the hole. The parallel curve of
// an ellipse is generally not an ellipse with two smaller radii.
float ellipseHoleCoverage(vec2 p, vec2 radius, float stroke, vec4 inset)
{
    // Switch integration axes where the inward offset has a 45 degree normal.
    bool swapAxes = p.x - p.y > inset.z;
    vec2 r = swapAxes ? radius.yx : radius;
    vec2 center = swapAxes ? p.yx : p;
    vec2 lo = max(center - 0.5, vec2(0.0, 0.0));
    vec2 hi = center + 0.5;
    float ratio = r.y / r.x;
    float fraction = stroke / r.y;
    float endX = swapAxes ? inset.y : inset.x;
    float span = min(hi.x, endX) - lo.x;
    if (span <= 0.0 || lo.y >= r.y - stroke)
    {
        return 0.0;
    }

    // For outer contact (rx*u, ry*sqrt(1-u*u)), the inward normal
    // reaches normalized x = u*(1-k/d), d = sqrt(1+e*u*u). Start on
    // the concave side from below or the convex side from above so
    // Newton stays on the monotone part even when a cusp forms.
    float x = (lo.x + 0.5 * span) / r.x;
    float k = fraction * ratio * ratio;
    float e = ratio * ratio - 1.0;
    float u = ratio < 1.0 ? x / (1.0 - k) : x + stroke / r.x;
    for (int i = 0; i < 3; ++i)
    {
        float inv = inversesqrt(1.0 + e * u * u);
        u += (x - u * (1.0 - k * inv)) / max(1.0 - k * inv * inv * inv, 0.000001);
    }

    // Approximate the arc by its tangent at the span midpoint, shifted
    // by the mean quadratic sag |y''| * span^2 / 24. Clip both tails of
    // this line against the pixel before normalizing the covered area.
    float d = sqrt(1.0 + e * u * u);
    float slopeScale = inversesqrt(max(1.0 - u * u, 0.0000001));
    float slopeSpan = span * ratio * slopeScale;
    float sag = slopeSpan * slopeSpan * slopeScale / (24.0 * r.y * max(1.0 - k / (d * d * d), 0.00001));
    float mid = (r.y * (1.0 - x * u) - stroke * d) * slopeScale - sag;
    float rise = max(slopeSpan * u, 0.00001);
    vec2 delta = mid - vec2(lo.y, hi.y);
    vec2 tail = max(0.5 * rise - abs(delta), vec2(0.0, 0.0));
    float mean = clamp(delta.x, 0.0, hi.y - lo.y) + (tail.x * tail.x - tail.y * tail.y) / (2.0 * rise);
    return clamp(mean * span / ((hi.x - lo.x) * (hi.y - lo.y)), 0.0, 1.0);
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

// Rect bounds are integer pixels. Integrate the portion outside the arc
// over one pixel, using the shallower axis to avoid a vertical tangent.
float cornerCut(vec2 inset, float radius)
{
    float x = radius - max(inset.x, inset.y);
    float y = radius - min(inset.x, inset.y);
    if (x <= 0.0 || x * x + y * y <= radius * radius)
    {
        return 0.0;
    }
    if (radius <= 1.0)
    {
        // The entire missing quarter-square fits inside this pixel.
        return (1.0 - 0.7853981634) * radius * radius;
    }

    // Clip the integration interval at the top and bottom of the pixel.
    // On the diagonal integrate only up to 45 degrees and mirror the area.
    // This bounds the slope by one even for radii just above one pixel.
    vec2 heights = vec2(y, y - 1.0);
    vec2 limits = sqrt(max((radius - heights) * (radius + heights), vec2(0.0, 0.0)));
    if (x == y)
    {
        limits.y = radius * 0.7071067812;
    }
    float start = max(x - 1.0, 0.0);
    limits = clamp(limits, vec2(start, start), vec2(x, x));
    // Two-point Gauss quadrature for the arc, plus the fully cut tail
    // (a square on the diagonal, a strip elsewhere).
    float span = limits.y - limits.x;
    vec2 taps = limits.x + span * vec2(0.2113248654, 0.7886751346);
    vec2 arc = sqrt(max((radius - taps) * (radius + taps), vec2(0.0, 0.0)));
    float area = span * (y - 0.5 * (arc.x + arc.y));
    float tail = x - limits.y;
    return x == y ? tail * tail + 2.0 * area : tail + area;
}

float roundedCoverage(vec2 uv, vec2 extent, float maxRadius, vec4 radii)
{
    vec2 first = floor(uv * extent);
    vec2 last = extent - first - vec2(1.0, 1.0);
    vec2 inset = min(first, last);
    if (max(inset.x, inset.y) >= maxRadius)
    {
        return 1.0;
    }

    // An odd-sized pill can have two arcs in its middle row or column.
    // For a one-pixel strip even the opposite edge can contribute.
    vec2 side = first.y <= last.y ? radii.xy : radii.wz;
    float radius = first.x <= last.x ? side.x : side.y;
    float cut = cornerCut(inset, radius);
    if (first.x == last.x || first.y == last.y)
    {
        if (min(extent.x, extent.y) == 1.0)
        {
            vec4 mask = vec4(first.x, last.x, last.x, first.x) + vec4(first.y, first.y, last.y, last.y);
            vec4 activeRadii = max(radii - mask, vec4(0.0, 0.0, 0.0, 0.0));
            return 1.0 - (1.0 - 0.7853981634) * dot(activeRadii, activeRadii);
        }
        float other = first.x == last.x ? side.y : (first.x < last.x ? radii.w : radii.z);
        cut += cornerCut(inset, other);
    }
    return clamp(1.0 - cut, 0.0, 1.0);
}

void main()
{
    if (v_shapeParams.z > 0.0)
    {
        gl_FragColor = v_color0 * roundedCoverage(v_texcoord0, v_shapeParams.xy, v_shapeParams.z, v_cornerRadii);
        return;
    }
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
    if (v_shapeParams.z <= -1.0)
    {
        vec2 halfExtent = v_shapeParams.xy * 0.5;
        float strokeWidth = -v_shapeParams.z - 1.0;
        float coverage;
        if (halfExtent.x == halfExtent.y)
        {
            coverage = circleCoverage(v_texcoord0, halfExtent.x, strokeWidth);
        }
        else
        {
            vec2 p = abs(floor(v_texcoord0 * v_shapeParams.xy) + 0.5 - halfExtent);
            coverage = filledEllipseCoverage(p, halfExtent);
            // The vertex shader supplies hole limits in pixels. Test a
            // limit, since the squared inner scale can underflow first.
            vec4 inset = v_cornerRadii;
            if (inset.x > 0.0 && coverage > 0.0)
            {
                // Uniform shrinking leaves at least the requested inset
                // everywhere. Skip pixels wholly inside this smaller disk.
                vec2 farCorner = (p + 0.5) / halfExtent;
                if (dot(farCorner, farCorner) <= inset.w)
                {
                    coverage = 0.0;
                }
                else
                {
                    // A convex contour inside a unit pixel is bounded by
                    // its perimeter. Keep vanishing strokes transparent
                    // even when the two area estimates round differently.
                    float hole = ellipseHoleCoverage(p, halfExtent, strokeWidth, inset);
                    coverage = clamp(coverage - hole, 0.0, 4.0 * strokeWidth);
                }
            }
        }
        gl_FragColor = v_color0 * coverage;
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
    gl_FragColor = v_color0 * sampled.r;
}
