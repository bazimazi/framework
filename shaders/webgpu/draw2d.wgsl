// draw2d.wgsl: the single draw2d pipeline on WebGPU (task 1B-42), a port of
// shaders/d3d11/draw2d.hlsl operation for operation (same quads, same exact pixel distances, same
// coverage rule), so both backends rasterize the same images up to rasterizer differences.
// Bindings follow gpu.h: uniforms @binding(0..3), textures @binding(8..15), samplers @binding(16..19).
//
// Differences from the HLSL forced by WGSL: f16tof32 is unpack2x16float (low half in .x, high in
// .y); the sprite texture is read with textureSampleLevel at level 0 (the texture has one level,
// so this equals HLSL's Sample, and it is allowed in non-uniform control flow; MSDF glyphs use
// SampleLevel at level 0 on both).

struct Frame {
    target_size: vec2f,           // pixels
    inverse_target_size: vec2f,   // 1 / target_size
};
@group(0) @binding(0) var<uniform> frame: Frame;
@group(0) @binding(8) var sprite_texture: texture_2d<f32>;
@group(0) @binding(16) var sprite_sampler: sampler;

const KIND_RECT: u32 = 0u;
const KIND_CIRCLE: u32 = 1u;
const KIND_CAPSULE: u32 = 2u;
const KIND_TRIANGLE: u32 = 3u;
const KIND_SPRITE: u32 = 4u;
const KIND_GLYPH: u32 = 5u;
const KIND_MSDF: u32 = 6u;

struct VsIn {
    @location(0) position: vec2f,
    @location(1) size: vec2f,
    @location(2) rotation: f32,           // radians, y-down pixel space
    @location(3) color_abgr: vec4f,       // bmf_color bytes in memory order: a, b, g, r
    @location(4) extra: vec4f,            // uv rect, or the other capsule/triangle points
    @location(5) kind_corner: u32,        // kind (bits 0..7) | corner radius f16 (16..31)
    @location(6) stroke_softness: u32,    // stroke f16 (0..15) | softness f16 (16..31)
};

// shape_a / shape_b per kind (pixels): as in draw2d.hlsl.
struct VsOut {
    @builtin(position) position: vec4f,
    @location(0) color: vec4f,                                  // straight alpha
    @location(1) uv: vec2f,                                     // SPRITE and MSDF
    @location(2) @interpolate(flat) shape_a: vec4f,
    @location(3) @interpolate(flat) shape_b: vec4f,
    @location(4) @interpolate(flat) stroke_softness: vec2f,
    @location(5) @interpolate(flat) kind: u32,
};

@vertex
fn vs_main(input: VsIn, @builtin(vertex_index) vertex_id: u32) -> VsOut {
    let corner = vec2f(f32(vertex_id & 1u), f32(vertex_id >> 1u));   // strip: (0,0) (1,0) (0,1) (1,1)
    let kind = input.kind_corner & 0xFFu;
    let stroke_softness = unpack2x16float(input.stroke_softness);
    let stroke = stroke_softness.x;
    let softness = stroke_softness.y;
    var pad = 1.0 + softness;
    if (kind == KIND_MSDF) { pad = 0.0; }
    var output: VsOut;
    output.uv = vec2f(0.5, 0.5);
    var pixel: vec2f;
    if (kind == KIND_CAPSULE || kind == KIND_GLYPH) {
        // Segment a..b with radius r: a box from a - (r + pad) dir to b + (r + pad) dir, 2 (r + pad) wide.
        let a = input.position;
        let b = input.extra.xy;
        let radius = input.size.y * 0.5;
        let axis = b - a;
        let axis_length = length(axis);
        var direction = vec2f(1.0, 0.0);
        if (axis_length > 0.0) { direction = axis / axis_length; }
        let normal = vec2f(-direction.y, direction.x);
        let reach = radius + pad;
        pixel = a + direction * mix(-reach, axis_length + reach, corner.x) + normal * mix(-reach, reach, corner.y);
        output.shape_a = vec4f(a, b);
        output.shape_b = vec4f(radius, 0.0, 0.0, 0.0);
    } else if (kind == KIND_TRIANGLE) {
        let low = min(input.position, min(input.extra.xy, input.extra.zw)) - pad;
        let high = max(input.position, max(input.extra.xy, input.extra.zw)) + pad;
        pixel = mix(low, high, corner);
        output.shape_a = vec4f(input.position, input.extra.xy);
        output.shape_b = vec4f(input.extra.zw, 0.0, 0.0);
    } else {
        // RECT, CIRCLE, SPRITE, MSDF: centered box of `size` plus padding, rotated.
        let local = (corner - 0.5) * (input.size + 2.0 * pad);
        let s = sin(input.rotation);
        let c = cos(input.rotation);
        pixel = input.position + vec2f(c * local.x - s * local.y, s * local.x + c * local.y);
        let half_size = input.size * 0.5;
        if (kind == KIND_CIRCLE) {
            output.shape_a = vec4f(input.position, 0.0, 0.0);
            output.shape_b = vec4f(half_size.x, 0.0, 0.0, 0.0);
        } else {
            let corner_field = unpack2x16float(input.kind_corner).y;
            var corner_radius = 0.0;
            if (kind == KIND_RECT) { corner_radius = corner_field; }
            var msdf_range = 0.0;
            if (kind == KIND_MSDF) { msdf_range = corner_field; }
            output.shape_a = vec4f(input.position, c, s);
            output.shape_b = vec4f(half_size, corner_radius, msdf_range);
        }
        if (kind == KIND_SPRITE || kind == KIND_MSDF) {
            // uv follows the unpadded rect; the padding extrapolates (clamped by the sampler).
            var t = vec2f(0.5, 0.5);
            if (input.size.x > 0.0 && input.size.y > 0.0) { t = local / input.size + 0.5; }
            output.uv = mix(input.extra.xy, input.extra.zw, t);
        }
    }
    output.position = vec4f(pixel.x * frame.inverse_target_size.x * 2.0 - 1.0, 1.0 - pixel.y * frame.inverse_target_size.y * 2.0, 0.0, 1.0);
    output.color = input.color_abgr.wzyx;
    output.stroke_softness = vec2f(stroke, softness);
    output.kind = kind;
    return output;
}

