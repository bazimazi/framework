// test_phys_toi.c: continuous collision (task 1B-08): fast bodies do not tunnel through thin walls
// (SPEC §14.1: a ball at 100 m/s at 60 Hz through a 0.1 m wall, 10 000 random angles), spinning
// thin bodies almost never do, bullets are swept against moving bodies too, one-sided chains and
// segments behave, and bodies sliding or rolling on the ground are not frozen.
// Uses tests/physics/test_phys_world.c's helpers.

typedef struct toi_test_state {
    BMF_PHYS_DECL(16, 16, 0, 64) phys;
} toi_test_state;
static toi_test_state toi_test_world;

static bmf_phys_world* toi_test_init(void) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 16;
    d.max_shapes = 16;
    d.max_joints = 0;
    d.max_contacts = 64;
    bmf_phys_init(&toi_test_world.phys.world, sizeof toi_test_world.phys, &d);
    return &toi_test_world.phys.world;
}

// Random shots at a wall 0.1 m thick and 4 m tall (static, or kinematic drifting up at 1 m/s),
// turned by -57..57 degrees (spinning bodies only; balls hit an upright wall). Balls: radius
// 0.05..0.2 m, aimed at a random point of the face (|y| < 1.9) from -75..75 degrees at 100 m/s,
// restitution 0 or 1. Sticks: boxes of 6s x 0.6s for s in 0.05..0.2 m (0.03 m thin at the least),
// spinning at up to 200 rad/s, aimed at |y| < 2.2 from -85..85 degrees at 100..300 m/s, no gravity.
// A body tunnels when its center crosses the wall's middle line within the wall (|y| < 2 at the
// crossing, in the wall's frame). Returns the tunnel count; *worst gets the deepest ball overlap.
static i32 toi_test_shots(i32 trials, b32 sticks, b32 bullet, b32 kinematic, f32* worst) {
    bmf_rng rng;
    bmf_rng_seed(&rng, sticks ? 0xE1u : 0x70157u, sticks ? 3u : 1u);
    i32 tunnels = 0;
    *worst = 0.0f;
    for (i32 trial = 0; trial < trials; trial++) {
        bmf_phys_world* w = toi_test_init();
        bmf_phys_body_desc wall_desc = bmf_phys_body_desc_default();
        wall_desc.type = kinematic ? BMF_PHYS_BODY_KINEMATIC : BMF_PHYS_BODY_STATIC;
        wall_desc.velocity = bmf_v2_make(0.0f, kinematic ? 1.0f : 0.0f);
        wall_desc.angle = sticks ? bmf_rng_range_f32(&rng, -1.0f, 1.0f) : 0.0f;
        bmf_handle wall = bmf_phys_body_create(w, &wall_desc);
        bmf_phys_shape_desc wall_shape = bmf_phys_shape_desc_default();
        wall_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.05f, 2.0f));
        bmf_phys_shape_create(w, wall, &wall_shape);
        bmf_rot wall_rotation = bmf_phys_body_transform(w, wall).rotation;
        f32 size = bmf_rng_range_f32(&rng, 0.05f, 0.2f);
        f32 angle = bmf_rng_range_f32(&rng, sticks ? -85.0f : -75.0f, sticks ? 85.0f : 75.0f) * BMF_PI / 180.0f;
        f32 aim = sticks ? bmf_rng_range_f32(&rng, -2.2f, 2.2f) : bmf_rng_range_f32(&rng, -1.9f, 1.9f);
        f32 distance = bmf_rng_range_f32(&rng, 0.3f, 3.0f);
        f32 speed = sticks ? bmf_rng_range_f32(&rng, 100.0f, 300.0f) : 100.0f;
        bmf_v2 direction = bmf_v2_make(bmf_cosf(angle), bmf_sinf(angle));   // in the wall's frame
        bmf_v2 start = sticks ? bmf_v2_sub(bmf_v2_make(-0.3f, aim), bmf_v2_scale(direction, distance))
                              : bmf_v2_sub(bmf_v2_make(-0.05f - size / direction.x, aim), bmf_v2_scale(direction, distance));
        bmf_phys_body_desc body_desc = bmf_phys_body_desc_default();
        body_desc.position = bmf_rot_apply(wall_rotation, start);
        body_desc.velocity = bmf_v2_scale(bmf_rot_apply(wall_rotation, direction), speed);
        body_desc.angular_velocity = sticks ? bmf_rng_range_f32(&rng, -200.0f, 200.0f) : 0.0f;
        body_desc.gravity_scale = sticks ? 0.0f : 1.0f;
        body_desc.bullet = bullet;
        bmf_handle body = bmf_phys_body_create(w, &body_desc);
        bmf_phys_shape_desc body_shape = bmf_phys_shape_desc_default();
        body_shape.geometry = sticks ? bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(3.0f * size, 0.3f * size))
                                     : bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), size);
        body_shape.restitution = sticks ? 0.0f : (f32)(trial & 1);
        bmf_phys_shape_create(w, body, &body_shape);
        bmf_v2 previous = start;
        b32 tunneled = 0;
        for (i32 tick = 0; tick < 8 && !tunneled; tick++) {
            bmf_phys_step(w, 1.0f / 60.0f);
            bmf_v2 p = bmf_phys_transform_point_inverse(bmf_phys_body_transform(w, wall), bmf_phys_body_world_center(w, body));
            if (previous.x <= 0.0f && p.x > 0.0f) {
                f32 y = previous.y + (p.y - previous.y) * (-previous.x) / (p.x - previous.x);
                tunneled = bmf_fabsf(y) < 2.0f;
            }
            if (!sticks && bmf_fabsf(p.y) < 2.0f) *worst = bmf_fmaxf(*worst, p.x + size + 0.05f);
            previous = p;
        }
        tunnels += tunneled;
    }
    return tunnels;
}

