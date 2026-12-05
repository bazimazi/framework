// test_phys_solver.c: the soft-step solver (task 1B-06) on the plan's scenarios: a stack of 10
// boxes stays for 10 s, a 2 000-circle pile settles without explosion, restitution 1 keeps the
// bounce height within 2 % over 10 bounces, and boxes on slopes hold or slide as Coulomb friction
// says. Uses tests/physics/test_phys_world.c's helpers.

typedef struct solver_test_state {
    BMF_PHYS_DECL(2100, 2100, 4, 12000) phys;
} solver_test_state;
static solver_test_state solver_test_world;

static bmf_phys_world* solver_test_init(void) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 2100;
    d.max_shapes = 2100;
    d.max_joints = 4;
    d.max_contacts = 12000;
    bmf_phys_init(&solver_test_world.phys.world, sizeof solver_test_world.phys, &d);
    return &solver_test_world.phys.world;
}

static bmf_handle solver_test_box(bmf_phys_world* w, bmf_phys_body_type type, bmf_v2 position, f32 angle, f32 half_width, f32 half_height,
                                  f32 friction, f32 restitution) {
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = type;
    bd.position = position;
    bd.angle = angle;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(half_width, half_height));
    sd.friction = friction;
    sd.restitution = restitution;
    bmf_phys_shape_create(w, body, &sd);
    return body;
}

