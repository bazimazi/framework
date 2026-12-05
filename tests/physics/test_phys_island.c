// test_phys_island.c: islands and sleeping (task 1B-10, D-40): a settled 2 000-disc pile goes to
// sleep and its step cost drops by more than 80 %; waking is correct (a body landing on a stack,
// setters, a destroyed support, a moving kinematic body, joints, gravity) while separate islands
// stay asleep; the same scenario twice gives the same state. Uses test_phys_world.c's helpers and
// test_phys_solver.c's world.

static bmf_handle island_test_box(bmf_phys_world* w, bmf_phys_body_type type, bmf_v2 position, f32 half_width, f32 half_height) {
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = type;
    bd.position = position;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(half_width, half_height));
    bmf_phys_shape_create(w, body, &sd);
    return body;
}

static i32 island_test_step_until_asleep(bmf_phys_world* w, i32 max_ticks) {
    for (i32 tick = 0; tick < max_ticks; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        if (bmf_phys_awake_body_count(w) == 0) return tick + 1;
    }
    return -1;
}

// ---------------------------------------------------------------- physics.island.pile_sleeps
static void test_phys_island_pile_sleeps(bmf_test* t) {
    bmf_phys_world* w = solver_test_init();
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
    // Settle with sleeping off, time 60 awake steps, then let it sleep and time 60 more.
    w->time_to_sleep = 0.0f;
    for (i32 tick = 0; tick < 480; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    i64 start = bmf_platform_time_ns();
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    i64 awake_ns = bmf_platform_time_ns() - start;
    w->time_to_sleep = 0.5f;
    i32 slept_after = island_test_step_until_asleep(w, 900);
    start = bmf_platform_time_ns();
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    i64 asleep_ns = bmf_platform_time_ns() - start;
    f32 drop = 1.0f - (f32)asleep_ns / (f32)awake_ns;
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "2000 discs: asleep %i steps after sleeping was enabled; %li us per step awake, %li asleep (this build): %f %% less; awake after 60 more steps: %i",
                slept_after, awake_ns / 60000, asleep_ns / 60000, (f64)(drop * 100.0f), bmf_phys_awake_body_count(w));
    bmf_check(t, slept_after > 0 && drop > 0.8f && bmf_phys_awake_body_count(w) == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.island.wake
static void test_phys_island_wake(bmf_test* t) {
    bmf_phys_world* w = joint_test_init();
    island_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 30.0f, 1.0f);
    bmf_handle stack[5], other[3];
    for (i32 i = 0; i < 5; i++) stack[i] = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.5f + (f32)i), 0.5f, 0.5f);
    for (i32 i = 0; i < 3; i++) other[i] = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(10.0f, 0.5f + (f32)i), 0.5f, 0.5f);
    i32 slept = island_test_step_until_asleep(w, 300);
    bmf_v2 rest_top = bmf_phys_body_position(w, stack[4]);
    // 1. A ball dropped on the stack wakes all of it the step it touches; the other stack sleeps on.
    bmf_phys_body_desc ball_desc = bmf_phys_body_desc_default();
    ball_desc.position = bmf_v2_make(0.0f, 7.0f);
    bmf_handle ball = bmf_phys_body_create(w, &ball_desc);
    bmf_phys_shape_desc ball_shape = bmf_phys_shape_desc_default();
    ball_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.3f);
    bmf_phys_shape_create(w, ball, &ball_shape);
    i32 stack_awake_when_hit = -1;
    b32 other_slept = 1;
    for (i32 tick = 0; tick < 120 && stack_awake_when_hit < 0; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        b32 bottom_awake = bmf_phys_body_awake(w, stack[0]);
        if (bottom_awake) {
            stack_awake_when_hit = 1;
            for (i32 i = 0; i < 5; i++) stack_awake_when_hit &= bmf_phys_body_awake(w, stack[i]);
        }
        for (i32 i = 0; i < 3; i++) other_slept &= !bmf_phys_body_awake(w, other[i]);
    }
    i32 slept_again = island_test_step_until_asleep(w, 600);
    f32 settled = bmf_v2_length(bmf_v2_sub(bmf_phys_body_position(w, stack[4]), rest_top));
    // 2. A setter wakes the body at once and its island on the next step.
    bmf_phys_body_set_velocity(w, other[2], bmf_v2_make(0.5f, 0.0f));
    b32 setter_wakes = bmf_phys_body_awake(w, other[2]) && !bmf_phys_body_awake(w, other[0]);
    bmf_phys_step(w, 1.0f / 60.0f);
    b32 island_follows = bmf_phys_body_awake(w, other[0]) && bmf_phys_body_awake(w, other[1]);
    island_test_step_until_asleep(w, 600);
    // 3. Destroying the bottom box wakes what rested on it: the stack falls.
    f32 top_before = bmf_phys_body_position(w, stack[4]).y;
    bmf_phys_body_destroy(w, stack[0]);
    b32 destroy_wakes = bmf_phys_body_awake(w, stack[1]);
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 fell = top_before - bmf_phys_body_position(w, stack[4]).y;
    char note[300];
    bmf_fmt_buf(note, (i32)sizeof note, "stack asleep after %i steps; ball hit: whole stack awake %i, other stack asleep %i; asleep again after %i, top %f m from its rest; "
                "setter %i, island next step %i; destroyed support: woke %i, top fell %f m",
                slept, stack_awake_when_hit, other_slept, slept_again, (f64)settled, setter_wakes, island_follows, destroy_wakes, (f64)fell);
    bmf_check(t, slept > 0 && stack_awake_when_hit == 1 && other_slept && slept_again > 0 && settled < 0.02f, __FILE__, __LINE__, note);
    bmf_check(t, setter_wakes && island_follows && destroy_wakes && fell > 0.9f, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.island.wake_more
// set_awake(0) freezes a falling body until woken; a kinematic platform moving under a sleeping
// box wakes it and carries it; changing gravity wakes everything (setting the same does not); a
// static shelf teleported from under a sleeping box lets it fall; a resting chain of jointed
// bodies sleeps and wakes whole when one link is pushed.
static void test_phys_island_wake_more(bmf_test* t) {
    bmf_phys_world* w = joint_test_init();
    island_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 40.0f, 1.0f);
    // Frozen in the air.
    bmf_phys_body_desc fly_desc = bmf_phys_body_desc_default();
    fly_desc.position = bmf_v2_make(-20.0f, 10.0f);
    bmf_handle fly = bmf_phys_body_create(w, &fly_desc);
    bmf_phys_shape_desc fly_shape = bmf_phys_shape_desc_default();
    fly_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.2f);
    bmf_phys_shape_create(w, fly, &fly_shape);
    bmf_phys_body_set_awake(w, fly, 0);
    for (i32 tick = 0; tick < 60; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 frozen_y = bmf_phys_body_position(w, fly).y;
    bmf_phys_body_set_awake(w, fly, 1);
    for (i32 tick = 0; tick < 30; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 falling_y = bmf_phys_body_position(w, fly).y;
    bmf_phys_body_set_awake(w, fly, 0);   // while falling: its velocity is dropped
    b32 stopped = bmf_phys_body_velocity(w, fly).y == 0.0f;
    bmf_phys_body_set_awake(w, fly, 1);
    // A kinematic platform, a box on it; both settle, the box sleeps; then the platform moves.
    bmf_handle platform = island_test_box(w, BMF_PHYS_BODY_KINEMATIC, bmf_v2_make(10.0f, 0.5f), 2.0f, 0.25f);
    bmf_handle rider = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(10.0f, 1.25f), 0.5f, 0.5f);
    // A chain of 4 links hanging from a static anchor, at rest.
    bmf_phys_body_desc anchor_desc = bmf_phys_body_desc_default();
    anchor_desc.type = BMF_PHYS_BODY_STATIC;
    anchor_desc.position = bmf_v2_make(-5.0f, 10.0f);
    bmf_handle previous = bmf_phys_body_create(w, &anchor_desc);
    bmf_handle links[4];
    for (i32 i = 0; i < 4; i++) {
        links[i] = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-5.0f, 9.75f - 0.5f * (f32)i), 0.0625f, 0.25f);
        bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, previous, links[i], bmf_v2_make(-5.0f, 10.0f - 0.5f * (f32)i));
        bmf_phys_joint_create(w, &d);
        previous = links[i];
    }
    i32 slept = island_test_step_until_asleep(w, 900);
    bmf_phys_body_set_awake(w, rider, 1);   // woken at rest: its timer restarts, so it stays awake a while
    for (i32 tick = 0; tick < 10; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    b32 stays_awake = bmf_phys_body_awake(w, rider);
    bmf_phys_body_set_velocity(w, platform, bmf_v2_make(1.0f, 0.0f));
    bmf_phys_step(w, 1.0f / 60.0f);
    b32 rider_woke = bmf_phys_body_awake(w, rider);
    for (i32 tick = 0; tick < 59; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 carried = bmf_phys_body_position(w, rider).x - 10.0f;
    bmf_phys_body_set_velocity(w, platform, bmf_v2_make(0.0f, 0.0f));
    i32 slept_again = island_test_step_until_asleep(w, 900);
    bmf_phys_set_gravity(w, bmf_v2_make(0.0f, -10.0f));   // unchanged: nothing wakes
    b32 same_gravity_quiet = bmf_phys_awake_body_count(w) == 0;
    bmf_phys_set_gravity(w, bmf_v2_make(2.0f, -10.0f));
    b32 gravity_wakes = bmf_phys_awake_body_count(w) == 6;   // fly, rider, 4 links
    bmf_phys_set_gravity(w, bmf_v2_make(0.0f, -10.0f));
    island_test_step_until_asleep(w, 900);
    // A static shelf teleported away from under a sleeping box: the box wakes and falls.
    bmf_handle shelf = island_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(25.0f, 5.0f), 1.0f, 0.25f);
    bmf_handle shelved = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(25.0f, 5.75f), 0.5f, 0.5f);
    island_test_step_until_asleep(w, 900);
    bmf_phys_body_set_transform(w, shelf, bmf_v2_make(35.0f, 5.0f), 0.0f);
    for (i32 tick = 0; tick < 30; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    f32 shelved_y = bmf_phys_body_position(w, shelved).y;
    island_test_step_until_asleep(w, 900);
    bmf_phys_body_apply_impulse(w, links[3], bmf_v2_make(0.2f, 0.0f), bmf_phys_body_world_center(w, links[3]));
    bmf_phys_step(w, 1.0f / 60.0f);
    b32 chain_woke = 1;
    for (i32 i = 0; i < 4; i++) chain_woke &= bmf_phys_body_awake(w, links[i]);
    char note[480];
    bmf_fmt_buf(note, (i32)sizeof note, "frozen at y %f (10), falling to %f after waking, stopped by set_awake(0) %i; all asleep after %i, woken rider awake 10 steps later %i; platform woke the rider %i and carried it %f m in 1 s; "
                "asleep again after %i; same gravity quiet %i, new gravity woke all %i; shelf moved away: box at y %f (5.75 before); pushed link woke the chain %i",
                (f64)frozen_y, (f64)falling_y, stopped, slept, stays_awake, rider_woke, (f64)carried, slept_again, same_gravity_quiet, gravity_wakes, (f64)shelved_y, chain_woke);
    bmf_check(t, frozen_y == 10.0f && falling_y < 9.0f && stopped && slept > 0 && stays_awake && rider_woke && carried > 0.9f && slept_again > 0 && shelved_y < 5.0f && chain_woke && same_gravity_quiet && gravity_wakes,
              __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.island.deterministic
static u64 island_test_run(void) {
    bmf_phys_world* w = joint_test_init();
    island_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 30.0f, 1.0f);
    for (i32 i = 0; i < 12; i++) island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make((f32)(i % 4) * 3.0f, 0.5f + (f32)(i / 4) * 1.1f), 0.5f, 0.5f);
    island_test_step_until_asleep(w, 600);
    bmf_phys_body_apply_impulse(w, bmf_phys_body_at(w, 5), bmf_v2_make(3.0f, 2.0f), bmf_phys_body_world_center(w, bmf_phys_body_at(w, 5)));
    for (i32 tick = 0; tick < 400; tick++) bmf_phys_step(w, 1.0f / 60.0f);
    return bmf_hash(&joint_test_world, sizeof joint_test_world, 0);
}

