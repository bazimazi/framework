// test_phys_world.c: world storage and API (task 1B-03): the carved layout, bodies, shapes,
// chains, joints and mass, a churn of 20 000 random operations against a model, the integrate-only
// step against closed forms, and the acceptance test: a state block copied to another address in
// the middle of a run continues with identical hashes.

typedef struct world_test_state {
    u32 tick;
    BMF_PHYS_DECL(64, 128, 16, 64) phys;
} world_test_state;

static world_test_state world_test_a, world_test_b;

static bmf_phys_world_desc world_test_desc(void) {
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 64;
    d.max_shapes = 128;
    d.max_joints = 16;
    d.max_contacts = 64;
    return d;
}

// bmf_phys_step uses the scratch arenas: give the test process the engine's memory layout once
// (a core test may later point the scratch pair at its own memory, which stays reserved too).
static void phys_test_memory(void) {
    static bmf_memory memory;
    static b32 ready;
    if (ready) return;
    b32 ok = bmf_memory_init(&memory, 0, 4096);   // not inside BMF_ASSERT: release builds drop it
    if (!ok) bmf_panic("physics tests: bmf_memory_init failed");
    ready = 1;
}

static bmf_phys_world* world_test_init(world_test_state* s) {
    phys_test_memory();
    bmf_phys_world_desc d = world_test_desc();
    bmf_memset(s, 0, sizeof *s);
    bmf_phys_init(&s->phys.world, sizeof s->phys, &d);
    return &s->phys.world;
}

// ---------------------------------------------------------------- physics.world.layout
static void test_phys_world_layout(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_check_eq_i64(t, (i64)sizeof world_test_a.phys, phys_decl_size(64, 128, 16, 64), __FILE__, __LINE__, "sizeof BMF_PHYS_DECL == phys_decl_size");
    bmf_check(t, ((u64)w & 63) == 0, __FILE__, __LINE__, "the world is 64-byte aligned inside a state struct");
    static const i32 capacity_of_kind[4] = { 64, 128, 16, 64 };
    static const i32 kind_of[PHYS_ARRAY_COUNT] = { 0,0,0,0,0,0,0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,1, 2,2,2, 3,3 };
    b32 ok = 1;
    i64 end = (i64)sizeof(bmf_phys_world);
    for (i32 a = 0; a < PHYS_ARRAY_COUNT; a++) {
        i64 offset = w->offsets[a];
        ok &= offset % 64 == 0 && offset >= end;
        end = offset + (i64)capacity_of_kind[kind_of[a]] * PHYS_ARRAYS[a].size;
        ok &= PHYS_ARRAYS[a].kind == kind_of[a];
    }
    bmf_check(t, ok && end <= (i64)sizeof world_test_a.phys, __FILE__, __LINE__, "arrays 64-byte aligned, in order, apart, inside the storage");
    bmf_check(t, bmf_phys_body_count(w) == 0 && w->bodies.capacity == 64 && w->shapes.capacity == 128 && w->joints.capacity == 16,
              __FILE__, __LINE__, "empty pools with the declared capacities");
    bmf_v2 g = bmf_phys_gravity(w);
    bmf_check(t, g.x == 0.0f && g.y == -10.0f, __FILE__, __LINE__, "default gravity");
    // Odd capacities: alignment is not a side effect of round numbers.
    static struct { u8 before; BMF_PHYS_DECL(7, 13, 3, 5) phys; } odd;
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 7; d.max_shapes = 13; d.max_joints = 3; d.max_contacts = 5;
    bmf_phys_init(&odd.phys.world, sizeof odd.phys, &d);
    b32 aligned = 1;
    for (i32 a = 0; a < PHYS_ARRAY_COUNT; a++) aligned &= odd.phys.world.offsets[a] % 64 == 0 && odd.phys.world.offsets[a] < (i32)sizeof odd.phys;
    bmf_check(t, aligned && (i64)sizeof odd.phys == phys_decl_size(7, 13, 3, 5), __FILE__, __LINE__, "odd capacities: every array 64-byte aligned");
}

