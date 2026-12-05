// games/infinitebounce/ib_fx.c: presentation effects advanced in present (task 1B-51 stage F; port of
// src/fx/view.ts and the effect half of Game.ts feel/advance). Included by game.c after the state
// types of the simulation and the meta record.
//
// The original keeps these outside the simulation and advances them per frame with Math.random.
// Here they are advanced once per tick (1/120 s, in the present callback) from the simulation's event bits, with their own
// Mulberry32 (`rng`, seeded from the run seed), and kept in the presentation block, so every replay and
// golden shot sees the same particles. The simulation never reads them. Things the original does
// once per 60 Hz frame (trail samples, afterimages) happen on every second tick.
// Pools as the original: 640 particles (dot, spark, shard, puff, star; `glow` ones draw
// additively), 14 floating texts, 16 rings, a 26-point trail, 10 dash afterimages; plus the ball's
// jelly spring, the white flash, the death fade and the background's biome crossfade and lift.
// bmf-lint: sim

enum { IB_FX_PARTICLES = 640, IB_FX_FLOATERS = 14, IB_FX_RINGS = 16, IB_FX_TRAIL = 26, IB_FX_AFTERIMAGES = 10 };
enum { IB_PART_DOT, IB_PART_SPARK, IB_PART_SHARD, IB_PART_PUFF, IB_PART_STAR };
enum { IB_FLOAT_PERFECT, IB_FLOAT_WALL, IB_FLOAT_STEP, IB_FLOAT_NEAR, IB_FLOAT_THREADED, IB_FLOAT_GEM, IB_FLOAT_ECHO, IB_FLOAT_BEST };

typedef struct ib_fx {
    u32 rng;
    i32 cursor;
    f32 part_x[IB_FX_PARTICLES], part_y[IB_FX_PARTICLES], part_vx[IB_FX_PARTICLES], part_vy[IB_FX_PARTICLES];
    f32 part_life[IB_FX_PARTICLES], part_max[IB_FX_PARTICLES], part_size[IB_FX_PARTICLES];
    f32 part_grav[IB_FX_PARTICLES], part_drag[IB_FX_PARTICLES], part_rot[IB_FX_PARTICLES], part_vr[IB_FX_PARTICLES];
    u32 part_color[IB_FX_PARTICLES];
    u8 part_shape[IB_FX_PARTICLES], part_glow[IB_FX_PARTICLES];   // alive while part_life > 0
    i32 floater_count;
    f32 floater_x[IB_FX_FLOATERS], floater_y[IB_FX_FLOATERS], floater_life[IB_FX_FLOATERS], floater_size[IB_FX_FLOATERS];
    u32 floater_color[IB_FX_FLOATERS];
    i32 floater_kind[IB_FX_FLOATERS], floater_arg[IB_FX_FLOATERS];
    i32 ring_count;
    f32 ring_x[IB_FX_RINGS], ring_y[IB_FX_RINGS], ring_life[IB_FX_RINGS], ring_power[IB_FX_RINGS], ring_flat[IB_FX_RINGS], ring_width[IB_FX_RINGS];
    u32 ring_color[IB_FX_RINGS];
    i32 trail_count;
    f32 trail_x[IB_FX_TRAIL], trail_y[IB_FX_TRAIL], trail_speed[IB_FX_TRAIL];
    i32 after_count;
    f32 after_x[IB_FX_AFTERIMAGES], after_y[IB_FX_AFTERIMAGES], after_life[IB_FX_AFTERIMAGES];
    f32 wobble, wobble_v, wobble_angle;   // the ball's jelly spring
    f32 flash;                            // white flash, 0..1
    f32 dead_fade;                        // death tint and vignette, 0..1
    i32 bg_biome, bg_prev;                // the background shown and the one it fades from
    f32 bg_mix;                           // 0..1 crossfade
    b32 bg_ref_set;
    f32 bg_ref, bg_lift;                  // vertical parallax (draw.ts render state)
    i32 frame_parity;                     // the original's 60 Hz frame on every second tick
} ib_fx;

static f32 ib_fx_rand(ib_fx* f) { return ib_rng_next(&f->rng); }

static i32 ib_fx_next(ib_fx* f) {
    i32 i = f->cursor;
    f->cursor = (f->cursor + 1) % IB_FX_PARTICLES;
    f->part_rot[i] = 0.0f;
    f->part_vr[i] = 0.0f;
    f->part_drag[i] = 0.0f;
    f->part_glow[i] = 0;
    f->part_shape[i] = IB_PART_DOT;
    return i;
}

