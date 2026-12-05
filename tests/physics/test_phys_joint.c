// test_phys_joint.c: joints in the solver (task 1B-07) on the plan's scenarios: pendulum periods
// within 1 % (revolute and distance), a chain of 20 links stays together, a ragdoll respects its
// limits and comes to rest, a motor reaches its speed (and is torque limited), distance springs,
// ropes and rods, welds, mouse joints. Uses tests/physics/test_phys_world.c's helpers.

typedef struct joint_test_state {
    BMF_PHYS_DECL(64, 64, 64, 512) phys;
} joint_test_state;
static joint_test_state joint_test_world;

static bmf_phys_world* joint_test_init(void) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 64;
    d.max_shapes = 64;
    d.max_joints = 64;
    d.max_contacts = 512;
    bmf_phys_init(&joint_test_world.phys.world, sizeof joint_test_world.phys, &d);
    return &joint_test_world.phys.world;
}

static bmf_handle joint_test_body(bmf_phys_world* w, bmf_phys_body_type type, bmf_v2 position, bmf_phys_geometry geometry) {
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = type;
    bd.position = position;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = geometry;
    bmf_phys_shape_create(w, body, &sd);
    return body;
}

static bmf_phys_geometry joint_test_box(f32 half_width, f32 half_height) { return bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(half_width, half_height)); }
static bmf_phys_geometry joint_test_disc(f32 radius) { return bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), radius); }

// A joint of `type` between a and b anchored at the world point `at` (bodies at angle 0 when created).
static bmf_phys_joint_desc joint_test_desc(bmf_phys_world* w, bmf_phys_joint_type type, bmf_handle a, bmf_handle b, bmf_v2 at) {
    bmf_phys_joint_desc d;
    bmf_memset(&d, 0, sizeof d);
    d.type = type;
    d.body_a = a;
    d.body_b = b;
    if (a) d.local_anchor_a = bmf_v2_sub(at, bmf_phys_body_position(w, a));
    d.local_anchor_b = bmf_v2_sub(at, bmf_phys_body_position(w, b));
    return d;
}

// Distance between the joint's two world anchors.
static f32 joint_test_gap(const bmf_phys_world* w, bmf_handle joint) {
    bmf_phys_joint_desc d = bmf_phys_joint_get(w, joint);
    bmf_v2 pa = bmf_phys_transform_point(bmf_phys_body_transform(w, d.body_a), d.local_anchor_a);
    bmf_v2 pb = bmf_phys_transform_point(bmf_phys_body_transform(w, d.body_b), d.local_anchor_b);
    return bmf_v2_length(bmf_v2_sub(pb, pa));
}

static f32 joint_test_wrap(f32 angle) {
    if (angle > BMF_PI) angle -= 2.0f * BMF_PI;
    if (angle < -BMF_PI) angle += 2.0f * BMF_PI;
    return angle;
}

