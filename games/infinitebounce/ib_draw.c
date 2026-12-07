// games/infinitebounce/ib_draw.c: the view (task 1B-51 stage F; port of src/render/draw.ts and the
// HUD of ui/shell.ts). Included by game.c after the state, the camera and the screens.
//
// Canvas 2D maps onto draw2d like this:
// - gradients: generated textures (ib_make_textures: the sky per biome, the fog band, lava, a
//   vertical and a horizontal alpha ramp, a soft radial glow, a vignette; texgen gradients with
//   the original's stops) drawn as tinted sprites, or a few flat bands;
// - 'lighter' glows: the glow sprite and shapes under bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
// - paths: triangle fans (convex shapes), triangle strips (ridges, ribbons), line capsules
//   (strokes); ellipses and arcs as bmf_draw_ellipse, _ellipse_ring and bmf_draw_arc;
// - clip(): rectangles are real clips (bmf_draw_set_clip, ib_clip): each zone to its rect, the
//   crusher's stripes to the striking face, each platform's body, cap and overlay to its rect.
//   Shapes clips stay approximations: the ball's band is pulled inside the ball, and platform
//   caps and overlays keep clear of the rounded corners by construction. draw2d draws a layer's
//   unclipped shapes before its clip groups (in the order their boxes were first set), so a
//   layer either clips everything per object (zones, platforms: object order kept) or clips one
//   detail drawn last (crusher stripes, on top of the hazards layer's other shapes); platform
//   shadows and rails moved to their own layer under the platforms;
// - the biome crossfade (an offscreen canvas in the original): the new background is painted
//   into a render target (bmf_draw_target, IB_TARGET_BG) and drawn over the old one as one
//   picture whose alpha fades in;
// - Math.random in the draw (laser flicker): a hash of the time.
// Presentation state the original keeps per frame (particles, trail, wobble, flash, fade, the
// background's crossfade and lift) is advanced in present (ib_fx.c); draw reads cx->present.
// Layers: the background in screen space (two sets for the crossfade), the world under the
// camera, then weather and screen effects, the HUD, overlays and the touch field.
// bmf-lint: sim

enum {
    IB_TEX_GLOW = BMF_TEX_GEN_ID_BASE, IB_TEX_VRAMP, IB_TEX_HRAMP, IB_TEX_VIGNETTE, IB_TEX_FOG, IB_TEX_LAVA,
    IB_TEX_SKY,   // + biome
};
enum { IB_TARGET_BG = BMF_DRAW_TARGET_ID_BASE };   // the crossfading background (render target, task B-01)
enum {
    IB_LAYER_BG = 0,          // 8 per background: the faded-out one at 0..7, the shown one at 8..15
    IB_LAYER_BG_MIX = 16,     // during a crossfade: the shown one (layers 8..15 in IB_TARGET_BG) over the other
    IB_LAYER_ZONES = 20, IB_LAYER_HAZARDS, IB_LAYER_PLATFORM_UNDER, IB_LAYER_PLATFORMS, IB_LAYER_PLATFORM_FX, IB_LAYER_ACTORS, IB_LAYER_SIGNS,
    IB_LAYER_UNDER_BALL, IB_LAYER_RINGS, IB_LAYER_BALL, IB_LAYER_BALL_TOP, IB_LAYER_PARTICLES, IB_LAYER_FLOATERS,
    IB_LAYER_WORLD_TEXT,
    IB_LAYER_WEATHER = 40, IB_LAYER_SCREEN_FX, IB_LAYER_FLASH,
    IB_LAYER_HUD = 50, IB_LAYER_HUD_TEXT, IB_LAYER_OVERLAY, IB_LAYER_OVERLAY_TEXT, IB_LAYER_FIELD, IB_LAYER_FIELD_TEXT,
};

// ---------------------------------------------------------------- textures (init)
// Piecewise-linear stops (t ascending) of color and alpha: ib_sky_at reads the sky texture's stops at a height.
static void ib_stops(f32 t, const f32* at, const u32* colors, const f32* alphas, i32 n, u32* color, f32* alpha) {
    i32 k = 0;
    while (k < n - 2 && t > at[k + 1]) k++;
    f32 u = at[k + 1] > at[k] ? ib_clamp((t - at[k]) / (at[k + 1] - at[k]), 0.0f, 1.0f) : 0.0f;
    *color = ib_mix(colors[k], colors[k + 1], u);
    *alpha = alphas[k] + (alphas[k + 1] - alphas[k]) * u;
}

// A 4-pixel-wide column of `height` rows: row y has the stops' color at t = y / (height - 1)
// (texgen samples row centers, so the gradient runs from row 0's center to the last row's).
static void ib_vertical_texture(bmf_ctx* cx, u32 id, i32 height, const bmf_tex_gradient_stop* stops, i32 n) {
    bmf_tex_image im = bmf_tex_gen_image(cx->frame, 4, height, 0);
    bmf_tex_gradient_desc column = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.5f }, .to = { 0.0f, (f32)height - 0.5f }, .stops = stops, .stop_count = n };
    bmf_tex_gen_gradient(&im, &column);
    bmf_tex_gen_atlas_add(id, &im);
}

// The original's canvas gradients as texgen gradients with its stops (alpha 0.55 is byte 140,
// 0.14 is 36, 0.4 is 102).
static void ib_make_textures(bmf_ctx* cx) {
    // Glow (draw.ts glowSprite): radial, white at alpha 1, 0.55 at 0.22, 0.14 at 0.55, 0 at 1.
    bmf_tex_image glow = bmf_tex_gen_image(cx->frame, 128, 128, 0);
    static const bmf_tex_gradient_stop glow_stops[4] = { { 0.0f, 0xFFFFFFFFu }, { 0.22f, 0xFFFFFF8Cu }, { 0.55f, 0xFFFFFF24u }, { 1.0f, 0xFFFFFF00u } };
    bmf_tex_gradient_desc glow_gradient = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 64.0f, 64.0f }, .to = { 128.0f, 64.0f }, .stops = glow_stops, .stop_count = 4 };
    bmf_tex_gen_gradient(&glow, &glow_gradient);
    bmf_tex_gen_atlas_add(IB_TEX_GLOW, &glow);
    static const bmf_tex_gradient_stop vramp_stops[2] = { { 0.0f, 0xFFFFFFFFu }, { 1.0f, 0xFFFFFF00u } };
    ib_vertical_texture(cx, IB_TEX_VRAMP, 64, vramp_stops, 2);
    bmf_tex_image h = bmf_tex_gen_image(cx->frame, 64, 4, 0);
    bmf_tex_gradient_desc hramp = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.5f, 0.0f }, .to = { 63.5f, 0.0f }, .from_color = 0xFFFFFF00u, .to_color = 0xFFFFFFFFu };
    bmf_tex_gen_gradient(&h, &hramp);
    bmf_tex_gen_atlas_add(IB_TEX_HRAMP, &h);
    // Vignette: clear inside half the radius, dark at the edge (the original's 0.35 .. 0.72 of the
    // window, here of an ellipse stretched over the view): alpha 0 at 0.35 / 0.72 of the radius.
    bmf_tex_image vig = bmf_tex_gen_image(cx->frame, 128, 128, 0);
    static const bmf_tex_gradient_stop vig_stops[2] = { { 0.35f / 0.72f, 0xFFFFFF00u }, { 1.0f, 0xFFFFFFFFu } };
    bmf_tex_gradient_desc vignette = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 64.0f, 64.0f }, .to = { 128.0f, 64.0f }, .stops = vig_stops, .stop_count = 2 };
    bmf_tex_gen_gradient(&vig, &vignette);
    bmf_tex_gen_atlas_add(IB_TEX_VIGNETTE, &vig);
    static const bmf_tex_gradient_stop fog_stops[3] = { { 0.0f, 0xFFFFFF00u }, { 0.55f, 0xFFFFFFFFu }, { 1.0f, 0xFFFFFF66u } };
    ib_vertical_texture(cx, IB_TEX_FOG, 64, fog_stops, 3);
    static const bmf_tex_gradient_stop lava_stops[3] = { { 0.0f, 0xFFD04AFFu }, { 0.18f, 0xFF6A2AFFu }, { 1.0f, 0x6A1408FFu } };
    ib_vertical_texture(cx, IB_TEX_LAVA, 64, lava_stops, 3);
    for (i32 b = 0; b < IB_BIOME_COUNT; b++) {
        const ib_look* look = &IB_LOOKS[b];
        bmf_tex_gradient_stop sky_stops[4] = { { 0.0f, look->top | 0xFFu }, { 0.5f, look->mid | 0xFFu }, { 0.78f, look->horizon | 0xFFu }, { 1.0f, look->horizon | 0xFFu } };
        ib_vertical_texture(cx, (u32)(IB_TEX_SKY + b), 256, sky_stops, 4);
    }
}

// ---------------------------------------------------------------- helpers
// draw.ts hash01: a deterministic unit hash for visuals.
static f32 ib_hash01(f32 n) {
    f32 s = bmf_sinf(n * 127.1f + 311.7f) * 43758.5453f;
    return s - bmf_floorf(s);
}

static f32 ib_noise1(f32 x, f32 seed) {
    f32 i = bmf_floorf(x);
    f32 f = x - i;
    f32 a = ib_hash01(i * 12.9898f + seed * 78.233f);
    f32 b = ib_hash01((i + 1.0f) * 12.9898f + seed * 78.233f);
    f32 u = f * f * (3.0f - 2.0f * f);
    return a + (b - a) * u;
}

static f32 ib_fbm(f32 x, f32 seed) {
    return ib_noise1(x, seed) * 0.58f + ib_noise1(x * 2.03f, seed + 7.0f) * 0.28f + ib_noise1(x * 4.1f, seed + 13.0f) * 0.14f;
}

static f32 ib_mod(f32 a, f32 n) { return a - bmf_floorf(a / n) * n; }

// Clips `layer` to the world rect (x, y, w, h) until bmf_draw_clear_clip. draw2d holds 255
// distinct boxes per frame and drops a layer's shapes past that, so past IB_CLIP_BUDGET boxes
// (counted per frame by ib_draw) the shapes are drawn unclipped instead.
enum { IB_CLIP_BUDGET = 200 };
static i32 ib_clips_used;

static void ib_clip(i32 layer, f32 x, f32 y, f32 w, f32 h) {
    if (ib_clips_used >= IB_CLIP_BUDGET) return;
    ib_clips_used++;
    bmf_draw_set_clip(layer, bmf_rect_make(x, y, bmf_fmaxf(0.0f, w), bmf_fmaxf(0.0f, h)));
}

static void ib_glow(i32 layer, f32 x, f32 y, f32 r, u32 color, f32 a) {
    if (a <= 0.003f || r <= 0.0f) return;
    bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    bmf_draw_sprite(layer, IB_TEX_GLOW, bmf_v2_make(x, y), bmf_v2_make(r * 2.0f, r * 2.0f), 0.0f, ib_alpha(color, bmf_fminf(1.0f, a)));
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
}

// A convex polygon as a triangle fan.
static void ib_poly(i32 layer, const bmf_v2* p, i32 n, u32 color) {
    for (i32 i = 1; i + 1 < n; i++) bmf_draw_triangle(layer, p[0], p[i], p[i + 1], color);
}

// Canvas ellipse() (y down: the original's rot and angles turn clockwise on screen, bmf's turn
// counter-clockwise, hence the negations). A stroke is centered on the path: a full turn is an
// elliptical ring reaching width / 2 outside it, a part of a turn a circular arc (every partial
// stroke here has rx == ry).
static void ib_ellipse(i32 layer, f32 x, f32 y, f32 rx, f32 ry, f32 rot, u32 color) {
    bmf_draw_ellipse(layer, bmf_v2_make(x, y), bmf_v2_make(rx, ry), -rot, color);
}

static void ib_ellipse_stroke(i32 layer, f32 x, f32 y, f32 rx, f32 ry, f32 rot, f32 a0, f32 a1, f32 width, u32 color) {
    if (bmf_fabsf(a1 - a0) >= BMF_TAU) bmf_draw_ellipse_ring(layer, bmf_v2_make(x, y), bmf_v2_make(rx + width * 0.5f, ry + width * 0.5f), -rot, width, color);
    else bmf_draw_arc(layer, bmf_v2_make(x, y), rx, -(a0 + rot), -(a1 + rot), width, color);
}

// A 4-point star (draw.ts star4).
static void ib_star4(i32 layer, f32 x, f32 y, f32 r, f32 rot, u32 color) {
    bmf_v2 p[9];
    p[0] = bmf_v2_make(x, y);
    for (i32 i = 0; i < 8; i++) {
        f32 a = rot + (f32)i * BMF_PI / 4.0f;
        f32 rr = i % 2 == 0 ? r : r * 0.3f;
        p[i + 1] = bmf_v2_make(x + bmf_cosf(a) * rr, y + bmf_sinf(a) * rr);
    }
    for (i32 i = 1; i <= 8; i++) bmf_draw_triangle(layer, p[0], p[i], p[i % 8 + 1], color);
}

// ---------------------------------------------------------------- background (screen space)
typedef struct ib_bg_frame { f32 w, h, cam_x, anchor, lift, time; b32 reduced; } ib_bg_frame;

static f32 ib_layer_y(const ib_bg_layer* layer, f32 u, const ib_bg_frame* f) {
    f32 base = f->h * layer->base + f->lift * layer->par * 2.2f;
    f32 seed = (f32)layer->seed;
    if (layer->kind == IB_BGL_JAG) {
        f32 n = ib_fbm(u * layer->freq, seed);
        f32 ridge = 1.0f - bmf_fabsf(n * 2.0f - 1.0f);
        return base - layer->amp * (0.25f + ridge * ridge * 0.95f);
    }
    return base - layer->amp * ib_fbm(u * layer->freq, seed);
}

static void ib_decorate(i32 layer_id, const ib_bg_layer* layer, const ib_look* look, const ib_bg_frame* f, f32 offset) {
    f32 cell = layer->deco == IB_DECO_PINES ? 22.0f : layer->deco == IB_DECO_TREES ? 48.0f : 60.0f;
    i32 k0 = bmf_f32_to_i32(bmf_floorf(offset / cell)) - 1, k1 = bmf_f32_to_i32(bmf_floorf((offset + f->w) / cell)) + 2;
    u32 color = ib_alpha(layer->color, 1.0f);
    for (i32 k = k0; k <= k1; k++) {
        f32 kf = (f32)k;
        f32 r = ib_hash01(kf * 9.13f + (f32)layer->seed);
        if (r < (layer->deco == IB_DECO_PINES ? 0.35f : 0.45f)) continue;
        f32 u = kf * cell + ib_hash01(kf * 2.2f) * cell * 0.6f;
        f32 sx = u - offset;
        f32 gy = ib_layer_y(layer, u, f) + 3.0f;
        f32 s = 0.6f + r * 0.7f;
        if (layer->deco == IB_DECO_PINES) {
            bmf_draw_triangle(layer_id, bmf_v2_make(sx - 7.0f * s, gy), bmf_v2_make(sx, gy - 28.0f * s), bmf_v2_make(sx + 7.0f * s, gy), color);
        } else if (layer->deco == IB_DECO_TREES) {
            bmf_draw_rect(layer_id, bmf_v2_make(sx, gy - 8.0f * s), bmf_v2_make(3.0f, 16.0f * s), 0.0f, color);
            bmf_draw_circle(layer_id, bmf_v2_make(sx, gy - 20.0f * s), 11.0f * s, color);
            bmf_draw_circle(layer_id, bmf_v2_make(sx + 7.0f * s, gy - 14.0f * s), 8.0f * s, color);
            bmf_draw_circle(layer_id, bmf_v2_make(sx - 7.0f * s, gy - 15.0f * s), 7.0f * s, color);
        } else if (layer->deco == IB_DECO_CRYSTALS) {
            bmf_v2 p[4] = { bmf_v2_make(sx - 5.0f * s, gy), bmf_v2_make(sx - 2.0f * s, gy - 26.0f * s), bmf_v2_make(sx + 3.0f * s, gy - 30.0f * s), bmf_v2_make(sx + 6.0f * s, gy) };
            ib_poly(layer_id, p, 4, ib_alpha(look->accent, 0.28f));
            if (!f->reduced) ib_glow(layer_id, sx, gy - 14.0f * s, 18.0f * s, look->accent, (0.12f + 0.08f * bmf_sinf(f->time * 1.5f + kf)));
        }
    }
}