// ---------------------------------------------------------------- physics.world.bodies_shapes
static void test_phys_world_bodies_shapes(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(1.0f, 2.0f);
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_mass_data m = bmf_phys_body_mass(w, body);
    bmf_check(t, body && m.mass == 1.0f && m.rotational_inertia == 1.0f, __FILE__, __LINE__, "a dynamic body without shapes: mass 1, inertia 1");

    // A 2 x 1 box of density 3 centered at (0.5, 0): mass 6, inertia 6 (4 + 1) / 12 = 2.5 about its center.
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(1.0f, 0.5f, bmf_v2_make(0.5f, 0.0f), 0.0f));
    sd.density = 3.0f;
    sd.friction = 0.25f;
    sd.user_data = 77;
    bmf_handle box = bmf_phys_shape_create(w, body, &sd);
    m = bmf_phys_body_mass(w, body);
    bmf_v2 center = bmf_phys_body_world_center(w, body);
    bmf_check(t, box && bmf_fabsf(m.mass - 6.0f) < 1e-5f && bmf_fabsf(m.center.x - 0.5f) < 1e-6f && bmf_fabsf(m.rotational_inertia - 2.5f) < 1e-5f,
              __FILE__, __LINE__, "box mass, local center, inertia about the center");
    bmf_check(t, bmf_fabsf(center.x - 1.5f) < 1e-6f && bmf_fabsf(center.y - 2.0f) < 1e-6f, __FILE__, __LINE__, "world center");
    // A circle of radius 0.5, density 4 at (-1, 0): adds mass pi, shifts the center.
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(-1.0f, 0.0f), 0.5f);
    sd.density = 4.0f;
    bmf_handle disc = bmf_phys_shape_create(w, body, &sd);
    m = bmf_phys_body_mass(w, body);
    f32 disc_mass = 4.0f * BMF_PI * 0.25f;
    f32 expected_x = (6.0f * 0.5f + disc_mass * -1.0f) / (6.0f + disc_mass);
    bmf_check(t, bmf_fabsf(m.mass - (6.0f + disc_mass)) < 1e-4f && bmf_fabsf(m.center.x - expected_x) < 1e-5f, __FILE__, __LINE__, "two shapes: summed mass, combined center");
    bmf_check(t, bmf_phys_body_shape_count(w, body) == 2 && bmf_phys_body_shape(w, body, 0) == disc && bmf_phys_body_shape(w, body, 1) == box &&
                 bmf_phys_shape_body(w, disc) == body, __FILE__, __LINE__, "shape list, newest first");
    bmf_phys_shape_desc got = bmf_phys_shape_get(w, box);
    bmf_check(t, got.friction == 0.25f && got.density == 3.0f && got.user_data == 77 && got.geometry.type == BMF_PHYS_SHAPE_POLYGON &&
                 got.filter.category == 1u && got.filter.mask == 0xFFFFFFFFu && !got.sensor, __FILE__, __LINE__, "shape_get");
    got.density = 0.0f;
    got.sensor = 1;
    got.restitution = 0.5f;
    bmf_phys_shape_set(w, box, &got);
    got = bmf_phys_shape_get(w, box);
    m = bmf_phys_body_mass(w, body);
    bmf_check(t, got.sensor && got.restitution == 0.5f && bmf_fabsf(m.mass - disc_mass) < 1e-5f, __FILE__, __LINE__, "shape_set: density 0 removes the box's mass");
    // Mass override survives shape changes.
    bmf_phys_mass_data override = { 5.0f, { 0.25f, 0.0f }, 2.0f };
    bmf_phys_body_set_mass(w, body, override);
    bmf_phys_shape_destroy(w, disc);
    m = bmf_phys_body_mass(w, body);
    bmf_check(t, m.mass == 5.0f && m.rotational_inertia == 2.0f && m.center.x == 0.25f && !bmf_phys_shape_valid(w, disc) &&
                 bmf_phys_body_shape_count(w, body) == 1, __FILE__, __LINE__, "override kept after destroying a shape");
    // Fixed rotation: no inertia, torque does nothing.
    bmf_phys_body_desc fixed = bmf_phys_body_desc_default();
    fixed.fixed_rotation = 1;
    bmf_handle fixed_body = bmf_phys_body_create(w, &fixed);
    sd.density = 1.0f;
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 1.0f);
    bmf_phys_shape_create(w, fixed_body, &sd);
    bmf_phys_body_apply_torque(w, fixed_body, 10.0f);
    bmf_phys_step(w, 0.1f);
    bmf_check(t, bmf_phys_body_mass(w, fixed_body).rotational_inertia == 0.0f && bmf_phys_body_angular_velocity(w, fixed_body) == 0.0f,
              __FILE__, __LINE__, "fixed rotation: inertia 0, torque ignored");
    bmf_phys_body_destroy(w, fixed_body);
    // A spinning body whose center of mass moves keeps its material velocity: v += w x shift.
    bmf_phys_body_desc spin = bmf_phys_body_desc_default();
    spin.angular_velocity = 2.0f;
    bmf_handle spinning = bmf_phys_body_create(w, &spin);
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(1.0f, 0.0f), 0.5f);
    bmf_phys_shape_create(w, spinning, &sd);
    bmf_v2 sv = bmf_phys_body_velocity(w, spinning);
    bmf_check(t, sv.x == 0.0f && sv.y == 2.0f, __FILE__, __LINE__, "center moved 1 m along x at 2 rad/s: velocity (0, 2)");
    bmf_phys_body_destroy(w, spinning);
    // AABB follows a teleport.
    bmf_phys_body_set_transform(w, body, bmf_v2_make(10.0f, 0.0f), 0.0f);
    bmf_aabb box_aabb = bmf_phys_shape_aabb(w, box);
    bmf_check(t, bmf_fabsf(box_aabb.min.x - 9.5f) < 1e-6f && bmf_fabsf(box_aabb.max.x - 11.5f) < 1e-6f, __FILE__, __LINE__, "AABB after set_transform");

    // Static body with a chain; joints; destroying a body takes its shapes and joints.
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_v2 points[4] = { { -5.0f, 0.0f }, { 0.0f, -1.0f }, { 5.0f, 0.0f }, { 5.0f, 5.0f } };
    bmf_check_eq_i64(t, bmf_phys_chain_create(w, ground, points, 4, 0, &sd), 3, __FILE__, __LINE__, "open chain of 4 points: 3 segments");
    bmf_check(t, bmf_phys_body_mass(w, ground).mass == 0.0f && bmf_phys_body_shape_count(w, ground) == 3, __FILE__, __LINE__, "static: no mass");
    bmf_phys_joint_desc jd;
    bmf_memset(&jd, 0, sizeof jd);
    jd.type = BMF_PHYS_JOINT_DISTANCE;
    jd.body_a = ground;
    jd.body_b = body;
    jd.length = 2.0f;
    bmf_handle joint = bmf_phys_joint_create(w, &jd);
    bmf_check(t, joint && bmf_phys_joint_valid(w, joint) && bmf_phys_joint_get(w, joint).length == 2.0f, __FILE__, __LINE__, "joint");
    i32 shapes_before = w->shapes.live_count;
    bmf_phys_body_destroy(w, ground);
    bmf_check(t, !bmf_phys_body_valid(w, ground) && !bmf_phys_joint_valid(w, joint) && w->shapes.live_count == shapes_before - 3,
              __FILE__, __LINE__, "body destroy frees its shapes and joints");
    // Capacity: 64 bodies, then 0.
    i32 made = 1;
    while (bmf_phys_body_create(w, &bd)) made++;
    bmf_check_eq_i64(t, made, 64, __FILE__, __LINE__, "max_bodies alive, then 0");
    // A chain that does not fit makes nothing.
    world_test_init(&world_test_a);
    bmf_handle g2 = bmf_phys_body_create(w, &ground_desc);
    static bmf_v2 many[200];
    for (i32 i = 0; i < 200; i++) many[i] = bmf_v2_make((f32)i, 0.0f);
    bmf_check(t, bmf_phys_chain_create(w, g2, many, 200, 0, &sd) == 0 && bmf_phys_body_shape_count(w, g2) == 0, __FILE__, __LINE__, "chain too long: none made");
}

