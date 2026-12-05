// games/_physics: a test game for the public physics API (tasks 1B-03..1B-11). It is not a
// template; new games start from games/hello. The run's seed picks a scenario scene (seed % 3),
// and the draw callback shows the world with bmf_phys_debug_draw (its goldens are the debug-draw
// pictures of the scenes, whole and zoomed on details with `set view X Y` and `set zoom Z`):
//   0 falling   a V-shaped chain floor, boxes and discs that land on it (contact events:
//               `get phys.events`), and a disc on a revolute joint swinging from (6, 6) (body 5)
//   1 stack     a stack of boxes, a capsule, a rounded box, a sensor area and a kinematic platform
//               sliding back and forth (its velocity is reversed every 2 s)
//   2 joints    a chain of revolute links, a welded beam, a disc on a distance spring and a box
//               pulled by a mouse joint
// The world is reflected (BMF_FIELD_PHYS), so the protocol reads it:
//   get phys.body_count, get phys.body[1].position, get phys.joint[0], dump phys,
//   phys query ray -10 2 20 0, phys draw on
// bmf-lint: sim

#include "bmf.h"

enum { PHYSICS_MAX_BODIES = 32, PHYSICS_MAX_SHAPES = 64, PHYSICS_MAX_JOINTS = 16, PHYSICS_MAX_CONTACTS = 128 };

typedef struct physics_state {
    i32 ticks;
    i32 scene;
    bmf_handle platform;   // scene 1's kinematic platform
    bmf_v2 view;           // presentation: the view center (default (0, 3.5))
    f32 zoom;              // presentation: 1 shows 26.7 x 15 m at 320 x 180 (0 = 1); goldens zoom on details
    BMF_PHYS_DECL(PHYSICS_MAX_BODIES, PHYSICS_MAX_SHAPES, PHYSICS_MAX_JOINTS, PHYSICS_MAX_CONTACTS) phys;
} physics_state;

static bmf_handle physics_body(bmf_phys_world* w, bmf_phys_body_type type, bmf_v2 position, bmf_phys_geometry geometry) {
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = type;
    bd.position = position;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = geometry;
    bmf_phys_shape_create(w, body, &sd);
    return body;
}

static bmf_phys_geometry physics_box(f32 half_width, f32 half_height) { return bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(half_width, half_height)); }

// A joint of `type` between a and b at the world point `at` (bodies at angle 0).
static bmf_phys_joint_desc physics_joint(bmf_phys_world* w, bmf_phys_joint_type type, bmf_handle a, bmf_handle b, bmf_v2 at) {
    bmf_phys_joint_desc d = { .type = type, .body_a = a, .body_b = b };
    if (a) d.local_anchor_a = bmf_v2_sub(at, bmf_phys_body_position(w, a));
    d.local_anchor_b = bmf_v2_sub(at, bmf_phys_body_position(w, b));
    return d;
}

static void physics_scene_falling(bmf_phys_world* w) {
    bmf_phys_body_desc ground = bmf_phys_body_desc_default();
    ground.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground_body = bmf_phys_body_create(w, &ground);
    bmf_phys_shape_desc material = bmf_phys_shape_desc_default();
    bmf_v2 floor[3] = { { -10.0f, 0.0f }, { 0.0f, -1.0f }, { 10.0f, 0.0f } };
    bmf_phys_chain_create(w, ground_body, floor, 3, 0, &material);
    for (i32 i = 0; i < 4; i++) {
        bmf_phys_body_desc body = bmf_phys_body_desc_default();
        body.position = bmf_v2_make(-3.0f + 2.0f * (f32)i, 5.0f + (f32)i);
        body.user_data = (u32)i;
        bmf_handle h = bmf_phys_body_create(w, &body);
        bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
        shape.geometry = i % 2 ? bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.4f) : physics_box(0.4f, 0.3f);
        bmf_phys_shape_create(w, h, &shape);
    }
    // A pendulum: released 2 m to the side of its pivot, 2 m long.
    bmf_phys_body_desc bob_desc = bmf_phys_body_desc_default();
    bob_desc.position = bmf_v2_make(8.0f, 6.0f);
    bob_desc.user_data = 4;
    bmf_handle bob = bmf_phys_body_create(w, &bob_desc);
    bmf_phys_shape_desc bob_shape = bmf_phys_shape_desc_default();
    bob_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.3f);
    bmf_phys_shape_create(w, bob, &bob_shape);
    bmf_phys_joint_desc pivot = {
        .type = BMF_PHYS_JOINT_REVOLUTE,
        .body_a = ground_body,
        .body_b = bob,
        .local_anchor_a = { 6.0f, 6.0f },
        .local_anchor_b = { -2.0f, 0.0f },
    };
    bmf_phys_joint_create(w, &pivot);
}

