// texgen.c: procedural textures (task 1B-33). Contract in texgen.h.
//
// Noise: a lattice of integer points, each with a hashed value (value noise) or a hashed unit
// gradient out of 16 directions (gradient noise), blended with the quintic fade
// 6t^5 - 15t^4 + 10t^3 across each cell. Periodic lattices wrap the integer coordinates, which
// makes the image tile. The hash is an integer mixer (multiply, xor-shift), not bmf_hash: it runs
// four times per pixel and octave.
//
// Shapes: signed distance in pixels at each pixel center, negative inside. Circle and rotated
// rounded rectangle in closed form; stars and regular polygons as a vertex ring (distance to the
// nearest edge, sign from the even-odd crossing count). A clip (2-06) uses the same distances as
// a mask: alpha = min(alpha, the shape's coverage as a byte).
//
// Gradient falloff (2-06): t -> 1 - (1 - t)^falloff (bmf_powf) when falloff is not 0 or 1.
//
// Compositing: straight-alpha "over" in f32 per pixel, stored rounded to the nearest byte.

// ---------------------------------------------------------------- pixels
static f32 texgen_channel(bmf_color c, i32 shift) { return (f32)((c >> shift) & 0xFFu) * (1.0f / 255.0f); }

static u8 texgen_byte(f32 v) { return (u8)bmf_f32_to_i32(bmf_saturatef(v) * 255.0f + 0.5f); }

// Composites straight-alpha (r, g, b, a), each 0..1, over the pixel at `p`.
static void texgen_over(u8* p, f32 r, f32 g, f32 b, f32 a) {
    if (a <= 0.0f) return;
    if (a >= 1.0f) {
        p[0] = texgen_byte(r); p[1] = texgen_byte(g); p[2] = texgen_byte(b); p[3] = 255;
        return;
    }
    f32 da = (f32)p[3] * (1.0f / 255.0f);
    f32 keep = da * (1.0f - a);
    f32 out_a = a + keep;
    f32 inv = 1.0f / out_a;
    p[0] = texgen_byte((r * a + (f32)p[0] * (1.0f / 255.0f) * keep) * inv);
    p[1] = texgen_byte((g * a + (f32)p[1] * (1.0f / 255.0f) * keep) * inv);
    p[2] = texgen_byte((b * a + (f32)p[2] * (1.0f / 255.0f) * keep) * inv);
    p[3] = texgen_byte(out_a);
}

// Composites lerp(c0, c1, t) (per channel, alpha too) times `coverage` over `p`.
static void texgen_over_lerp(u8* p, bmf_color c0, bmf_color c1, f32 t, f32 coverage) {
    f32 a = bmf_lerpf(texgen_channel(c0, 0), texgen_channel(c1, 0), t) * coverage;
    texgen_over(p, bmf_lerpf(texgen_channel(c0, 24), texgen_channel(c1, 24), t),
                bmf_lerpf(texgen_channel(c0, 16), texgen_channel(c1, 16), t),
                bmf_lerpf(texgen_channel(c0, 8), texgen_channel(c1, 8), t), a);
}

bmf_tex_image bmf_tex_gen_image(bmf_arena* arena, i32 width, i32 height, bmf_color fill) {
    BMF_ASSERT(arena && width >= 1 && width <= BMF_TEX_GEN_MAX_SIZE && height >= 1 && height <= BMF_TEX_GEN_MAX_SIZE &&
               "bmf_tex_gen_image: arena, width and height 1..BMF_TEX_GEN_MAX_SIZE");
    bmf_tex_image image;
    image.width = width;
    image.height = height;
    i64 size = (i64)width * height * 4;
    image.pixels = (u8*)bmf_arena_push_aligned(arena, size, 64);
    u8 bytes[4] = { (u8)(fill >> 24), (u8)(fill >> 16), (u8)(fill >> 8), (u8)fill };
    for (i64 i = 0; i < size; i += 4) bmf_memcpy(image.pixels + i, bytes, 4);
    return image;
}