// ---------------------------------------------------------------- physics.joint.pendulum
// Period of a pendulum of length L released at `amplitude` rad, from 10 upward zero crossings of
// x (linear interpolation in time). Expected: the physical pendulum (revolute on a disc of radius
// 0.05, I about the pivot = I_cm + m L^2) or the simple one (distance joint at the disc's center:
// the disc turns freely), with the finite-amplitude series 1 + a^2/16 + 11 a^4/3072. Mode 2 is
// the revolute pendulum built with the body's origin at the pivot and the disc L below it (the
// anchor is not the center of mass).
static f32 joint_test_period(i32 mode, f32 length, f32 amplitude, f32* expected) {
    b32 distance = mode == 1;
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc pivot_desc = bmf_phys_body_desc_default();
    pivot_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle pivot = bmf_phys_body_create(w, &pivot_desc);
    bmf_v2 start = bmf_v2_make(length * bmf_sinf(amplitude), -length * bmf_cosf(amplitude));
    bmf_handle bob = 0;
    if (mode == 2) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        bd.angle = amplitude;
        bob = bmf_phys_body_create(w, &bd);
        bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
        sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, -length), 0.05f);
        bmf_phys_shape_create(w, bob, &sd);
    } else {
        bob = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, start, joint_test_disc(0.05f));
    }
    bmf_phys_joint_desc d = joint_test_desc(w, distance ? BMF_PHYS_JOINT_DISTANCE : BMF_PHYS_JOINT_REVOLUTE, pivot, bob, bmf_v2_make(0.0f, 0.0f));
    if (distance) {
        d.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
        d.length = length;
    }
    bmf_phys_joint_create(w, &d);
    bmf_phys_mass_data mass = bmf_phys_body_mass(w, bob);
    f32 base = distance ? 2.0f * BMF_PI * bmf_sqrtf(length / 10.0f)
                        : 2.0f * BMF_PI * bmf_sqrtf((mass.rotational_inertia + mass.mass * length * length) / (mass.mass * 10.0f * length));
    *expected = base * (1.0f + amplitude * amplitude / 16.0f + 11.0f * amplitude * amplitude * amplitude * amplitude / 3072.0f);
    f32 dt = 1.0f / 60.0f, previous_x = start.x, first = 0.0f, last = 0.0f;
    i32 crossings = 0;
    for (i32 tick = 0; tick < 6000 && crossings < 11; tick++) {
        bmf_phys_step(w, dt);
        f32 x = bmf_phys_body_world_center(w, bob).x;
        if (previous_x < 0.0f && x >= 0.0f) {
            f32 t = ((f32)tick + (-previous_x) / (x - previous_x)) * dt;
            if (crossings == 0) first = t;
            last = t;
            crossings++;
        }
        previous_x = x;
    }
    return crossings == 11 ? (last - first) / 10.0f : 0.0f;
}