static void ib_draw_bg_layer(i32 layer_id, const ib_bg_layer* layer, const ib_look* look, const ib_bg_frame* f) {
    f32 w = f->w, h = f->h;
    f32 offset = f->cam_x * layer->par - f->anchor;
    f32 base = h * layer->base + f->lift * layer->par * 2.2f;
    u32 color = ib_alpha(layer->color, 1.0f);
    f32 seed = (f32)layer->seed;
    if (layer->kind == IB_BGL_SOFT || layer->kind == IB_BGL_JAG || layer->kind == IB_BGL_CAVE) {
        f32 step = layer->kind == IB_BGL_JAG ? 12.0f : 8.0f;
        f32 prev_y = ib_layer_y(layer, -step + offset, f);
        for (f32 sx = -step; sx <= w + step; sx += step) {
            f32 y = ib_layer_y(layer, sx + step + offset, f);
            bmf_v2 p[4] = { bmf_v2_make(sx, prev_y), bmf_v2_make(sx + step, y), bmf_v2_make(sx + step, h + 10.0f), bmf_v2_make(sx, h + 10.0f) };
            ib_poly(layer_id, p, 4, color);
            prev_y = y;
        }
        if (layer->kind == IB_BGL_CAVE) {
            // Stalactites hang from a ceiling that scrolls with the same layer.
            f32 cell = 34.0f;
            i32 k0 = bmf_f32_to_i32(bmf_floorf(offset / cell)) - 1, k1 = bmf_f32_to_i32(bmf_floorf((offset + w) / cell)) + 2;
            bmf_draw_rect(layer_id, bmf_v2_make(w * 0.5f, 10.0f), bmf_v2_make(w + 20.0f, 40.0f), 0.0f, color);
            for (i32 k = k0; k <= k1; k++) {
                f32 kf = (f32)k;
                f32 sx = kf * cell - offset;
                f32 len = 20.0f + ib_hash01(kf * 3.3f + seed) * 110.0f + f->lift * layer->par;
                f32 top = 18.0f + ib_hash01(kf * 1.7f) * 14.0f;
                bmf_draw_triangle(layer_id, bmf_v2_make(sx, top), bmf_v2_make(sx + cell, top), bmf_v2_make(sx + cell * 0.5f, len), color);
                bmf_draw_rect(layer_id, bmf_v2_make(sx + cell * 0.5f, top * 0.5f), bmf_v2_make(cell + 1.0f, top), 0.0f, color);
            }
        }
        if (layer->deco != IB_DECO_NONE) ib_decorate(layer_id, layer, look, f, offset);
        return;
    }
    if (layer->kind == IB_BGL_CITY || layer->kind == IB_BGL_FACTORY) {
        f32 cell = layer->kind == IB_BGL_CITY ? 64.0f : 92.0f;
        i32 k0 = bmf_f32_to_i32(bmf_floorf(offset / cell)) - 1, k1 = bmf_f32_to_i32(bmf_floorf((offset + w) / cell)) + 2;
        for (i32 k = k0; k <= k1; k++) {
            f32 kf = (f32)k;
            f32 hr = ib_hash01(kf * 5.31f + seed), wr = ib_hash01(kf * 2.17f + seed * 3.0f);
            f32 bw = cell * (0.55f + wr * 0.5f);
            f32 bh = layer->amp * (0.3f + hr * 0.7f);
            f32 sx = kf * cell - offset;
            f32 top = base - bh;
            bmf_draw_rect(layer_id, bmf_v2_make(sx + bw * 0.5f, (top + h + 10.0f) * 0.5f), bmf_v2_make(bw, h + 10.0f - top), 0.0f, color);
            if (layer->kind == IB_BGL_CITY && hr > 0.55f) bmf_draw_rect(layer_id, bmf_v2_make(sx + bw * 0.45f + 1.0f, top - 9.0f), bmf_v2_make(2.0f, 18.0f), 0.0f, color);
            if (layer->kind == IB_BGL_FACTORY) {
                if (wr > 0.45f) {
                    f32 cxs = sx + bw * 0.7f;
                    f32 stack = 50.0f + hr * 30.0f;
                    bmf_draw_rect(layer_id, bmf_v2_make(cxs + 4.5f, top - 44.0f - hr * 30.0f + stack * 0.5f), bmf_v2_make(9.0f, stack), 0.0f, color);
                    if (!f->reduced) {
                        for (i32 s = 0; s < 4; s++) {
                            f32 t = ib_mod(f->time * 0.22f + (f32)s * 0.25f + wr, 1.0f);
                            bmf_draw_circle(layer_id, bmf_v2_make(cxs + 4.0f + t * 26.0f, top - 50.0f - hr * 30.0f - t * 70.0f), 7.0f + t * 16.0f, ib_alpha(look->fog, (1.0f - t) * 0.22f));
                        }
                    }
                } else {
                    for (i32 t = 0; t < 3; t++) {   // saw-tooth roof
                        f32 x0 = sx + (f32)t * bw / 3.0f;
                        bmf_draw_triangle(layer_id, bmf_v2_make(x0, top), bmf_v2_make(x0 + bw / 3.0f, top - 14.0f), bmf_v2_make(x0 + bw / 3.0f, top), color);
                    }
                }
            }
            if (layer->deco == IB_DECO_WINDOWS) {
                f32 flick = f->reduced ? 1.0f : 0.75f + 0.25f * bmf_sinf(f->time * (0.8f + hr * 2.0f) + kf);
                f32 fade = layer->par < 0.1f ? 0.6f : 1.0f;
                f32 a = 0.35f * flick * fade;
                for (i32 row = 0; top + 10.0f + (f32)row * 11.0f < h; row++) {
                    for (i32 col = 0; (f32)col * 9.0f + 6.0f < bw - 4.0f; col++) {
                        f32 r = ib_hash01(kf * 31.1f + (f32)row * 7.3f + (f32)col * 1.9f + seed);
                        if (r < 0.7f) continue;
                        bmf_draw_rect(layer_id, bmf_v2_make(sx + 7.0f + (f32)col * 9.0f, top + 10.5f + (f32)row * 11.0f), bmf_v2_make(4.0f, 5.0f), 0.0f,
                                      ib_alpha(r > 0.9f ? look->sun : look->accent, a));
                    }
                }
            }
            if (layer->deco == IB_DECO_LIGHTS && hr > 0.5f) {
                b32 on = f->reduced || bmf_sinf(f->time * 2.4f + kf * 1.3f) > 0.0f;
                if (on) ib_glow(layer_id, sx + bw * 0.5f, top - 2.0f, 9.0f, 0xFF5A4AFFu, 0.8f);
            }
        }
        return;
    }
    if (layer->kind == IB_BGL_CLOUD) {
        f32 cell = 110.0f;
        i32 k0 = bmf_f32_to_i32(bmf_floorf(offset / cell)) - 2, k1 = bmf_f32_to_i32(bmf_floorf((offset + w) / cell)) + 3;
        f32 drift = f->reduced ? 0.0f : f->time * 6.0f * layer->par * 10.0f;
        for (i32 k = k0; k <= k1; k++) {
            f32 kf = (f32)k;
            f32 r = layer->amp * (0.55f + ib_hash01(kf * 4.1f + seed) * 0.6f);
            f32 sx = kf * cell - offset - ib_mod(drift, cell);
            f32 cy = base - ib_hash01(kf * 9.7f + seed) * layer->amp * 0.5f;
            bmf_draw_circle(layer_id, bmf_v2_make(sx, cy), r, color);
            bmf_draw_circle(layer_id, bmf_v2_make(sx + cell * 0.5f, cy + r * 0.2f), r * 0.62f, color);
        }
        bmf_draw_rect(layer_id, bmf_v2_make(w * 0.5f, (base + h + 10.0f) * 0.5f), bmf_v2_make(w + 20.0f, h + 10.0f - base), 0.0f, color);
        return;
    }
    // Floating islands.
    f32 cell = 240.0f;
    i32 k0 = bmf_f32_to_i32(bmf_floorf(offset / cell)) - 1, k1 = bmf_f32_to_i32(bmf_floorf((offset + w) / cell)) + 2;
    u32 rim = ib_alpha(ib_mix(layer->color, look->horizon, 0.35f), 1.0f);
    for (i32 k = k0; k <= k1; k++) {
        f32 kf = (f32)k;
        if (ib_hash01(kf * 7.7f + seed) < 0.3f) continue;
        f32 iw = 50.0f + ib_hash01(kf * 3.9f + seed) * 110.0f;
        f32 sx = kf * cell - offset + ib_hash01(kf * 1.3f) * 80.0f;
        f32 bob = f->reduced ? 0.0f : bmf_sinf(f->time * 0.6f + kf) * 5.0f;
        f32 iy = base - ib_hash01(kf * 2.9f + seed) * h * 0.26f + bob;
        f32 depth = iw * (0.5f + ib_hash01(kf * 6.1f) * 0.5f);
        bmf_v2 p[6] = {
            bmf_v2_make(sx, iy), bmf_v2_make(sx + iw, iy), bmf_v2_make(sx + iw * 0.78f, iy + depth * 0.35f),
            bmf_v2_make(sx + iw * 0.56f, iy + depth), bmf_v2_make(sx + iw * 0.38f, iy + depth * 0.5f), bmf_v2_make(sx + iw * 0.16f, iy + depth * 0.3f),
        };
        ib_poly(layer_id, p, 6, color);
        bmf_draw_rect(layer_id, bmf_v2_make(sx + iw * 0.5f, iy - 0.5f), bmf_v2_make(iw, 3.0f), 0.0f, rim);
    }
}

// The sky's color at height y (the gradient's stops), for the synth sun's scan gaps.
static u32 ib_sky_at(const ib_look* look, f32 t) {
    static const f32 at[4] = { 0.0f, 0.5f, 0.78f, 1.0f };
    static const f32 alphas[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    u32 colors[4] = { look->top, look->mid, look->horizon, look->horizon };
    u32 c;
    f32 a;
    ib_stops(ib_clamp(t, 0.0f, 1.0f), at, colors, alphas, 4, &c, &a);
    return c;
}

static void ib_celestial(i32 glow_layer, i32 disc_layer, const ib_look* look, const ib_bg_frame* f) {
    f32 w = f->w, h = f->h;
    f32 x = w * look->sun_x, y = h * look->sun_y + f->lift * 0.08f;
    f32 r = look->sun_r * bmf_fminf(1.2f, bmf_fmaxf(0.7f, h / 720.0f));
    switch (look->celestial) {
    case IB_CEL_SUN:
        ib_glow(glow_layer, x, y, r * 7.0f, look->sun_glow, 0.45f);
        ib_glow(glow_layer, x, y, r * 2.4f, look->sun, 0.55f);
        bmf_draw_circle(disc_layer, bmf_v2_make(x, y), r, ib_alpha(look->sun, 1.0f));
        break;
    case IB_CEL_SYNTH: {
        ib_glow(glow_layer, x, y, r * 4.0f, look->sun_glow, 0.5f);
        // A vertical gradient disc: bands of the two colors.
        for (i32 i = 0; i < 16; i++) {
            f32 t0 = (f32)i / 16.0f, t1 = (f32)(i + 1) / 16.0f;
            f32 yy = -r + (t0 + t1) * r;
            f32 half = bmf_sqrtf(bmf_fmaxf(0.0f, r * r - yy * yy));
            bmf_draw_rect(disc_layer, bmf_v2_make(x, y + yy), bmf_v2_make(half * 2.0f, r * 2.0f / 16.0f + 0.5f), 0.0f, ib_alpha(ib_mix(look->sun, look->sun_glow, (t0 + t1) * 0.5f), 1.0f));
        }
        // Retro scan gaps, painted with the sky so they read as cut-outs.
        for (i32 i = 0; i < 7; i++) {
            f32 gy = y + r * 0.08f + (f32)i * r * 0.14f, gh = 2.0f + (f32)i * 1.6f;
            bmf_draw_rect(disc_layer, bmf_v2_make(x, gy + gh * 0.5f), bmf_v2_make(r * 2.0f + 4.0f, gh), 0.0f, ib_alpha(ib_sky_at(look, (gy + gh * 0.5f) / h), 1.0f));
        }
        break;
    }
    case IB_CEL_PLANET: {
        ib_glow(glow_layer, x, y, r * 4.0f, look->sun_glow, 0.35f);
        bmf_draw_circle(disc_layer, bmf_v2_make(x, y), r, ib_alpha(ib_mix(look->sun, look->top, 0.5f), 1.0f));
        bmf_draw_circle(disc_layer, bmf_v2_make(x - r * 0.12f, y - r * 0.12f), r * 0.86f, ib_alpha(look->sun, 1.0f));
        bmf_draw_circle(disc_layer, bmf_v2_make(x - r * 0.35f, y - r * 0.35f), r * 0.35f, ib_alpha(ib_mix(look->sun, 0xFFFFFFFFu, 0.5f), 0.6f));
        ib_ellipse_stroke(disc_layer, x, y, r * 1.8f, r * 0.36f, -0.28f, 0.0f, BMF_TAU, 3.0f, ib_alpha(look->sun, 0.55f));
        break;
    }
    case IB_CEL_ECLIPSE: {
        f32 pulse = f->reduced ? 1.0f : 0.85f + bmf_sinf(f->time * 0.8f) * 0.15f;
        ib_glow(glow_layer, x, y, r * 5.0f, look->sun_glow, 0.4f * pulse);
        ib_glow(glow_layer, x, y, r * 1.8f, 0xFFF1C9FFu, 0.7f);
        bmf_draw_circle(disc_layer, bmf_v2_make(x, y), r, ib_alpha(look->sun, 1.0f));
        bmf_draw_ring(disc_layer, bmf_v2_make(x, y), r, 1.5f, ib_alpha(0xFFF1C9FFu, 0.8f));
        break;
    }
    case IB_CEL_SHAFTS:
        for (i32 i = 0; i < 4; i++) {
            f32 sway = f->reduced ? 0.0f : bmf_sinf(f->time * 0.3f + (f32)i * 1.7f) * 30.0f;
            f32 sx = w * (0.18f + (f32)i * 0.24f) + sway - ib_mod(f->cam_x * 0.04f, 80.0f);
            f32 top_w = 40.0f + (f32)i * 10.0f, len = h * 0.8f;
            // A slanted shaft: a rotated ramp sprite (the original's trapezoid with a gradient).
            f32 dx = 100.0f + (f32)i * 15.0f;
            f32 angle = bmf_atan2f(dx, len);
            bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
            bmf_draw_sprite(glow_layer, IB_TEX_VRAMP, bmf_v2_make(sx + top_w * 0.5f + dx * 0.5f, len * 0.5f), bmf_v2_make(top_w + 50.0f, len), angle, ib_alpha(look->sun, 0.12f));
            bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        }
        break;
    default: break;
    }
}

// draw.ts paintBackground: the sky, stars, the celestial, the far range, haze, the near ranges.
static void ib_paint_background(i32 base_layer, i32 biome, const ib_bg_frame* f, f32 heat) {
    const ib_look* look = &IB_LOOKS[biome];
    f32 w = f->w, h = f->h;
    bmf_draw_sprite(base_layer, (u32)(IB_TEX_SKY + biome), bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w + 2.0f, h + 2.0f), 0.0f, 0xFFFFFFFFu);
    if (look->nebula) {
        ib_glow(base_layer, w * 0.2f, h * 0.25f, w * 0.35f, 0xFF5AD0FFu, 0.18f);
        ib_glow(base_layer, w * 0.75f, h * 0.18f, w * 0.3f, 0x5AD0FFFFu, 0.14f);
    }
    if (look->stars > 0.0f) {
        for (i32 i = 0; i < 90; i++) {
            f32 fi = (f32)i;
            f32 sx = ib_mod(ib_hash01(fi * 19.1f) * w * 1.5f - f->cam_x * 0.01f, w);
            f32 sy = ib_hash01(fi * 7.7f) * h * 0.62f;
            f32 tw = f->reduced ? 1.0f : 0.55f + 0.45f * bmf_sinf(f->time * (1.2f + ib_hash01(fi * 3.1f) * 2.4f) + fi);
            f32 a = look->stars * (0.2f + ib_hash01(fi) * 0.6f) * tw * (1.0f - sy / (h * 0.7f));
            f32 size = ib_hash01(fi + 3.0f) > 0.86f ? 2.0f : 1.0f;
            bmf_draw_rect(base_layer, bmf_v2_make(sx + size * 0.5f, sy + size * 0.5f), bmf_v2_make(size, size), 0.0f, ib_alpha(0xFFFFFFFFu, a));
        }
        if (!f->reduced) {   // an occasional shooting star
            f32 cycle = ib_mod(f->time, 9.0f);
            if (cycle < 0.7f) {
                f32 t = cycle / 0.7f;
                f32 seed = bmf_floorf(f->time / 9.0f);
                f32 sx = w * (0.2f + ib_hash01(seed) * 0.6f) + t * 220.0f;
                f32 sy = h * (0.08f + ib_hash01(seed + 1.0f) * 0.2f) + t * 90.0f;
                for (i32 s = 0; s < 6; s++) {
                    f32 u0 = (f32)s / 6.0f, u1 = (f32)(s + 1) / 6.0f;
                    bmf_draw_line(base_layer, bmf_v2_make(sx - 90.0f + 90.0f * u0, sy - 36.0f + 36.0f * u0), bmf_v2_make(sx - 90.0f + 90.0f * u1, sy - 36.0f + 36.0f * u1),
                                  1.5f, ib_alpha(0xFFFFFFFFu, 0.8f * (1.0f - t) * u1));
                }
            }
        }
    }
    ib_celestial(base_layer + 1, base_layer + 2, look, f);
    ib_draw_bg_layer(base_layer + 3, &look->layers[0], look, f);
    // Atmospheric perspective: a band of haze in front of the far range.
    f32 fog_top = h * 0.4f;
    bmf_draw_sprite(base_layer + 4, IB_TEX_FOG, bmf_v2_make(w * 0.5f, (fog_top + h) * 0.5f), bmf_v2_make(w + 2.0f, h - fog_top), 0.0f, ib_alpha(look->fog, look->fog_a));
    ib_draw_bg_layer(base_layer + 5, &look->layers[1], look, f);
    ib_draw_bg_layer(base_layer + 6, &look->layers[2], look, f);
    if (heat > 0.05f && !f->reduced) bmf_draw_rect(base_layer + 7, bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(0xFF6E32FFu, heat * 0.1f));
}