// ---------------------------------------------------------------- noise
// Multipliers: the fractional bits of sqrt(2) and sqrt(3) (odd, no structure); quality is
// checked by asset.texgen_noise (value histogram, neighbor correlation).
static u32 texgen_mix(u32 h) {
    h ^= h >> 16; h *= 0x6A09E667u;
    h ^= h >> 15; h *= 0xBB67AE85u;
    h ^= h >> 16;
    return h;
}

static u32 texgen_lattice_hash(i32 x, i32 y, u64 seed) {
    u32 h = texgen_mix((u32)seed ^ 0x9E3779B9u);
    h = texgen_mix(h ^ (u32)(seed >> 32));
    h = texgen_mix(h ^ (u32)x);
    return texgen_mix(h ^ ((u32)y * 0x85EBCA77u));
}

// 16 unit directions, k * 22.5 degrees (the exact f32 values, so no trigonometry per pixel).
static const f32 texgen_gradients[16][2] = {
    {  1.0f,         0.0f        }, {  0.92387953f,  0.38268343f }, {  0.70710678f,  0.70710678f }, {  0.38268343f,  0.92387953f },
    {  0.0f,         1.0f        }, { -0.38268343f,  0.92387953f }, { -0.70710678f,  0.70710678f }, { -0.92387953f,  0.38268343f },
    { -1.0f,         0.0f        }, { -0.92387953f, -0.38268343f }, { -0.70710678f, -0.70710678f }, { -0.38268343f, -0.92387953f },
    {  0.0f,        -1.0f        }, {  0.38268343f, -0.92387953f }, {  0.70710678f, -0.70710678f }, {  0.92387953f, -0.38268343f },
};

static i32 texgen_wrap(i32 i, i32 period) {
    if (period <= 0) return i;
    i32 r = i % period;
    return r < 0 ? r + period : r;
}

