// tests/bench/bullets1k: the bullets-1k physics benchmark (SPEC §15 point 6; task 1B-08).
//
// 1 000 bullet discs (radius 0.1 m, restitution 1, no friction, no gravity) fly at 40..100 m/s in
// a closed 60 x 34 m arena of 0.1 m walls with 12 thin interior walls (0.1 x 4 m, turned), bouncing
// off the walls and each other for 600 ticks (10 s at 60 Hz). Every disc moves several radii per
// step, so continuous collision (phys_toi.c) runs for each against the walls it heads for; the
// state check is that none leaves the arena (`get escaped`, counted each tick). The work measured
// is the `tick` zone; perf.budget holds the limit and tests/bench.script the replay
// (`build test --update-golden bullets1k.bench`). Run it by hand:
//   build win64 release tests/bench/bullets1k --agent
//   out/bullets1k/win64-release-agent/game.exe --headless --replay tests/bench/bullets1k/tests/bench.60hz.bmfr --profile
//
// bmf-lint: sim

#include "bmf.h"

enum {
    BULLETS_COUNT = 1000,
    BULLETS_WALLS = 12,
    BULLETS_MAX_BODIES = BULLETS_COUNT + 1,
    BULLETS_MAX_SHAPES = BULLETS_COUNT + 4 + BULLETS_WALLS,
    BULLETS_MAX_JOINTS = 0,
    BULLETS_MAX_CONTACTS = 8 * BULLETS_COUNT,
};

typedef struct bullets_state {
    i32 ticks;
    i32 escaped;   // disc-ticks outside the arena (0 when continuous collision works)
    BMF_PHYS_DECL(BULLETS_MAX_BODIES, BULLETS_MAX_SHAPES, BULLETS_MAX_JOINTS, BULLETS_MAX_CONTACTS) phys;
} bullets_state;

static void bullets_init(bmf_ctx* cx, void* state, u64 seed) {
    bullets_state* s = (bullets_state*)state;
    bmf_phys_world_desc desc = bmf_phys_world_desc_default();
    desc.max_bodies = BULLETS_MAX_BODIES;
    desc.max_shapes = BULLETS_MAX_SHAPES;
    desc.max_joints = BULLETS_MAX_JOINTS;
    desc.max_contacts = BULLETS_MAX_CONTACTS;
    desc.gravity = bmf_v2_make(0.0f, 0.0f);
    bmf_phys_init(&s->phys.world, sizeof s->phys, &desc);
    bmf_phys_world* w = &s->phys.world;
    bmf_rng rng;
    bmf_rng_seed(&rng, seed, 7u);
    // The arena: four 0.1 m walls around [-30, 30] x [-17, 17] and the interior walls, one static body.
    bmf_phys_body_desc arena_desc = bmf_phys_body_desc_default();
    arena_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle arena = bmf_phys_body_create(w, &arena_desc);
    bmf_phys_shape_desc wall = bmf_phys_shape_desc_default();
    wall.friction = 0.0f;
    wall.restitution = 1.0f;
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(30.1f, 0.05f, bmf_v2_make(0.0f, -17.05f), 0.0f));
    bmf_phys_shape_create(w, arena, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(30.1f, 0.05f, bmf_v2_make(0.0f, 17.05f), 0.0f));
    bmf_phys_shape_create(w, arena, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(0.05f, 17.1f, bmf_v2_make(-30.05f, 0.0f), 0.0f));
    bmf_phys_shape_create(w, arena, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(0.05f, 17.1f, bmf_v2_make(30.05f, 0.0f), 0.0f));
    bmf_phys_shape_create(w, arena, &wall);
    for (i32 i = 0; i < BULLETS_WALLS; i++) {
        bmf_v2 center = bmf_v2_make(-25.0f + 10.0f * (f32)(i % 6), i < 6 ? -8.0f : 8.0f);
        wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(0.05f, 2.0f, center, 0.4f * (f32)(i % 4) - 0.6f));
        bmf_phys_shape_create(w, arena, &wall);
    }
    // The discs: a grid of 40 x 25 between the walls, random directions and speeds.
    bmf_phys_shape_desc disc = bmf_phys_shape_desc_default();
    disc.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.1f);
    disc.friction = 0.0f;
    disc.restitution = 1.0f;
    for (i32 i = 0; i < BULLETS_COUNT; i++) {
        bmf_phys_body_desc body = bmf_phys_body_desc_default();
        body.position = bmf_v2_make(-28.5f + 1.45f * (f32)(i % 40), -15.5f + 1.3f * (f32)(i / 40));
        f32 angle = bmf_rng_range_f32(&rng, -BMF_PI, BMF_PI);
        f32 speed = bmf_rng_range_f32(&rng, 40.0f, 100.0f);
        body.velocity = bmf_v2_make(speed * bmf_cosf(angle), speed * bmf_sinf(angle));
        body.bullet = 1;
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &body), &disc);
    }
}

static void bullets_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    bullets_state* s = (bullets_state*)state;
    bmf_phys_world* w = &s->phys.world;
    bmf_phys_step(w, cx->dt);
    for (i32 i = 1; i < bmf_phys_body_count(w); i++) {
        bmf_v2 p = bmf_phys_body_position(w, bmf_phys_body_at(w, i));
        s->escaped += p.x < -30.0f || p.x > 30.0f || p.y < -17.0f || p.y > 17.0f;
    }
    s->ticks++;
}

static void bullets_draw(bmf_ctx* cx, const void* state, f32 alpha) {}

static const bmf_field bullets_fields[] = {
    { "ticks", BMF_FIELD_I32, offsetof(bullets_state, ticks), 1, 0 },
    { "escaped", BMF_FIELD_I32, offsetof(bullets_state, escaped), 1, 0 },
    { "phys", BMF_FIELD_PHYS, offsetof(bullets_state, phys.world), 1, 0 },
};

static const bmf_game_desc bullets_game = {
    .api_version = BMF_API_VERSION,
    .name = "bullets1k",
    .state_size = sizeof(bullets_state),
    .fields = bullets_fields,
    .field_count = 3,
    .state_layout_hash = 0xcef420967665bb0ull,
    .init = bullets_init,
    .tick = bullets_tick,
    .draw = bullets_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &bullets_game; }