// ---------------------------------------------------------------- physics.toi.no_tunnel
// The SPEC's case, for bullets and for plain dynamic bodies (both are swept against static shapes).
static void test_phys_toi_no_tunnel(bmf_test* t) {
    f32 worst_bullet = 0.0f, worst_plain = 0.0f;
    i32 bullet = toi_test_shots(10000, 0, 1, 0, &worst_bullet);
    i32 plain = toi_test_shots(10000, 0, 0, 0, &worst_plain);
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "balls at 100 m/s at a 0.1 m wall, 10 000 random shots each: bullets tunnel %i (deepest overlap %f m), "
                "plain bodies %i (deepest %f m)", bullet, (f64)worst_bullet, plain, (f64)worst_plain);
    bmf_check(t, bullet == 0 && plain == 0 && worst_bullet < 0.01f && worst_plain < 0.01f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.toi.spinning
// Thin sticks spinning fast: the sweep turns them (conservative advancement with an angular
// bound). Measured 8 of 10 000 tunnel (865 without continuous collision, 34 with a sweep that
// ignores the turn); bullets against a kinematic wall likewise, while plain bodies (not swept
// against moving bodies) tunnel far more often.
// A 1 m stick standing 0.25 m from a thin wall, spinning in place at 60 rad/s (one radian per
// step) toward it: its end must stop at the wall, never reach past its far face. Returns how far
// past the far face (x 0.35) any corner got within the wall's height (<= 0 is fine).
static f32 toi_test_pivot(void) {
    bmf_phys_world* w = toi_test_init();
    bmf_phys_body_desc wall_desc = bmf_phys_body_desc_default();
    wall_desc.type = BMF_PHYS_BODY_STATIC;
    wall_desc.position = bmf_v2_make(0.3f, 0.0f);
    bmf_handle wall = bmf_phys_body_create(w, &wall_desc);
    bmf_phys_shape_desc wall_shape = bmf_phys_shape_desc_default();
    wall_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.05f, 2.0f));
    bmf_phys_shape_create(w, wall, &wall_shape);
    bmf_phys_body_desc stick_desc = bmf_phys_body_desc_default();
    stick_desc.angle = 0.5f * BMF_PI;
    stick_desc.angular_velocity = -60.0f;
    stick_desc.gravity_scale = 0.0f;
    bmf_handle stick = bmf_phys_body_create(w, &stick_desc);
    bmf_phys_shape_desc stick_shape = bmf_phys_shape_desc_default();
    bmf_phys_polygon box = bmf_phys_polygon_make_box(0.5f, 0.02f);
    stick_shape.geometry = bmf_phys_geometry_polygon(box);
    bmf_phys_shape_create(w, stick, &stick_shape);
    f32 deepest = -1.0f;
    for (i32 tick = 0; tick < 30; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        bmf_phys_transform x = bmf_phys_body_transform(w, stick);
        for (i32 i = 0; i < box.count; i++) {
            bmf_v2 corner = bmf_phys_transform_point(x, box.vertices[i]);
            if (bmf_fabsf(corner.y) < 2.0f) deepest = bmf_fmaxf(deepest, corner.x - 0.35f);
        }
    }
    return deepest;
}