static void ib_fx_burst(ib_fx* f, f32 x, f32 y, u32 color, i32 n, f32 speed, f32 size) {
    for (i32 k = 0; k < n; k++) {
        i32 i = ib_fx_next(f);
        f32 a = ib_fx_rand(f) * BMF_TAU;
        f32 s = speed * (0.35f + ib_fx_rand(f));
        f->part_x[i] = x;
        f->part_y[i] = y;
        f->part_vx[i] = bmf_cosf(a) * s;
        f->part_vy[i] = bmf_sinf(a) * s - speed * 0.3f;
        f->part_life[i] = 0.28f + ib_fx_rand(f) * 0.35f;
        f->part_max[i] = f->part_life[i];
        f->part_size[i] = size * (0.6f + ib_fx_rand(f));
        f->part_color[i] = color;
        f->part_grav[i] = 420.0f;
        f->part_drag[i] = 1.5f;
    }
}

// Streaks of light that fly out and fade, oriented along their velocity.
static void ib_fx_sparks(ib_fx* f, f32 x, f32 y, u32 color, i32 n, f32 speed, f32 spread, f32 dir) {
    for (i32 k = 0; k < n; k++) {
        i32 i = ib_fx_next(f);
        f32 a = dir + (ib_fx_rand(f) - 0.5f) * spread;
        f32 s = speed * (0.5f + ib_fx_rand(f) * 0.8f);
        f->part_x[i] = x;
        f->part_y[i] = y;
        f->part_vx[i] = bmf_cosf(a) * s;
        f->part_vy[i] = bmf_sinf(a) * s;
        f->part_life[i] = 0.22f + ib_fx_rand(f) * 0.3f;
        f->part_max[i] = f->part_life[i];
        f->part_size[i] = 1.6f + ib_fx_rand(f) * 1.6f;
        f->part_color[i] = color;
        f->part_grav[i] = 600.0f;
        f->part_drag[i] = 3.0f;
        f->part_shape[i] = IB_PART_SPARK;
        f->part_glow[i] = 1;
    }
}

// Puffs that skid along a surface in both directions, like dust off a landing.
static void ib_fx_dust(ib_fx* f, f32 x, f32 y, u32 color, i32 n, f32 power) {
    for (i32 k = 0; k < n; k++) {
        i32 i = ib_fx_next(f);
        f32 side = k % 2 == 0 ? 1.0f : -1.0f;
        f->part_x[i] = x + side * (4.0f + ib_fx_rand(f) * 8.0f);
        f->part_y[i] = y - 2.0f;
        f->part_vx[i] = side * (60.0f + ib_fx_rand(f) * 140.0f) * power;
        f->part_vy[i] = -(20.0f + ib_fx_rand(f) * 60.0f) * power;
        f->part_life[i] = 0.35f + ib_fx_rand(f) * 0.3f;
        f->part_max[i] = f->part_life[i];
        f->part_size[i] = 3.0f + ib_fx_rand(f) * 4.0f * power;
        f->part_color[i] = color;
        f->part_grav[i] = 0.0f;
        f->part_drag[i] = 5.0f;
        f->part_shape[i] = IB_PART_PUFF;
    }
}

// Tumbling fragments, used when the ball breaks.
static void ib_fx_shatter(ib_fx* f, f32 x, f32 y, const u32* colors, i32 color_count, i32 n, f32 speed) {
    for (i32 k = 0; k < n; k++) {
        i32 i = ib_fx_next(f);
        f32 a = ib_fx_rand(f) * BMF_TAU;
        f32 s = speed * (0.3f + ib_fx_rand(f));
        f->part_x[i] = x;
        f->part_y[i] = y;
        f->part_vx[i] = bmf_cosf(a) * s;
        f->part_vy[i] = bmf_sinf(a) * s - speed * 0.4f;
        f->part_life[i] = 0.7f + ib_fx_rand(f) * 0.6f;
        f->part_max[i] = f->part_life[i];
        f->part_size[i] = 3.0f + ib_fx_rand(f) * 5.0f;
        f->part_color[i] = colors[k % color_count];
        f->part_grav[i] = 900.0f;
        f->part_drag[i] = 0.8f;
        f->part_shape[i] = IB_PART_SHARD;
        f->part_rot[i] = ib_fx_rand(f) * BMF_PI;
        f->part_vr[i] = (ib_fx_rand(f) - 0.5f) * 18.0f;
    }
}