static f32 texgen_fade(f32 t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

static f32 texgen_corner(bmf_tex_noise_kind kind, u64 seed, i32 ix, i32 iy, f32 dx, f32 dy) {
    u32 h = texgen_lattice_hash(ix, iy, seed);
    if (kind == BMF_TEX_NOISE_VALUE) return (f32)(h >> 8) * (1.0f / 16777215.0f);
    const f32* g = texgen_gradients[h >> 28];
    return g[0] * dx + g[1] * dy;
}

f32 bmf_tex_gen_noise_sample(bmf_tex_noise_kind kind, u64 seed, f32 x, f32 y, i32 period_x, i32 period_y) {
    BMF_ASSERT((u32)kind < BMF_TEX_NOISE_KIND_COUNT && period_x >= 0 && period_y >= 0 && "bmf_tex_gen_noise_sample: kind, periods >= 0");
    f32 fx = bmf_floorf(x), fy = bmf_floorf(y);
    i32 x0 = bmf_f32_to_i32(fx), y0 = bmf_f32_to_i32(fy);
    f32 tx = x - fx, ty = y - fy;
    i32 xa = texgen_wrap(x0, period_x), xb = texgen_wrap(x0 + 1, period_x);
    i32 ya = texgen_wrap(y0, period_y), yb = texgen_wrap(y0 + 1, period_y);
    f32 c00 = texgen_corner(kind, seed, xa, ya, tx, ty);
    f32 c10 = texgen_corner(kind, seed, xb, ya, tx - 1.0f, ty);
    f32 c01 = texgen_corner(kind, seed, xa, yb, tx, ty - 1.0f);
    f32 c11 = texgen_corner(kind, seed, xb, yb, tx - 1.0f, ty - 1.0f);
    f32 u = texgen_fade(tx), v = texgen_fade(ty);
    f32 n = bmf_lerpf(bmf_lerpf(c00, c10, u), bmf_lerpf(c01, c11, u), v);
    if (kind == BMF_TEX_NOISE_GRADIENT) n = n * 0.70710678f + 0.5f;   // |n| <= sqrt(1/2) with unit gradients
    return bmf_saturatef(n);
}

void bmf_tex_gen_noise(bmf_tex_image* image, const bmf_tex_noise_desc* desc) {
    BMF_ASSERT(image && image->pixels && desc && "bmf_tex_gen_noise: image, desc");
    BMF_ASSERT((u32)desc->kind < BMF_TEX_NOISE_KIND_COUNT && "bmf_tex_gen_noise: kind");
    BMF_ASSERT(desc->frequency >= 0.5f && desc->frequency <= 1024.0f && "bmf_tex_gen_noise: frequency 0.5..1024");
    BMF_ASSERT(desc->octaves >= 1 && desc->octaves <= 12 && "bmf_tex_gen_noise: octaves 1..12");
    f32 lacunarity = desc->lacunarity == 0.0f ? 2.0f : desc->lacunarity;
    f32 gain = desc->gain == 0.0f ? 0.5f : desc->gain;
    BMF_ASSERT(lacunarity >= 1.0f && lacunarity <= 4.0f && "bmf_tex_gen_noise: lacunarity 1..4");
    BMF_ASSERT(gain > 0.0f && gain <= 1.0f && "bmf_tex_gen_noise: gain 0..1");
    f32 freq_x = desc->frequency;
    f32 freq_y = desc->frequency * (f32)image->height / (f32)image->width;
    if (desc->tile) {
        BMF_ASSERT(bmf_floorf(freq_x) == freq_x && bmf_floorf(freq_y) == freq_y && bmf_floorf(lacunarity) == lacunarity &&
                   "bmf_tex_gen_noise: tile needs whole cells per axis (frequency, frequency * height / width) and a whole lacunarity");
    }
    // Per-octave frequencies, periods and amplitudes; the sum is normalized by the total amplitude.
    f32 octave_fx[12], octave_fy[12], amplitude[12], total = 0.0f;
    i32 period_x[12], period_y[12];
    f32 fx = freq_x, fy = freq_y, amp = 1.0f;
    for (i32 o = 0; o < desc->octaves; o++) {
        octave_fx[o] = fx;
        octave_fy[o] = fy;
        period_x[o] = desc->tile ? bmf_f32_to_i32(fx) : 0;
        period_y[o] = desc->tile ? bmf_f32_to_i32(fy) : 0;
        amplitude[o] = amp;
        total += amp;
        fx *= lacunarity;
        fy *= lacunarity;
        amp *= gain;
    }
    f32 inv_w = 1.0f / (f32)image->width, inv_h = 1.0f / (f32)image->height, inv_total = 1.0f / total;
    for (i32 y = 0; y < image->height; y++) {
        f32 v = ((f32)y + 0.5f) * inv_h;
        u8* row = image->pixels + (i64)y * image->width * 4;
        for (i32 x = 0; x < image->width; x++) {
            f32 u = ((f32)x + 0.5f) * inv_w;
            f32 sum = 0.0f;
            for (i32 o = 0; o < desc->octaves; o++) {
                // Each octave gets its own seed so octaves do not repeat the same lattice.
                sum += amplitude[o] * bmf_tex_gen_noise_sample(desc->kind, desc->seed + (u64)o * 0x632BE59BD9B4E019ull,
                                                               u * octave_fx[o], v * octave_fy[o], period_x[o], period_y[o]);
            }
            texgen_over_lerp(row + x * 4, desc->low, desc->high, sum * inv_total, 1.0f);
        }
    }
}

// ---------------------------------------------------------------- gradients
void bmf_tex_gen_gradient(bmf_tex_image* image, const bmf_tex_gradient_desc* desc) {
    BMF_ASSERT(image && image->pixels && desc && "bmf_tex_gen_gradient: image, desc");
    BMF_ASSERT((u32)desc->kind < BMF_TEX_GRADIENT_KIND_COUNT && "bmf_tex_gen_gradient: kind");
    f32 ax = desc->to.x - desc->from.x, ay = desc->to.y - desc->from.y;
    f32 length_squared = ax * ax + ay * ay;
    BMF_ASSERT(length_squared > 0.0f && "bmf_tex_gen_gradient: from != to");
    f32 inv_length_squared = 1.0f / length_squared, inv_length = 1.0f / bmf_sqrtf(length_squared);
    BMF_ASSERT(desc->falloff >= 0.0f && desc->falloff <= 16.0f && "bmf_tex_gen_gradient: falloff 0..16 (0 means 1)");
    b32 curved = desc->falloff != 0.0f && desc->falloff != 1.0f;   // linear: exactly the t of before 2-06
    i32 stop_count = desc->stop_count;
    const bmf_tex_gradient_stop* stops = desc->stops;
    BMF_ASSERT((stop_count == 0 || (stops && stop_count >= 2 && stop_count <= BMF_TEX_GRADIENT_MAX_STOPS)) &&
               "bmf_tex_gen_gradient: stop_count 0 or 2..BMF_TEX_GRADIENT_MAX_STOPS, with stops");
    for (i32 k = 0; k < stop_count; k++)
        BMF_ASSERT(stops[k].position >= 0.0f && stops[k].position <= 1.0f && (k == 0 || stops[k].position >= stops[k - 1].position) &&
                   "bmf_tex_gen_gradient: stop positions 0..1, ascending");
    for (i32 y = 0; y < image->height; y++) {
        u8* row = image->pixels + (i64)y * image->width * 4;
        f32 py = (f32)y + 0.5f - desc->from.y;
        for (i32 x = 0; x < image->width; x++) {
            f32 px = (f32)x + 0.5f - desc->from.x;
            f32 t = desc->kind == BMF_TEX_GRADIENT_LINEAR ? (px * ax + py * ay) * inv_length_squared
                                                          : bmf_sqrtf(px * px + py * py) * inv_length;
            t = bmf_saturatef(t);
            if (curved) t = 1.0f - bmf_powf(1.0f - t, desc->falloff);
            if (stop_count == 0) {
                texgen_over_lerp(row + x * 4, desc->from_color, desc->to_color, t, 1.0f);
                continue;
            }
            // Multi-stop (task B-04): the segment k..k+1 holding t; before the first stop and
            // after the last, their colors (u clamped); a zero-length segment is a hard edge.
            i32 k = 0;
            while (k < stop_count - 2 && t > stops[k + 1].position) k++;
            f32 span = stops[k + 1].position - stops[k].position;
            f32 u = span > 0.0f ? bmf_saturatef((t - stops[k].position) / span) : (t >= stops[k + 1].position ? 1.0f : 0.0f);
            texgen_over_lerp(row + x * 4, stops[k].color, stops[k + 1].color, u, 1.0f);
        }
    }
}

// ---------------------------------------------------------------- shapes
// Signed distance from (px, py) to a closed vertex ring (any simple polygon), negative inside.
static f32 texgen_polygon_distance(const f32* vx, const f32* vy, i32 count, f32 px, f32 py) {
    f32 best = 3.0e38f;
    b32 inside = 0;
    for (i32 i = 0, j = count - 1; i < count; j = i++) {
        f32 ex = vx[j] - vx[i], ey = vy[j] - vy[i];
        f32 wx = px - vx[i], wy = py - vy[i];
        f32 t = bmf_saturatef((wx * ex + wy * ey) / (ex * ex + ey * ey));
        f32 bx = wx - ex * t, by = wy - ey * t;
        f32 d2 = bx * bx + by * by;
        if (d2 < best) best = d2;
        if ((vy[i] > py) != (vy[j] > py) && px < ex * (py - vy[i]) / ey + vx[i]) inside = !inside;
    }
    f32 d = bmf_sqrtf(best);
    return inside ? -d : d;
}

// A shape ready for distances: its ring of vertices (stars, polygons) or its rectangle terms, and
// how far from the center it reaches. Checked here for both users.
typedef struct texgen_shape {
    bmf_tex_shape_kind kind;
    bmf_v2 center;
    f32 radius;
    f32 vx[BMF_TEX_GEN_MAX_VERTICES], vy[BMF_TEX_GEN_MAX_VERTICES];
    i32 vertex_count;
    f32 extent;   // distance from the center to the farthest point of the shape
    f32 half_w, half_h, corner, rot_sin, rot_cos;
} texgen_shape;

static void texgen_shape_make(const bmf_tex_shape_desc* desc, texgen_shape* shape) {
    BMF_ASSERT((u32)desc->kind < BMF_TEX_SHAPE_KIND_COUNT && "bmf_tex_gen_shape: kind");
    BMF_ASSERT(desc->outline_width >= 0.0f && "bmf_tex_gen_shape: outline_width >= 0");
    BMF_ASSERT(desc->softness >= 0.0f && desc->softness <= 64.0f && "bmf_tex_gen_shape: softness 0..64");
    shape->kind = desc->kind;
    shape->center = desc->center;
    shape->radius = desc->radius;
    shape->vertex_count = 0;
    shape->extent = 0.0f;
    shape->half_w = 0.0f, shape->half_h = 0.0f, shape->corner = 0.0f, shape->rot_sin = 0.0f, shape->rot_cos = 1.0f;
    switch (desc->kind) {
    case BMF_TEX_SHAPE_CIRCLE:
        BMF_ASSERT(desc->radius > 0.0f && "bmf_tex_gen_shape: circle radius > 0");
        shape->extent = desc->radius;
        break;
    case BMF_TEX_SHAPE_RECT:
        BMF_ASSERT(desc->size.x > 0.0f && desc->size.y > 0.0f && desc->corner >= 0.0f && "bmf_tex_gen_shape: rect size > 0, corner >= 0");
        shape->half_w = desc->size.x * 0.5f;
        shape->half_h = desc->size.y * 0.5f;
        shape->corner = bmf_fminf(desc->corner, bmf_fminf(shape->half_w, shape->half_h));
        bmf_sincosf(desc->rotation, &shape->rot_sin, &shape->rot_cos);
        shape->extent = bmf_sqrtf(shape->half_w * shape->half_w + shape->half_h * shape->half_h);
        break;
    case BMF_TEX_SHAPE_STAR:
    case BMF_TEX_SHAPE_POLYGON: {
        b32 star = desc->kind == BMF_TEX_SHAPE_STAR;
        BMF_ASSERT(desc->radius > 0.0f && "bmf_tex_gen_shape: star/polygon radius > 0");
        BMF_ASSERT((star ? desc->points >= 2 && desc->points <= BMF_TEX_GEN_MAX_VERTICES / 2 : desc->points >= 3 && desc->points <= BMF_TEX_GEN_MAX_VERTICES) &&
                   "bmf_tex_gen_shape: points: star 2..32 tips, polygon 3..64 sides");
        BMF_ASSERT((!star || (desc->inner_radius > 0.0f && desc->inner_radius < desc->radius)) && "bmf_tex_gen_shape: star 0 < inner_radius < radius");
        shape->vertex_count = star ? desc->points * 2 : desc->points;
        f32 step = BMF_TAU / (f32)shape->vertex_count;
        for (i32 i = 0; i < shape->vertex_count; i++) {
            f32 sn, cs;
            bmf_sincosf(desc->rotation - BMF_PI * 0.5f + step * (f32)i, &sn, &cs);
            f32 r = star && (i & 1) ? desc->inner_radius : desc->radius;
            shape->vx[i] = desc->center.x + cs * r;
            shape->vy[i] = desc->center.y + sn * r;
        }
        shape->extent = desc->radius;
        break;
    }
    default: break;
    }
}

// Signed distance in pixels from the pixel center (px, py) to the shape's edge, negative inside.
static f32 texgen_shape_distance(const texgen_shape* shape, f32 px, f32 py) {
    if (shape->kind == BMF_TEX_SHAPE_CIRCLE) {
        f32 dx = px - shape->center.x, dy = py - shape->center.y;
        return bmf_sqrtf(dx * dx + dy * dy) - shape->radius;
    }
    if (shape->kind == BMF_TEX_SHAPE_RECT) {
        f32 dx = px - shape->center.x, dy = py - shape->center.y;
        f32 lx = bmf_fabsf(shape->rot_cos * dx + shape->rot_sin * dy) - (shape->half_w - shape->corner);
        f32 ly = bmf_fabsf(-shape->rot_sin * dx + shape->rot_cos * dy) - (shape->half_h - shape->corner);
        f32 ox = bmf_fmaxf(lx, 0.0f), oy = bmf_fmaxf(ly, 0.0f);
        return bmf_sqrtf(ox * ox + oy * oy) + bmf_fminf(bmf_fmaxf(lx, ly), 0.0f) - shape->corner;
    }
    return texgen_polygon_distance(shape->vx, shape->vy, shape->vertex_count, px, py);
}

void bmf_tex_gen_shape(bmf_tex_image* image, const bmf_tex_shape_desc* desc) {
    BMF_ASSERT(image && image->pixels && desc && "bmf_tex_gen_shape: image, desc");
    texgen_shape shape;
    texgen_shape_make(desc, &shape);
    // Pixels whose centers can have coverage: distance < 0.5 * (1 + softness) outside the shape.
    f32 reach = shape.extent + 0.5f * (1.0f + desc->softness) + 1.0f;
    i32 x_lo = bmf_f32_to_i32(bmf_floorf(desc->center.x - reach)), x_hi = bmf_f32_to_i32(bmf_floorf(desc->center.x + reach));
    i32 y_lo = bmf_f32_to_i32(bmf_floorf(desc->center.y - reach)), y_hi = bmf_f32_to_i32(bmf_floorf(desc->center.y + reach));
    if (x_lo < 0) x_lo = 0;
    if (y_lo < 0) y_lo = 0;
    if (x_hi > image->width - 1) x_hi = image->width - 1;
    if (y_hi > image->height - 1) y_hi = image->height - 1;
    f32 inv_edge = 1.0f / (1.0f + desc->softness);
    b32 outlined = desc->outline_width > 0.0f;
    for (i32 y = y_lo; y <= y_hi; y++) {
        u8* row = image->pixels + (i64)y * image->width * 4;
        f32 py = (f32)y + 0.5f;
        for (i32 x = x_lo; x <= x_hi; x++) {
            f32 px = (f32)x + 0.5f;
            f32 d = texgen_shape_distance(&shape, px, py);
            f32 outer = bmf_saturatef(0.5f - d * inv_edge);
            if (outer <= 0.0f) continue;
            u8* p = row + x * 4;
            if (outlined) {
                f32 inner = bmf_saturatef(0.5f - (d + desc->outline_width) * inv_edge);
                texgen_over_lerp(p, desc->outline, desc->outline, 0.0f, outer - inner);
                if (desc->fill) texgen_over_lerp(p, desc->fill, desc->fill, 0.0f, inner);
            } else if (desc->fill) {
                texgen_over_lerp(p, desc->fill, desc->fill, 0.0f, outer);
            }
        }
    }
}

// The clip (2-06): every pixel, inside or not; the coverage is the shape's, rounded to a byte as a
// shape painted alone would be, so clipping equals masking by that shape's own alpha.
void bmf_tex_gen_clip(bmf_tex_image* image, const bmf_tex_shape_desc* desc) {
    BMF_ASSERT(image && image->pixels && desc && "bmf_tex_gen_clip: image, desc");
    texgen_shape shape;
    texgen_shape_make(desc, &shape);
    f32 inv_edge = 1.0f / (1.0f + desc->softness);
    for (i32 y = 0; y < image->height; y++) {
        u8* row = image->pixels + (i64)y * image->width * 4;
        f32 py = (f32)y + 0.5f;
        for (i32 x = 0; x < image->width; x++) {
            u8* p = row + x * 4;
            if (p[3] == 0) continue;
            f32 coverage = bmf_saturatef(0.5f - texgen_shape_distance(&shape, (f32)x + 0.5f, py) * inv_edge);
            u8 keep = texgen_byte(coverage);
            if (keep < p[3]) p[3] = keep;
        }
    }
}

// ---------------------------------------------------------------- atlas
typedef struct texgen_sprite {
    i32 page_plus_one;   // 0 = no sprite under this id
    i32 x, y, width, height;
} texgen_sprite;

static struct {
    bmf_arena* arena;
    i32 page_size;
    i32 page_count;
    b32 batch_open;      // between begin and end
    b32 textures;        // the ended batch created GPU textures
    u8* pages[BMF_TEX_GEN_MAX_PAGES];
    bmf_skyline* skylines[BMF_TEX_GEN_MAX_PAGES];
    i32 heights[BMF_TEX_GEN_MAX_PAGES];   // cut height after end
    bmf_gpu_texture gpu[BMF_TEX_GEN_MAX_PAGES];
    texgen_sprite sprites[BMF_TEX_GEN_MAX_TEXTURES];
} texgen;

void bmf_tex_gen_atlas_begin(bmf_arena* arena, i32 page_size) {
    BMF_ASSERT(arena && page_size >= 64 && page_size <= BMF_GPU_MAX_TEXTURE_SIZE && "bmf_tex_gen_atlas_begin: arena, page_size 64..BMF_GPU_MAX_TEXTURE_SIZE");
    BMF_ASSERT(!texgen.textures && "bmf_tex_gen_atlas_begin: bmf_tex_gen_atlas_release the earlier batch's textures first");
    bmf_memset(&texgen, 0, (i64)sizeof texgen);
    texgen.arena = arena;
    texgen.page_size = page_size;
    texgen.batch_open = 1;
}

b32 bmf_tex_gen_atlas_add(u32 id, const bmf_tex_image* image) {
    BMF_ASSERT(texgen.batch_open && "bmf_tex_gen_atlas_add: only in init (between bmf_tex_gen_atlas_begin and _end)");
    BMF_ASSERT(image && image->pixels && image->width >= 1 && image->height >= 1 && "bmf_tex_gen_atlas_add: image");
    BMF_ASSERT(id >= (u32)BMF_TEX_GEN_ID_BASE && id - (u32)BMF_TEX_GEN_ID_BASE < (u32)BMF_TEX_GEN_MAX_TEXTURES &&
               "bmf_tex_gen_atlas_add: id BMF_TEX_GEN_ID_BASE .. + BMF_TEX_GEN_MAX_TEXTURES - 1");
    texgen_sprite* sprite = &texgen.sprites[id - (u32)BMF_TEX_GEN_ID_BASE];
    BMF_ASSERT(sprite->page_plus_one == 0 && "bmf_tex_gen_atlas_add: id already used in this batch");
    i32 cell_w = image->width + 2 * BMF_TEX_GEN_BORDER, cell_h = image->height + 2 * BMF_TEX_GEN_BORDER;
    if (cell_w > texgen.page_size || cell_h > texgen.page_size) return 0;
    i32 page = -1, cx = 0, cy = 0;
    for (i32 p = 0; p < texgen.page_count && page < 0; p++)
        if (bmf_skyline_insert(texgen.skylines[p], cell_w, cell_h, &cx, &cy)) page = p;
    if (page < 0) {
        if (texgen.page_count == BMF_TEX_GEN_MAX_PAGES) return 0;
        page = texgen.page_count++;
        texgen.pages[page] = (u8*)bmf_arena_push_zero(texgen.arena, (i64)texgen.page_size * texgen.page_size * 4, 64);
        texgen.skylines[page] = (bmf_skyline*)bmf_arena_push_aligned(texgen.arena, (i64)sizeof(bmf_skyline), 16);
        bmf_skyline_init(texgen.skylines[page], texgen.page_size, texgen.page_size);
        b32 placed = bmf_skyline_insert(texgen.skylines[page], cell_w, cell_h, &cx, &cy);
        BMF_ASSERT(placed && "bmf_tex_gen_atlas_add: a cell that fits a page fits an empty page");
        (void)placed;
    }
    // The image plus a 1-pixel ring of its edge pixels (extrusion: bilinear sampling at the edge
    // reads the image's own colors); the outer ring of the cell stays transparent (padding).
    // Pages hold premultiplied alpha (D-19, as the baker's): filtering an edge against the
    // transparent padding then fades it without a dark fringe.
    i32 x0 = cx + BMF_TEX_GEN_BORDER, y0 = cy + BMF_TEX_GEN_BORDER;
    u8* dst = texgen.pages[page];
    for (i32 y = -1; y <= image->height; y++) {
        i32 sy = y < 0 ? 0 : y >= image->height ? image->height - 1 : y;
        const u8* src_row = image->pixels + (i64)sy * image->width * 4;
        u8* dst_row = dst + ((i64)(y0 + y) * texgen.page_size + x0) * 4;
        for (i32 x = -1; x <= image->width; x++) {
            const u8* source = src_row + (i64)(x < 0 ? 0 : x >= image->width ? image->width - 1 : x) * 4;
            u8* texel = dst_row + (i64)x * 4;
            u32 alpha = source[3];
            texel[0] = (u8)((source[0] * alpha + 127) / 255);
            texel[1] = (u8)((source[1] * alpha + 127) / 255);
            texel[2] = (u8)((source[2] * alpha + 127) / 255);
            texel[3] = (u8)alpha;
        }
    }
    sprite->page_plus_one = page + 1;
    sprite->x = x0;
    sprite->y = y0;
    sprite->width = image->width;
    sprite->height = image->height;
    return 1;
}

void bmf_tex_gen_atlas_end(b32 create_textures) {
    BMF_ASSERT(texgen.batch_open && "bmf_tex_gen_atlas_end: after bmf_tex_gen_atlas_begin");
    texgen.batch_open = 0;
    for (i32 p = 0; p < texgen.page_count; p++) texgen.heights[p] = texgen.skylines[p]->used_height;
    if (create_textures) bmf_tex_gen_atlas_upload();
}

void bmf_tex_gen_atlas_upload(void) {
    if (texgen.batch_open || texgen.textures || texgen.page_count == 0) return;
    for (i32 p = 0; p < texgen.page_count; p++) {
        bmf_gpu_texture_desc desc;
        bmf_memset(&desc, 0, (i64)sizeof desc);
        desc.format = BMF_GPU_FORMAT_RGBA8_UNORM;
        desc.usage = BMF_GPU_TEXTURE_SAMPLED;
        desc.width = texgen.page_size;
        desc.height = texgen.heights[p];
        desc.data = texgen.pages[p];
        desc.label = "texgen.page";
        texgen.gpu[p] = bmf_gpu_texture_create(&desc);
    }
    texgen.textures = 1;
}

void bmf_tex_gen_atlas_unload(void) {
    for (i32 p = 0; p < texgen.page_count && texgen.textures; p++) bmf_gpu_texture_destroy(texgen.gpu[p]);
    texgen.textures = 0;
}

b32 bmf_tex_gen_atlas_open(void) { return texgen.batch_open; }

void bmf_tex_gen_atlas_release(void) {
    BMF_ASSERT(!texgen.batch_open && "bmf_tex_gen_atlas_release: end the batch first");
    for (i32 p = 0; p < texgen.page_count && texgen.textures; p++) bmf_gpu_texture_destroy(texgen.gpu[p]);
    bmf_memset(&texgen, 0, (i64)sizeof texgen);
}

b32 bmf_tex_gen_sprite(u32 id, bmf_asset_sprite_info* out) {
    BMF_ASSERT(out);
    if (texgen.batch_open || id < (u32)BMF_TEX_GEN_ID_BASE || id - (u32)BMF_TEX_GEN_ID_BASE >= (u32)BMF_TEX_GEN_MAX_TEXTURES) return 0;
    const texgen_sprite* s = &texgen.sprites[id - (u32)BMF_TEX_GEN_ID_BASE];
    if (s->page_plus_one == 0) return 0;
    i32 page = s->page_plus_one - 1;
    f32 pw = (f32)texgen.page_size, ph = (f32)texgen.heights[page];
    out->texture = texgen.textures ? texgen.gpu[page] : (bmf_gpu_texture){ 0 };
    out->page = page;
    out->x = s->x;
    out->y = s->y;
    out->width = s->width;
    out->height = s->height;
    out->uv = (bmf_rect){ (f32)s->x / pw, (f32)s->y / ph, (f32)s->width / pw, (f32)s->height / ph };
    return 1;
}

i32 bmf_tex_gen_atlas_page_count(void) { return texgen.batch_open ? 0 : texgen.page_count; }

const u8* bmf_tex_gen_atlas_page(i32 page, i32* out_width, i32* out_height) {
    BMF_ASSERT(!texgen.batch_open && page >= 0 && page < texgen.page_count && out_width && out_height && "bmf_tex_gen_atlas_page: an ended batch's page");
    *out_width = texgen.page_size;
    *out_height = texgen.heights[page];
    return texgen.pages[page];
}
