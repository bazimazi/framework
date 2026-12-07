// draw2d.bsl: the single draw2d pipeline (SPEC §12.2, src/draw2d/draw2d.h) in the bmf shader
// language (task 3-01), ported operation for operation, in the same evaluation order, from the
// hand-written draw2d.hlsl and draw2d.wgsl, which task 3-03 deleted after 3-02 showed the
// generated HLSL and WGSL render byte-identical images on WARP and SwiftShader. One instance per
// shape (bmf_draw_instance, 48 bytes), drawn as a 4-vertex triangle strip.
//
// Vertex function: places a quad around each kind's shape in target pixels, padded by 1 pixel plus
// the edge softness so the antialiased fringe fits, and passes the shape's parameters (constant
// per instance) to the fragment function.
// Fragment function: evaluates the kind's signed distance d (pixels, negative inside) at the pixel
// center (input.position.xy): rounded box (RECT, SPRITE), circle, capsule (CAPSULE, GLYPH),
// triangle. A stroke s > 0 turns the shape into the band of width s inside its edge. Coverage =
// saturate(0.5 - d / (1 + softness)): every distance is an exact Euclidean distance in target
// pixels (instances are in pixel space, so no derivatives are needed), which makes the result
// independent of the rasterizer's derivative precision and reproducible on the CPU (tests).
// Output: color * texture (SPRITE only; texels premultiplied) * coverage, premultiplied.
// MSDF (font glyphs, task 2-21): the quad has no padding; the distance is the median of the
// texture's three channels (0.5 on the outline, larger inside) times the distance range in target
// pixels, which the instance carries (computed on the CPU from the font size: no derivatives).
//
// Differences from the HLSL forced by the language: f16tof32 is unpack_half2 (low half in .x, high
// in .y); sincos is sin and cos; the sprite texture is read with sample_level at level 0 (the
// texture has one level, so this is HLSL's Sample); the fragment function returns a struct.

uniform(0) draw2d_frame {
    float2 target_size;           // pixels
    float2 inverse_target_size;   // 1 / target_size
};
texture2d(0) sprite_texture;
sampler(0) sprite_sampler;

const uint KIND_RECT = 0;
const uint KIND_CIRCLE = 1;
const uint KIND_CAPSULE = 2;
const uint KIND_TRIANGLE = 3;
const uint KIND_SPRITE = 4;
const uint KIND_GLYPH = 5;
const uint KIND_MSDF = 6;
const uint KIND_ELLIPSE = 7;
const uint KIND_ARC = 8;

struct vs_in {
    float2 position : attr(0);
    float2 size : attr(1);
    float rotation : attr(2);          // radians, y-down pixel space
    float4 color_abgr : attr(3);       // bmf_color bytes in memory order: a, b, g, r
    float4 extra : attr(4);            // uv rect, or the other capsule/triangle points
    uint kind_corner : attr(5);        // kind (bits 0..7) | corner radius f16 (16..31)
    uint stroke_softness : attr(6);    // stroke f16 (0..15) | softness f16 (16..31)
    uint vertex_id : vertex_index;
};

// shape_a / shape_b per kind (pixels):
//   RECT, SPRITE  a = (center.x, center.y, cos, sin), b = (half.x, half.y, corner radius, 0)
//   MSDF          as SPRITE with b.w = the distance range in target pixels
//   ELLIPSE       as RECT with b = (radius.x, radius.y, 0, 0)
//   ARC           a = (center.x, center.y, cos, sin), b = (radius, half width, sin, cos of half the sweep)
//   CIRCLE        a = (center.x, center.y, 0, 0),     b = (radius, 0, 0, 0)
//   CAPSULE/GLYPH a = (a.x, a.y, b.x, b.y),           b = (radius, 0, 0, 0)
//   TRIANGLE      a = (a.x, a.y, b.x, b.y),           b = (c.x, c.y, 0, 0)
struct vs_out {
    float4 position : position;
    float4 color;                      // straight alpha
    float2 uv;                         // SPRITE and MSDF
    flat float4 shape_a;
    flat float4 shape_b;
    flat float2 stroke_softness;
    flat uint kind;
};

struct ps_out {
    float4 color : target(0);
};