static void test_phys_joint_pendulum(bmf_test* t) {
    f32 expected_revolute = 0.0f, expected_distance = 0.0f, expected_offset = 0.0f;
    f32 revolute = joint_test_period(0, 2.0f, 0.3f, &expected_revolute);
    f32 distance = joint_test_period(1, 1.0f, 0.5f, &expected_distance);
    f32 offset = joint_test_period(2, 1.5f, 0.4f, &expected_offset);
    f32 error_revolute = bmf_fabsf(revolute - expected_revolute) / expected_revolute;
    f32 error_distance = bmf_fabsf(distance - expected_distance) / expected_distance;
    f32 error_offset = bmf_fabsf(offset - expected_offset) / expected_offset;
    char note[300];
    bmf_fmt_buf(note, (i32)sizeof note, "revolute L 2 m, 0.3 rad: %f s vs %f s (%f %%); distance L 1 m, 0.5 rad: %f s vs %f s (%f %%); "
                "revolute at the body origin, L 1.5 m, 0.4 rad: %f s vs %f s (%f %%)",
                (f64)revolute, (f64)expected_revolute, (f64)(error_revolute * 100.0f), (f64)distance, (f64)expected_distance, (f64)(error_distance * 100.0f),
                (f64)offset, (f64)expected_offset, (f64)(error_offset * 100.0f));
    bmf_check(t, error_revolute < 0.01f && error_distance < 0.01f && error_offset < 0.01f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.chain
// 20 links of 0.5 x 0.125 m (and a disc of 5 links' mass at the end) released horizontally from a
// static anchor: the anchors stay within 5 cm (10 % of a link; the joints are soft at the world's
// 60 Hz, and the top joint carries the whole chain at 14 m/s) during the whole swing, and the
// energy never grows by more than 1 %.
static f32 joint_test_energy(const bmf_phys_world* w) {
    f32 energy = 0.0f;
    for (i32 i = 0; i < bmf_phys_body_count(w); i++) {
        bmf_handle b = bmf_phys_body_at(w, i);
        if (bmf_phys_body_type_of(w, b) != BMF_PHYS_BODY_DYNAMIC) continue;
        bmf_phys_mass_data m = bmf_phys_body_mass(w, b);
        bmf_v2 v = bmf_phys_body_velocity(w, b);
        f32 omega = bmf_phys_body_angular_velocity(w, b);
        energy += 0.5f * m.mass * bmf_v2_dot(v, v) + 0.5f * m.rotational_inertia * omega * omega + m.mass * 10.0f * bmf_phys_body_world_center(w, b).y;
    }
    return energy;
}

static void test_phys_joint_chain(bmf_test* t) {
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    ground_desc.position = bmf_v2_make(0.0f, 20.0f);
    bmf_handle previous = bmf_phys_body_create(w, &ground_desc);
    bmf_handle joints[21];
    for (i32 i = 0; i < 21; i++) {
        bmf_handle link = i < 20 ? joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.25f + 0.5f * (f32)i, 20.0f), joint_test_box(0.25f, 0.0625f))
                                 : joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(10.25f, 20.0f), joint_test_disc(0.25f));
        if (i == 20) {   // the end weight: 5 links of mass
            bmf_phys_mass_data m = bmf_phys_body_mass(w, link);
            f32 scale = 5.0f * 0.0625f / m.mass;
            m.mass *= scale;
            m.rotational_inertia *= scale;
            bmf_phys_body_set_mass(w, link, m);
        }
        bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, previous, link, bmf_v2_make(0.5f * (f32)i, 20.0f));
        joints[i] = bmf_phys_joint_create(w, &d);
        previous = link;
    }
    f32 worst_gap = 0.0f, energy_start = joint_test_energy(w), energy_middle = 0.0f, energy_rise = 0.0f;
    i32 nonfinite = 0;
    for (i32 tick = 0; tick < 600; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        for (i32 i = 0; i < 21; i++) worst_gap = bmf_fmaxf(worst_gap, joint_test_gap(w, joints[i]));
        f32 energy = joint_test_energy(w);
        nonfinite += !(energy == energy);
        if (tick == 299) energy_middle = energy;
        if (tick >= 299) energy_rise = bmf_fmaxf(energy_rise, energy - energy_middle);
    }
    f32 energy_end = joint_test_energy(w);
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "20 links + end weight, 10 s: worst anchor gap %f m; energy %f J at the start, %f at 5 s, %f at 10 s (largest rise after 5 s %f)",
                (f64)worst_gap, (f64)energy_start, (f64)energy_middle, (f64)energy_end, (f64)energy_rise);
    bmf_check(t, nonfinite == 0 && worst_gap < 0.05f && energy_middle <= energy_start && energy_rise <= 0.01f * bmf_fabsf(energy_middle),
              __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.ragdoll
// A ragdoll of 10 bodies and 9 revolute joints with limits, thrown tumbling onto the ground: no
// limit is exceeded by more than 0.1 rad (limits are soft once crossed; the impacts overshoot),
// the anchors stay within 5 cm, it comes to rest above the ground, and two runs give the same state.
typedef struct joint_test_ragdoll_result { f32 worst_limit, worst_gap, fastest, lowest; u64 hash; } joint_test_ragdoll_result;

static joint_test_ragdoll_result joint_test_ragdoll(void) {
    bmf_phys_world* w = joint_test_init();
    joint_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), joint_test_box(20.0f, 1.0f));
    struct { bmf_v2 center; f32 half_width, half_height; } parts[10] = {
        { { 0.0f, 4.0f }, 0.2f, 0.4f },      // 0 torso
        { { 0.0f, 4.62f }, 0.2f, 0.0f },     // 1 head (disc)
        { { -0.32f, 4.15f }, 0.08f, 0.22f }, // 2 left upper arm
        { { -0.32f, 3.70f }, 0.07f, 0.22f }, // 3 left lower arm
        { { 0.32f, 4.15f }, 0.08f, 0.22f },  // 4 right upper arm
        { { 0.32f, 3.70f }, 0.07f, 0.22f },  // 5 right lower arm
        { { -0.1f, 3.35f }, 0.09f, 0.24f },  // 6 left upper leg
        { { -0.1f, 2.86f }, 0.08f, 0.24f },  // 7 left lower leg
        { { 0.1f, 3.35f }, 0.09f, 0.24f },   // 8 right upper leg
        { { 0.1f, 2.86f }, 0.08f, 0.24f },   // 9 right lower leg
    };
    struct { i32 a, b; bmf_v2 at; f32 lower, upper; } links[9] = {
        { 0, 1, { 0.0f, 4.42f }, -0.6f, 0.6f },     // neck
        { 0, 2, { -0.32f, 4.37f }, -2.5f, 1.0f },   // shoulders
        { 2, 3, { -0.32f, 3.93f }, 0.0f, 2.4f },    // elbows
        { 0, 4, { 0.32f, 4.37f }, -1.0f, 2.5f },
        { 4, 5, { 0.32f, 3.93f }, -2.4f, 0.0f },
        { 0, 6, { -0.1f, 3.6f }, -1.6f, 0.4f },     // hips
        { 6, 7, { -0.1f, 3.11f }, 0.0f, 2.2f },     // knees
        { 0, 8, { 0.1f, 3.6f }, -1.6f, 0.4f },
        { 8, 9, { 0.1f, 3.11f }, 0.0f, 2.2f },
    };
    bmf_handle bodies[10], joints[9];
    for (i32 i = 0; i < 10; i++)
        bodies[i] = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, parts[i].center,
                                    i == 1 ? joint_test_disc(parts[i].half_width) : joint_test_box(parts[i].half_width, parts[i].half_height));
    for (i32 i = 0; i < 9; i++) {
        bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, bodies[links[i].a], bodies[links[i].b], links[i].at);
        d.enable_limit = 1;
        d.lower_angle = links[i].lower;
        d.upper_angle = links[i].upper;
        joints[i] = bmf_phys_joint_create(w, &d);
    }
    bmf_phys_body_set_velocity(w, bodies[0], bmf_v2_make(3.0f, 2.0f));
    bmf_phys_body_set_angular_velocity(w, bodies[0], 4.0f);
    joint_test_ragdoll_result r = { 0 };
    for (i32 tick = 0; tick < 360; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        for (i32 i = 0; i < 9; i++) {
            f32 angle = joint_test_wrap(bmf_phys_body_angle(w, bodies[links[i].b]) - bmf_phys_body_angle(w, bodies[links[i].a]));
            r.worst_limit = bmf_fmaxf(r.worst_limit, bmf_fmaxf(links[i].lower - angle, angle - links[i].upper));
            r.worst_gap = bmf_fmaxf(r.worst_gap, joint_test_gap(w, joints[i]));
        }
    }
    r.lowest = 100.0f;
    for (i32 i = 0; i < 10; i++) {
        r.fastest = bmf_fmaxf(r.fastest, bmf_v2_length(bmf_phys_body_velocity(w, bodies[i])));
        r.lowest = bmf_fminf(r.lowest, bmf_phys_body_world_center(w, bodies[i]).y);
    }
    r.hash = bmf_hash(&joint_test_world, sizeof joint_test_world, 0);
    return r;
}