// draw.ts paintWeather (screen space, over the world).
static void ib_paint_weather(i32 layer, const ib_look* look, const ib_bg_frame* f, f32 cam_y, f32 a) {
    if (f->reduced || a <= 0.01f) return;
    f32 w = f->w, h = f->h, t = f->time;
    i32 n = look->weather == IB_WEATHER_RAIN ? 70 : look->weather == IB_WEATHER_WIND ? 22 : 46;
    for (i32 i = 0; i < n; i++) {
        f32 fi = (f32)i;
        f32 r1 = ib_hash01(fi * 3.17f), r2 = ib_hash01(fi * 7.31f), r3 = ib_hash01(fi * 1.93f);
        f32 par = 0.3f + r3 * 0.9f;
        f32 bx = r1 * (w + 80.0f) - f->cam_x * par * 0.6f;
        f32 by = r2 * (h + 80.0f) + cam_y * par * 0.15f;
        switch (look->weather) {
        case IB_WEATHER_POLLEN:
        case IB_WEATHER_ASH: {
            f32 fall = look->weather == IB_WEATHER_ASH ? 22.0f : -8.0f;
            f32 x = ib_mod(bx - t * 14.0f + bmf_sinf(t * 0.9f + fi) * 12.0f, w + 80.0f) - 40.0f;
            f32 y = ib_mod(by + t * fall, h + 80.0f) - 40.0f;
            bmf_draw_circle(layer, bmf_v2_make(x, y), 0.8f + r3 * 1.6f, ib_alpha(look->weather == IB_WEATHER_ASH ? 0xD8D0C8FFu : 0xFFF2C8FFu, a * (0.25f + r3 * 0.45f)));
            break;
        }
        case IB_WEATHER_WIND: {
            f32 x = ib_mod(bx - t * (380.0f + r3 * 300.0f), w + 400.0f) - 200.0f;
            f32 y = ib_mod(by, h);
            f32 len = 110.0f + r3 * 60.0f;
            u32 c = ib_alpha(0xFFFFFFFFu, a * (0.12f + r3 * 0.2f));
            bmf_draw_line(layer, bmf_v2_make(x, y), bmf_v2_make(x + len * 0.5f, y - 3.0f), 1.0f + r3, c);
            bmf_draw_line(layer, bmf_v2_make(x + len * 0.5f, y - 3.0f), bmf_v2_make(x + len, y + bmf_sinf(t + fi) * 4.0f), 1.0f + r3, c);
            break;
        }
        case IB_WEATHER_RAIN: {
            f32 x = ib_mod(bx - t * 120.0f, w + 80.0f) - 40.0f;
            f32 y = ib_mod(by + t * (700.0f + r3 * 400.0f), h + 80.0f) - 40.0f;
            bmf_draw_line(layer, bmf_v2_make(x, y), bmf_v2_make(x - 4.0f, y + 14.0f + r3 * 10.0f), 1.0f, ib_alpha(r1 > 0.8f ? 0xFF7AD8FFu : 0x8AF3FFFFu, a * (0.1f + r3 * 0.25f)));
            break;
        }
        case IB_WEATHER_EMBERS:
        case IB_WEATHER_SPARKS:
        case IB_WEATHER_GOLD: {
            f32 rise = look->weather == IB_WEATHER_SPARKS ? 30.0f : 46.0f;
            f32 x = ib_mod(bx + bmf_sinf(t * 1.3f + fi) * 18.0f - t * 10.0f, w + 80.0f) - 40.0f;
            f32 y = ib_mod(by - t * rise * (0.5f + r3), h + 80.0f) - 40.0f;
            f32 flick = 0.5f + 0.5f * bmf_sinf(t * 6.0f + fi * 2.1f);
            u32 c = look->weather == IB_WEATHER_EMBERS ? (r1 > 0.5f ? 0xFF9A3CFFu : 0xFFD07AFFu) : look->weather == IB_WEATHER_SPARKS ? 0x9FF5E0FFu : 0xFFE08AFFu;
            ib_glow(layer, x, y, 4.0f + r3 * 5.0f, c, a * (0.25f + r3 * 0.5f) * (0.5f + flick * 0.5f));
            break;
        }
        default: {   // dust, motes, glitter
            f32 x = ib_mod(bx + bmf_sinf(t * 0.4f + fi) * 20.0f - t * 6.0f, w + 80.0f) - 40.0f;
            f32 y = ib_mod(by + bmf_cosf(t * 0.3f + fi) * 16.0f + t * 4.0f, h + 80.0f) - 40.0f;
            f32 tw = 0.5f + 0.5f * bmf_sinf(t * (2.0f + r3 * 3.0f) + fi);
            f32 alpha = a * (0.2f + tw * 0.5f);
            if (look->weather == IB_WEATHER_GLITTER && r1 > 0.6f) ib_star4(layer, x, y, 2.0f + tw * 3.0f, t + fi, ib_alpha(0xFFE8FFFFu, alpha));
            else bmf_draw_rect(layer, bmf_v2_make(x + 0.75f, y + 0.75f), bmf_v2_make(1.5f, 1.5f), 0.0f, ib_alpha(look->weather == IB_WEATHER_MOTES ? 0xC4B5FDFFu : look->dust, alpha));
        }
        }
    }
}

// ---------------------------------------------------------------- the world (camera space)
static void ib_draw_zone(const ib_sim* s, i32 z, f32 time, b32 reduced) {
    f32 x = s->zone_x[z], y = s->zone_y[z], w = s->zone_w[z], h = s->zone_h[z];
    f32 id = (f32)s->zone_id[z];
    i32 L = IB_LAYER_ZONES;
    i32 kind = s->zone_kind[z];
    ib_clip(L, x, y, w, h);
    if (kind == IB_ZONE_FLIPGRAV) {
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h * 0.25f), bmf_v2_make(w, h * 0.5f), 0.0f, 0xAA8CFF24u);
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h * 0.75f), bmf_v2_make(w, h * 0.5f), 0.0f, 0xAA8CFF24u);
        bmf_draw_sprite(L, IB_TEX_VRAMP, bmf_v2_make(x + w * 0.5f, y + h * 0.15f), bmf_v2_make(w, h * 0.3f), 0.0f, 0xAA8CFF20u);
        for (f32 lx = x + 20.0f; lx < x + w; lx += 60.0f) {
            f32 ly = y + h - ib_mod(time * 60.0f + lx, h);
            bmf_draw_line(L, bmf_v2_make(lx - 7.0f, ly + 7.0f), bmf_v2_make(lx, ly), 2.0f, 0xC8B4FF5Au);
            bmf_draw_line(L, bmf_v2_make(lx, ly), bmf_v2_make(lx + 7.0f, ly + 7.0f), 2.0f, 0xC8B4FF5Au);
        }
    } else if (kind == IB_ZONE_WIND || kind == IB_ZONE_GLIDE) {
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w, h), 0.0f, 0xFFFFFF0Au);
        f32 dir = kind == IB_ZONE_GLIDE ? 1.0f : ib_sign(s->zone_vx[z] != 0.0f ? s->zone_vx[z] : 1.0f);
        i32 n = bmf_max_i32(4, bmf_f32_to_i32(bmf_floorf((w * h) / 9000.0f)));
        for (i32 i = 0; i < n; i++) {
            f32 lx = x + ib_mod(ib_hash01((f32)i * 3.3f + id) * w + (reduced ? 0.0f : time * 260.0f * dir), w + 60.0f) - 30.0f;
            f32 ly = y + ib_hash01((f32)i * 5.1f + id) * h;
            bmf_draw_line(L, bmf_v2_make(lx, ly), bmf_v2_make(lx + 36.0f * dir, ly), 1.5f, 0xFFFFFF38u);
        }
    } else if (kind == IB_ZONE_UPDRAFT) {
        bmf_draw_sprite(L, IB_TEX_VRAMP, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w, h), BMF_PI, 0xB4E6FF29u);
        for (i32 i = 0; i < 10; i++) {
            f32 lx = x + ib_hash01((f32)i * 2.7f + id) * w;
            f32 ly = y + h - ib_mod(ib_hash01((f32)i * 8.1f) * h + (reduced ? 0.0f : time * 200.0f), h + 40.0f);
            bmf_draw_line(L, bmf_v2_make(lx, ly), bmf_v2_make(lx, ly + 26.0f), 1.5f, 0xD2F0FF4Du);
        }
    } else {
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w, h), 0.0f, 0xC8DCFF0Fu);
        for (i32 i = 0; i < 8; i++) {
            f32 bx = x + ib_hash01((f32)i * 4.4f + id) * w;
            f32 by = y + h - ib_mod(ib_hash01((f32)i * 1.1f) * h + (reduced ? 0.0f : time * 30.0f), h);
            bmf_draw_ring(L, bmf_v2_make(bx, by), 3.0f + ib_hash01((f32)i) * 4.0f, 1.0f, 0xDCEBFF4Du);
        }
    }
    bmf_draw_clear_clip(L);
}

static void ib_draw_hazard(const ib_sim* s, i32 hz, f32 time, u32 danger, b32 reduced) {
    i32 L = IB_LAYER_HAZARDS;
    f32 x = s->hazard_x[hz], y = s->hazard_y[hz], w = s->hazard_w[hz], h = s->hazard_h[hz];
    f32 id = (f32)s->hazard_id[hz];
    i32 kind = s->hazard_kind[hz];
    if (kind == IB_HAZ_SPIKES) {
        i32 n = bmf_max_i32(1, bmf_f32_to_i32(bmf_floorf(w / 14.0f)));
        f32 sw = w / (f32)n;
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h - 1.0f), bmf_v2_make(w, 4.0f), 0.0f, 0x140A148Cu);
        u32 hi = ib_mix(danger, 0xFFFFFFFFu, 0.35f), lo = ib_mix(danger, 0x1E0A1EFFu, 0.5f);
        for (i32 i = 0; i < n; i++) {
            f32 sx = x + (f32)i * sw;
            bmf_draw_triangle(L, bmf_v2_make(sx, y + h), bmf_v2_make(sx + sw * 0.5f, y), bmf_v2_make(sx + sw, y + h), lo);
            bmf_draw_triangle(L, bmf_v2_make(sx + sw * 0.25f, y + h * 0.5f), bmf_v2_make(sx + sw * 0.5f, y), bmf_v2_make(sx + sw * 0.75f, y + h * 0.5f), hi);
            bmf_draw_triangle(L, bmf_v2_make(sx + sw * 0.5f, y), bmf_v2_make(sx + sw * 0.32f, y + h), bmf_v2_make(sx + sw * 0.42f, y + h), 0xFFFFFF59u);
        }
        return;
    }
    if (kind == IB_HAZ_LASER) {
        b32 hot = ib_laser_hot(s, hz, time), warm = ib_laser_warm(s, hz, time);
        f32 cx = x + w * 0.5f;
        bmf_draw_rect_rounded(L, bmf_v2_make(cx, y - 3.0f), bmf_v2_make(14.0f, 10.0f), 0.0f, 3.0f, 0x2A2436FFu);
        bmf_draw_rect_rounded(L, bmf_v2_make(cx, y + h + 3.0f), bmf_v2_make(14.0f, 10.0f), 0.0f, 3.0f, 0x2A2436FFu);
        if (hot) {
            f32 flick = reduced ? 1.0f : 0.85f + ib_hash01(time * 60.0f + id) * 0.15f;
            bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
            bmf_draw_rect(L, bmf_v2_make(cx, y + h * 0.5f), bmf_v2_make(18.0f, h), 0.0f, ib_alpha(danger, 0.28f * flick));
            bmf_draw_rect(L, bmf_v2_make(cx, y + h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(danger, 0.9f));
            bmf_draw_rect(L, bmf_v2_make(cx, y + h * 0.5f), bmf_v2_make(2.0f, h), 0.0f, 0xFFFFFFE6u);
            bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
            ib_glow(L, cx, y, 20.0f, danger, 0.9f);
            ib_glow(L, cx, y + h, 20.0f, danger, 0.9f);
        } else {
            u32 c = warm ? ib_alpha(0xFFD0A8FFu, 0.55f + 0.3f * bmf_sinf(time * 30.0f)) : 0xFFD0A824u;
            f32 dash = warm ? 6.0f : 2.0f, gap = warm ? 4.0f : 8.0f;
            for (f32 yy = y; yy < y + h; yy += dash + gap) bmf_draw_line(L, bmf_v2_make(cx, yy), bmf_v2_make(cx, bmf_fminf(y + h, yy + dash)), warm ? 2.0f : 1.0f, c);
            if (warm) {
                ib_glow(L, cx, y, 14.0f, 0xFFB080FFu, 0.7f);
                ib_glow(L, cx, y + h, 14.0f, 0xFFB080FFu, 0.7f);
            }
        }
        return;
    }
    if (kind == IB_HAZ_CRUSHER) {
        f32 u = ib_crusher_amount(s, hz, time);
        f32 cy = y + u * s->hazard_amp[hz];
        b32 hot = u > 0.62f;
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, cy - 300.0f), bmf_v2_make(12.0f, 600.0f), 0.0f, 0x3A3440FFu);
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f - 4.5f, cy - 300.0f), bmf_v2_make(3.0f, 600.0f), 0.0f, 0xFFFFFF1Fu);
        bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, cy + h * 0.5f), bmf_v2_make(w, h), 0.0f, 4.0f, 0x4A4452FFu);
        bmf_draw_sprite(L, IB_TEX_VRAMP, bmf_v2_make(x + w * 0.5f, cy + (h - 12.0f) * 0.5f), bmf_v2_make(w - 4.0f, h - 12.0f), 0.0f, 0x8A8094FFu);
        // Hazard stripes along the striking face, clipped to it (drawn after the layer's unclipped shapes).
        ib_clip(L, x, cy + h - 12.0f, w, 12.0f);
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, cy + h - 6.0f), bmf_v2_make(w, 12.0f), 0.0f, hot ? danger : 0xF2C14EFFu);
        for (f32 sx = x - 12.0f; sx < x + w + 12.0f; sx += 16.0f) {
            bmf_v2 p[4] = { bmf_v2_make(sx, cy + h), bmf_v2_make(sx + 8.0f, cy + h - 12.0f), bmf_v2_make(sx + 14.0f, cy + h - 12.0f), bmf_v2_make(sx + 6.0f, cy + h) };
            ib_poly(L, p, 4, 0x1B1620FFu);
        }
        bmf_draw_clear_clip(L);
        if (u == 0.0f) {   // telegraph: a warning glow that swells before the slam
            f32 t = ib_mod(time * s->hazard_freq[hz] + s->hazard_phase[hz], 1.0f);
            if (t > 0.4f && t < 0.58f) ib_glow(L, x + w * 0.5f, cy + h, w * 0.7f, 0xFFB15AFFu, (t - 0.4f) / 0.18f * 0.6f);
        }
        if (hot) ib_glow(L, x + w * 0.5f, cy + h, w * 0.6f, danger, 0.4f);
        return;
    }
    if (kind == IB_HAZ_LAVA) {
        // The wavy surface as a strip of quads over the lava gradient's columns.
        for (f32 sx = x; sx < x + w; sx += 8.0f) {
            f32 x1 = bmf_fminf(x + w, sx + 8.0f);
            f32 w0 = reduced ? 0.0f : bmf_sinf(sx * 0.05f + time * 3.0f) * 3.0f + bmf_sinf(sx * 0.11f - time * 2.0f) * 2.0f;
            f32 w1 = reduced ? 0.0f : bmf_sinf(x1 * 0.05f + time * 3.0f) * 3.0f + bmf_sinf(x1 * 0.11f - time * 2.0f) * 2.0f;
            f32 top = bmf_fminf(w0, w1);
            bmf_draw_sprite(L, IB_TEX_LAVA, bmf_v2_make((sx + x1) * 0.5f, y + (top + h) * 0.5f), bmf_v2_make(x1 - sx + 0.5f, h - top), 0.0f, 0xFFFFFFFFu);
        }
        bmf_draw_sprite(L, IB_TEX_VRAMP, bmf_v2_make(x + w * 0.5f, y - 30.0f), bmf_v2_make(w, 60.0f), BMF_PI, 0xFF6E284Du);
        if (!reduced) {
            for (i32 i = 0; (f32)i < bmf_ceilf(w / 60.0f); i++) {
                f32 t = ib_mod(time * 0.8f + ib_hash01((f32)i + id), 1.0f);
                f32 bx = x + ib_hash01((f32)i * 3.7f + id) * w;
                bmf_draw_circle(L, bmf_v2_make(bx, y + 4.0f - t * 10.0f), 2.0f + t * 4.0f, ib_alpha(0xFFDC78FFu, 0.8f * (1.0f - t)));
            }
        }
        return;
    }
    if (kind == IB_HAZ_SWEEP && s->hazard_phase[hz] > 0.0f) {
        f32 sx = ib_sweep_x(s, hz, time);
        bmf_draw_sprite(L, IB_TEX_HRAMP, bmf_v2_make(sx - 80.0f, y + h * 0.5f), bmf_v2_make(160.0f, h), 0.0f, ib_alpha(danger, 0.6f));
        bmf_v2 prev = bmf_v2_make(sx, y);
        for (f32 yy = y; yy <= y + h; yy += 14.0f) {
            bmf_v2 p = bmf_v2_make(sx + (reduced ? 0.0f : bmf_sinf(yy * 0.2f + time * 18.0f) * 5.0f), yy);
            if (yy > y) bmf_draw_line(L, prev, p, 3.0f, 0xFFE6DCD9u);
            prev = p;
        }
    }
}