static void ib_fx_stars(ib_fx* f, f32 x, f32 y, u32 color, i32 n, f32 speed) {
    for (i32 k = 0; k < n; k++) {
        i32 i = ib_fx_next(f);
        f32 a = ((f32)k / (f32)n) * BMF_TAU + ib_fx_rand(f) * 0.3f;
        f32 s = speed * (0.7f + ib_fx_rand(f) * 0.5f);
        f->part_x[i] = x;
        f->part_y[i] = y;
        f->part_vx[i] = bmf_cosf(a) * s;
        f->part_vy[i] = bmf_sinf(a) * s;
        f->part_life[i] = 0.45f + ib_fx_rand(f) * 0.25f;
        f->part_max[i] = f->part_life[i];
        f->part_size[i] = 3.5f + ib_fx_rand(f) * 2.5f;
        f->part_color[i] = color;
        f->part_grav[i] = 200.0f;
        f->part_drag[i] = 4.0f;
        f->part_shape[i] = IB_PART_STAR;
        f->part_rot[i] = ib_fx_rand(f) * BMF_PI;
        f->part_vr[i] = (ib_fx_rand(f) - 0.5f) * 8.0f;
        f->part_glow[i] = 1;
    }
}

static void ib_fx_text(ib_fx* f, f32 x, f32 y, i32 kind, i32 arg, u32 color, f32 size) {
    if (f->floater_count == IB_FX_FLOATERS) {   // the oldest goes (shift)
        for (i32 i = 1; i < IB_FX_FLOATERS; i++) {
            f->floater_x[i - 1] = f->floater_x[i];
            f->floater_y[i - 1] = f->floater_y[i];
            f->floater_life[i - 1] = f->floater_life[i];
            f->floater_size[i - 1] = f->floater_size[i];
            f->floater_color[i - 1] = f->floater_color[i];
            f->floater_kind[i - 1] = f->floater_kind[i];
            f->floater_arg[i - 1] = f->floater_arg[i];
        }
        f->floater_count--;
    }
    i32 i = f->floater_count++;
    f->floater_x[i] = x;
    f->floater_y[i] = y;
    f->floater_life[i] = 0.95f;
    f->floater_size[i] = size;
    f->floater_color[i] = color;
    f->floater_kind[i] = kind;
    f->floater_arg[i] = arg;
}

static void ib_fx_ring(ib_fx* f, f32 x, f32 y, u32 color, f32 power, f32 flat, f32 width) {
    if (f->ring_count == IB_FX_RINGS) {
        for (i32 i = 1; i < IB_FX_RINGS; i++) {
            f->ring_x[i - 1] = f->ring_x[i];
            f->ring_y[i - 1] = f->ring_y[i];
            f->ring_life[i - 1] = f->ring_life[i];
            f->ring_power[i - 1] = f->ring_power[i];
            f->ring_flat[i - 1] = f->ring_flat[i];
            f->ring_width[i - 1] = f->ring_width[i];
            f->ring_color[i - 1] = f->ring_color[i];
        }
        f->ring_count--;
    }
    i32 i = f->ring_count++;
    f->ring_x[i] = x;
    f->ring_y[i] = y;
    f->ring_life[i] = 0.42f;
    f->ring_power[i] = power;
    f->ring_flat[i] = flat;
    f->ring_width[i] = width;
    f->ring_color[i] = color;
}

// Kicks the ball's jelly spring; `angle` is the impact normal.
static void ib_fx_impact(ib_fx* f, f32 angle, f32 strength) {
    f->wobble_angle = angle;
    f->wobble = ib_clamp(strength, -0.4f, 0.4f);
    f->wobble_v = 0.0f;
}

static void ib_fx_push_trail(ib_fx* f, f32 x, f32 y, f32 speed) {
    if (f->trail_count == IB_FX_TRAIL) {
        for (i32 i = 1; i < IB_FX_TRAIL; i++) {
            f->trail_x[i - 1] = f->trail_x[i];
            f->trail_y[i - 1] = f->trail_y[i];
            f->trail_speed[i - 1] = f->trail_speed[i];
        }
        f->trail_count--;
    }
    i32 i = f->trail_count++;
    f->trail_x[i] = x;
    f->trail_y[i] = y;
    f->trail_speed[i] = speed;
}

static void ib_fx_shift_trail(ib_fx* f) {
    if (f->trail_count == 0) return;
    for (i32 i = 1; i < f->trail_count; i++) {
        f->trail_x[i - 1] = f->trail_x[i];
        f->trail_y[i - 1] = f->trail_y[i];
        f->trail_speed[i - 1] = f->trail_speed[i];
    }
    f->trail_count--;
}