vertex vs_out vs_main(vs_in input) {
    float2 corner = float2(float(input.vertex_id & 1u), float(input.vertex_id >> 1u));   // strip: (0,0) (1,0) (0,1) (1,1)
    uint kind = input.kind_corner & 0xFFu;
    float2 stroke_softness = unpack_half2(input.stroke_softness);
    float stroke = stroke_softness.x;
    float softness = stroke_softness.y;
    float pad = kind == KIND_MSDF ? 0.0 : 1.0 + softness;
    vs_out output;
    output.uv = float2(0.5, 0.5);
    float2 pixel;
    if (kind == KIND_CAPSULE || kind == KIND_GLYPH) {
        // Segment a..b with radius r: a box from a - (r + pad) dir to b + (r + pad) dir, 2 (r + pad) wide.
        float2 a = input.position;
        float2 b = input.extra.xy;
        float radius = input.size.y * 0.5;
        float2 axis = b - a;
        float axis_length = length(axis);
        float2 direction = axis_length > 0.0 ? axis / axis_length : float2(1.0, 0.0);
        float2 normal = float2(-direction.y, direction.x);
        float reach = radius + pad;
        pixel = a + direction * lerp(-reach, axis_length + reach, corner.x) + normal * lerp(-reach, reach, corner.y);
        output.shape_a = float4(a, b);
        output.shape_b = float4(radius, 0.0, 0.0, 0.0);
    } else if (kind == KIND_TRIANGLE) {
        float2 low = min(input.position, min(input.extra.xy, input.extra.zw)) - pad;
        float2 high = max(input.position, max(input.extra.xy, input.extra.zw)) + pad;
        pixel = lerp(low, high, corner);
        output.shape_a = float4(input.position, input.extra.xy);
        output.shape_b = float4(input.extra.zw, 0.0, 0.0);
    } else {
        // RECT, CIRCLE, SPRITE, MSDF, ELLIPSE, ARC: centered box of `size` plus padding, rotated.
        float2 local = (corner - 0.5) * (input.size + 2.0 * pad);
        float s = sin(input.rotation);
        float c = cos(input.rotation);
        pixel = input.position + float2(c * local.x - s * local.y, s * local.x + c * local.y);
        float2 half_size = input.size * 0.5;
        if (kind == KIND_CIRCLE) {
            output.shape_a = float4(input.position, 0.0, 0.0);
            output.shape_b = float4(half_size.x, 0.0, 0.0, 0.0);
        } else if (kind == KIND_ARC) {
            output.shape_a = float4(input.position, c, s);
            output.shape_b = input.extra;
        } else {
            output.shape_a = float4(input.position, c, s);
            float corner_field = unpack_half2(input.kind_corner).y;
            output.shape_b = float4(half_size, kind == KIND_RECT ? corner_field : 0.0, kind == KIND_MSDF ? corner_field : 0.0);
        }
        if (kind == KIND_SPRITE || kind == KIND_MSDF) {
            // uv follows the unpadded rect; the padding extrapolates (clamped by the sampler).
            float2 t = input.size.x > 0.0 && input.size.y > 0.0 ? local / input.size + 0.5 : float2(0.5, 0.5);
            output.uv = lerp(input.extra.xy, input.extra.zw, t);
        }
    }
    output.position = float4(pixel.x * inverse_target_size.x * 2.0 - 1.0, 1.0 - pixel.y * inverse_target_size.y * 2.0, 0.0, 1.0);
    output.color = input.color_abgr.wzyx;
    output.stroke_softness = float2(stroke, softness);
    output.kind = kind;
    return output;
}