static void physics_scene_stack(physics_state* s, bmf_phys_world* w) {
    physics_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), physics_box(12.0f, 1.0f));
    for (i32 i = 0; i < 5; i++) physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-6.0f, 0.5f + (f32)i), physics_box(0.5f, 0.5f));
    physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-2.0f, 3.0f), bmf_phys_geometry_capsule(bmf_v2_make(-0.6f, 0.0f), bmf_v2_make(0.6f, 0.0f), 0.3f));
    physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.5f, 4.0f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_rounded_box(0.6f, 0.3f, 0.15f)));
    // A sensor area over the platform's path.
    bmf_phys_body_desc sensor_body = bmf_phys_body_desc_default();
    sensor_body.type = BMF_PHYS_BODY_STATIC;
    sensor_body.position = bmf_v2_make(6.0f, 3.0f);
    bmf_handle sensor = bmf_phys_body_create(w, &sensor_body);
    bmf_phys_shape_desc sensor_shape = bmf_phys_shape_desc_default();
    sensor_shape.geometry = physics_box(1.5f, 1.5f);
    sensor_shape.sensor = 1;
    bmf_phys_shape_create(w, sensor, &sensor_shape);
    // A kinematic platform with a box riding on it.
    bmf_phys_body_desc platform = bmf_phys_body_desc_default();
    platform.type = BMF_PHYS_BODY_KINEMATIC;
    platform.position = bmf_v2_make(4.0f, 1.0f);
    platform.velocity = bmf_v2_make(1.5f, 0.0f);
    s->platform = bmf_phys_body_create(w, &platform);
    bmf_phys_shape_desc platform_shape = bmf_phys_shape_desc_default();
    platform_shape.geometry = physics_box(1.2f, 0.2f);
    bmf_phys_shape_create(w, s->platform, &platform_shape);
    physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(4.0f, 1.7f), physics_box(0.4f, 0.4f));
}

static void physics_scene_joints(bmf_phys_world* w) {
    physics_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), physics_box(12.0f, 1.0f));
    bmf_phys_body_desc anchor_desc = bmf_phys_body_desc_default();
    anchor_desc.type = BMF_PHYS_BODY_STATIC;
    anchor_desc.position = bmf_v2_make(-8.0f, 8.0f);
    bmf_handle previous = bmf_phys_body_create(w, &anchor_desc);
    for (i32 i = 0; i < 6; i++) {   // a chain released horizontally
        bmf_handle link = physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-7.75f + 0.5f * (f32)i, 8.0f), physics_box(0.25f, 0.06f));
        bmf_phys_joint_desc d = physics_joint(w, BMF_PHYS_JOINT_REVOLUTE, previous, link, bmf_v2_make(-8.0f + 0.5f * (f32)i, 8.0f));
        bmf_phys_joint_create(w, &d);
        previous = link;
    }
    bmf_phys_body_desc wall_desc = bmf_phys_body_desc_default();   // a beam of 3 welded boxes on a wall
    wall_desc.type = BMF_PHYS_BODY_STATIC;
    wall_desc.position = bmf_v2_make(-2.0f, 4.0f);
    previous = bmf_phys_body_create(w, &wall_desc);
    for (i32 i = 0; i < 3; i++) {
        bmf_handle beam = physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-1.5f + (f32)i, 4.0f), physics_box(0.5f, 0.1f));
        bmf_phys_joint_desc d = physics_joint(w, BMF_PHYS_JOINT_WELD, previous, beam, bmf_v2_make(-2.0f + (f32)i, 4.0f));
        bmf_phys_joint_create(w, &d);
        previous = beam;
    }
    bmf_phys_body_desc hook_desc = bmf_phys_body_desc_default();   // a disc on a 1 Hz spring
    hook_desc.type = BMF_PHYS_BODY_STATIC;
    hook_desc.position = bmf_v2_make(4.0f, 7.0f);
    bmf_handle hook = bmf_phys_body_create(w, &hook_desc);
    bmf_handle disc = physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(4.0f, 4.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.35f));
    bmf_phys_joint_desc spring = physics_joint(w, BMF_PHYS_JOINT_DISTANCE, hook, disc, bmf_v2_make(4.0f, 7.0f));
    spring.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
    spring.length = 2.0f;
    spring.hertz = 1.0f;
    spring.damping_ratio = 0.1f;
    bmf_phys_joint_create(w, &spring);
    bmf_handle crate = physics_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(8.0f, 0.5f), physics_box(0.5f, 0.5f));   // pulled up and left
    bmf_phys_joint_desc mouse = physics_joint(w, BMF_PHYS_JOINT_MOUSE, 0, crate, bmf_v2_make(8.3f, 0.8f));
    mouse.target = bmf_v2_make(7.0f, 3.0f);
    mouse.hertz = 2.0f;
    mouse.damping_ratio = 0.7f;
    mouse.max_force = 200.0f;
    bmf_phys_joint_create(w, &mouse);
}