static void ib_draw_platform(const ib_sim* s, i32 p, ib_rect rect, const ib_look* look, f32 time, b32 reduced) {
    i32 L = IB_LAYER_PLATFORMS, G = IB_LAYER_PLATFORM_FX, U = IB_LAYER_PLATFORM_UNDER;
    i32 kind = s->platform_kind[p];
    f32 x = rect.x, y = rect.y, w = rect.w, h = rect.h;
    f32 flash = s->platform_flash[p], id = (f32)s->platform_id[p];
    if (flash > 0.0f && kind != IB_PLAT_WALL) y += flash * flash * 5.0f;
    if (kind == IB_PLAT_COLLAPSING && s->platform_touched_at[p] > 0.0f && !s->platform_collapsed[p] && !reduced) x += bmf_sinf(time * 70.0f + id) * 1.6f;
    f32 a = 1.0f;
    if (s->platform_collapsed[p]) a = bmf_fmaxf(0.0f, 1.0f - (s->platform_fall_y[p] - s->platform_y[p]) / 240.0f);
    if (a <= 0.0f) return;

    if (kind == IB_PLAT_MOVING && !s->platform_collapsed[p]) {   // the rail, dashed
        f32 amp = s->platform_amp[p];
        b32 ax = s->platform_axis[p] == IB_AXIS_X;
        f32 x0 = ax ? s->platform_x[p] - amp + w * 0.5f : s->platform_x[p] + w * 0.5f;
        f32 y0 = ax ? s->platform_y[p] + h * 0.5f : s->platform_y[p] - amp + h * 0.5f;
        for (f32 d = 0.0f; d < amp * 2.0f; d += 10.0f) {
            f32 d1 = bmf_fminf(amp * 2.0f, d + 3.0f);
            bmf_draw_line(U, bmf_v2_make(x0 + (ax ? d : 0.0f), y0 + (ax ? 0.0f : d)), bmf_v2_make(x0 + (ax ? d1 : 0.0f), y0 + (ax ? 0.0f : d1)), 2.0f, 0xFFFFFF29u);
        }
    }
    f32 radius = kind == IB_PLAT_WALL ? 6.0f : 9.0f;
    bmf_draw_rect_rounded(U, bmf_v2_make(x + 5.0f + w * 0.5f, y + 9.0f + h * 0.5f), bmf_v2_make(w, h), 0.0f, radius, ib_alpha(0x000000FFu, 0.22f * a));   // drop shadow

    if (kind == IB_PLAT_CLOUD) {
        // Not clipped in the original; a box around the puffs keeps it in platform order.
        f32 puff_r = h * 0.6f + 8.0f;
        ib_clip(L, x - puff_r, y + h * 0.55f - puff_r, w + puff_r * 2.0f, puff_r * 2.0f);
        i32 puffs = bmf_max_i32(3, bmf_f32_to_i32(bmf_floorf(w / 26.0f + 0.5f)));
        for (i32 i = 0; i < puffs; i++) {
            f32 px = x + ((f32)i + 0.5f) * w / (f32)puffs;
            f32 r = h * 0.6f + ib_hash01(id * 3.0f + (f32)i) * 7.0f;
            bmf_draw_circle(L, bmf_v2_make(px, y + h * 0.55f), r, ib_alpha(0xFFFFFFFFu, 0.88f * a));
        }
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h * 0.8f + 2.0f), bmf_v2_make(w - 12.0f, 4.0f), 0.0f, ib_alpha(0xBED2EBFFu, 0.5f * a));
        bmf_draw_clear_clip(L);
        return;
    }
    u32 body = look->body, body2 = look->body2, lip = look->lip;
    if (kind == IB_PLAT_ICE) {
        body = 0xBFE8FFFFu;
        body2 = 0x5A9FCFFFu;
        lip = 0xF2FCFFFFu;
    } else if (kind == IB_PLAT_WEAK) {
        body = ib_mix(look->body, 0x8C8278FFu, 0.55f);
        body2 = ib_mix(look->body2, 0x3C3732FFu, 0.5f);
    } else if (kind == IB_PLAT_STICKY) lip = 0xC77DFFFFu;
    else if (kind == IB_PLAT_SUPER) lip = 0x8CFF9EFFu;
    else if (kind == IB_PLAT_LAUNCH) lip = 0xFFB15AFFu;
    else if (kind == IB_PLAT_BUMPER) lip = 0xFF7AA8FFu;
    else if (kind == IB_PLAT_MAGNETIC) lip = 0x7AB8FFFFu;
    f32 body_a = kind == IB_PLAT_ONEWAY ? a * 0.75f : a;
    // The body: body2 below, body fading in from the top (the original's vertical gradient).
    // From here to the outline everything is clipped to the platform's rect (the original clips
    // to the rounded rect; the corners stay approximated).
    ib_clip(L, x, y, w, h);
    bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w, h), 0.0f, radius, ib_alpha(body2, body_a));
    bmf_draw_sprite(L, IB_TEX_VRAMP, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w - radius, h - 2.0f), 0.0f, ib_alpha(body, body_a));
    bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + h - 2.0f), bmf_v2_make(w - radius * 2.0f, 4.0f), 0.0f, ib_alpha(0x000000FFu, 0.18f * a));
    bmf_draw_rect(L, bmf_v2_make(x + 1.5f, y + h * 0.5f), bmf_v2_make(3.0f, h - radius), 0.0f, ib_alpha(0xFFFFFFFFu, 0.07f * a));

    if (kind == IB_PLAT_WALL) {
        for (f32 by = y + 18.0f; by < y + h; by += 18.0f)
            bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, by), bmf_v2_make(w - 2.0f, 1.0f), 0.0f, ib_alpha(0x000000FFu, 0.18f * a));
        u32 c = ib_alpha(lip, 0.8f * a);
        bmf_draw_rect(L, bmf_v2_make(x + 1.5f, y + h * 0.5f), bmf_v2_make(3.0f, h - 4.0f), 0.0f, c);
        bmf_draw_rect(L, bmf_v2_make(x + w - 1.5f, y + h * 0.5f), bmf_v2_make(3.0f, h - 4.0f), 0.0f, c);
        bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 2.0f), bmf_v2_make(w, 4.0f), 0.0f, 2.0f, c);
    } else {
        // capPainter: the biome's lip on top.
        u32 lip_a = ib_alpha(lip, a);
        switch (look->cap) {
        case IB_CAP_GRASS:
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 3.0f), bmf_v2_make(w - 2.0f, 6.0f), 0.0f, 3.0f, lip_a);
            for (f32 sx = x + w - 4.5f; sx > x + 4.0f; sx -= 9.0f)
                bmf_draw_circle(L, bmf_v2_make(sx, y + 5.0f + ib_hash01(id * 7.0f + sx * 0.37f) * 2.0f), 3.2f, lip_a);
            bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 0.75f), bmf_v2_make(w - 8.0f, 1.5f), 0.0f, ib_alpha(0xFFFFFFFFu, 0.35f * a));
            break;
        case IB_CAP_METAL:
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 2.0f), bmf_v2_make(w - 2.0f, 4.0f), 0.0f, 2.0f, lip_a);
            bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 4.75f), bmf_v2_make(w - 4.0f, 1.5f), 0.0f, ib_alpha(0x000000FFu, 0.25f * a));
            for (f32 rx = x + 12.0f; rx < x + w - 6.0f; rx += 26.0f) bmf_draw_circle(L, bmf_v2_make(rx, y + h * 0.58f), 1.8f, ib_alpha(0xFFFFFFFFu, 0.28f * a));
            break;
        case IB_CAP_CLOUD:
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 2.5f), bmf_v2_make(w - 2.0f, 5.0f), 0.0f, 2.5f, lip_a);
            for (f32 sx = x + 10.0f; sx < x + w - 10.0f; sx += 18.0f) bmf_draw_circle(L, bmf_v2_make(sx, y + 5.0f), 4.0f, ib_alpha(0xFFFFFFFFu, 0.5f * a));
            break;
        case IB_CAP_NEON: {
            f32 pulse = reduced ? 1.0f : 0.8f + 0.2f * bmf_sinf(time * 3.0f + id);
            bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 4.0f), bmf_v2_make(w - 4.0f, 8.0f), 0.0f, ib_alpha(lip, 0.25f * pulse * a));
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 1.25f), bmf_v2_make(w - 2.0f, 2.5f), 0.0f, 1.0f, lip_a);
            for (f32 gx = x + 16.0f; gx < x + w - 4.0f; gx += 16.0f)
                bmf_draw_rect(L, bmf_v2_make(gx, y + 6.0f + (h - 8.0f) * 0.5f), bmf_v2_make(1.0f, h - 8.0f), 0.0f, ib_alpha(look->accent, 0.25f * a));
            break;
        }
        case IB_CAP_CRYSTAL: {
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 1.5f), bmf_v2_make(w - 2.0f, 3.0f), 0.0f, 1.5f, lip_a);
            for (f32 sx = x + 10.0f + ib_hash01(id) * 30.0f; sx < x + w - 24.0f; sx += 44.0f + ib_hash01(sx * 0.7f) * 50.0f) {
                f32 r = ib_hash01(id * 5.0f + sx);
                bmf_v2 q[4] = { bmf_v2_make(sx, y + 4.0f), bmf_v2_make(sx + 10.0f + r * 8.0f, y + 4.0f), bmf_v2_make(sx + 4.0f + r * 8.0f, y + h - 2.0f), bmf_v2_make(sx - 6.0f + 6.0f, y + h - 2.0f) };
                ib_poly(L, q, 4, ib_alpha(lip, 0.07f * a));
            }
            if (!reduced) {
                ib_clip(G, x, y, w, h);
                ib_glow(G, x + w * (0.3f + 0.4f * ib_hash01(id)), y + 2.0f, 26.0f, lip, (0.12f + 0.06f * bmf_sinf(time * 2.0f + id)) * a);
                bmf_draw_clear_clip(G);
            }
            break;
        }
        case IB_CAP_ROCK: {
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 1.5f), bmf_v2_make(w - 2.0f, 3.0f), 0.0f, 1.5f, lip_a);
            u32 crack = ib_alpha(0xFF8A3CFFu, (reduced ? 0.6f : 0.4f + 0.25f * bmf_sinf(time * 2.0f + id)) * a);
            for (f32 sx = x + 14.0f + ib_hash01(id) * 20.0f; sx < x + w - 14.0f; sx += 50.0f + ib_hash01(sx) * 40.0f) {
                f32 r1 = ib_hash01(id * 3.0f + sx), r2 = ib_hash01(id * 7.0f + sx * 1.3f);
                bmf_v2 mid = bmf_v2_make(sx + (r1 - 0.5f) * 14.0f, y + h * (0.45f + r2 * 0.2f));
                bmf_draw_line(L, bmf_v2_make(sx, y + h - 1.0f), mid, 1.5f, crack);
                bmf_draw_line(L, mid, bmf_v2_make(sx + (r2 - 0.5f) * 18.0f, y + 5.0f), 1.5f, crack);
                bmf_draw_line(L, mid, bmf_v2_make(sx + 10.0f + r1 * 8.0f, y + h * 0.3f), 1.5f, crack);
            }
            break;
        }
        default:   // glow
            bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 3.5f), bmf_v2_make(w - 4.0f, 7.0f), 0.0f, ib_alpha(lip, 0.22f * a));
            bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 1.25f), bmf_v2_make(w - 2.0f, 2.5f), 0.0f, 1.0f, lip_a);
            break;
        }
    }

    // kindOverlay: what each kind does, shown on its body.
    f32 t = reduced ? 0.0f : time;
    switch (kind) {
    case IB_PLAT_SUPER:
        for (f32 i = 16.0f; i < w - 8.0f; i += 22.0f) {
            f32 lift = bmf_sinf(t * 6.0f + i) * 1.5f;
            bmf_draw_line(L, bmf_v2_make(x + i, y + 17.0f + lift), bmf_v2_make(x + i + 6.0f, y + 9.0f + lift), 2.0f, ib_alpha(0xC8FFD2FFu, 0.75f * a));
            bmf_draw_line(L, bmf_v2_make(x + i + 6.0f, y + 9.0f + lift), bmf_v2_make(x + i + 12.0f, y + 17.0f + lift), 2.0f, ib_alpha(0xC8FFD2FFu, 0.75f * a));
        }
        break;
    case IB_PLAT_LAUNCH: {
        f32 off = ib_mod(t * 26.0f, 12.0f);
        for (f32 i = 14.0f; i < w - 10.0f; i += 26.0f)
            for (i32 k = 0; k < 2; k++) {
                f32 yy = y + h - 4.0f - off - (f32)k * 12.0f;
                if (yy < y + 4.0f) continue;
                bmf_draw_line(L, bmf_v2_make(x + i, yy + 6.0f), bmf_v2_make(x + i + 6.0f, yy), 2.5f, ib_alpha(0xFFE6BEFFu, 0.85f * a));
                bmf_draw_line(L, bmf_v2_make(x + i + 6.0f, yy), bmf_v2_make(x + i + 12.0f, yy + 6.0f), 2.5f, ib_alpha(0xFFE6BEFFu, 0.85f * a));
            }
        break;
    }
    case IB_PLAT_ICE: {
        f32 sheen = ib_mod(t * 60.0f + id * 40.0f, w + 80.0f) - 40.0f;
        if (sheen > 0.0f && sheen < w - 18.0f) {
            bmf_draw_line(L, bmf_v2_make(x + sheen, y + h - 1.0f), bmf_v2_make(x + sheen + 14.0f, y + 1.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.6f * a));
            bmf_draw_line(L, bmf_v2_make(x + sheen + 10.0f, y + h - 1.0f), bmf_v2_make(x + sheen + 18.0f, y + 1.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.6f * a));
        }
        break;
    }
    case IB_PLAT_WEAK:
        for (f32 d = x + 6.0f; d < x + w - 6.0f; d += 8.0f)
            bmf_draw_line(L, bmf_v2_make(d, y + h * 0.5f), bmf_v2_make(bmf_fminf(x + w - 6.0f, d + 4.0f), y + h * 0.5f), 1.5f, ib_alpha(0x1E140AFFu, 0.45f * a));
        break;
    case IB_PLAT_STICKY:
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 3.0f), bmf_v2_make(w - 4.0f, 6.0f), 0.0f, ib_alpha(0xC77DFFFFu, a));
        for (f32 i = 8.0f; i < w - 6.0f; i += 17.0f) {
            f32 len = 4.0f + (bmf_sinf(t * 1.6f + i) * 0.5f + 0.5f) * 7.0f;
            ib_ellipse(L, x + i, y + 6.0f + len * 0.5f, 3.0f, len * 0.5f + 1.0f, 0.0f, ib_alpha(0xC77DFFFFu, a));
        }
        break;
    case IB_PLAT_BUMPER: {
        bmf_draw_rect(L, bmf_v2_make(x + w * 0.5f, y + 3.0f), bmf_v2_make(w - 4.0f, 6.0f), 0.0f, ib_alpha(0xFF7AA8FFu, a));
        f32 cx = x + w * 0.5f, cy = y + h * 0.5f + 2.0f, ang = s->platform_bumper_angle[p];
        bmf_draw_ring(L, bmf_v2_make(cx, cy), 7.0f, 2.0f, ib_alpha(0xFFFFFFFFu, 0.8f * a));
        bmf_draw_line(L, bmf_v2_make(cx, cy), bmf_v2_make(cx + bmf_cosf(ang) * 14.0f, cy + bmf_sinf(ang) * 14.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.8f * a));
        break;
    }
    case IB_PLAT_COLLAPSING: {
        u32 c = ib_alpha(0x1E0F05FFu, (s->platform_touched_at[p] > 0.0f ? 0.6f : 0.22f) * a);
        bmf_draw_line(L, bmf_v2_make(x + w * 0.3f, y + 3.0f), bmf_v2_make(x + w * 0.36f, y + h * 0.5f), 1.5f, c);
        bmf_draw_line(L, bmf_v2_make(x + w * 0.36f, y + h * 0.5f), bmf_v2_make(x + w * 0.5f, y + h - 1.0f), 1.5f, c);
        bmf_draw_line(L, bmf_v2_make(x + w * 0.7f, y + 2.0f), bmf_v2_make(x + w * 0.62f, y + h * 0.6f), 1.5f, c);
        bmf_draw_line(L, bmf_v2_make(x + w * 0.62f, y + h * 0.6f), bmf_v2_make(x + w * 0.66f, y + h - 1.0f), 1.5f, c);
        break;
    }
    case IB_PLAT_CONVEYOR: {
        f32 conveyor = s->platform_conveyor[p] != 0.0f ? s->platform_conveyor[p] : 120.0f;
        f32 dir = ib_sign(conveyor);
        f32 shift = ib_mod(t * conveyor * 0.4f, 18.0f);
        for (f32 i = shift; i < w - 6.0f; i += 18.0f) {
            if (i < 4.0f) continue;
            bmf_draw_line(L, bmf_v2_make(x + i, y + 7.0f), bmf_v2_make(x + i + 5.0f * dir, y + 11.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.4f * a));
            bmf_draw_line(L, bmf_v2_make(x + i + 5.0f * dir, y + 11.0f), bmf_v2_make(x + i, y + 15.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.4f * a));
        }
        bmf_draw_circle(L, bmf_v2_make(x + 8.0f, y + h * 0.5f + 2.0f), 5.0f, ib_alpha(0x000000FFu, 0.35f * a));
        bmf_draw_circle(L, bmf_v2_make(x + w - 8.0f, y + h * 0.5f + 2.0f), 5.0f, ib_alpha(0x000000FFu, 0.35f * a));
        break;
    }
    case IB_PLAT_MAGNETIC: {
        f32 r = 10.0f + ib_mod(t * 12.0f, 10.0f);
        ib_ellipse_stroke(L, x + w * 0.5f, y, r, r, 0.0f, BMF_PI, BMF_TAU, 1.5f, ib_alpha(0x8CBEFFFFu, 0.5f * a));
        ib_ellipse_stroke(L, x + w * 0.5f, y, r + 10.0f, r + 10.0f, 0.0f, BMF_PI, BMF_TAU, 1.5f, ib_alpha(0x8CBEFFFFu, 0.5f * a));
        break;
    }
    case IB_PLAT_ONEWAY:
        for (f32 d = x; d < x + w; d += 14.0f) bmf_draw_line(L, bmf_v2_make(d, y + 1.0f), bmf_v2_make(bmf_fminf(x + w, d + 8.0f), y + 1.0f), 2.0f, ib_alpha(0xFFFFFFFFu, 0.55f * a));
        break;
    default: break;
    }
    if (flash > 0.0f) {
        bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + h * 0.5f), bmf_v2_make(w, h), 0.0f, radius, ib_alpha(0xFFFFFFFFu, flash * 0.3f));
        bmf_draw_rect_rounded(L, bmf_v2_make(x + w * 0.5f, y + 2.0f), bmf_v2_make(w - 2.0f, 4.0f), 0.0f, 2.0f, ib_alpha(0xFFFFFFFFu, flash * 0.7f));
    }
    if (s->platform_route[p] == IB_ROUTE_EXPERT) {   // the wager's gold outline and its travelling glint
        u32 c = ib_alpha(look->accent, a);
        bmf_draw_line(L, bmf_v2_make(x + 4.0f, y + 1.0f), bmf_v2_make(x + w - 4.0f, y + 1.0f), 2.0f, c);
        bmf_draw_line(L, bmf_v2_make(x + 4.0f, y + h - 1.0f), bmf_v2_make(x + w - 4.0f, y + h - 1.0f), 2.0f, c);
        bmf_draw_line(L, bmf_v2_make(x + 1.0f, y + 4.0f), bmf_v2_make(x + 1.0f, y + h - 4.0f), 2.0f, c);
        bmf_draw_line(L, bmf_v2_make(x + w - 1.0f, y + 4.0f), bmf_v2_make(x + w - 1.0f, y + h - 4.0f), 2.0f, c);
    }
    bmf_draw_clear_clip(L);
    if (s->platform_route[p] == IB_ROUTE_EXPERT) {
        if (!reduced) {
            f32 g = ib_mod(time * 0.45f + id * 0.13f, 1.6f);
            if (g < 1.0f) ib_glow(G, x + g * w, y + 2.0f, 16.0f, look->accent, 0.5f * bmf_sinf(g * BMF_PI) * a);
        }
    }
    if (kind == IB_PLAT_SUPER || kind == IB_PLAT_LAUNCH) {
        f32 pulse = reduced ? 0.5f : 0.35f + 0.25f * bmf_sinf(time * 5.0f + id);
        ib_glow(G, x + w * 0.5f, y, bmf_fminf(w * 0.6f, 70.0f), lip, pulse * a);
    }
}