static void test_phys_joint_ragdoll(bmf_test* t) {
    joint_test_ragdoll_result first = joint_test_ragdoll();
    joint_test_ragdoll_result second = joint_test_ragdoll();
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "6 s: worst limit excess %f rad, worst anchor gap %f m, fastest part %f m/s at the end, lowest center %f m, hash %016lx",
                (f64)first.worst_limit, (f64)first.worst_gap, (f64)first.fastest, (f64)first.lowest, first.hash);
    bmf_check(t, first.worst_limit < 0.1f && first.worst_gap < 0.05f && first.fastest < 0.05f && first.lowest > 0.0f, __FILE__, __LINE__, note);
    bmf_check(t, first.hash == second.hash, __FILE__, __LINE__, "two runs, same state");

    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.motor
// A disc on a revolute joint at its center: a strong motor reaches 5 rad/s within 1 %; a weak one
// (0.5 N m) accelerates at torque / inertia until then.
static f32 joint_test_motor(f32 torque, i32 ticks, f32* inertia) {
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_handle wheel = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), joint_test_disc(0.5f));
    bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, ground, wheel, bmf_v2_make(0.0f, 0.0f));
    d.enable_motor = 1;
    d.motor_speed = 5.0f;
    d.max_motor_torque = torque;
    bmf_phys_joint_create(w, &d);
    *inertia = bmf_phys_body_mass(w, wheel).rotational_inertia;
    for (i32 tick = 0; tick < ticks; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return bmf_phys_body_angular_velocity(w, wheel);
}