// Rounded box centered at 0 with half size `half_size` and corner radius r (clamped to the
// shorter half side).
float distance_round_box(float2 p, float2 half_size, float r) {
    r = min(r, min(half_size.x, half_size.y));
    float2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float distance_segment(float2 p, float2 a, float2 b) {
    float2 pa = p - a;
    float2 ba = b - a;
    float length_sq = dot(ba, ba);
    float h = length_sq > 0.0 ? saturate(dot(pa, ba) / length_sq) : 0.0;
    return length(pa - ba * h);
}

// Exact signed distance to a triangle of either winding (negative inside).
float distance_triangle(float2 p, float2 p0, float2 p1, float2 p2) {
    float2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2;
    float2 v0 = p - p0, v1 = p - p1, v2 = p - p2;
    float2 q0 = v0 - e0 * saturate(dot(v0, e0) / max(dot(e0, e0), 1e-12));
    float2 q1 = v1 - e1 * saturate(dot(v1, e1) / max(dot(e1, e1), 1e-12));
    float2 q2 = v2 - e2 * saturate(dot(v2, e2) / max(dot(e2, e2), 1e-12));
    float s = e0.x * e2.y - e0.y * e2.x >= 0.0 ? 1.0 : -1.0;
    float2 d0 = float2(dot(q0, q0), s * (v0.x * e0.y - v0.y * e0.x));
    float2 d1 = float2(dot(q1, q1), s * (v1.x * e1.y - v1.y * e1.x));
    float2 d2 = float2(dot(q2, q2), s * (v2.x * e2.y - v2.y * e2.x));
    float2 d = min(min(d0, d1), d2);
    return d.y > 0.0 ? -sqrt(d.x) : sqrt(d.x);
}

// Ellipse centered at 0 with radii r (both > 0): its implicit function |p / r| - 1 divided by the
// length of its gradient, k (k - 1) / |p / r^2| with k = |p / r|. Exact for circles, first order
// near the edge elsewhere (the coverage needs about one pixel); -min(r) at the center.
float distance_ellipse(float2 p, float2 r) {
    float2 q = p / r;
    float k = length(q);
    float gradient = length(q / r);
    return gradient > 0.0 ? k * (k - 1.0) / gradient : -min(r.x, r.y);
}

// Exact distance to a circular arc with round caps, symmetric about +y: arc = (radius, half
// width, sin, cos of half the sweep). Beyond the end angle the nearest point is the end point.
float distance_arc(float2 p, float4 arc) {
    float2 q = float2(abs(p.x), p.y);
    float2 end_direction = float2(arc.z, arc.w);
    float d = arc.w * q.x > arc.z * q.y ? length(q - end_direction * arc.x) : abs(length(q) - arc.x);
    return d - arc.y;
}

fragment ps_out ps_main(vs_out input) {
    ps_out output;
    if (input.kind == KIND_MSDF) {
        // Font glyph: median of the three distance channels (0.5 = the outline), scaled to target pixels.
        float3 field = sample_level(sprite_texture, sprite_sampler, input.uv, 0.0).rgb;
        float median = max(min(field.r, field.g), min(max(field.r, field.g), field.b));
        float glyph_alpha = input.color.a * saturate((median - 0.5) * input.shape_b.w + 0.5);
        output.color = float4(input.color.rgb * glyph_alpha, glyph_alpha);
        return output;
    }
    float2 p = input.position.xy;   // pixel center, target pixels
    float d;
    if (input.kind == KIND_CIRCLE) {
        d = length(p - input.shape_a.xy) - input.shape_b.x;
    } else if (input.kind == KIND_CAPSULE || input.kind == KIND_GLYPH) {
        d = distance_segment(p, input.shape_a.xy, input.shape_a.zw) - input.shape_b.x;
    } else if (input.kind == KIND_TRIANGLE) {
        d = distance_triangle(p, input.shape_a.xy, input.shape_a.zw, input.shape_b.xy);
    } else {
        float2 offset = p - input.shape_a.xy;
        float c = input.shape_a.z, s = input.shape_a.w;
        float2 local = float2(c * offset.x + s * offset.y, c * offset.y - s * offset.x);   // inverse rotation
        if (input.kind == KIND_ELLIPSE) {
            d = distance_ellipse(local, input.shape_b.xy);
        } else if (input.kind == KIND_ARC) {
            d = distance_arc(local, input.shape_b);
        } else {
            d = distance_round_box(local, input.shape_b.xy, input.shape_b.z);
        }
    }
    float stroke = input.stroke_softness.x;
    if (stroke > 0.0) d = abs(d + stroke * 0.5) - stroke * 0.5;
    float coverage = saturate(0.5 - d / (1.0 + input.stroke_softness.y));
    float4 color = input.color;
    float alpha = color.a * coverage;
    if (input.kind == KIND_SPRITE) {
        // Texels are premultiplied (atlas pages, D-19): tint, then scale by tint alpha and coverage.
        float4 texel = sample_level(sprite_texture, sprite_sampler, input.uv, 0.0);
        output.color = float4(color.rgb * texel.rgb * alpha, texel.a * alpha);
        return output;
    }
    output.color = float4(color.rgb * alpha, alpha);
    return output;
}