static void ib_draw_enemy(const ib_sim* s, i32 e, b32 colorblind, f32 bx, f32 by, f32 time, b32 reduced) {
    i32 L = IB_LAYER_ACTORS;
    f32 x = s->enemy_x[e], y = s->enemy_y[e], r = s->enemy_r[e], id = (f32)s->enemy_id[e];
    f32 look = bmf_atan2f(by - y, bx - x);
    f32 px = bmf_cosf(look) * 1.6f, py = bmf_sinf(look) * 1.6f;
    b32 blink = !reduced && ib_mod(time + id * 1.37f, 3.4f) < 0.12f;
    i32 kind = s->enemy_kind[e];
    if (kind == IB_ENEMY_SHARD) {
        u32 c = colorblind ? 0x3D8BFDFFu : 0xFF5D73FFu;
        ib_glow(L, x, y, r * 2.6f, c, 0.45f);
        f32 rot = reduced ? 0.0f : time * 2.2f + id;
        bmf_v2 q[7];
        q[0] = bmf_v2_make(x, y);
        for (i32 i = 0; i < 6; i++) {
            f32 ang = rot + (f32)i * BMF_PI / 3.0f;
            f32 rr = i % 2 == 0 ? r * 1.15f : r * 0.55f;
            q[i + 1] = bmf_v2_make(x + bmf_cosf(ang) * rr, y + bmf_sinf(ang) * rr);
        }
        for (i32 i = 1; i <= 6; i++) bmf_draw_triangle(L, q[0], q[i], q[i % 6 + 1], c);
        bmf_draw_triangle(L, q[0], q[1], q[2], 0xFFFFFF8Cu);
    } else if (kind == IB_ENEMY_WISP) {
        f32 flick = reduced ? 1.0f : 0.8f + bmf_sinf(time * 9.0f + id) * 0.2f;
        ib_glow(L, x, y, r * 3.0f, 0xFFD37AFFu, 0.55f * flick);
        u32 c = s->enemy_flash[e] > 0.0f ? 0xFFFFFFFFu : 0xFFD37AFFu;
        f32 tail = reduced ? 0.0f : bmf_sinf(time * 5.0f + id) * 4.0f;
        bmf_draw_circle(L, bmf_v2_make(x, y), r * 0.95f, c);
        bmf_draw_circle(L, bmf_v2_make(x - r * 0.25f + tail * 0.5f, y + r * 0.95f), r * 0.45f, c);
        bmf_draw_circle(L, bmf_v2_make(x - r * 0.2f + tail, y + r * 1.3f), r * 0.25f, c);
        if (!blink) {
            bmf_draw_circle(L, bmf_v2_make(x - 3.0f + px, y - 2.0f + py), 1.8f, 0x5A3A10FFu);
            bmf_draw_circle(L, bmf_v2_make(x + 3.0f + px, y - 2.0f + py), 1.8f, 0x5A3A10FFu);
        }
    } else {
        f32 hop = reduced ? 0.0f : bmf_fabsf(bmf_sinf(time * 6.0f + s->enemy_phase[e]));
        f32 sq = 1.0f - (1.0f - hop) * 0.18f;
        b32 flash = s->enemy_flash[e] > 0.0f;
        bmf_draw_rect_rounded(L, bmf_v2_make(x, y), bmf_v2_make(r * 2.0f / sq, r * 1.7f * sq), 0.0f, r * 0.85f, flash ? 0xFFE0EEFFu : 0xD9709EFFu);
        bmf_draw_circle(L, bmf_v2_make(x - r * 0.25f, y - r * 0.3f * sq), r * 0.6f, flash ? 0xFFFFFFFFu : 0xFFD0E4C0u);
        ib_ellipse(L, x - r * 0.5f / sq, y + r * 0.85f * sq, 4.0f, 2.5f, 0.0f, 0xB25480FFu);
        ib_ellipse(L, x + r * 0.5f / sq, y + r * 0.85f * sq, 4.0f, 2.5f, 0.0f, 0xB25480FFu);
        ib_ellipse(L, x - 4.5f, y - 2.0f * sq, 3.6f, blink ? 0.6f : 4.0f, 0.0f, 0xFFFFFFFFu);
        ib_ellipse(L, x + 4.5f, y - 2.0f * sq, 3.6f, blink ? 0.6f : 4.0f, 0.0f, 0xFFFFFFFFu);
        if (!blink) {
            bmf_draw_circle(L, bmf_v2_make(x - 4.5f + px, y - 2.0f * sq + py), 1.9f, 0x1B1220FFu);
            bmf_draw_circle(L, bmf_v2_make(x + 4.5f + px, y - 2.0f * sq + py), 1.9f, 0x1B1220FFu);
        }
    }
}

static void ib_draw_pickup(const ib_sim* s, i32 k, const ib_look* look, f32 time, b32 reduced) {
    i32 L = IB_LAYER_ACTORS;
    f32 t = reduced ? 0.0f : time;
    f32 bobv = s->pickup_bob[k];
    f32 x = s->pickup_x[k], y = s->pickup_y[k] + bmf_sinf(t * 3.0f + bobv) * 4.0f;
    switch (s->pickup_kind[k]) {
    case IB_PICK_GEM: {
        ib_glow(L, x, y, 22.0f, 0xFFE08AFFu, 0.4f);
        f32 spin = bmf_cosf(t * 2.4f + bobv);
        f32 hw = 2.0f + bmf_fabsf(spin) * 7.0f;
        bmf_v2 q[4] = { bmf_v2_make(x, y - 10.0f), bmf_v2_make(x + hw, y - 2.0f), bmf_v2_make(x, y + 10.0f), bmf_v2_make(x - hw, y - 2.0f) };
        ib_poly(L, q, 4, spin > 0.0f ? 0xFFE7A0FFu : 0xFFC94AFFu);
        bmf_draw_triangle(L, bmf_v2_make(x, y - 10.0f), bmf_v2_make(x + hw * 0.5f * (spin >= 0.0f ? 1.0f : -1.0f), y - 2.0f), bmf_v2_make(x, y - 2.0f), 0xFFFFFFBFu);
        if (!reduced && ib_mod(t + bobv, 2.2f) < 0.25f) ib_star4(L, x + 6.0f, y - 8.0f, 4.0f, t * 3.0f, 0xFFFFFFFFu);
        break;
    }
    case IB_PICK_ECHO: {
        f32 pulse = 0.5f + 0.5f * bmf_sinf(t * 4.0f + bobv);
        ib_glow(L, x, y, 22.0f + pulse * 6.0f, look->accent, 0.45f);
        bmf_draw_ring(L, bmf_v2_make(x, y), 9.25f, 2.5f, look->accent);
        bmf_draw_ring(L, bmf_v2_make(x, y), 9.25f + pulse * 8.0f, 2.5f, ib_alpha(look->accent, 0.5f * (1.0f - pulse)));
        bmf_draw_circle(L, bmf_v2_make(x, y), 3.0f, 0xFFFFFFFFu);
        break;
    }
    case IB_PICK_SHIELD:
        ib_glow(L, x, y, 24.0f, 0x9EE7FFFFu, 0.4f);
        bmf_draw_circle(L, bmf_v2_make(x, y), 11.0f, 0x9EE7FF38u);
        bmf_draw_ring(L, bmf_v2_make(x, y), 12.0f, 2.0f, 0xBFF0FFFFu);
        {
            bmf_v2 q[5] = { bmf_v2_make(x, y - 6.0f), bmf_v2_make(x + 5.0f, y - 3.5f), bmf_v2_make(x + 4.0f, y + 3.0f), bmf_v2_make(x, y + 6.5f), bmf_v2_make(x - 4.0f, y + 3.0f) };
            ib_poly(L, q, 5, 0xE8FBFFFFu);
            bmf_draw_triangle(L, q[0], q[4], bmf_v2_make(x - 5.0f, y - 3.5f), 0xE8FBFFFFu);
        }
        break;
    case IB_PICK_DASH: {
        ib_glow(L, x, y, 22.0f, 0xFFB703FFu, 0.45f);
        bmf_draw_circle(L, bmf_v2_make(x, y), 10.0f, 0xFFB703FFu);
        bmf_draw_triangle(L, bmf_v2_make(x + 1.5f, y - 7.0f), bmf_v2_make(x - 4.0f, y + 1.0f), bmf_v2_make(x + 0.5f, y - 1.0f), 0x2A1A06FFu);
        bmf_draw_triangle(L, bmf_v2_make(x - 1.5f, y + 7.0f), bmf_v2_make(x + 4.0f, y - 1.0f), bmf_v2_make(x - 0.5f, y + 1.0f), 0x2A1A06FFu);
        bmf_draw_triangle(L, bmf_v2_make(x - 4.0f, y + 1.0f), bmf_v2_make(x + 4.0f, y - 1.0f), bmf_v2_make(x + 0.5f, y - 1.0f), 0x2A1A06FFu);
        break;
    }
    case IB_PICK_FRAGMENT:
        ib_glow(L, x, y, 34.0f, 0xFFF4C2FFu, 0.6f);
        ib_star4(L, x, y, 12.0f, t * 0.8f, 0xFFF4C2FFu);
        ib_star4(L, x, y, 6.0f, -t * 1.2f, 0xFFFFFFFFu);
        break;
    default:   // loop
        ib_glow(L, x, y, 20.0f, 0xFFFFFFFFu, 0.35f);
        ib_ellipse_stroke(L, x, y, 8.0f, 8.0f, 0.0f, t * 3.0f, t * 3.0f + BMF_PI * 1.5f, 2.5f, 0xFFFFFFFFu);
        break;
    }
}