static void test_phys_joint_motor(bmf_test* t) {
    f32 inertia = 0.0f;
    f32 strong = joint_test_motor(1000.0f, 60, &inertia);
    f32 weak = joint_test_motor(0.5f, 30, &inertia);
    f32 expected_weak = 0.5f * 0.5f / inertia;
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "strong: %f rad/s after 1 s (target 5); 0.5 N m: %f rad/s after 0.5 s, expected %f (inertia %f)",
                (f64)strong, (f64)weak, (f64)expected_weak, (f64)inertia);
    bmf_check(t, bmf_fabsf(strong - 5.0f) < 0.05f && bmf_fabsf(weak - expected_weak) < 0.01f * expected_weak, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.distance
// A spring of 2 Hz on a disc hanging from a static anchor oscillates with a period of 0.5 s (the
// axial mass is the disc's); a rope (limits 0..2 m, hertz 0) lets the disc fall freely until it
// is taut and then holds it at 2 m; a rod (hertz 0, no limits) keeps 1 m.
static void test_phys_joint_distance(bmf_test* t) {
    f32 dt = 1.0f / 60.0f;
    // Spring.
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc anchor_desc = bmf_phys_body_desc_default();
    anchor_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle anchor = bmf_phys_body_create(w, &anchor_desc);
    bmf_handle disc = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, -2.0f), joint_test_disc(0.1f));
    bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_DISTANCE, anchor, disc, bmf_v2_make(0.0f, 0.0f));
    d.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
    d.length = 1.5f;
    d.hertz = 2.0f;
    bmf_phys_joint_create(w, &d);
    f32 previous_vy = 0.0f, first = 0.0f, last = 0.0f;
    i32 bottoms = 0;
    for (i32 tick = 0; tick < 600 && bottoms < 6; tick++) {
        bmf_phys_step(w, dt);
        f32 vy = bmf_phys_body_velocity(w, disc).y;
        if (previous_vy < 0.0f && vy >= 0.0f) {   // lowest point
            f32 time = ((f32)tick + (-previous_vy) / (vy - previous_vy)) * dt;
            if (bottoms == 0) first = time;
            last = time;
            bottoms++;
        }
        previous_vy = vy;
    }
    f32 period = bottoms == 6 ? (last - first) / 5.0f : 0.0f;
    // Rope.
    w = joint_test_init();
    anchor = bmf_phys_body_create(w, &anchor_desc);
    disc = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(1.0f, 0.0f), joint_test_disc(0.1f));
    d = joint_test_desc(w, BMF_PHYS_JOINT_DISTANCE, anchor, disc, bmf_v2_make(0.0f, 0.0f));
    d.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
    d.length = 1.0f;
    d.enable_limit = 1;
    d.min_length = 0.0f;
    d.max_length = 2.0f;
    bmf_phys_joint_create(w, &d);
    f32 free_y = 0.0f, rope_longest = 0.0f;
    for (i32 tick = 0; tick < 240; tick++) {
        bmf_phys_step(w, dt);
        if (tick == 17) free_y = bmf_phys_body_position(w, disc).y;
        rope_longest = bmf_fmaxf(rope_longest, bmf_v2_length(bmf_phys_body_position(w, disc)));
    }
    f32 rope_end = bmf_v2_length(bmf_phys_body_position(w, disc));
    // Rod.
    w = joint_test_init();
    anchor = bmf_phys_body_create(w, &anchor_desc);
    disc = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(1.0f, 0.0f), joint_test_disc(0.1f));
    d = joint_test_desc(w, BMF_PHYS_JOINT_DISTANCE, anchor, disc, bmf_v2_make(0.0f, 0.0f));
    d.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
    d.length = 1.0f;
    bmf_phys_joint_create(w, &d);
    f32 rod_error = 0.0f;
    for (i32 tick = 0; tick < 240; tick++) {
        bmf_phys_step(w, dt);
        rod_error = bmf_fmaxf(rod_error, bmf_fabsf(bmf_v2_length(bmf_phys_body_position(w, disc)) - 1.0f));
    }
    // Free fall over 18 ticks of 4 substeps (semi-implicit Euler): y = -g h^2 n (n + 1) / 2.
    f32 h = dt / 4.0f;
    f32 expected_free_y = -10.0f * h * h * 72.0f * 73.0f / 2.0f;
    char note[260];
    bmf_fmt_buf(note, (i32)sizeof note, "spring 2 Hz: period %f s (0.5); rope: y %f after 0.3 s (free fall %f), longest %f m, %f m after 4 s; rod: worst length error %f m",
                (f64)period, (f64)free_y, (f64)expected_free_y, (f64)rope_longest, (f64)rope_end, (f64)rod_error);
    bmf_check(t, bmf_fabsf(period - 0.5f) < 0.005f, __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(free_y - expected_free_y) < 1e-4f && rope_longest < 2.02f && bmf_fabsf(rope_end - 2.0f) < 0.005f, __FILE__, __LINE__, note);
    bmf_check(t, rod_error < 0.01f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.weld
// A cantilever of 5 boxes (1 x 0.2 m) welded to a wall and to each other: rigid welds (the world's
// 60 Hz joint stiffness) hold the tip within 3 % of the length after 3 s; soft welds (2 Hz) sag more.
static f32 joint_test_cantilever(f32 hertz) {
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc wall_desc = bmf_phys_body_desc_default();
    wall_desc.type = BMF_PHYS_BODY_STATIC;
    wall_desc.position = bmf_v2_make(0.0f, 5.0f);
    bmf_handle previous = bmf_phys_body_create(w, &wall_desc);
    bmf_handle tip = 0;
    for (i32 i = 0; i < 5; i++) {
        tip = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.5f + (f32)i, 5.0f), joint_test_box(0.5f, 0.1f));
        bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_WELD, previous, tip, bmf_v2_make((f32)i, 5.0f));
        d.hertz = hertz;
        d.damping_ratio = 1.0f;
        bmf_phys_joint_create(w, &d);
        previous = tip;
    }
    for (i32 tick = 0; tick < 180; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return 5.0f - bmf_phys_body_position(w, tip).y;
}