static void test_phys_toi_spinning(bmf_test* t) {
    f32 pierce = toi_test_pivot();
    char pivot_note[120];
    bmf_fmt_buf(pivot_note, (i32)sizeof pivot_note, "a stick spinning in place at 60 rad/s next to a wall: deepest corner %f m past its far face", (f64)pierce);
    bmf_check(t, pierce <= 0.0f, __FILE__, __LINE__, pivot_note);
    f32 worst = 0.0f;
    i32 fixed = toi_test_shots(10000, 1, 0, 0, &worst);
    i32 moving_bullet = toi_test_shots(2000, 1, 1, 1, &worst);
    i32 moving_plain = toi_test_shots(2000, 1, 0, 1, &worst);
    char note[300];
    bmf_fmt_buf(note, (i32)sizeof note, "spinning sticks at 100..300 m/s: static wall %i of 10 000 tunnel; kinematic wall, 2 000 each: bullets %i, plain bodies %i; "
                "pivot: deepest corner %f m past the wall", fixed, moving_bullet, moving_plain, (f64)pierce);
    bmf_check(t, fixed <= 10 && moving_bullet <= 4 && moving_plain > 10 * (moving_bullet + 1), __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.toi.lines_and_rolling
// A one-sided chain floor stops a ball falling at 100 m/s from above and lets one rising from below
// through untouched; a two-sided segment stops both, unless the ball's filter excludes it. A ball rolling at 30 m/s on the ground (more
// than half its radius per step, so it is swept while touching) keeps its speed, and a plank
// landing while sliding keeps its horizontal motion.
static f32 toi_test_line(i32 kind, f32 start_y, f32 vy) {   // kind 0 segment, 1 chain, 2 segment the ball's mask excludes
    bmf_phys_world* w = toi_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_phys_shape_desc line_shape = bmf_phys_shape_desc_default();
    line_shape.filter.category = kind == 2 ? 2u : 1u;
    if (kind == 1) {
        bmf_v2 points[2] = { { -5.0f, 0.0f }, { 5.0f, 0.0f } };
        bmf_phys_chain_create(w, ground, points, 2, 0, &line_shape);
    } else {
        line_shape.geometry = bmf_phys_geometry_segment(bmf_v2_make(-5.0f, 0.0f), bmf_v2_make(5.0f, 0.0f));
        bmf_phys_shape_create(w, ground, &line_shape);
    }
    bmf_phys_body_desc ball_desc = bmf_phys_body_desc_default();
    ball_desc.position = bmf_v2_make(0.3f, start_y);
    ball_desc.velocity = bmf_v2_make(0.0f, vy);
    ball_desc.gravity_scale = 0.0f;
    bmf_handle ball = bmf_phys_body_create(w, &ball_desc);
    bmf_phys_shape_desc ball_shape = bmf_phys_shape_desc_default();
    ball_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.1f);
    ball_shape.filter.mask = ~2u;
    bmf_phys_shape_create(w, ball, &ball_shape);
    for (i32 tick = 0; tick < 6; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return bmf_phys_body_position(w, ball).y;
}

// A disc of radius 0.1 starting 8 cm deep in a thin static wall (center at x 0.23, faces 0.25 and
// 0.35), squeezed by a kinematic box pushing at 20 m/s: the contacts cannot hold it (the pusher
// does not yield), so continuous collision must keep its center short of the face (the bare
// centroid sweep; without it the disc is squeezed through). Returns the largest x of its center
// over 0.5 s.
static f32 toi_test_squeeze(void) {
    bmf_phys_world* w = toi_test_init();
    bmf_phys_body_desc wall_desc = bmf_phys_body_desc_default();
    wall_desc.type = BMF_PHYS_BODY_STATIC;
    wall_desc.position = bmf_v2_make(0.3f, 0.0f);
    bmf_handle wall = bmf_phys_body_create(w, &wall_desc);
    bmf_phys_shape_desc wall_shape = bmf_phys_shape_desc_default();
    wall_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.05f, 2.0f));
    bmf_phys_shape_create(w, wall, &wall_shape);
    bmf_phys_body_desc pusher_desc = bmf_phys_body_desc_default();
    pusher_desc.type = BMF_PHYS_BODY_KINEMATIC;
    pusher_desc.position = bmf_v2_make(0.03f, 0.0f);
    pusher_desc.velocity = bmf_v2_make(20.0f, 0.0f);
    bmf_handle pusher = bmf_phys_body_create(w, &pusher_desc);
    bmf_phys_shape_desc pusher_shape = bmf_phys_shape_desc_default();
    pusher_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.1f, 0.5f));
    bmf_phys_shape_create(w, pusher, &pusher_shape);
    bmf_phys_body_desc disc_desc = bmf_phys_body_desc_default();
    disc_desc.position = bmf_v2_make(0.23f, 0.0f);
    disc_desc.gravity_scale = 0.0f;
    bmf_handle disc = bmf_phys_body_create(w, &disc_desc);
    bmf_phys_shape_desc disc_shape = bmf_phys_shape_desc_default();
    disc_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.1f);
    bmf_phys_shape_create(w, disc, &disc_shape);
    f32 farthest = -1.0f;
    for (i32 tick = 0; tick < 30; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        farthest = bmf_fmaxf(farthest, bmf_phys_body_position(w, disc).x);
    }
    return farthest;
}