// The ball (draw.ts drawBall): glow, stretch along velocity and the jelly wobble, the spin band,
// lighting, the dash flash and the shield.
static void ib_draw_ball(const ib_state* g, const ib_fx* f, f32 bx, f32 by, const ib_look* look, f32 time, b32 reduced) {
    const ib_sim* s = &g->sim;
    const ib_ball* b = &s->ball;
    f32 speed = ib_hypot(b->vx, b->vy);
    f32 heat = bmf_fminf(1.0f, bmf_fmaxf(s->flow / 90.0f, (bmf_fabsf(b->vx) - 600.0f) / 500.0f));
    i32 trail = g->run_kind == IB_RUN_ATTRACT ? IB_TRAIL_DUSK : g->meta.equipped_trail;
    u32 trail_color = IB_TRAIL_COLORS[trail];
    u32 base = ib_mix(IB_CORE_TINTS[s->config.core], 0xFFC48CFFu, bmf_fmaxf(0.0f, heat) * 0.55f);
    b32 dashing = s->dash_timer > 0.0f;
    ib_glow(IB_LAYER_UNDER_BALL, bx, by, b->r * (2.6f + heat * 1.6f), dashing ? 0xFFFFFFFFu : heat > 0.4f ? 0xFFB15AFFu : 0xFFF4DCFFu, 0.25f + heat * 0.35f);
    f32 alpha = s->invuln > 0.0f && !reduced && ib_mod(bmf_floorf(time * 20.0f), 2.0f) == 0.0f ? 0.45f : 1.0f;

    // The ball's shape transform: stretch along the velocity (area preserving), then the squash
    // along the last impact normal.
    f32 since = s->time - b->last_bounce;
    f32 st = reduced ? 0.0f : bmf_fminf(0.26f, speed / 4400.0f) * bmf_fminf(1.0f, since * 8.0f);
    f32 va = bmf_atan2f(b->vy, b->vx != 0.0f ? b->vx : 0.0001f);
    f32 m[4] = { 1.0f, 0.0f, 0.0f, 1.0f };   // column-major 2x2: x' = m0 x + m2 y, y' = m1 x + m3 y
    for (i32 pass = 0; pass < 2; pass++) {
        f32 ang = pass == 0 ? va : f->wobble_angle;
        f32 sx = pass == 0 ? 1.0f + st : 1.0f - f->wobble, sy = pass == 0 ? 1.0f / (1.0f + st) : 1.0f + f->wobble * 0.85f;
        if (pass == 1 && (reduced || f->wobble == 0.0f)) break;
        f32 c = bmf_cosf(ang), si = bmf_sinf(ang);
        // R(ang) S R(-ang)
        f32 a00 = c * c * sx + si * si * sy, a01 = c * si * (sx - sy), a11 = si * si * sx + c * c * sy;
        f32 n0 = m[0] * a00 + m[2] * a01, n1 = m[1] * a00 + m[3] * a01, n2 = m[0] * a01 + m[2] * a11, n3 = m[1] * a01 + m[3] * a11;
        m[0] = n0; m[1] = n1; m[2] = n2; m[3] = n3;
    }
    f32 r = b->r;
    bmf_v2 q[24];
    for (i32 i = 0; i < 24; i++) {
        f32 ang = (f32)i * BMF_TAU / 24.0f;
        f32 ux = bmf_cosf(ang) * r, uy = bmf_sinf(ang) * r;
        q[i] = bmf_v2_make(bx + m[0] * ux + m[2] * uy, by + m[1] * ux + m[3] * uy);
    }
    i32 L = IB_LAYER_BALL;
    ib_poly(L, q, 24, ib_alpha(base, alpha));
    // The rolling equator band: half an ellipse in front, a thin half behind, kept inside the ball.
    f32 cs = bmf_cosf(b->spin), sn = bmf_sinf(b->spin);
    u32 band = trail == IB_TRAIL_NONE ? 0x3C2850FFu : trail_color;
    for (i32 half = 0; half < 2; half++) {
        bmf_v2 prev = bmf_v2_make(0.0f, 0.0f);
        for (i32 i = 0; i <= 12; i++) {
            f32 ang = (half == 0 ? 0.0f : BMF_PI) + BMF_PI * (f32)i / 12.0f;
            f32 ex = bmf_cosf(ang) * r * 1.02f, ey = bmf_sinf(ang) * r * 0.34f;
            f32 rx = ex * cs - ey * sn, ry = ex * sn + ey * cs;
            f32 len = ib_hypot(rx, ry);
            f32 lim = r * (half == 0 ? 0.85f : 0.95f);
            if (len > lim) { rx *= lim / len; ry *= lim / len; }
            bmf_v2 p = bmf_v2_make(bx + m[0] * rx + m[2] * ry, by + m[1] * rx + m[3] * ry);
            if (i > 0) bmf_draw_line(IB_LAYER_BALL_TOP, prev, p, half == 0 ? r * 0.3f : r * 0.1f, ib_alpha(band, (half == 0 ? 0.85f : 0.5f) * alpha));
            prev = p;
        }
    }
    // Lighting: the sky-colored shade at the edge, the key light upper left, a rim from the horizon.
    bmf_draw_ring(IB_LAYER_BALL_TOP, bmf_v2_make(bx, by), r, r * 0.22f, ib_alpha(look->top, 0.35f * alpha));
    bmf_draw_sprite(IB_LAYER_BALL_TOP, IB_TEX_GLOW, bmf_v2_make(bx - r * 0.38f, by - r * 0.42f), bmf_v2_make(r * 1.1f, r * 1.1f), 0.0f, ib_alpha(0xFFFFFFFFu, 0.75f * alpha));
    ib_ellipse_stroke(IB_LAYER_BALL_TOP, bx, by, r - 1.0f, r - 1.0f, 0.0f, 0.1f, BMF_PI * 0.6f, 1.6f, ib_alpha(look->horizon, 0.7f * alpha));
    ib_ellipse(IB_LAYER_BALL_TOP, bx - r * 0.36f, by - r * 0.44f, r * 0.2f, r * 0.13f, -0.6f, ib_alpha(0xFFFFFFFFu, 0.95f * alpha));
    if (dashing) ib_poly(IB_LAYER_BALL_TOP, q, 24, ib_alpha(0xFFFFFFFFu, 0.55f * alpha));
    if (s->shield > 0) {
        f32 pulse = reduced ? 0.0f : bmf_sinf(time * 4.0f) * 1.5f;
        bmf_draw_circle(IB_LAYER_BALL_TOP, bmf_v2_make(bx, by), r + 8.0f + pulse, 0x9EE7FF1Au);
        bmf_draw_ring(IB_LAYER_BALL_TOP, bmf_v2_make(bx, by), r + 9.0f + pulse, 2.0f, 0x9EE7FFBFu);
        ib_ellipse_stroke(IB_LAYER_BALL_TOP, bx, by, r + 8.0f + pulse, r + 8.0f + pulse, 0.0f, -2.4f, -1.6f, 2.0f, 0xFFFFFFB3u);
    }
}

// The 26-point trail ribbon (draw.ts drawTrail): two tapered ribbons, alpha rising to the ball.
static void ib_draw_trail(const ib_state* g, const ib_fx* f, f32 bx, f32 by) {
    i32 n = f->trail_count;
    if (n < 2) return;
    i32 trail = g->run_kind == IB_RUN_ATTRACT ? IB_TRAIL_DUSK : g->meta.equipped_trail;
    u32 base = IB_TRAIL_COLORS[trail];
    u32 hot = ib_mix(base, 0xFFFFFFFFu, 0.55f);
    b32 faint = trail == IB_TRAIL_NONE;
    f32 r = g->sim.ball.r;
    f32 fast = bmf_fminf(1.0f, f->trail_speed[n - 1] / 1100.0f);
    bmf_v2 path[IB_FX_TRAIL];
    for (i32 i = 0; i < n - 1; i++) path[i] = bmf_v2_make(f->trail_x[i], f->trail_y[i]);
    path[n - 1] = bmf_v2_make(bx, by);   // end at the ball itself
    if (ib_trail_additive(trail)) bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    for (i32 ribbon = 0; ribbon < (faint ? 1 : 2); ribbon++) {
        f32 width = ribbon == 0 ? r * 0.85f : r * 0.32f;
        u32 color = ribbon == 0 ? ib_mix(base, hot, fast * 0.5f) : hot;
        f32 head_a = ribbon == 0 ? (faint ? 0.12f : 0.5f) : 0.55f;
        f32 start_t = ribbon == 0 ? 0.0f : 0.3f;
        bmf_v2 pl = bmf_v2_make(0.0f, 0.0f), pr = pl;
        for (i32 i = 0; i < n; i++) {
            bmf_v2 a = path[bmf_max_i32(0, i - 1)], c = path[bmf_min_i32(n - 1, i + 1)];
            f32 nx = -(c.y - a.y), ny = c.x - a.x;
            f32 len = ib_hypot(nx, ny);
            if (len == 0.0f) len = 1.0f;
            nx /= len;
            ny /= len;
            f32 t = (f32)i / (f32)(n - 1);
            f32 half = width * bmf_powf(t, 1.15f);
            bmf_v2 l = bmf_v2_make(path[i].x + nx * half, path[i].y + ny * half), rr = bmf_v2_make(path[i].x - nx * half, path[i].y - ny * half);
            if (i > 0) {
                f32 ta = ib_clamp(((f32)i - 0.5f) / (f32)(n - 1) - start_t, 0.0f, 1.0f) / (1.0f - start_t);
                u32 c2 = ib_alpha(color, head_a * ta);
                bmf_draw_triangle(IB_LAYER_UNDER_BALL, pl, l, pr, c2);
                bmf_draw_triangle(IB_LAYER_UNDER_BALL, l, rr, pr, c2);
            }
            pl = l;
            pr = rr;
        }
    }
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
}

static void ib_draw_particles(const ib_fx* f) {
    for (i32 i = 0; i < IB_FX_PARTICLES; i++) {
        if (f->part_life[i] <= 0.0f) continue;
        f32 life = bmf_fmaxf(0.0f, f->part_life[i] / f->part_max[i]);
        u32 c = ib_alpha(f->part_color[i], life);
        f32 x = f->part_x[i], y = f->part_y[i], size = f->part_size[i];
        bmf_draw_set_blend(f->part_glow[i] ? BMF_DRAW_BLEND_ADD : BMF_DRAW_BLEND_NORMAL);
        switch (f->part_shape[i]) {
        case IB_PART_SPARK:
            bmf_draw_line(IB_LAYER_PARTICLES, bmf_v2_make(x, y), bmf_v2_make(x - f->part_vx[i] * 0.035f, y - f->part_vy[i] * 0.035f), size * life + 0.4f, c);
            break;
        case IB_PART_PUFF:
            bmf_draw_circle(IB_LAYER_PARTICLES, bmf_v2_make(x, y), size * (1.0f + (1.0f - life) * 1.4f), ib_alpha(f->part_color[i], life * 0.5f));
            break;
        case IB_PART_SHARD: {
            f32 cr = bmf_cosf(f->part_rot[i]), sr = bmf_sinf(f->part_rot[i]);
            bmf_v2 a = bmf_v2_make(x + (-size) * cr - (-size * 0.6f) * sr, y + (-size) * sr + (-size * 0.6f) * cr);
            bmf_v2 b = bmf_v2_make(x + size * cr, y + size * sr);
            bmf_v2 d = bmf_v2_make(x + (-size * 0.4f) * cr - (size * 0.8f) * sr, y + (-size * 0.4f) * sr + (size * 0.8f) * cr);
            bmf_draw_triangle(IB_LAYER_PARTICLES, a, b, d, c);
            break;
        }
        case IB_PART_STAR: ib_star4(IB_LAYER_PARTICLES, x, y, size * (0.5f + life * 0.5f), f->part_rot[i], c); break;
        default: bmf_draw_circle(IB_LAYER_PARTICLES, bmf_v2_make(x, y), size * (0.4f + life * 0.6f), c); break;
        }
    }
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
}