static void test_phys_joint_weld(bmf_test* t) {
    f32 rigid = joint_test_cantilever(0.0f);
    f32 soft = joint_test_cantilever(2.0f);
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "tip of a 5 m cantilever after 3 s: rigid welds sag %f m, 2 Hz welds %f m", (f64)rigid, (f64)soft);
    bmf_check(t, rigid >= 0.0f && rigid < 0.15f && soft > rigid, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.mouse
// A box pulled to a target by a 5 Hz mouse joint ends within 2 cm of it (gravity pulls it below
// by g / omega^2 = 1 cm); with max_force below its weight it cannot hold and falls.
static bmf_v2 joint_test_mouse(f32 force_per_weight) {
    bmf_phys_world* w = joint_test_init();
    bmf_handle box = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), joint_test_box(0.5f, 0.25f));
    bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_MOUSE, 0, box, bmf_v2_make(0.0f, 0.0f));
    d.target = bmf_v2_make(2.0f, 3.0f);
    d.hertz = 5.0f;
    d.damping_ratio = 0.7f;
    d.max_force = force_per_weight * bmf_phys_body_mass(w, box).mass * 10.0f;
    bmf_phys_joint_create(w, &d);
    for (i32 tick = 0; tick < 180; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return bmf_phys_body_position(w, box);
}