static void ib_fx_afterimage(ib_fx* f, f32 x, f32 y) {
    if (f->after_count == IB_FX_AFTERIMAGES) {
        for (i32 i = 1; i < IB_FX_AFTERIMAGES; i++) {
            f->after_x[i - 1] = f->after_x[i];
            f->after_y[i - 1] = f->after_y[i];
            f->after_life[i - 1] = f->after_life[i];
        }
        f->after_count--;
    }
    i32 i = f->after_count++;
    f->after_x[i] = x;
    f->after_y[i] = y;
    f->after_life[i] = 0.22f;
}

// view.ts clearAll and draw.ts resetRenderState: a new run starts clean.
static void ib_fx_reset(ib_fx* f, u32 seed, i32 biome) {
    __builtin_memset(f, 0, sizeof *f);
    f->rng = seed ^ 0x5bd1e995u;
    f->wobble_angle = BMF_PI * 0.5f;
    f->bg_biome = biome;
    f->bg_prev = biome;
    f->bg_mix = 1.0f;
}

// view.ts update: particles, texts, rings, afterimages, the jelly spring.
static void ib_fx_update(ib_fx* f, f32 dt) {
    for (i32 i = 0; i < IB_FX_PARTICLES; i++) {
        if (f->part_life[i] <= 0.0f) continue;
        f->part_life[i] -= dt;
        if (f->part_life[i] <= 0.0f) {
            f->part_life[i] = 0.0f;
            continue;
        }
        if (f->part_drag[i] != 0.0f) {
            f32 k = bmf_expf(-f->part_drag[i] * dt);
            f->part_vx[i] *= k;
            f->part_vy[i] *= k;
        }
        f->part_vy[i] += f->part_grav[i] * dt;
        f->part_x[i] += f->part_vx[i] * dt;
        f->part_y[i] += f->part_vy[i] * dt;
        f->part_rot[i] += f->part_vr[i] * dt;
    }
    i32 kept = 0;
    for (i32 i = 0; i < f->floater_count; i++) {
        f->floater_life[i] -= dt;
        f->floater_y[i] -= 34.0f * dt * (f->floater_life[i] / 0.95f);
        if (f->floater_life[i] <= 0.0f) continue;
        f->floater_x[kept] = f->floater_x[i];
        f->floater_y[kept] = f->floater_y[i];
        f->floater_life[kept] = f->floater_life[i];
        f->floater_size[kept] = f->floater_size[i];
        f->floater_color[kept] = f->floater_color[i];
        f->floater_kind[kept] = f->floater_kind[i];
        f->floater_arg[kept] = f->floater_arg[i];
        kept++;
    }
    f->floater_count = kept;
    kept = 0;
    for (i32 i = 0; i < f->ring_count; i++) {
        f->ring_life[i] -= dt;
        if (f->ring_life[i] <= 0.0f) continue;
        f->ring_x[kept] = f->ring_x[i];
        f->ring_y[kept] = f->ring_y[i];
        f->ring_life[kept] = f->ring_life[i];
        f->ring_power[kept] = f->ring_power[i];
        f->ring_flat[kept] = f->ring_flat[i];
        f->ring_width[kept] = f->ring_width[i];
        f->ring_color[kept] = f->ring_color[i];
        kept++;
    }
    f->ring_count = kept;
    kept = 0;
    for (i32 i = 0; i < f->after_count; i++) {
        f->after_life[i] -= dt;
        if (f->after_life[i] <= 0.0f) continue;
        f->after_x[kept] = f->after_x[i];
        f->after_y[kept] = f->after_y[i];
        f->after_life[kept] = f->after_life[i];
        kept++;
    }
    f->after_count = kept;
    // Under-damped spring: a squash that overshoots once or twice, then settles.
    f->wobble_v += (-420.0f * f->wobble - 13.0f * f->wobble_v) * dt;
    f->wobble += f->wobble_v * dt;
    if (bmf_fabsf(f->wobble) < 0.0005f && bmf_fabsf(f->wobble_v) < 0.01f) {
        f->wobble = 0.0f;
        f->wobble_v = 0.0f;
    }
}

static f32 ib_damp_to(f32 current, f32 target, f32 lambda, f32 dt) { return ib_lerp(current, target, 1.0f - bmf_expf(-lambda * dt)); }
