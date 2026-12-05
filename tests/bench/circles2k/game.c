// tests/bench/circles2k: the circles-2k-pile physics benchmark (SPEC §15 point 6; task 1B-06:
// tick < 2 ms on desktop).
//
// 2 000 dynamic discs of radius 0.25 m start in a loose grid (50 per row, 40 rows) inside a static
// container 30 m wide and fall into a pile; the replay runs 600 ticks (10 s at 60 Hz), the
// settling and the resting pile. The work measured is the `tick` zone: one bmf_phys_step
// (broadphase, narrowphase, contact table, 4 solver substeps). The draw callback is empty.
// perf.budget holds the limit and tests/bench.script the replay
// (`build test --update-golden circles2k.bench`). Run it by hand:
//   build win64 release tests/bench/circles2k --agent
//   out/circles2k/win64-release-agent/game.exe --headless --replay tests/bench/circles2k/tests/bench.60hz.bmfr --profile
//
// bmf-lint: sim

#include "bmf.h"

enum {
    CIRCLES_COUNT = 2000,
    CIRCLES_PER_ROW = 50,
    CIRCLES_MAX_BODIES = CIRCLES_COUNT + 1,
    CIRCLES_MAX_SHAPES = CIRCLES_COUNT + 3,
    CIRCLES_MAX_JOINTS = 0,
    CIRCLES_MAX_CONTACTS = 6 * CIRCLES_COUNT,
};

typedef struct circles_state {
    i32 ticks;
    BMF_PHYS_DECL(CIRCLES_MAX_BODIES, CIRCLES_MAX_SHAPES, CIRCLES_MAX_JOINTS, CIRCLES_MAX_CONTACTS) phys;
} circles_state;

static void circles_init(bmf_ctx* cx, void* state, u64 seed) {
    circles_state* s = (circles_state*)state;
    bmf_phys_world_desc desc = bmf_phys_world_desc_default();
    desc.max_bodies = CIRCLES_MAX_BODIES;
    desc.max_shapes = CIRCLES_MAX_SHAPES;
    desc.max_joints = CIRCLES_MAX_JOINTS;
    desc.max_contacts = CIRCLES_MAX_CONTACTS;
    bmf_phys_init(&s->phys.world, sizeof s->phys, &desc);
    bmf_phys_world* w = &s->phys.world;
    // The container: a floor and two walls on one static body.
    bmf_phys_body_desc ground = bmf_phys_body_desc_default();
    ground.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground_body = bmf_phys_body_create(w, &ground);
    bmf_phys_shape_desc wall = bmf_phys_shape_desc_default();
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(16.0f, 1.0f, bmf_v2_make(0.0f, -1.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(1.0f, 21.0f, bmf_v2_make(-16.0f, 20.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(1.0f, 21.0f, bmf_v2_make(16.0f, 20.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    bmf_phys_body_desc body = bmf_phys_body_desc_default();
    bmf_phys_shape_desc disc = bmf_phys_shape_desc_default();
    disc.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.25f);
    for (i32 i = 0; i < CIRCLES_COUNT; i++) {
        i32 row = i / CIRCLES_PER_ROW, column = i % CIRCLES_PER_ROW;
        body.position = bmf_v2_make(-14.5f + (f32)column * 0.59f + (f32)(row % 2) * 0.2f, 0.5f + (f32)row * 0.55f);
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &body), &disc);
    }
}

static void circles_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    circles_state* s = (circles_state*)state;
    bmf_phys_step(&s->phys.world, cx->dt);
    s->ticks++;
}

static void circles_draw(bmf_ctx* cx, const void* state, f32 alpha) {}

static const bmf_field circles_fields[] = {
    { "ticks", BMF_FIELD_I32, offsetof(circles_state, ticks), 1, 0 },
    { "phys", BMF_FIELD_PHYS, offsetof(circles_state, phys.world), 1, 0 },
};

static const bmf_game_desc circles_game = {
    .api_version = BMF_API_VERSION,
    .name = "circles2k",
    .state_size = sizeof(circles_state),
    .fields = circles_fields,
    .field_count = 2,
    .state_layout_hash = 0x3a25ee85c0d6d66full,
    .init = circles_init,
    .tick = circles_tick,
    .draw = circles_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &circles_game; }