// ---------------------------------------------------------------- physics.solver.box_stack
static void test_phys_solver_box_stack(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 20.0f, 1.0f, 0.6f, 0.0f);
    bmf_handle boxes[10];
    for (i32 i = 0; i < 10; i++) boxes[i] = solver_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.5f + (f32)i), 0.0f, 0.5f, 0.5f, 0.6f, 0.0f);
    for (i32 tick = 0; tick < 600; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 worst_x = 0.0f, worst_y = 0.0f, worst_angle = 0.0f, worst_speed = 0.0f;
    for (i32 i = 0; i < 10; i++) {
        bmf_v2 p = bmf_phys_body_position(w, boxes[i]);
        worst_x = bmf_fmaxf(worst_x, bmf_fabsf(p.x));
        worst_y = bmf_fmaxf(worst_y, bmf_fabsf(p.y - (0.5f + (f32)i)));
        worst_angle = bmf_fmaxf(worst_angle, bmf_fabsf(bmf_phys_body_angle(w, boxes[i])));
        worst_speed = bmf_fmaxf(worst_speed, bmf_v2_length(bmf_phys_body_velocity(w, boxes[i])));
    }
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "after 10 s: max |x| %f, max |y - rest| %f, max |angle| %f, max speed %f", (f64)worst_x, (f64)worst_y, (f64)worst_angle, (f64)worst_speed);
    bmf_check(t, worst_x < 0.01f && worst_y < 0.05f && worst_angle < 0.01f && worst_speed < 0.01f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.circle_pile
static void test_phys_solver_circle_pile(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
    // A container 30 m wide: floor and two walls.
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 16.0f, 1.0f, 0.6f, 0.0f);
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(-16.0f, 20.0f), 0.0f, 1.0f, 21.0f, 0.6f, 0.0f);
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(16.0f, 20.0f), 0.0f, 1.0f, 21.0f, 0.6f, 0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.25f);
    for (i32 i = 0; i < 2000; i++) {
        bd.position = bmf_v2_make(-14.5f + (f32)(i % 50) * 0.59f + (f32)((i / 50) % 2) * 0.2f, 0.5f + (f32)(i / 50) * 0.55f);
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &bd), &sd);
    }
    // 10 s: the pile settles by then (a few discs still roll down its slopes at 6 s). No body may
    // ever move faster than a free fall from the top row (about 22 m: 21 m/s).
    i64 elapsed = 0;
    f32 peak = 0.0f;
    for (i32 tick = 0; tick < 600; tick++) {
        i64 start = bmf_platform_time_ns();
        bmf_phys_step(w, 1.0f / 60.0f);
        elapsed += bmf_platform_time_ns() - start;
        for (i32 i = 0; i < bmf_phys_body_count(w); i++) peak = bmf_fmaxf(peak, bmf_v2_length(bmf_phys_body_velocity(w, bmf_phys_body_at(w, i))));
    }
    i32 escaped = 0, nonfinite = 0;
    f32 fastest = 0.0f, highest = 0.0f;
    for (i32 i = 0; i < bmf_phys_body_count(w); i++) {
        bmf_handle b = bmf_phys_body_at(w, i);
        if (bmf_phys_body_type_of(w, b) != BMF_PHYS_BODY_DYNAMIC) continue;
        bmf_v2 p = bmf_phys_body_position(w, b);
        bmf_v2 v = bmf_phys_body_velocity(w, b);
        if (!(p.x == p.x) || !(v.x == v.x)) nonfinite++;
        if (p.x < -15.0f || p.x > 15.0f || p.y < 0.0f) escaped++;
        fastest = bmf_fmaxf(fastest, bmf_v2_length(v));
        highest = bmf_fmaxf(highest, p.y);
    }
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "2000 circles after 10 s: %i escaped, fastest %f m/s (peak during the run %f), top %f m; %li us per step (this build)",
                escaped, (f64)fastest, (f64)peak, (f64)highest, elapsed / 1000 / 600);
    // 2 000 discs of 0.5 m in a 30 m box: about 34 rows of up to 0.5 m.
    bmf_check(t, nonfinite == 0 && escaped == 0 && fastest < 0.05f && peak < 21.0f && highest < 18.0f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.restitution
static void test_phys_solver_restitution(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 5.0f, 1.0f, 0.6f, 1.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(0.0f, 5.0f);
    bmf_handle ball = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    sd.restitution = 1.0f;
    bmf_phys_shape_create(w, ball, &sd);
    f32 drop = 5.0f - 0.5f;   // height of the ball's bottom
    i32 peaks = 0;
    f32 worst = 0.0f, previous_vy = 0.0f;
    char apex_text[400] = { 0 };
    i32 apex_length = 0;
    for (i32 tick = 0; tick < 6000 && peaks < 10; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        f32 vy = bmf_phys_body_velocity(w, ball).y;
        if (previous_vy > 0.0f && vy <= 0.0f && tick > 10) {   // apex of a bounce
            f32 height = bmf_phys_body_position(w, ball).y - 0.5f;
            worst = bmf_fmaxf(worst, bmf_fabsf(height - drop) / drop);
            if (peaks < 6) apex_length += bmf_fmt_buf(apex_text + apex_length, (i32)sizeof apex_text - apex_length, " %f", (f64)height);
            peaks++;
        }
        previous_vy = vy;
    }
    char note[600];
    bmf_fmt_buf(note, (i32)sizeof note, "%i bounces, worst apex error %f %% of the drop height; apexes:%s", peaks, (f64)(worst * 100.0f), apex_text);
    bmf_check(t, peaks == 10 && worst < 0.02f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.restitution_touching
// A ball already resting on the ground (touching, not apart) and then thrown down at 5 m/s
// bounces at about 5 m/s: the step-end restitution, not the in-substep bounce.
static void test_phys_solver_restitution_touching(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 5.0f, 1.0f, 0.6f, 0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(0.0f, 0.5f);
    bmf_handle ball = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    sd.restitution = 1.0f;
    bmf_phys_shape_create(w, ball, &sd);
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 rest_y = bmf_phys_body_position(w, ball).y;
    bmf_phys_body_set_velocity(w, ball, bmf_v2_make(0.0f, -5.0f));
    bmf_phys_step(w, 1.0f / 60.0f);
    f32 vy = bmf_phys_body_velocity(w, ball).y;
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "rest y %f; thrown down at 5 m/s, after one step vy %f m/s", (f64)rest_y, (f64)vy);
    bmf_check(t, bmf_fabsf(rest_y - 0.5f) < 0.02f && vy > 4.5f && vy < 5.5f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.push_out
// A box created half a meter deep in the ground is pushed out no faster than contact_push_speed
// and comes to rest on the surface. Contacts with a static body are twice as stiff, so the rest
// depth is about 9e-5 m (3.5e-4 m at the dynamic-pair stiffness).
static void test_phys_solver_push_out(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 20.0f, 1.0f, 0.6f, 0.0f);
    bmf_handle box = solver_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), 0.0f, 0.5f, 0.5f, 0.6f, 0.0f);
    f32 fastest = 0.0f, previous_y = 0.0f;   // the rise per step: relax removes the push velocity
    for (i32 tick = 0; tick < 120; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        f32 y = bmf_phys_body_position(w, box).y;
        fastest = bmf_fmaxf(fastest, (y - previous_y) * 60.0f);
        previous_y = y;
    }
    f32 rest = bmf_phys_body_position(w, box).y;
    f32 limit = w->contact_push_speed;
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "fastest rise %f m/s (limit %f), rest depth after 2 s %f m", (f64)fastest, (f64)limit, (f64)(0.5f - rest));
    bmf_check(t, fastest <= limit && 0.5f - rest > 0.0f && 0.5f - rest < 0.00015f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.friction_slope
// A 1 x 0.5 box on a static slope of angle theta, friction 0.5 on both: holds while tan theta <
// 0.5, else slides with a = g (sin theta - 0.5 cos theta).
static f32 solver_test_slope_speed(f32 theta, f32 seconds) {
    bmf_phys_world* w = solver_test_init();
    bmf_rot r = bmf_rot_from_angle(theta);
    bmf_v2 up = bmf_v2_make(-r.s, r.c);   // the slope's surface normal
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_scale(up, -1.0f), theta, 30.0f, 1.0f, 0.5f, 0.0f);
    bmf_handle box = solver_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_scale(up, 0.25f), theta, 0.5f, 0.25f, 0.5f, 0.0f);
    i32 ticks = (i32)(seconds * 60.0f + 0.5f);
    for (i32 tick = 0; tick < ticks; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return bmf_v2_length(bmf_phys_body_velocity(w, box));
}

static void test_phys_solver_friction_slope(bmf_test* t) {
    f32 hold = solver_test_slope_speed(20.0f * BMF_PI / 180.0f, 2.0f);
    f32 theta = 35.0f * BMF_PI / 180.0f;
    f32 slide = solver_test_slope_speed(theta, 1.0f);
    f32 expected = 10.0f * (bmf_sinf(theta) - 0.5f * bmf_cosf(theta)) * 1.0f;
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "20 deg: %f m/s after 2 s (holds); 35 deg: %f m/s after 1 s, expected %f", (f64)hold, (f64)slide, (f64)expected);
    bmf_check(t, hold < 0.01f, __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(slide - expected) < 0.05f * expected, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.deterministic
static void test_phys_solver_deterministic(bmf_test* t) {
    u64 hashes[2];
    for (i32 run = 0; run < 2; run++) {
        bmf_phys_world* w = solver_test_init();
        solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 10.0f, 1.0f, 0.6f, 0.0f);
        for (i32 i = 0; i < 40; i++) solver_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make((f32)(i % 5) * 1.1f - 2.0f, 1.0f + (f32)(i / 5) * 1.2f), 0.1f * (f32)i, 0.4f, 0.3f, 0.6f, 0.2f);
        for (i32 tick = 0; tick < 240; tick++) bmf_phys_step(w, 1.0f / 60.0f);
        hashes[run] = bmf_hash(&solver_test_world, sizeof solver_test_world, 0);
    }
    char note[64];
    bmf_fmt_buf(note, (i32)sizeof note, "40 tumbling boxes, 4 s: state hash %016lx", hashes[0]);
    bmf_check(t, hashes[0] == hashes[1], __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.solver.rolling_resistance
// (2-06) A disc (r 0.5 m) rolling at 3 m/s on flat ground: without rolling resistance it keeps
// rolling (> 2.95 m/s after 2 s); with rolling_resistance 0.05 it decelerates at 2/3 x 0.05 x g
// (a solid disc: the torque c r N slows spin and speed together) and stops (under 1 cm/s by 12 s).
// A ball on ground whose polygon shape has rolling resistance rolls bit for bit as without it
// (ignored on polygons), a sliding box with it slides bit for bit as without it, and a spinning
// disc in the air keeps its spin exactly.
static void solver_test_rolling(f32 ball_resistance, f32 ground_resistance, f32* speed_2s, f32* speed_12s, f32* spin_12s) {
    bmf_phys_world* w = solver_test_init();
    bmf_phys_body_desc gd = bmf_phys_body_desc_default();
    gd.type = BMF_PHYS_BODY_STATIC;
    gd.position = bmf_v2_make(0.0f, -1.0f);
    bmf_handle ground = bmf_phys_body_create(w, &gd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(100.0f, 1.0f));
    sd.rolling_resistance = ground_resistance;
    bmf_phys_shape_create(w, ground, &sd);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(-40.0f, 0.5f);
    bd.velocity = bmf_v2_make(3.0f, 0.0f);
    bd.angular_velocity = -6.0f;   // rolling: v = -w r
    bmf_handle ball = bmf_phys_body_create(w, &bd);
    sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    sd.rolling_resistance = ball_resistance;
    bmf_phys_shape_create(w, ball, &sd);
    for (i32 tick = 0; tick < 720; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        if (tick == 119) *speed_2s = bmf_phys_body_velocity(w, ball).x;
    }
    *speed_12s = bmf_phys_body_velocity(w, ball).x;
    *spin_12s = bmf_phys_body_angular_velocity(w, ball);
}

static u64 solver_test_rolling_box(f32 resistance) {
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 50.0f, 1.0f, 0.6f, 0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.position = bmf_v2_make(0.0f, 0.25f);
    bd.velocity = bmf_v2_make(4.0f, 0.0f);
    bmf_handle box = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.5f, 0.25f));
    sd.friction = 0.3f;
    sd.rolling_resistance = resistance;
    bmf_phys_shape_create(w, box, &sd);
    for (i32 tick = 0; tick < 120; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    // The material differs (it is stored); hash the motion only.
    bmf_phys_transform x = bmf_phys_body_transform(w, box);
    bmf_v2 v = bmf_phys_body_velocity(w, box);
    f32 motion[5] = { x.position.x, x.position.y, x.rotation.s, v.x, v.y };
    return bmf_hash(motion, (i64)sizeof motion, 0);
}

static void test_phys_solver_rolling_resistance(bmf_test* t) {
    f32 free_2s = 0.0f, free_12s = 0.0f, free_spin = 0.0f;
    f32 braked_2s = 0.0f, braked_12s = 0.0f, braked_spin = 0.0f;
    f32 polygon_2s = 0.0f, polygon_12s = 0.0f, polygon_spin = 0.0f;
    solver_test_rolling(0.0f, 0.0f, &free_2s, &free_12s, &free_spin);
    solver_test_rolling(0.05f, 0.0f, &braked_2s, &braked_12s, &braked_spin);
    solver_test_rolling(0.0f, 1.0f, &polygon_2s, &polygon_12s, &polygon_spin);
    f32 expected_2s = 3.0f - 2.0f / 3.0f * 0.05f * 10.0f * 2.0f;   // g = 10
    u64 box_plain = solver_test_rolling_box(0.0f), box_resisting = solver_test_rolling_box(0.5f);
    // A spinning disc in the air (no contact): the spin is untouched.
    bmf_phys_world* w = solver_test_init();
    bmf_phys_set_gravity(w, bmf_v2_make(0.0f, 0.0f));
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.angular_velocity = 7.0f;
    bmf_handle spinner = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    sd.rolling_resistance = 1.0f;
    bmf_handle spinner_shape = bmf_phys_shape_create(w, spinner, &sd);
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 air_spin = bmf_phys_body_angular_velocity(w, spinner);
    f32 stored = bmf_phys_shape_get(w, spinner_shape).rolling_resistance;
    char note[400];
    bmf_fmt_buf(note, (i32)sizeof note, "free: %f m/s at 2 s, %f at 12 s; rolling_resistance 0.05: %f at 2 s (expected %f), %f at 12 s (spin %f); "
                "ground polygon with 1.0: %f at 12 s; sliding box %s; spin in the air %f (7), stored %f",
                (f64)free_2s, (f64)free_12s, (f64)braked_2s, (f64)expected_2s, (f64)braked_12s, (f64)braked_spin, (f64)polygon_12s,
                box_plain == box_resisting ? "same" : "differs", (f64)air_spin, (f64)stored);
    bmf_check(t, free_2s > 2.95f && free_12s > 2.9f, __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(braked_2s - expected_2s) < 0.05f * expected_2s, __FILE__, __LINE__, note);
    bmf_check(t, bmf_fabsf(braked_12s) < 0.01f && bmf_fabsf(braked_spin) < 0.02f, __FILE__, __LINE__, note);
    bmf_check(t, polygon_2s == free_2s && polygon_12s == free_12s && polygon_spin == free_spin, __FILE__, __LINE__, note);
    bmf_check(t, box_plain == box_resisting, __FILE__, __LINE__, note);
    bmf_check(t, air_spin == 7.0f && stored == 1.0f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}