// ---------------------------------------------------------------- physics.world.churn
static void test_phys_world_churn(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    static bmf_handle live[64];
    static i32 live_shapes[64];
    i32 live_count = 0;
    static bmf_handle dead[4096];
    i32 dead_count = 0;
    u32 rng = 0x0B03u;
    b32 consistent = 1;
    for (i32 op = 0; op < 20000; op++) {
        u32 r = decode_test_next(&rng);
        if (live_count < 64 && (r % 3 != 0 || live_count == 0)) {
            bmf_phys_body_desc bd = bmf_phys_body_desc_default();
            bd.type = (bmf_phys_body_type)(r % 3);
            bd.position = bmf_v2_make((f32)(r % 100), (f32)((r >> 8) % 100));
            bmf_handle h = bmf_phys_body_create(w, &bd);
            consistent &= h != 0;
            i32 shapes = (i32)((r >> 16) % 3);
            for (i32 k = 0; k < shapes && w->shapes.live_count < 128; k++) {
                bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
                sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, (f32)k), 0.5f);
                consistent &= bmf_phys_shape_create(w, h, &sd) != 0;
            }
            live_shapes[live_count] = bmf_phys_body_shape_count(w, h);
            live[live_count++] = h;
        } else {
            i32 victim = (i32)((r >> 4) % (u32)live_count);
            bmf_phys_body_destroy(w, live[victim]);
            if (dead_count < 4096) dead[dead_count++] = live[victim];
            live[victim] = live[live_count - 1];
            live_shapes[victim] = live_shapes[live_count - 1];
            live_count--;
        }
        if (op % 97 == 0) {
            i32 shapes = 0;
            consistent &= bmf_phys_body_count(w) == live_count;
            for (i32 i = 0; i < live_count; i++) {
                consistent &= bmf_phys_body_valid(w, live[i]) && bmf_phys_body_shape_count(w, live[i]) == live_shapes[i];
                shapes += live_shapes[i];
            }
            consistent &= w->shapes.live_count == shapes;
            for (i32 i = 0; i < bmf_phys_body_count(w); i++) {   // dense iteration gives exactly the live set
                bmf_handle h = bmf_phys_body_at(w, i);
                b32 found = 0;
                for (i32 k = 0; k < live_count; k++) found |= live[k] == h;
                consistent &= found;
            }
        }
    }
    b32 stale_invalid = 1;
    for (i32 i = 0; i < dead_count; i++) {
        b32 reused = 0;
        for (i32 k = 0; k < live_count; k++) reused |= live[k] == dead[i];
        if (!reused) stale_invalid &= !bmf_phys_body_valid(w, dead[i]);
    }
    bmf_check(t, consistent, __FILE__, __LINE__, "counts, shapes per body and dense iteration match the model");
    bmf_check(t, stale_invalid, __FILE__, __LINE__, "destroyed handles stay invalid");
}