// Rounded box centered at 0 with half size `half_size` and corner radius r (clamped to the
// shorter half side).
fn distance_round_box(p: vec2f, half_size: vec2f, r_in: f32) -> f32 {
    let r = min(r_in, min(half_size.x, half_size.y));
    let q = abs(p) - half_size + r;
    return length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

fn distance_segment(p: vec2f, a: vec2f, b: vec2f) -> f32 {
    let pa = p - a;
    let ba = b - a;
    let length_sq = dot(ba, ba);
    var h = 0.0;
    if (length_sq > 0.0) { h = saturate(dot(pa, ba) / length_sq); }
    return length(pa - ba * h);
}

// Exact signed distance to a triangle of either winding (negative inside).
fn distance_triangle(p: vec2f, p0: vec2f, p1: vec2f, p2: vec2f) -> f32 {
    let e0 = p1 - p0;
    let e1 = p2 - p1;
    let e2 = p0 - p2;
    let v0 = p - p0;
    let v1 = p - p1;
    let v2 = p - p2;
    let q0 = v0 - e0 * saturate(dot(v0, e0) / max(dot(e0, e0), 1e-12));
    let q1 = v1 - e1 * saturate(dot(v1, e1) / max(dot(e1, e1), 1e-12));
    let q2 = v2 - e2 * saturate(dot(v2, e2) / max(dot(e2, e2), 1e-12));
    var s = -1.0;
    if (e0.x * e2.y - e0.y * e2.x >= 0.0) { s = 1.0; }
    let d0 = vec2f(dot(q0, q0), s * (v0.x * e0.y - v0.y * e0.x));
    let d1 = vec2f(dot(q1, q1), s * (v1.x * e1.y - v1.y * e1.x));
    let d2 = vec2f(dot(q2, q2), s * (v2.x * e2.y - v2.y * e2.x));
    let d = min(min(d0, d1), d2);
    if (d.y > 0.0) { return -sqrt(d.x); }
    return sqrt(d.x);
}

@fragment
fn ps_main(input: VsOut) -> @location(0) vec4f {
    if (input.kind == KIND_MSDF) {
        // Font glyph: median of the three distance channels (0.5 = the outline), scaled to target pixels.
        let field = textureSampleLevel(sprite_texture, sprite_sampler, input.uv, 0.0).rgb;
        let median = max(min(field.r, field.g), min(max(field.r, field.g), field.b));
        let glyph_alpha = input.color.a * saturate((median - 0.5) * input.shape_b.w + 0.5);
        return vec4f(input.color.rgb * glyph_alpha, glyph_alpha);
    }
    let p = input.position.xy;   // pixel center, target pixels
    var d: f32;
    if (input.kind == KIND_CIRCLE) {
        d = length(p - input.shape_a.xy) - input.shape_b.x;
    } else if (input.kind == KIND_CAPSULE || input.kind == KIND_GLYPH) {
        d = distance_segment(p, input.shape_a.xy, input.shape_a.zw) - input.shape_b.x;
    } else if (input.kind == KIND_TRIANGLE) {
        d = distance_triangle(p, input.shape_a.xy, input.shape_a.zw, input.shape_b.xy);
    } else {
        let offset = p - input.shape_a.xy;
        let c = input.shape_a.z;
        let s = input.shape_a.w;
        let local = vec2f(c * offset.x + s * offset.y, c * offset.y - s * offset.x);   // inverse rotation
        d = distance_round_box(local, input.shape_b.xy, input.shape_b.z);
    }
    let stroke = input.stroke_softness.x;
    if (stroke > 0.0) { d = abs(d + stroke * 0.5) - stroke * 0.5; }
    let coverage = saturate(0.5 - d / (1.0 + input.stroke_softness.y));
    let color = input.color;
    let alpha = color.a * coverage;
    if (input.kind == KIND_SPRITE) {
        // Texels are premultiplied (atlas pages, D-19): tint, then scale by tint alpha and coverage.
        let texel = textureSampleLevel(sprite_texture, sprite_sampler, input.uv, 0.0);
        return vec4f(color.rgb * texel.rgb * alpha, texel.a * alpha);
    }
    return vec4f(color.rgb * alpha, alpha);
}