static void test_phys_island_deterministic(bmf_test* t) {
    u64 first = island_test_run(), second = island_test_run();
    char note[80];
    bmf_fmt_buf(note, (i32)sizeof note, "sleep, wake, sleep: state hash %016lx", first);
    bmf_check(t, first == second, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.island.moving_member
// An island sleeps only when all of it is at rest: a pendulum hinged on a heavy box resting on the
// ground keeps swinging (the box's own timer runs out long before) for the whole 5 s.
static void test_phys_island_moving_member(bmf_test* t) {
    bmf_phys_world* w = joint_test_init();
    island_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 10.0f, 1.0f);
    bmf_handle base = island_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 1.0f), 1.0f, 1.0f);
    bmf_phys_body_desc bob_desc = bmf_phys_body_desc_default();
    bob_desc.position = bmf_v2_make(1.0f, 1.5f);
    bmf_handle bob = bmf_phys_body_create(w, &bob_desc);
    bmf_phys_shape_desc bob_shape = bmf_phys_shape_desc_default();
    bob_shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.05f);
    bob_shape.density = 0.1f;
    bmf_phys_shape_create(w, bob, &bob_shape);
    bmf_phys_joint_desc d = joint_test_desc(w, BMF_PHYS_JOINT_REVOLUTE, base, bob, bmf_v2_make(0.0f, 1.5f));
    bmf_phys_joint_create(w, &d);
    i32 bob_asleep_ticks = 0;
    for (i32 tick = 0; tick < 300; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        bob_asleep_ticks += !bmf_phys_body_awake(w, bob);
    }
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "pendulum on a resting box, 5 s: bob asleep for %i ticks, base awake %i, bob speed %f m/s at the end",
                bob_asleep_ticks, bmf_phys_body_awake(w, base), (f64)bmf_v2_length(bmf_phys_body_velocity(w, bob)));
    bmf_check(t, bob_asleep_ticks == 0 && bmf_phys_body_awake(w, base), __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}