// ---------------------------------------------------------------- physics.world.relocate (acceptance)
// One tick of a scripted game: impulses, forces, a body created or destroyed now and then, a step.
static void world_test_tick(world_test_state* s) {
    bmf_phys_world* w = &s->phys.world;
    u32 rng = 0x9E3779B9u ^ s->tick;
    for (i32 k = 0; k < 3; k++) rng = rng * 1664525u + 1013904223u;
    if (s->tick % 7 == 0 && bmf_phys_body_count(w) < 60) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        bd.position = bmf_v2_make((f32)(rng % 50), 10.0f);
        bd.angular_velocity = (f32)(rng % 7) * 0.5f;
        bd.linear_damping = 0.1f;
        bmf_handle h = bmf_phys_body_create(w, &bd);
        bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
        sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.5f, 0.25f));
        if (h) bmf_phys_shape_create(w, h, &sd);
    }
    if (s->tick % 11 == 0 && bmf_phys_body_count(w) > 0) bmf_phys_body_destroy(w, bmf_phys_body_at(w, (i32)(rng % (u32)bmf_phys_body_count(w))));
    for (i32 i = 0; i < bmf_phys_body_count(w); i++) {
        bmf_handle h = bmf_phys_body_at(w, i);
        if ((rng >> (i % 24)) & 1) bmf_phys_body_apply_force(w, h, bmf_v2_make(3.0f, 12.0f));
        if (i % 5 == 0) bmf_phys_body_apply_impulse(w, h, bmf_v2_make(0.1f, 0.0f), bmf_v2_add(bmf_phys_body_world_center(w, h), bmf_v2_make(0.0f, 0.3f)));
    }
    bmf_phys_step(w, 1.0f / 60.0f);
    s->tick++;
}