static f32 ib_ease_out_back(f32 t) {
    f32 c1 = 1.9f, c3 = c1 + 1.0f;
    f32 u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

static void ib_draw_floaters(const ib_fx* f, b32 reduced) {
    for (i32 i = 0; i < f->floater_count; i++) {
        f32 age = 1.0f - f->floater_life[i] / 0.95f;
        f32 pop = reduced ? 1.0f : age < 0.18f ? ib_ease_out_back(age / 0.18f) : 1.0f;
        f32 a = f->floater_life[i] < 0.3f ? f->floater_life[i] / 0.3f : 1.0f;
        char text[40];
        switch (f->floater_kind[i]) {
        case IB_FLOAT_PERFECT:
            if (f->floater_arg[i] > 1) bmf_fmt_buf(text, (i32)sizeof text, "Perfect x%i", f->floater_arg[i]);
            else bmf_fmt_buf(text, (i32)sizeof text, "Perfect");
            break;
        case IB_FLOAT_WALL: bmf_fmt_buf(text, (i32)sizeof text, "Wall kick"); break;
        case IB_FLOAT_STEP: bmf_fmt_buf(text, (i32)sizeof text, "Step"); break;
        case IB_FLOAT_NEAR: bmf_fmt_buf(text, (i32)sizeof text, "Near miss"); break;
        case IB_FLOAT_THREADED: bmf_fmt_buf(text, (i32)sizeof text, "Threaded!"); break;
        case IB_FLOAT_GEM: bmf_fmt_buf(text, (i32)sizeof text, "+%i", f->floater_arg[i]); break;
        case IB_FLOAT_ECHO: bmf_fmt_buf(text, (i32)sizeof text, "+%i echo", f->floater_arg[i]); break;
        default: bmf_fmt_buf(text, (i32)sizeof text, "New best!"); break;
        }
        f32 size = f->floater_size[i] * pop;
        bmf_v2 at = bmf_v2_make(f->floater_x[i], f->floater_y[i] - size * 0.5f);
        bmf_draw_text(IB_LAYER_FLOATERS, at, size, size * 0.26f, ib_alpha(0x140C1CFFu, 0.7f * a), BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr(text));
        bmf_draw_text(IB_LAYER_FLOATERS, at, size, size * 0.11f, ib_alpha(f->floater_color[i], a), BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr(text));
    }
}

// ---------------------------------------------------------------- the HUD (ui/shell.ts, drawn)
static const char* const IB_STATE_NAMES[8] = { "Stable", "Accelerating", "High momentum", "Critical", "Braking", "Air", "Wall", "Dash" };

static void ib_draw_hud(const ib_state* g, f32 hud_w, f32 hud_h) {
    const ib_sim* s = &g->sim;
    i32 L = IB_LAYER_HUD, T = IB_LAYER_HUD_TEXT;
    char text[96];
    // Left: the biome pill, the distance, the way to the best.
    const char* biome = IB_BIOME_NAMES[s->biome];
    f32 pill_w = bmf_text_measure(9.0f, bmf_str_from_cstr(biome)).x + 22.0f;
    bmf_draw_rect_rounded(L, bmf_v2_make(14.0f + pill_w * 0.5f, 18.0f), bmf_v2_make(pill_w, 16.0f), 0.0f, 8.0f, 0x100E1870u);
    bmf_draw_circle(L, bmf_v2_make(22.0f, 18.0f), 3.0f, IB_LOOKS[s->biome].accent);
    ib_text(T, 28.0f, 13.5f, 9.0f, 0xFFF8ECFFu, BMF_TEXT_ALIGN_LEFT, biome);
    bmf_fmt_buf(text, (i32)sizeof text, "%i", bmf_f32_to_i32(bmf_floorf(s->distance)));
    f32 dist_w = bmf_text_measure(26.0f, bmf_str_from_cstr(text)).x;
    ib_text(T, 14.0f, 30.0f, 26.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, text);
    ib_text(T, 18.0f + dist_w, 42.0f, 11.0f, 0xFFF8ECB0u, BMF_TEXT_ALIGN_LEFT, "m");
    f32 best = g->run_kind == IB_RUN_PRACTICE ? 0.0f : s->personal_best;
    if (best > 0.0f) {
        f32 k = ib_clamp(s->distance / best, 0.0f, 1.0f);
        bmf_draw_rect_rounded(L, bmf_v2_make(14.0f + 45.0f, 64.0f), bmf_v2_make(90.0f, 4.0f), 0.0f, 2.0f, 0xFFFFFF30u);
        if (k > 0.0f) bmf_draw_rect_rounded(L, bmf_v2_make(14.0f + 45.0f * k, 64.0f), bmf_v2_make(90.0f * k, 4.0f), 0.0f, 2.0f, 0xFFB703FFu);
        if (s->distance < best) bmf_fmt_buf(text, (i32)sizeof text, "%i m to best", bmf_f32_to_i32(bmf_ceilf(best - s->distance)));
        else bmf_fmt_buf(text, (i32)sizeof text, "New best");
        ib_text(T, 14.0f, 69.0f, 8.0f, 0xFFF8ECB0u, BMF_TEXT_ALIGN_LEFT, text);
    }
    // Middle: the score and the flow ring.
    f32 mid = hud_w * 0.5f;
    bmf_fmt_buf(text, (i32)sizeof text, "%i", bmf_f32_to_i32(bmf_floorf(s->score)));
    ib_text(T, mid, 10.0f, 18.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, text);
    i32 chain = bmf_f32_to_i32(bmf_floorf(s->chain));
    b32 hot = s->chain >= 8.0f;
    f32 grace = IB_CHAIN_GRACE / s->mods.flow_decay;
    f32 left = s->chain >= 1.0f ? bmf_fmaxf(0.0f, 1.0f - s->flow_idle / grace) : 0.0f;
    f32 ring_a = chain > 0 ? 1.0f : 0.45f;
    bmf_v2 rc = bmf_v2_make(mid, 50.0f);
    bmf_draw_circle(L, rc, 17.0f, ib_alpha(0x0A0812FFu, 0.35f * ring_a));
    bmf_draw_ring(L, rc, 18.0f, 3.0f, ib_alpha(0xFFFFFFFFu, 0.14f * ring_a));
    if (left > 0.0f) {
        u32 c = hot ? 0xFFB703FFu : 0xFFF8ECFFu;
        if (hot) ib_glow(L, rc.x, rc.y, 30.0f, 0xFFB703FFu, 0.35f);
        ib_ellipse_stroke(L, rc.x, rc.y, 16.5f, 16.5f, 0.0f, -BMF_PI * 0.5f, -BMF_PI * 0.5f + BMF_TAU * left, 3.0f, c);
    }
    bmf_fmt_buf(text, (i32)sizeof text, "%i", chain);
    ib_text(T, mid, 42.0f, 12.0f, ib_alpha(hot ? 0xFFE08AFFu : 0xFFFFFFFFu, ring_a), BMF_TEXT_ALIGN_CENTER, text);
    ib_text(T, mid, 55.0f, 6.0f, ib_alpha(0xFFF8ECFFu, 0.7f * ring_a), BMF_TEXT_ALIGN_CENTER, "FLOW");
    // Right: the speed and its 12-segment meter.
    f32 max_v = IB_MAX_VX * s->mods.max_vx;
    f32 meter = ib_clamp(bmf_fabsf(s->ball.vx) / max_v, 0.0f, 1.0f);
    b32 critical = meter > 0.82f;
    f32 rx = hud_w - 14.0f;
    ib_text(T, rx, 10.0f, 7.0f, 0xFFF8ECB0u, BMF_TEXT_ALIGN_RIGHT, "SPEED");
    bmf_fmt_buf(text, (i32)sizeof text, "%i", bmf_f32_to_i32(bmf_floorf(bmf_fabsf(s->ball.vx) / IB_PX_PER_METER + 0.5f)));
    ib_text(T, rx, 19.0f, 22.0f, critical ? 0xFF7A5AFFu : 0xFFFFFFFFu, BMF_TEXT_ALIGN_RIGHT, text);
    i32 lit = bmf_f32_to_i32(bmf_floorf(meter * 12.0f + 0.5f));
    for (i32 i = 0; i < 12; i++) {
        f32 sx = rx - 96.0f + (f32)i * 8.0f + 3.0f;
        u32 c = i < lit ? (critical ? 0xFF5A4AFFu : i >= 9 ? 0xFFB703FFu : 0xFFF8ECFFu) : 0xFFFFFF26u;
        bmf_draw_rect_rounded(L, bmf_v2_make(sx, 48.0f), bmf_v2_make(5.0f, 9.0f), 0.0f, 1.5f, c);
    }
    // Bottom: the momentum state, dash and shield pips, the run tag.
    f32 by = hud_h - 20.0f;
    ib_text(T, 14.0f, by - 6.0f, 9.0f, 0xFFF8ECD0u, BMF_TEXT_ALIGN_LEFT, IB_STATE_NAMES[bmf_clamp_i32(s->ball.state, 0, 7)]);
    f32 cd = IB_DASH_CD * s->mods.dash_cd;
    for (i32 i = 0; i < s->mods.dash_charges; i++) {
        f32 fill = i < s->dash_charges ? 1.0f : i == s->dash_charges && cd > 0.0f ? 1.0f - s->dash_cd / cd : 0.0f;
        bmf_v2 at = bmf_v2_make(hud_w * 0.5f - 10.0f * (f32)(s->mods.dash_charges - 1) + 20.0f * (f32)i, by);
        bmf_draw_ring(L, at, 6.0f, 1.5f, 0xFFF8ECB0u);
        if (fill > 0.0f) bmf_draw_circle(L, at, 4.5f * fill, fill >= 1.0f ? 0xFFB703FFu : 0xFFB70380u);
    }
    for (i32 i = 0; i < s->shield; i++) bmf_draw_circle(L, bmf_v2_make(hud_w * 0.5f + 40.0f + 14.0f * (f32)i, by), 5.0f, 0x9EE7FFFFu);
    if (g->run_kind == IB_RUN_PRACTICE || g->run_kind == IB_RUN_DAILY || g->autopilot) {
        char tag[40];
        if (g->run_kind == IB_RUN_PRACTICE) bmf_fmt_buf(tag, (i32)sizeof tag, "Practice");
        else if (g->run_kind == IB_RUN_DAILY) ib_day_text(g->daily_day, tag, (i32)sizeof tag);
        else bmf_fmt_buf(tag, (i32)sizeof tag, "Autopilot");
        f32 tw = bmf_text_measure(8.0f, bmf_str_from_cstr(tag)).x + 16.0f;
        bmf_draw_rect_rounded(L, bmf_v2_make(hud_w - 14.0f - tw * 0.5f, by), bmf_v2_make(tw, 14.0f), 0.0f, 7.0f, 0x100E1870u);
        ib_text(T, hud_w - 14.0f - tw * 0.5f, by - 4.0f, 8.0f, 0xFFF8ECFFu, BMF_TEXT_ALIGN_CENTER, tag);
    }
    // The banner (lessons, biomes, flow), as #banner: a title and a line under it.
    if (s->banner_kind != IB_BANNER_NONE && s->time - s->banner_time < 3.2f) {
        f32 age = s->time - s->banner_time;
        f32 a = bmf_fminf(1.0f, bmf_fminf(age / 0.25f, (3.2f - age) / 0.4f));
        const char* title = "";
        const char* sub = "";
        char flow[32];
        switch (s->banner_kind) {
        case IB_BANNER_LESSON: title = IB_LESSONS[s->banner_arg]; break;
        case IB_BANNER_BIOME: title = IB_BIOME_NAMES[s->banner_arg]; sub = IB_BIOME_LINES[s->banner_arg]; break;
        case IB_BANNER_GRAVITY: title = "Gravity flips"; break;
        case IB_BANNER_FRAGMENT: title = "Fragment"; sub = IB_FRAGMENT_TEXTS[bmf_clamp_i32(s->banner_arg, 0, IB_FRAGMENT_COUNT - 1)]; break;
        case IB_BANNER_RECORD: title = "New distance"; break;
        case IB_BANNER_SHIELD: title = "Shield"; sub = "The next solid hit will break, not you."; break;
        default:
            bmf_fmt_buf(flow, (i32)sizeof flow, "Flow %i", s->banner_arg);
            title = flow;
            break;
        }
        b32 lesson = s->banner_kind == IB_BANNER_LESSON;
        f32 size = lesson ? 11.0f : s->banner_kind == IB_BANNER_BIOME ? 24.0f : 18.0f;
        f32 y = hud_h * (s->banner_kind == IB_BANNER_BIOME ? 0.3f : 0.24f);
        ib_text(T, mid, y + 1.0f, size, ib_alpha(0x000000FFu, 0.35f * a), BMF_TEXT_ALIGN_CENTER, title);
        ib_text(T, mid, y, size, ib_alpha(s->banner_kind == IB_BANNER_FLOW ? 0xFFE08AFFu : 0xFFF8ECFFu, a), BMF_TEXT_ALIGN_CENTER, title);
        if (sub[0]) ib_text(T, mid, y + size + 4.0f, 9.0f, ib_alpha(0xFFF8ECFFu, 0.8f * a), BMF_TEXT_ALIGN_CENTER, sub);
    }
}

// ---------------------------------------------------------------- the frame
// The touch field camera (game.c): 640 x 360 units fitted into the view, its bottom edge on the
// view's bottom edge, centered across. Also the pointer camera.
static bmf_camera ib_field_camera(bmf_v2 view) {
    bmf_camera camera = bmf_camera_screen_default();
    camera.pixels_per_unit = bmf_fminf(view.x / IB_FIELD_W, view.y / IB_FIELD_H);
    camera.position = bmf_v2_make(IB_FIELD_W * 0.5f - view.x * 0.5f / camera.pixels_per_unit, IB_FIELD_H - view.y / camera.pixels_per_unit);
    return camera;
}

static void ib_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const ib_state* g = (const ib_state*)state;
    const ib_sim* s = &g->sim;
    const ib_settings* st = &g->meta.settings;
    b32 reduced = st->reduced_motion;
    bmf_v2 view = cx->view_size;
    if (view.x <= 0.0f || view.y <= 0.0f) return;
    // The presentation block; before present has followed this run (a frame before its first
    // tick), a snapped camera, the ball where it is and no effects.
    ib_clips_used = 0;
    const ib_present* present = (const ib_present*)cx->present;
    static const ib_present none = { 0 };
    ib_view snapped = { 0 };
    ib_view_snap(&snapped, s->ball.x, s->ball.y);
    b32 fresh = present != 0 && present->run_serial == g->run_serial;
    if (!fresh) present = &none;
    const ib_fx* fx = &present->fx;

    // Cameras. The world (render/draw.ts: scale zoom, the camera point at (anchor * width + shake,
    // 0.58 * height + shake), turned by tilt around it), between the previous and this tick.
    const ib_view* va = fresh ? &present->view_prev : &snapped;
    const ib_view* vb = fresh ? &present->view : &snapped;
    f32 zoom = ib_lerp(va->zoom, vb->zoom, alpha);
    bmf_v2 center = bmf_v2_make(ib_lerp(va->x, vb->x, alpha), ib_lerp(va->y, vb->y, alpha));
    f32 anchor = ib_lerp(va->anchor, vb->anchor, alpha) * view.x;
    bmf_v2 screen_point = bmf_v2_make(anchor + ib_lerp(va->shake_x, vb->shake_x, alpha), view.y * 0.58f + ib_lerp(va->shake_y, vb->shake_y, alpha));
    bmf_camera world = bmf_camera_screen_default();
    world.pixels_per_unit = zoom;
    world.rotation = ib_lerp(va->tilt, vb->tilt, alpha);
    bmf_v2 offset = bmf_camera_screen_to_world(&world, view, screen_point);   // position 0: the rotated, scaled offset
    world.position = bmf_v2_sub(center, offset);
    f32 left = center.x - screen_point.x / zoom - 260.0f, right = center.x + (view.x - screen_point.x) / zoom + 260.0f;
    f32 prev_x = fresh ? present->draw_prev_x : s->ball.x, prev_y = fresh ? present->draw_prev_y : s->ball.y;
    f32 bx = prev_x + (s->ball.x - prev_x) * alpha;
    f32 by = prev_y + (s->ball.y - prev_y) * alpha;
    bmf_camera screen = bmf_camera_screen_default();   // logical pixels (the original's CSS pixels)
    bmf_camera hud = bmf_camera_screen_default();      // 360 units tall (at least 560 wide), from the top-left
    hud.pixels_per_unit = bmf_fminf(view.y / 360.0f, view.x / 560.0f) * st->ui_scale;
    f32 hud_w = view.x / hud.pixels_per_unit, hud_h = view.y / hud.pixels_per_unit;
    bmf_camera field = ib_field_camera(view);
    // The biome crossfade (an offscreen canvas in the original): while it runs, the shown biome's
    // background is painted into a render target (before any camera is pushed on its layers) and
    // drawn over the previous one as one picture.
    b32 crossfade = fx->bg_mix < 1.0f && fx->bg_prev != fx->bg_biome;
    if (crossfade) bmf_draw_target(IB_TARGET_BG, IB_LAYER_BG + 8, IB_LAYER_BG + 15, view, 0);
    for (i32 layer = IB_LAYER_ZONES; layer <= IB_LAYER_WORLD_TEXT; layer++) bmf_draw_camera_push(layer, &world);
    for (i32 layer = IB_LAYER_BG; layer <= IB_LAYER_BG_MIX; layer++) bmf_draw_camera_push(layer, &screen);
    for (i32 layer = IB_LAYER_WEATHER; layer <= IB_LAYER_FLASH; layer++) bmf_draw_camera_push(layer, &screen);
    for (i32 layer = IB_LAYER_HUD; layer <= IB_LAYER_OVERLAY_TEXT; layer++) bmf_draw_camera_push(layer, &hud);
    bmf_draw_camera_push(IB_LAYER_FIELD, &field);
    bmf_draw_camera_push(IB_LAYER_FIELD_TEXT, &field);
    bmf_input_set_pointer_camera(&field);

    f32 time = vb->time;   // the original's elapsed time (backgrounds, weather)
    const ib_look* look = &IB_LOOKS[s->biome];
    u32 danger = st->colorblind ? 0x3D8BFDFFu : 0xFF4D6AFFu;

    // The background, with the biome crossfade (the shown biome, in IB_TARGET_BG, fades in over
    // the previous one).
    f32 heat = bmf_fminf(1.0f, s->flow / 80.0f);
    ib_bg_frame bgf = { view.x, view.y, center.x, anchor, fx->bg_lift, time, reduced };
    if (crossfade) ib_paint_background(IB_LAYER_BG, fx->bg_prev, &bgf, reduced ? 0.0f : heat);
    ib_paint_background(IB_LAYER_BG + 8, fx->bg_biome, &bgf, reduced ? 0.0f : heat);
    if (crossfade) {
        f32 mix = fx->bg_mix;
        bmf_draw_sprite(IB_LAYER_BG_MIX, IB_TARGET_BG, bmf_v2_scale(view, 0.5f), view, 0.0f, ib_alpha(0xFFFFFFFFu, mix * mix * (3.0f - 2.0f * mix)));
    }

    // The world.
    for (i32 z = 0; z < s->zone_count; z++) {
        if (s->zone_x[z] > right || s->zone_x[z] + s->zone_w[z] < left) continue;
        ib_draw_zone(s, z, s->time, reduced);
    }
    for (i32 hz = 0; hz < s->hazard_count; hz++) {
        if (s->hazard_kind[hz] != IB_HAZ_SWEEP && (s->hazard_x[hz] > right || s->hazard_x[hz] + s->hazard_w[hz] < left)) continue;
        ib_draw_hazard(s, hz, s->time, danger, reduced);
    }
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (s->chunk_x[c] > right || s->chunk_x[c] + s->chunk_w[c] < left) continue;
        const ib_look* clook = &IB_LOOKS[s->chunk_biome[c]];
        i32 end = s->chunk_platform_first[c] + s->chunk_platform_count[c];
        for (i32 p = s->chunk_platform_first[c]; p < end; p++) {
            ib_rect r = ib_platform_rect(s, p, s->time);
            if (r.x > right || r.x + r.w < left) continue;
            ib_draw_platform(s, p, r, clook, s->time, reduced);
        }
        i32 eend = s->chunk_enemy_first[c] + s->chunk_enemy_count[c];
        for (i32 e = s->chunk_enemy_first[c]; e < eend; e++) ib_draw_enemy(s, e, st->colorblind, s->ball.x, s->ball.y, s->time, reduced);
        i32 kend = s->chunk_pickup_first[c] + s->chunk_pickup_count[c];
        for (i32 k = s->chunk_pickup_first[c]; k < kend; k++) if (!s->pickup_taken[k]) ib_draw_pickup(s, k, clook, s->time, reduced);
    }
    for (i32 i = 0; i < s->sign_count; i++) {
        if (s->sign_x[i] > right || s->sign_x[i] + 400.0f < left) continue;
        bmf_str text = bmf_str_from_cstr(IB_SIGN_TEXTS[s->sign_text[i]]);
        f32 tw = bmf_text_measure(13.0f, text).x;
        bmf_draw_rect_rounded(IB_LAYER_SIGNS, bmf_v2_make(s->sign_x[i] - 9.0f + (tw + 18.0f) * 0.5f, s->sign_y[i] - 4.0f), bmf_v2_make(tw + 18.0f, 22.0f), 0.0f, 11.0f, 0x0C0A1461u);
        bmf_draw_text(IB_LAYER_SIGNS, bmf_v2_make(s->sign_x[i], s->sign_y[i] - 13.0f), 13.0f, 0.0f, 0xFFF8ECEBu, BMF_TEXT_ALIGN_LEFT, text);
    }
    if (g->labels) {
        for (i32 c = 0; c < s->chunk_count; c++) {
            char label[64];
            bmf_fmt_buf(label, (i32)sizeof label, "#%i %s d%.2f", s->chunk_index[c], IB_MODULE_NAMES[s->chunk_module[c]], s->chunk_difficulty[c]);
            ib_text(IB_LAYER_WORLD_TEXT, s->chunk_x[c] + 12.0f, s->chunk_floor_y[c] - 60.0f, 12.0f, 0xFFFFFFB3u, BMF_TEXT_ALIGN_LEFT, label);
        }
    }

    // The personal-best ghost (Game.ts ghostFor: the setting on, a normal or daily run on the
    // best run's seed): the dashed path from 8 samples back to 40 ahead, and the ghost ball.
    const ib_meta* m = &g->meta;
    b32 ghost_run = g->run_kind == IB_RUN_NORMAL || g->run_kind == IB_RUN_DAILY;
    if (st->ghost && ghost_run && m->ghost_count > 1 && s->config.seed == m->ghost_seed) {
        i32 start = m->ghost_count - 1;
        for (i32 i = 0; i < m->ghost_count; i++) if (m->ghost_t[i] > s->stats.time) { start = i; break; }
        i32 from = bmf_max_i32(0, start - 8), to = bmf_min_i32(m->ghost_count, start + 40);
        f32 run = 0.0f;   // dashes of 4 on, 6 off along the path
        for (i32 i = from + 1; i < to; i++) {
            bmf_v2 a = bmf_v2_make(m->ghost_x[i - 1], m->ghost_y[i - 1]), c = bmf_v2_make(m->ghost_x[i], m->ghost_y[i]);
            f32 len = ib_hypot(c.x - a.x, c.y - a.y);
            for (f32 d = 0.0f; d < len; ) {
                f32 phase = ib_mod(run + d, 10.0f);
                f32 seg = phase < 4.0f ? bmf_fminf(4.0f - phase, len - d) : bmf_fminf(10.0f - phase, len - d);
                if (phase < 4.0f && len > 0.0f)
                    bmf_draw_line(IB_LAYER_SIGNS, bmf_v2_make(a.x + (c.x - a.x) * d / len, a.y + (c.y - a.y) * d / len),
                                  bmf_v2_make(a.x + (c.x - a.x) * (d + seg) / len, a.y + (c.y - a.y) * (d + seg) / len), 2.0f, 0xFFFFFF38u);
                d += bmf_fmaxf(seg, 0.01f);
            }
            run += len;
        }
        bmf_v2 at = bmf_v2_make(m->ghost_x[start], m->ghost_y[start]);
        bmf_draw_circle(IB_LAYER_SIGNS, at, s->ball.r * 0.9f, 0xFFFFFF1Fu);
        bmf_draw_ring(IB_LAYER_SIGNS, at, s->ball.r * 0.9f + 0.5f, 1.0f, 0xFFFFFF80u);
        bmf_draw_text(IB_LAYER_SIGNS, bmf_v2_make(at.x, at.y - s->ball.r - 16.0f), 10.0f, 0.0f, 0xFFFFFF99u, BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr("BEST"));
    }

    // The ball: contact shadow, trail, afterimages, rings, the ball, particles, floating text.
    if (!s->dead) {
        f32 ground = 0.0f;
        if (ib_ground_below(s, s->ball.x, s->ball.y, &ground)) {
            f32 height = bmf_fmaxf(0.0f, ground - by - s->ball.r);
            f32 k = bmf_fmaxf(0.0f, 1.0f - height / 420.0f);
            if (k > 0.0f) ib_ellipse(IB_LAYER_UNDER_BALL, bx, ground + 1.0f, s->ball.r * (0.5f + 0.6f * k), 3.0f + 2.0f * k, 0.0f, ib_alpha(0x000000FFu, 0.28f * k));
        }
    }
    ib_draw_trail(g, fx, bx, by);
    i32 trail = g->run_kind == IB_RUN_ATTRACT ? IB_TRAIL_DUSK : g->meta.equipped_trail;
    for (i32 i = 0; i < fx->after_count; i++) {
        f32 life = fx->after_life[i] / 0.22f;
        bmf_draw_circle(IB_LAYER_UNDER_BALL, bmf_v2_make(fx->after_x[i], fx->after_y[i]), s->ball.r * (0.8f + 0.2f * life), ib_alpha(IB_TRAIL_COLORS[trail], life * 0.35f));
    }
    for (i32 i = 0; i < fx->ring_count; i++) {
        f32 t = 1.0f - fx->ring_life[i] / 0.42f;
        f32 e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        f32 rad = 10.0f + e * 40.0f * fx->ring_power[i];
        ib_ellipse_stroke(IB_LAYER_RINGS, fx->ring_x[i], fx->ring_y[i], rad, rad * fx->ring_flat[i], 0.0f, 0.0f, BMF_TAU, fx->ring_width[i] * (1.0f - t) + 0.5f,
                          ib_alpha(fx->ring_color[i], (fx->ring_life[i] / 0.42f) * 0.9f));
    }
    if (!s->dead) ib_draw_ball(g, fx, bx, by, look, time, reduced);
    ib_draw_particles(fx);
    ib_draw_floaters(fx, reduced);

    // Screen space: weather, speed lines, the flow aura, the fall warning, vignette, death tint, flash.
    ib_paint_weather(IB_LAYER_WEATHER, look, &bgf, center.y, fx->bg_mix);
    f32 w = view.x, h = view.y;
    f32 speed = bmf_fabsf(s->ball.vx);
    if (!reduced && speed > 640.0f && !s->dead) {
        f32 k = bmf_fminf(1.0f, (speed - 640.0f) / 500.0f);
        for (i32 i = 0; i < 18; i++) {
            f32 fi = (f32)i;
            f32 lane = ib_hash01(fi * 7.1f);
            f32 y = lane * h;
            f32 edge = bmf_fabsf(lane - 0.5f) * 2.0f;
            f32 len = 50.0f + k * 140.0f * (0.5f + ib_hash01(fi * 3.3f));
            f32 x = w - ib_mod(time * 1000.0f * (1.2f + ib_hash01(fi) * 1.4f) + ib_hash01(fi * 5.5f) * w, w + len * 2.0f) + len;
            bmf_draw_line(IB_LAYER_SCREEN_FX, bmf_v2_make(x, y), bmf_v2_make(x + len, y), 1.0f + ib_hash01(fi * 9.2f) * 1.5f, ib_alpha(0xFFFFFFFFu, k * 0.22f * (0.3f + edge * 0.7f)));
        }
    }
    if (!reduced && s->chain >= 8.0f && !s->dead) {
        f32 k = bmf_fminf(1.0f, (s->chain - 6.0f) / 20.0f);
        f32 pulse = 0.75f + 0.25f * bmf_sinf(time * 6.0f);
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        bmf_draw_sprite(IB_LAYER_SCREEN_FX, IB_TEX_VIGNETTE, bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(look->accent, 0.22f * k * pulse));
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
    }
    i32 under = ib_chunk_under(s, s->ball.x);
    if (!s->dead && under >= 0 && s->ball.y > s->chunk_floor_y[under] + 60.0f && s->ball.vy > 0.0f) {
        f32 k = bmf_fminf(1.0f, (s->ball.y - s->chunk_floor_y[under] - 60.0f) / 300.0f);
        bmf_draw_sprite(IB_LAYER_SCREEN_FX, IB_TEX_VRAMP, bmf_v2_make(w * 0.5f, h * 0.775f), bmf_v2_make(w, h * 0.45f), BMF_PI, ib_alpha(danger, 0.35f * k));
    }
    f32 dead_k = bmf_fminf(1.0f, fx->dead_fade);
    bmf_draw_sprite(IB_LAYER_SCREEN_FX, IB_TEX_VIGNETTE, bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(0x000000FFu, 0.34f + dead_k * 0.35f));
    if (dead_k > 0.0f) bmf_draw_rect(IB_LAYER_FLASH, bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(0x140810FFu, dead_k * 0.28f));
    if (!reduced && fx->flash > 0.01f) bmf_draw_rect(IB_LAYER_FLASH, bmf_v2_make(w * 0.5f, h * 0.5f), bmf_v2_make(w, h), 0.0f, ib_alpha(0xFFF8EEFFu, bmf_fminf(0.45f, fx->flash)));

    // The HUD (in play, not behind the title).
    b32 playing = g->run_kind != IB_RUN_ATTRACT && (g->mode == IB_MODE_PLAY || g->mode == IB_MODE_CHOICE || g->mode == IB_MODE_DEAD);
    if (playing) ib_draw_hud(g, hud_w, hud_h);

    // Overlays: choice cards and screens in the touch field, the death title, touch controls.
    if (g->mode != IB_MODE_PLAY && !(g->mode == IB_MODE_MENU && g->run_kind == IB_RUN_ATTRACT))
        bmf_draw_rect(IB_LAYER_OVERLAY, bmf_v2_make(hud_w * 0.5f, hud_h * 0.5f), bmf_v2_make(hud_w, hud_h), 0.0f, 0x05050A80u);
    if (g->mode == IB_MODE_PLAY && g->steer_slot >= 0 && st->pointer == IB_POINTER_DRAG)
        bmf_draw_touch_stick(IB_LAYER_FIELD, bmf_v2_make(g->steer_origin_x, g->steer_origin_y), IB_DRAG_FULL, bmf_v2_make(g->steer_value, 0.0f), 0xFFFFFF60u);
    if (g->touch_buttons) {
        bmf_draw_touch_button(IB_LAYER_FIELD, bmf_v2_make(IB_BRAKE_X, IB_BUTTON_Y), IB_BUTTON_RADIUS, g->touch_brake, g->touch_brake ? 0xFFB7034Du : 0x100E1873u);
        bmf_draw_touch_button(IB_LAYER_FIELD, bmf_v2_make(IB_DASH_X, IB_BUTTON_Y), IB_BUTTON_RADIUS, g->touch_dash, g->touch_dash ? 0xFFB7034Du : 0x100E1873u);
        ib_text(IB_LAYER_FIELD_TEXT, IB_BRAKE_X, IB_BUTTON_Y - 7.0f, 13.0f, 0xFFECD6FFu, BMF_TEXT_ALIGN_CENTER, "Brake");
        ib_text(IB_LAYER_FIELD_TEXT, IB_DASH_X, IB_BUTTON_Y - 7.0f, 13.0f, 0xFFECD6FFu, BMF_TEXT_ALIGN_CENTER, "Dash");
    }
    if (g->mode == IB_MODE_CHOICE) {
        b32 upgrade = s->choice_kind == IB_CHOICE_UPGRADE;
        f32 mid = IB_FIELD_W * 0.5f;
        ib_text(IB_LAYER_FIELD_TEXT, mid, IB_CARD_TOP - 58.0f, 9.0f, 0xFFB703FFu, BMF_TEXT_ALIGN_CENTER, upgrade ? "AN OFFER" : "FORK IN THE ROAD");
        ib_text(IB_LAYER_FIELD_TEXT, mid, IB_CARD_TOP - 44.0f, 22.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, upgrade ? "Choose how you bounce" : "The road divides");
        for (i32 i = 0; i < s->choice_count; i++) {
            i32 id = s->choice_cards[i];
            char card[160];
            if (upgrade) bmf_fmt_buf(card, (i32)sizeof card, "%s", IB_UPGRADE_TITLES[id]);
            else bmf_fmt_buf(card, (i32)sizeof card, "%s %s", id == s->biome ? "Stay:" : "Enter", IB_BIOME_NAMES[id]);
            f32 top = IB_CARD_TOP + (f32)i * IB_CARD_STEP;
            bmf_draw_rect_rounded(IB_LAYER_FIELD, bmf_v2_make(mid, top + IB_CARD_H * 0.5f), bmf_v2_make(IB_CARD_RIGHT - IB_CARD_LEFT, IB_CARD_H), 0.0f, 12.0f, 0x1A1628E8u);
            bmf_draw_rect_rounded(IB_LAYER_FIELD, bmf_v2_make(IB_CARD_LEFT + 22.0f, top + IB_CARD_H * 0.5f), bmf_v2_make(22.0f, 22.0f), 0.0f, 5.0f, 0xFFFFFF1Au);
            char key[4];
            bmf_fmt_buf(key, (i32)sizeof key, "%i", i + 1);
            ib_text(IB_LAYER_FIELD_TEXT, IB_CARD_LEFT + 22.0f, top + IB_CARD_H * 0.5f - 6.0f, 12.0f, 0xFFF8ECFFu, BMF_TEXT_ALIGN_CENTER, key);
            ib_text(IB_LAYER_FIELD_TEXT, mid + 10.0f, top + 6.0f, 18.0f, 0xFFE08AFFu, BMF_TEXT_ALIGN_CENTER, card);
            ib_text(IB_LAYER_FIELD_TEXT, mid + 10.0f, top + 29.0f, 11.0f, 0xC8D0E0FFu, BMF_TEXT_ALIGN_CENTER, upgrade ? IB_UPGRADE_BODIES[id] : IB_BIOME_LINES[id]);
        }
    } else if (g->mode == IB_MODE_DEAD) {
        ib_text(IB_LAYER_OVERLAY_TEXT, hud_w * 0.5f, hud_h * 0.3f, 26.0f, 0xFF8A7AFFu, BMF_TEXT_ALIGN_CENTER, IB_DEATH_TITLES[s->death]);
        ib_text(IB_LAYER_OVERLAY_TEXT, hud_w * 0.5f, hud_h * 0.3f + 32.0f, 11.0f, 0xF2E8F0FFu, BMF_TEXT_ALIGN_CENTER, IB_DEATH_LINES[s->death]);
    } else if (g->mode == IB_MODE_MENU) {
        ib_rows rows;
        ib_build_rows(g, present->results_time, &rows);
        ib_draw_menu(g, &rows, IB_LAYER_FIELD, IB_LAYER_FIELD_TEXT);
    }
}