static void test_phys_joint_mouse(bmf_test* t) {
    bmf_v2 strong = joint_test_mouse(100.0f);
    bmf_v2 weak = joint_test_mouse(0.5f);
    f32 miss = bmf_v2_length(bmf_v2_sub(strong, bmf_v2_make(2.0f, 3.0f)));
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "strong: (%f, %f) after 3 s, %f m from the target (2, 3); half its weight: (%f, %f)",
                (f64)strong.x, (f64)strong.y, (f64)miss, (f64)weak.x, (f64)weak.y);
    bmf_check(t, miss < 0.02f && weak.y < -5.0f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.angular_spring
// A box on a revolute or weld joint at its center with a 2 Hz spring (no damping), created at
// 0.7 rad and spun at 1 rad/s: it oscillates about 0.7 rad (the creation angle) with a period of
// 0.5 s (the axial mass is the box's inertia); created at 3.1 rad it swings across +-pi the same
// way. Then a mouse joint at a spinning box's center:
// its spin damping (0.5 Hz, ratio 0.1) slows the spin.
static void joint_test_angular_spring(bmf_phys_joint_type type, f32 start_angle, f32* period, f32* middle) {
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.angle = start_angle;
    bmf_handle box = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = joint_test_box(0.5f, 0.25f);
    bmf_phys_shape_create(w, box, &sd);
    bmf_phys_joint_desc d = joint_test_desc(w, type, ground, box, bmf_v2_make(0.0f, 0.0f));
    d.hertz = 2.0f;
    bmf_phys_joint_create(w, &d);
    bmf_phys_body_set_angular_velocity(w, box, 1.0f);
    f32 dt = 1.0f / 60.0f, previous = 1.0f, first = 0.0f, last = 0.0f, lowest = 10.0f, highest = -10.0f;
    i32 crossings = 0;
    for (i32 tick = 0; tick < 300 && crossings < 6; tick++) {
        bmf_phys_step(w, dt);
        f32 omega = bmf_phys_body_angular_velocity(w, box);
        f32 angle = bmf_phys_body_angle(w, box);
        lowest = bmf_fminf(lowest, angle);
        highest = bmf_fmaxf(highest, angle);
        if (previous < 0.0f && omega >= 0.0f) {
            f32 time = ((f32)tick + (-previous) / (omega - previous)) * dt;
            if (crossings == 0) first = time;
            last = time;
            crossings++;
        }
        previous = omega;
    }
    *period = crossings == 6 ? (last - first) / 5.0f : 0.0f;
    *middle = 0.5f * (lowest + highest);
}

static void test_phys_joint_angular_spring(bmf_test* t) {
    f32 revolute_period = 0.0f, revolute_middle = 0.0f, weld_period = 0.0f, weld_middle = 0.0f;
    f32 wrapped_period = 0.0f, wrapped_middle = 0.0f;
    joint_test_angular_spring(BMF_PHYS_JOINT_REVOLUTE, 0.7f, &revolute_period, &revolute_middle);
    joint_test_angular_spring(BMF_PHYS_JOINT_WELD, 0.7f, &weld_period, &weld_middle);
    joint_test_angular_spring(BMF_PHYS_JOINT_REVOLUTE, 3.1f, &wrapped_period, &wrapped_middle);   // swings across +-pi
    bmf_phys_world* w = joint_test_init();
    bmf_handle box = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), joint_test_box(0.5f, 0.25f));
    bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_MOUSE, 0, box, bmf_v2_make(0.0f, 0.0f));
    d.max_force = 1000.0f;
    bmf_phys_joint_create(w, &d);
    bmf_phys_body_set_angular_velocity(w, box, 10.0f);
    for (i32 tick = 0; tick < 120; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 spin = bmf_phys_body_angular_velocity(w, box);
    char note[260];
    bmf_fmt_buf(note, (i32)sizeof note, "2 Hz: revolute period %f s about %f rad, weld period %f s about %f rad (0.5 s about 0.7), across pi %f s; mouse: spin 10 -> %f rad/s after 2 s",
                (f64)revolute_period, (f64)revolute_middle, (f64)weld_period, (f64)weld_middle, (f64)wrapped_period, (f64)spin);
    bmf_check(t, bmf_fabsf(revolute_period - 0.5f) < 0.005f && bmf_fabsf(weld_period - 0.5f) < 0.005f && bmf_fabsf(wrapped_period - 0.5f) < 0.005f,
              __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(revolute_middle - 0.7f) < 0.01f && bmf_fabsf(weld_middle - 0.7f) < 0.01f, __FILE__, __LINE__, note);
    bmf_check(t, spin > 0.0f && spin < 9.0f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.joint.world_anchors
// (2-06) bmf_phys_joint_world_anchors equals the bodies' transforms applied to the local anchors
// while a rope and a revolute pendulum swing (a mouse joint without body_a: its target), and
// bmf_phys_overlap_joints picks the joint whose link passes near a point: nearest first, the
// total count past the capacity, nothing beyond the radius, and a destroyed (cut) joint is gone.
static void test_phys_joint_world_anchors(bmf_test* t) {
    bmf_phys_world* w = joint_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    ground_desc.position = bmf_v2_make(0.0f, 10.0f);
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_handle crate = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(3.0f, 6.0f), joint_test_box(0.5f, 0.5f));
    bmf_handle bob = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-8.0f, 10.0f), joint_test_disc(0.3f));
    bmf_handle puck = joint_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(20.0f, 0.0f), joint_test_disc(0.3f));
    bmf_phys_joint_desc rope = joint_test_desc(w, BMF_PHYS_JOINT_DISTANCE, ground, crate, bmf_v2_make(0.0f, 10.0f));
    rope.local_anchor_b = bmf_v2_make(0.0f, 0.5f);   // the crate's top
    rope.length = 5.0f;
    rope.enable_limit = 1;
    rope.max_length = 5.0f;
    bmf_handle rope_joint = bmf_phys_joint_create(w, &rope);
    bmf_phys_joint_desc swing = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, ground, bob, bmf_v2_make(-5.0f, 10.0f));
    bmf_handle pendulum = bmf_phys_joint_create(w, &swing);
    bmf_phys_joint_desc drag = joint_test_desc(w, BMF_PHYS_JOINT_MOUSE, 0, puck, bmf_v2_make(20.0f, 0.0f));
    drag.target = bmf_v2_make(21.0f, 1.0f);
    drag.max_force = 50.0f;
    drag.hertz = 5.0f;
    drag.damping_ratio = 0.7f;
    bmf_handle mouse = bmf_phys_joint_create(w, &drag);
    f32 worst = 0.0f;
    for (i32 tick = 0; tick < 90; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        bmf_handle joints[3] = { rope_joint, pendulum, mouse };
        for (i32 k = 0; k < 3; k++) {
            bmf_phys_joint_desc d = bmf_phys_joint_get(w, joints[k]);
            bmf_v2 a, b;
            bmf_phys_joint_world_anchors(w, joints[k], &a, &b);
            bmf_v2 ea = d.body_a ? bmf_phys_transform_point(bmf_phys_body_transform(w, d.body_a), d.local_anchor_a) : d.target;
            bmf_v2 eb = bmf_phys_transform_point(bmf_phys_body_transform(w, d.body_b), d.local_anchor_b);
            worst = bmf_fmaxf(worst, bmf_fmaxf(bmf_v2_length(bmf_v2_sub(a, ea)), bmf_v2_length(bmf_v2_sub(b, eb))));
        }
    }
    // Picking: the rope's middle, a point far away, then near the rope's top anchor (0, 10): the
    // pendulum's link (pivot (-5, 10), 3 m, swinging left of x = -2) is 2.1..5.1 m away, second.
    bmf_v2 ra, rb;
    bmf_phys_joint_world_anchors(w, rope_joint, &ra, &rb);
    bmf_v2 rope_middle = bmf_v2_scale(bmf_v2_add(ra, rb), 0.5f);
    bmf_handle hits[4] = { 0, 0, 0, 0 };
    i32 on_rope = bmf_phys_overlap_joints(w, rope_middle, 0.1f, hits, 4);
    bmf_handle rope_hit = hits[0];
    i32 far = bmf_phys_overlap_joints(w, bmf_v2_make(-30.0f, -30.0f), 0.5f, hits, 4);
    bmf_v2 near_rope = bmf_v2_add(ra, bmf_v2_make(0.1f, 0.0f));
    i32 both = bmf_phys_overlap_joints(w, near_rope, 6.0f, hits, 4);
    bmf_handle first = hits[0], second = hits[1];
    bmf_handle one[1] = { 0 };
    i32 truncated = bmf_phys_overlap_joints(w, near_rope, 6.0f, one, 1);
    i32 counted = bmf_phys_overlap_joints(w, near_rope, 6.0f, 0, 0);
    bmf_phys_joint_destroy(w, rope_joint);
    i32 after_cut = bmf_phys_overlap_joints(w, rope_middle, 0.1f, hits, 4);
    char note[400];
    bmf_fmt_buf(note, (i32)sizeof note, "anchors within %f m of the transforms over 90 ticks; rope middle: %i hit(s) (%s); far: %i; "
                "near the rope's top, radius 6: %i (first %s, second %s), capacity 1: %i kept %s, capacity 0: %i; after the cut: %i",
                (f64)worst, on_rope, rope_hit == rope_joint ? "the rope" : "wrong", far, both, first == rope_joint ? "rope" : "other",
                second == pendulum ? "pendulum" : "other", truncated, one[0] == rope_joint ? "the rope" : "wrong", counted, after_cut);
    bmf_check(t, worst == 0.0f, __FILE__, __LINE__, note);
    bmf_check(t, on_rope == 1 && rope_hit == rope_joint && far == 0, __FILE__, __LINE__, note);
    bmf_check(t, both == 2 && first == rope_joint && second == pendulum && truncated == both && one[0] == rope_joint && counted == both, __FILE__, __LINE__, note);
    bmf_check(t, after_cut == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}