static void test_phys_toi_lines_and_rolling(bmf_test* t) {
    f32 squeezed = toi_test_squeeze();
    f32 chain_down = toi_test_line(1, 1.0f, -100.0f), chain_up = toi_test_line(1, -1.0f, 100.0f);
    f32 segment_down = toi_test_line(0, 1.0f, -100.0f), segment_up = toi_test_line(0, -1.0f, 100.0f);
    f32 filtered = toi_test_line(2, 1.0f, -100.0f);
    bmf_phys_world* w = toi_test_init();
    bmf_phys_body_desc ground_desc = bmf_phys_body_desc_default();
    ground_desc.type = BMF_PHYS_BODY_STATIC;
    ground_desc.position = bmf_v2_make(0.0f, -1.0f);
    bmf_handle ground = bmf_phys_body_create(w, &ground_desc);
    bmf_phys_shape_desc ground_shape = bmf_phys_shape_desc_default();
    ground_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(100.0f, 1.0f));
    bmf_phys_shape_create(w, ground, &ground_shape);
    bmf_phys_body_desc ball_desc = bmf_phys_body_desc_default();
    ball_desc.position = bmf_v2_make(-80.0f, 0.2f);
    ball_desc.velocity = bmf_v2_make(30.0f, 0.0f);
    ball_desc.angular_velocity = -30.0f / 0.2f;
    bmf_handle ball = bmf_phys_body_create(w, &ball_desc);
    bmf_phys_shape_desc ball_shape = bmf_phys_shape_desc_default();
    ball_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.2f);
    bmf_phys_shape_create(w, ball, &ball_shape);
    // A frictionless plank 0.04 m thick landing at (30, -12) m/s: the contacts stop its fall within
    // the step, and that landing must not cost horizontal motion (it ends 30 m on).
    bmf_phys_body_desc plank_desc = bmf_phys_body_desc_default();
    plank_desc.position = bmf_v2_make(-40.0f, 3.0f);
    plank_desc.velocity = bmf_v2_make(30.0f, -12.0f);
    plank_desc.gravity_scale = 0.0f;
    bmf_handle plank = bmf_phys_body_create(w, &plank_desc);
    bmf_phys_shape_desc plank_shape = bmf_phys_shape_desc_default();
    plank_shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.5f, 0.02f));
    plank_shape.friction = 0.0f;
    bmf_phys_shape_create(w, plank, &plank_shape);
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 rolled = bmf_phys_body_position(w, ball).x + 80.0f;
    f32 slid = bmf_phys_body_position(w, plank).x + 40.0f;
    char note[360];
    bmf_fmt_buf(note, (i32)sizeof note, "chain: falling stops at y %f, rising passes to %f (9); segment: %f, %f; rolling at 30 m/s: %f m in 1 s; "
                "landing plank: %f m in 1 s; squeezed disc: center x at most %f (wall face 0.25); filtered out: %f (-9)", (f64)chain_down, (f64)chain_up,
                (f64)segment_down, (f64)segment_up, (f64)rolled, (f64)slid, (f64)squeezed, (f64)filtered);
    bmf_check(t, chain_down > 0.09f && bmf_fabsf(chain_up - 9.0f) < 0.01f && segment_down > 0.09f && segment_up < -0.09f, __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(rolled - 30.0f) < 0.3f && bmf_fabsf(slid - 30.0f) < 0.05f, __FILE__, __LINE__, note);
    bmf_check(t, squeezed < 0.25f && bmf_fabsf(filtered + 9.0f) < 0.01f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}