static void test_phys_world_relocate(bmf_test* t) {
    world_test_init(&world_test_a);
    for (i32 i = 0; i < 300; i++) world_test_tick(&world_test_a);
    bmf_memcpy(&world_test_b, &world_test_a, sizeof world_test_a);   // the state block at another address
    b32 same = 1;
    for (i32 i = 0; i < 700; i++) {
        world_test_tick(&world_test_a);
        world_test_tick(&world_test_b);
        same &= bmf_hash(&world_test_a, sizeof world_test_a, 0) == bmf_hash(&world_test_b, sizeof world_test_b, 0);
    }
    bmf_check(t, same && bmf_phys_body_count(&world_test_a.phys.world) > 0, __FILE__, __LINE__, "700 ticks after the copy: identical hashes every tick");
    char note[96];
    bmf_fmt_buf(note, (i32)sizeof note, "%i bodies after 1000 ticks, state hash %016lx", bmf_phys_body_count(&world_test_a.phys.world),
                bmf_hash(&world_test_a, sizeof world_test_a, 0));
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.world.integrate
static void test_phys_world_integrate(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_handle falling = bmf_phys_body_create(w, &bd);
    bd.type = BMF_PHYS_BODY_KINEMATIC;
    bd.velocity = bmf_v2_make(2.0f, 0.0f);
    bd.angular_velocity = 1.0f;
    bmf_handle kinematic = bmf_phys_body_create(w, &bd);
    bd.type = BMF_PHYS_BODY_STATIC;
    bmf_handle still = bmf_phys_body_create(w, &bd);
    f32 dt = 1.0f / 60.0f;
    // Semi-implicit Euler over 4 substeps of h = dt / 4, accumulated in the same f32 order.
    f32 v = 0.0f, y = 0.0f, h = dt / 4.0f;
    for (i32 i = 0; i < 120; i++) {
        bmf_phys_step(w, dt);
        for (i32 k = 0; k < 4; k++) {
            v += -10.0f * h;
            y += v * h;
        }
    }
    bmf_check(t, bmf_phys_body_velocity(w, falling).y == v && bmf_phys_body_position(w, falling).y == y, __FILE__, __LINE__, "free fall, bit-exact with the same f32 sums");
    bmf_check(t, bmf_fabsf(y - (-10.0f * h * h * 480.0f * 481.0f / 2.0f)) < 1e-3f, __FILE__, __LINE__, "free fall vs the closed form");
    bmf_v2 kp = bmf_phys_body_position(w, kinematic);
    bmf_check(t, bmf_fabsf(kp.x - 4.0f) < 1e-4f && kp.y == 0.0f && bmf_fabsf(bmf_phys_body_angle(w, kinematic) - 2.0f) < 1e-3f,
              __FILE__, __LINE__, "kinematic: moves 2 m/s for 2 s, turns 2 rad, no gravity");
    bmf_phys_transform kt = bmf_phys_body_transform(w, kinematic);
    bmf_check(t, bmf_fabsf(kt.rotation.c * kt.rotation.c + kt.rotation.s * kt.rotation.s - 1.0f) < 1e-6f, __FILE__, __LINE__, "rotation stays unit length");
    bmf_check(t, bmf_phys_body_position(w, still).y == 0.0f && bmf_phys_body_velocity(w, still).x == 0.0f, __FILE__, __LINE__, "static: never moves");
    // Damping, forces, torque, impulses.
    world_test_init(&world_test_a);
    bd = bmf_phys_body_desc_default();
    bd.gravity_scale = 0.0f;
    bd.velocity = bmf_v2_make(1.0f, 0.0f);
    bd.linear_damping = 2.0f;
    bmf_handle damped = bmf_phys_body_create(w, &bd);
    bmf_phys_step(w, 0.5f);
    f32 damped_v = 1.0f;
    for (i32 k = 0; k < 4; k++) damped_v = damped_v * (1.0f / (1.0f + 0.125f * 2.0f));
    bmf_check(t, bmf_phys_body_velocity(w, damped).x == damped_v, __FILE__, __LINE__, "damping: v / (1 + h c) per substep");
    bmf_phys_body_set_velocity(w, damped, bmf_v2_make(0.0f, 0.0f));
    bmf_phys_body_apply_force(w, damped, bmf_v2_make(4.0f, 0.0f));
    bmf_phys_body_apply_torque(w, damped, 3.0f);
    bmf_phys_body_set_damping(w, damped, 0.0f, 0.0f);
    bmf_phys_step(w, 0.5f);
    bmf_check(t, bmf_phys_body_velocity(w, damped).x == 2.0f && bmf_phys_body_angular_velocity(w, damped) == 1.5f, __FILE__, __LINE__, "force and torque (mass 1, inertia 1)");
    bmf_phys_step(w, 0.5f);
    bmf_check(t, bmf_phys_body_velocity(w, damped).x == 2.0f, __FILE__, __LINE__, "forces last one step");
    bmf_phys_body_apply_impulse(w, damped, bmf_v2_make(0.0f, 1.0f), bmf_v2_add(bmf_phys_body_world_center(w, damped), bmf_v2_make(2.0f, 0.0f)));
    bmf_check(t, bmf_phys_body_velocity(w, damped).y == 1.0f && bmf_phys_body_angular_velocity(w, damped) == 3.5f, __FILE__, __LINE__, "impulse at a point: linear and angular");
}

// ---------------------------------------------------------------- expected crashes
static void test_phys_world_wrong_size_asserts(bmf_test* t) {
    bmf_phys_world_desc d = world_test_desc();
    d.max_shapes = 127;   // the declaration says 128
    bmf_phys_init(&world_test_a.phys.world, sizeof world_test_a.phys, &d);
    bmf_check(t, 0, __FILE__, __LINE__, "bmf_phys_init accepted mismatched capacities");
}

static void test_phys_world_stale_handle_asserts(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_handle h = bmf_phys_body_create(w, &bd);
    bmf_phys_body_destroy(w, h);
    bmf_phys_body_position(w, h);
    bmf_check(t, 0, __FILE__, __LINE__, "a destroyed handle was accepted");
}

// ---------------------------------------------------------------- physics.world.reflect
// A BMF_FIELD_PHYS field gives the protocol read-only paths into the world (1A-30 integration).
static void test_phys_world_reflect(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(1.5f, 2.0f);
    bd.user_data = 9;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    sd.friction = 0.5f;
    bmf_phys_shape_create(w, body, &sd);
    // Dense order differs from slots: a second body (slot 1) moves to dense position 0 when the
    // first (slot 0) is destroyed; the dead slot 0 still holds a different position.
    bmf_handle first = body;
    bd.position = bmf_v2_make(1.5f, 2.0f);
    body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_create(w, body, &sd);
    bmf_phys_body_set_transform(w, first, bmf_v2_make(7.0f, 7.0f), 0.0f);
    bmf_phys_body_destroy(w, first);
    static const bmf_field fields[2] = {
        { "tick_count", BMF_FIELD_U32, 0, 1, 0 },
        { "phys", BMF_FIELD_PHYS, 64, 1, 0 },
    };
    char error[256];
    bmf_check_eq_i64(t, bmf_reflect_check_fields(fields, 2, (i32)sizeof world_test_a, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, "a physics field table is valid");
    bmf_check_eq_i64(t, (i64)((u8*)&world_test_a.phys.world - (u8*)&world_test_a), 64, __FILE__, __LINE__, "the world is at offset 64");
    bmf_reflect r = { fields, 2, (u8*)&world_test_a, (i32)sizeof world_test_a, 0 };
    static const struct { const char* path; const char* expected; } gets[] = {
        { "phys.body_count", "1" }, { "phys.shape_count", "1" }, { "phys.gravity", "[0,-10]" },
        { "phys.body[0].position", "[1.5,2]" }, { "phys.body[0].type", "\"dynamic\"" }, { "phys.body[0].user_data", "9" },
        { "phys.body[*].position", "[[1.5,2]]" }, { "phys.shape[0].friction", "0.5" }, { "phys.shape[0].aabb", "[1,1.5,2,2.5]" },
        { "phys.shape[0].type", "\"circle\"" },
    };
    for (i32 i = 0; i < (i32)(sizeof gets / sizeof gets[0]); i++) {
        char out[512], detail[256];
        bmf_json_writer j;
        bmf_json_init(&j, out, (i32)sizeof out);
        bmf_reflect_status status = bmf_reflect_get(&r, bmf_str_from_cstr(gets[i].path), &j, detail, (i32)sizeof detail);
        char message[700];
        bmf_fmt_buf(message, (i32)sizeof message, "get %s: %s (expected %s)", gets[i].path, status == BMF_REFLECT_OK ? out : detail, gets[i].expected);
        bmf_check(t, status == BMF_REFLECT_OK && bmf_cstr_eq(out, gets[i].expected), __FILE__, __LINE__, message);
    }
    static const struct { const char* path; bmf_reflect_status expected; } errors[] = {
        { "phys.body[1].position", BMF_REFLECT_INDEX_OUT_OF_RANGE }, { "phys.body[0].speed", BMF_REFLECT_UNKNOWN_PATH },
        { "phys.bodies", BMF_REFLECT_UNKNOWN_PATH }, { "phys.body[x]", BMF_REFLECT_BAD_PATH },
    };
    for (i32 i = 0; i < (i32)(sizeof errors / sizeof errors[0]); i++) {
        char out[256], detail[256];
        bmf_json_writer j;
        bmf_json_init(&j, out, (i32)sizeof out);
        bmf_check_eq_i64(t, bmf_reflect_get(&r, bmf_str_from_cstr(errors[i].path), &j, detail, (i32)sizeof detail), errors[i].expected, __FILE__, __LINE__, errors[i].path);
    }
    char detail[256];
    bmf_str value = bmf_str_from_cstr("1");
    bmf_check_eq_i64(t, bmf_reflect_set(&r, bmf_str_from_cstr("phys.body[0].angle"), &value, 1, detail, (i32)sizeof detail), BMF_REFLECT_READ_ONLY,
                     __FILE__, __LINE__, "physics paths are read-only");
    char out[4096];
    bmf_json_writer j;
    bmf_json_init(&j, out, (i32)sizeof out);
    bmf_reflect_dump(&r, bmf_str_from_cstr("phys"), &j);
    bmf_check(t, bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr("\"phys\":{\"body_count\":1,\"shape_count\":1,\"joint_count\":0,"), 0) >= 0 &&
                 bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr("\"position\":[1.5,2]"), 0) >= 0, __FILE__, __LINE__, out);
    // Joints: world anchors, their gap, the angle from the creation pose (a mouse joint's anchor_a
    // is its target).
    bmf_phys_body_desc anchor_desc = bmf_phys_body_desc_default();
    anchor_desc.type = BMF_PHYS_BODY_STATIC;
    anchor_desc.position = bmf_v2_make(1.5f, 3.0f);
    bmf_handle anchor = bmf_phys_body_create(w, &anchor_desc);
    bmf_phys_joint_desc mouse = { .type = BMF_PHYS_JOINT_MOUSE, .body_b = body, .target = { 3.0f, 4.0f }, .max_force = 10.0f, .user_data = 5 };
    bmf_phys_joint_create(w, &mouse);
    bmf_phys_joint_desc pin = { .type = BMF_PHYS_JOINT_REVOLUTE, .body_a = anchor, .body_b = body, .local_anchor_a = { 0.0f, -0.5f }, .local_anchor_b = { 0.0f, 0.5f } };
    bmf_phys_joint_create(w, &pin);
    static const struct { const char* path; const char* expected; } joint_gets[] = {
        { "phys.joint_count", "2" }, { "phys.joint[0].type", "\"mouse\"" }, { "phys.joint[0].anchor_a", "[3,4]" },
        { "phys.joint[0].anchor_b", "[1.5,2]" }, { "phys.joint[0].gap", "2.5" }, { "phys.joint[0].user_data", "5" },
        { "phys.joint[*].type", "[\"mouse\",\"revolute\"]" }, { "phys.joint[1].anchor_a", "[1.5,2.5]" }, { "phys.joint[1].gap", "0" },
        { "phys.joint[1].angle", "0" },
    };
    for (i32 i = 0; i < (i32)(sizeof joint_gets / sizeof joint_gets[0]); i++) {
        char joint_out[512], joint_detail[256];
        bmf_json_writer jw;
        bmf_json_init(&jw, joint_out, (i32)sizeof joint_out);
        bmf_reflect_status status = bmf_reflect_get(&r, bmf_str_from_cstr(joint_gets[i].path), &jw, joint_detail, (i32)sizeof joint_detail);
        char message[700];
        bmf_fmt_buf(message, (i32)sizeof message, "get %s: %s (expected %s)", joint_gets[i].path, status == BMF_REFLECT_OK ? joint_out : joint_detail, joint_gets[i].expected);
        bmf_check(t, status == BMF_REFLECT_OK && bmf_cstr_eq(joint_out, joint_gets[i].expected), __FILE__, __LINE__, message);
    }
    {
        char joint_out[256], joint_detail[256];
        bmf_json_writer jw;
        bmf_json_init(&jw, joint_out, (i32)sizeof joint_out);
        bmf_check_eq_i64(t, bmf_reflect_get(&r, bmf_str_from_cstr("phys.joint[2]"), &jw, joint_detail, (i32)sizeof joint_detail), BMF_REFLECT_INDEX_OUT_OF_RANGE,
                         __FILE__, __LINE__, "phys.joint[2]");
        bmf_check_eq_i64(t, bmf_reflect_get(&r, bmf_str_from_cstr("phys.joint[0].length"), &jw, joint_detail, (i32)sizeof joint_detail), BMF_REFLECT_UNKNOWN_PATH,
                         __FILE__, __LINE__, "phys.joint[0].length");
    }
    // A NaN in the world is found and named.
    char path[96];
    bmf_check(t, !bmf_reflect_find_nonfinite(&r, path, (i32)sizeof path), __FILE__, __LINE__, "no NaN yet");
    i32 slot = bmf_pool_index(&w->bodies, phys_body_slots(w), body);
    phys_velocities(w)[slot].y = bmf_f32_from_bits(0x7FC00000u);
    bmf_check(t, bmf_reflect_find_nonfinite(&r, path, (i32)sizeof path) && bmf_cstr_eq(path, "phys.body[0].velocity"), __FILE__, __LINE__, path);
    // A physics field must have count 1.
    static const bmf_field bad[1] = { { "phys", BMF_FIELD_PHYS, 64, 2, 0 } };
    bmf_check_eq_i64(t, bmf_reflect_check_fields(bad, 1, (i32)sizeof world_test_a, error, (i32)sizeof error), BMF_ERR_INVALID, __FILE__, __LINE__, "count 2 refused");
}