static void physics_init(bmf_ctx* cx, void* state, u64 seed) {
    physics_state* s = (physics_state*)state;
    bmf_phys_world_desc desc = bmf_phys_world_desc_default();
    desc.max_bodies = PHYSICS_MAX_BODIES;
    desc.max_shapes = PHYSICS_MAX_SHAPES;
    desc.max_joints = PHYSICS_MAX_JOINTS;
    desc.max_contacts = PHYSICS_MAX_CONTACTS;
    bmf_phys_init(&s->phys.world, sizeof s->phys, &desc);
    s->scene = (i32)(seed % 3u);
    s->view = bmf_v2_make(0.0f, 3.5f);
    s->zoom = 1.0f;
    if (s->scene == 0) physics_scene_falling(&s->phys.world);
    else if (s->scene == 1) physics_scene_stack(s, &s->phys.world);
    else physics_scene_joints(&s->phys.world);
}

static void physics_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    physics_state* s = (physics_state*)state;
    if (s->scene == 1 && s->ticks > 0 && s->ticks % (2 * cx->tick_rate) == 0) {   // the platform turns around every 2 s
        bmf_v2 v = bmf_phys_body_velocity(&s->phys.world, s->platform);
        bmf_phys_body_set_velocity(&s->phys.world, s->platform, bmf_v2_make(-v.x, 0.0f));
    }
    bmf_phys_step(&s->phys.world, cx->dt);
    s->ticks++;
}

// The world through the debug draw: 26.7 x 15 m at 320 x 180 times 1 / zoom, centered at `view`
// (`set zoom 6` and `set view X Y` look closer; lines stay 1.5 logical pixels wide).
static void physics_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const physics_state* s = (const physics_state*)state;
    f32 zoom = s->zoom > 0.0f ? s->zoom : 1.0f;
    f32 pixels_per_meter = 12.0f * zoom * cx->view_size.x / 320.0f;
    bmf_camera camera = { BMF_CAMERA_WORLD, s->view, pixels_per_meter, 0.0f };
    bmf_draw_camera_push(0, &camera);
    bmf_phys_debug_draw(&s->phys.world, 0, BMF_PHYS_DRAW_ALL, 1.5f / pixels_per_meter);
    bmf_draw_camera_pop(0);
}

static const bmf_field physics_fields[] = {
    { "ticks", BMF_FIELD_I32, offsetof(physics_state, ticks), 1, 0 },
    { "scene", BMF_FIELD_I32, offsetof(physics_state, scene), 1, 0 },
    { "view", BMF_FIELD_V2, offsetof(physics_state, view), 1, 0 },
    { "zoom", BMF_FIELD_F32, offsetof(physics_state, zoom), 1, 0 },
    { "phys", BMF_FIELD_PHYS, offsetof(physics_state, phys.world), 1, 0 },
};

static const bmf_game_desc physics_game = {
    .api_version = BMF_API_VERSION,
    .name = "_physics",
    .state_size = sizeof(physics_state),
    .fields = physics_fields,
    .field_count = 5,
    .state_layout_hash = 0xb570e7e57b373c61ull,
    .init = physics_init,
    .tick = physics_tick,
    .draw = physics_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &physics_game; }
