// test_phys_contact.c: persistent contacts and events (task 1B-05) on scripted scenarios: bodies
// are placed with bmf_phys_body_set_transform before each step (no solver yet), so every event
// is known in advance. Checks exact event sequences (types, shapes, order, hit points and speeds),
// warm-start impulses carried by feature id, sensors, destruction, joints, two sensors, overflow.
// Uses tests/physics/test_phys_world.c's state and helpers.

typedef struct contact_test_expect { bmf_phys_event_type type; bmf_handle a, b; } contact_test_expect;

// The step's events equal `expected` (type and shapes, in order).
static b32 contact_test_events(const bmf_phys_world* w, const contact_test_expect* expected, i32 count) {
    if (bmf_phys_event_count(w) != count) return 0;
    for (i32 i = 0; i < count; i++) {
        bmf_phys_event e = bmf_phys_event_at(w, i);
        if (e.type != expected[i].type || e.shape_a != expected[i].a || e.shape_b != expected[i].b) return 0;
    }
    return 1;
}

static bmf_handle contact_test_body(bmf_phys_world* w, bmf_phys_body_type type, bmf_v2 position, bmf_phys_geometry geometry, b32 sensor, bmf_handle* shape) {
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = type;
    bd.position = position;
    bd.gravity_scale = 0.0f;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = geometry;
    sd.sensor = sensor;
    *shape = bmf_phys_shape_create(w, body, &sd);
    return body;
}

// A circle (radius 0.5) dropping onto a static box whose top is at y = 0.
static void test_phys_contact_touch_sequence(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_handle ground_shape, ball_shape;
    contact_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(5.0f, 1.0f)), 0, &ground_shape);
    bmf_handle ball = contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 3.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f), 0, &ball_shape);
    bmf_handle a = ground_shape < ball_shape ? ground_shape : ball_shape, b = ground_shape < ball_shape ? ball_shape : ground_shape;
    // Shape slots: ground 0, ball 1; pairs name the lower slot first.
    bmf_check(t, a == ground_shape, __FILE__, __LINE__, "slot order");
    struct { f32 y; f32 vy; i32 count; contact_test_expect e[2]; const char* what; } script[] = {
        { 3.0f, 0.0f, 0, { { 0 } }, "far: nothing" },
        { 0.55f, -2.0f, 0, { { 0 } }, "0.05 m above: within the fat boxes but beyond the speculative distance" },
        { 0.51f, -3.0f, 2, { { BMF_PHYS_EVENT_BEGIN_TOUCH, a, b }, { BMF_PHYS_EVENT_HIT, a, b } }, "0.01 m above at 3 m/s: begin and hit" },
        { 0.45f, -0.1f, 0, { { 0 } }, "overlapping: still touching, no event" },
        { 0.50f, 0.0f, 0, { { 0 } }, "resting" },
        { 0.53f, 1.0f, 1, { { BMF_PHYS_EVENT_END_TOUCH, a, b } }, "0.03 m above: end" },
        { 0.515f, -0.5f, 1, { { BMF_PHYS_EVENT_BEGIN_TOUCH, a, b } }, "back at 0.5 m/s: begin without a hit" },
        { 4.0f, 0.0f, 1, { { BMF_PHYS_EVENT_END_TOUCH, a, b } }, "gone from the broadphase: end" },
    };
    for (i32 k = 0; k < (i32)(sizeof script / sizeof script[0]); k++) {
        bmf_phys_body_set_transform(w, ball, bmf_v2_make(0.0f, script[k].y), 0.0f);
        bmf_phys_body_set_velocity(w, ball, bmf_v2_make(0.0f, script[k].vy));
        bmf_phys_step(w, 1.0f / 60.0f);
        bmf_check(t, contact_test_events(w, script[k].e, script[k].count), __FILE__, __LINE__, script[k].what);
        if (k == 2 && bmf_phys_event_count(w) == 2) {
            bmf_phys_event hit = bmf_phys_event_at(w, 1);
            bmf_check(t, bmf_fabsf(hit.approach_speed - 3.0f) < 1e-5f && bmf_fabsf(hit.normal.y - 1.0f) < 1e-6f && bmf_fabsf(hit.point.y - 0.005f) < 1e-5f &&
                         bmf_phys_contact_count(w) == 1, __FILE__, __LINE__, "hit: 3 m/s along the normal (0, 1), midway between the surfaces");
        }
    }
    bmf_check_eq_i64(t, bmf_phys_contact_count(w), 0, __FILE__, __LINE__, "no contact left");
}

// Impulses carry from one contact update to the next while the feature ids stay; a new feature
// starts from zero. Tested on phys_update_contacts alone (the solver rewrites impulses every step).
static void contact_test_update(bmf_phys_world* w) {
    bmf_scratch scratch = bmf_scratch_begin(0);
    phys_update_contacts(w, 1.0f / 60.0f, scratch.arena);
    bmf_scratch_end(scratch);
}

static void test_phys_contact_warm_start(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_handle ground_shape, box_shape;
    contact_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(5.0f, 1.0f)), 0, &ground_shape);
    bmf_handle box = contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.49f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.5f, 0.5f)), 0, &box_shape);
    bmf_phys_step(w, 1.0f / 60.0f);
    phys_contact* c = &phys_contacts(w)[0];
    bmf_check(t, w->contact_count == 1 && c->manifold.point_count == 2, __FILE__, __LINE__, "a box on the ground: two points");
    bmf_check(t, c->friction == 0.6f && c->restitution == 0.0f, __FILE__, __LINE__, "default materials");
    bmf_phys_shape_desc material = bmf_phys_shape_get(w, ground_shape);
    material.friction = 0.8f;
    material.restitution = 0.1f;
    bmf_phys_shape_set(w, ground_shape, &material);
    material = bmf_phys_shape_get(w, box_shape);
    material.friction = 0.2f;
    material.restitution = 0.3f;
    bmf_phys_shape_set(w, box_shape, &material);
    bmf_phys_body_set_transform(w, box, bmf_v2_make(0.0f, 0.49f), 0.0f);
    bmf_phys_step(w, 1.0f / 60.0f);
    c = &phys_contacts(w)[0];
    bmf_check(t, c->friction == bmf_sqrtf(0.8f * 0.2f) && c->restitution == 0.3f, __FILE__, __LINE__, "friction: geometric mean; restitution: maximum");
    c->manifold.points[0].normal_impulse = 1.5f;
    c->manifold.points[0].tangent_impulse = -0.25f;
    c->manifold.points[1].normal_impulse = 2.5f;
    u32 id0 = c->manifold.points[0].id, id1 = c->manifold.points[1].id;
    for (i32 tick = 0; tick < 30; tick++) {   // small sideways motion: same features
        bmf_phys_body_set_transform(w, box, bmf_v2_make(0.001f * (f32)tick, 0.49f), 0.0005f * (f32)tick);
        contact_test_update(w);
    }
    c = &phys_contacts(w)[0];
    f32 impulse_of_id0 = c->manifold.points[0].id == id0 ? c->manifold.points[0].normal_impulse : c->manifold.points[1].normal_impulse;
    f32 tangent_of_id0 = c->manifold.points[0].id == id0 ? c->manifold.points[0].tangent_impulse : c->manifold.points[1].tangent_impulse;
    f32 impulse_of_id1 = c->manifold.points[0].id == id1 ? c->manifold.points[0].normal_impulse : c->manifold.points[1].normal_impulse;
    bmf_check(t, impulse_of_id0 == 1.5f && tangent_of_id0 == -0.25f && impulse_of_id1 == 2.5f && bmf_phys_event_count(w) == 0,
              __FILE__, __LINE__, "30 steps later the impulses follow their feature ids");
    // Tilted onto a corner: other features, impulses start from 0.
    bmf_phys_body_set_transform(w, box, bmf_v2_make(0.0f, 0.70f), 0.6f);
    contact_test_update(w);
    c = &phys_contacts(w)[0];
    b32 fresh = c->manifold.point_count >= 1;
    for (i32 i = 0; i < c->manifold.point_count; i++) fresh &= (c->manifold.points[i].id != id0 && c->manifold.points[i].id != id1) ? c->manifold.points[i].normal_impulse == 0.0f : 1;
    bmf_check(t, fresh, __FILE__, __LINE__, "new feature ids: impulses 0");
}

static void test_phys_contact_sensors_and_rules(bmf_test* t) {
    bmf_phys_world* w = world_test_init(&world_test_a);
    bmf_handle zone_shape, ball_shape;
    contact_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 1.0f), 1, &zone_shape);
    bmf_handle ball = contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(5.0f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f), 0, &ball_shape);
    struct { f32 x; i32 count; bmf_phys_event_type type; const char* what; } script[] = {
        { 1.51f, 0, 0, "near but not overlapping: no sensor event" },
        { 1.4f, 1, BMF_PHYS_EVENT_SENSOR_BEGIN, "overlapping: sensor begin (sensor first)" },
        { 0.0f, 0, 0, "inside: nothing" },
        { 1.501f, 1, BMF_PHYS_EVENT_SENSOR_END, "out (within the speculative distance): sensor end" },
    };
    for (i32 k = 0; k < 4; k++) {
        bmf_phys_body_set_transform(w, ball, bmf_v2_make(script[k].x, 0.0f), 0.0f);
        bmf_phys_step(w, 1.0f / 60.0f);
        contact_test_expect e = { script[k].type, zone_shape, ball_shape };
        bmf_check(t, contact_test_events(w, &e, script[k].count) && bmf_phys_contact_count(w) == 0, __FILE__, __LINE__, script[k].what);
    }
    // Destroying a touching shape ends its contact at once (the event is there before the next step).
    bmf_handle ground_shape;
    bmf_handle ground = contact_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(10.0f, -0.5f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(1.0f, 0.5f)), 0, &ground_shape);
    bmf_phys_body_set_transform(w, ball, bmf_v2_make(10.0f, 0.49f), 0.0f);
    bmf_phys_step(w, 1.0f / 60.0f);
    bmf_check(t, bmf_phys_contact_count(w) == 1, __FILE__, __LINE__, "touching the second ground");
    bmf_phys_body_destroy(w, ground);
    contact_test_expect end = { BMF_PHYS_EVENT_END_TOUCH, ball_shape, ground_shape };
    bmf_check(t, contact_test_events(w, (contact_test_expect[]){ { BMF_PHYS_EVENT_BEGIN_TOUCH, ball_shape, ground_shape }, end }, 2) &&
                 bmf_phys_contact_count(w) == 0, __FILE__, __LINE__, "destroy: end touch appended at once");
    // A joint without collide_connected keeps its bodies apart in the contact table; with it, they touch.
    w = world_test_init(&world_test_a);
    bmf_handle sa, sb;
    bmf_handle body_a = contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f), 0, &sa);
    bmf_handle body_b = contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.9f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f), 0, &sb);
    bmf_phys_joint_desc jd;
    bmf_memset(&jd, 0, sizeof jd);
    jd.type = BMF_PHYS_JOINT_REVOLUTE;
    jd.body_a = body_a;
    jd.body_b = body_b;
    bmf_handle joint = bmf_phys_joint_create(w, &jd);
    bmf_phys_step(w, 1.0f / 60.0f);
    bmf_check(t, bmf_phys_contact_count(w) == 0 && bmf_phys_event_count(w) == 0, __FILE__, __LINE__, "joined bodies: no contact");
    bmf_phys_joint_destroy(w, joint);
    jd.collide_connected = 1;
    bmf_phys_joint_create(w, &jd);
    bmf_phys_body_set_transform(w, body_b, bmf_v2_make(0.9f, 0.0f), 0.0f);
    bmf_phys_step(w, 1.0f / 60.0f);
    bmf_check(t, bmf_phys_contact_count(w) == 1, __FILE__, __LINE__, "collide_connected: contact");
    // Two sensors never pair.
    w = world_test_init(&world_test_a);
    bmf_handle s1, s2;
    contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.0f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 1.0f), 1, &s1);
    contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(0.5f, 0.0f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 1.0f), 1, &s2);
    bmf_phys_step(w, 1.0f / 60.0f);
    bmf_check(t, w->contact_count == 0 && bmf_phys_event_count(w) == 0, __FILE__, __LINE__, "two sensors: nothing");
}

// More touching pairs than max_contacts: the first ones by key are kept, the rest counted.
static void test_phys_contact_overflow(bmf_test* t) {
    static struct { BMF_PHYS_DECL(8, 8, 0, 2) phys; } small;
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 8; d.max_shapes = 8; d.max_joints = 0; d.max_contacts = 2;
    d.gravity = bmf_v2_make(0.0f, 0.0f);
    bmf_phys_init(&small.phys.world, sizeof small.phys, &d);
    bmf_phys_world* w = &small.phys.world;
    bmf_handle shape;
    contact_test_body(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(10.0f, 1.0f)), 0, &shape);
    for (i32 i = 0; i < 4; i++) contact_test_body(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make((f32)i * 2.0f, 0.49f), bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f), 0, &shape);
    bmf_phys_step(w, 1.0f / 60.0f);
    bmf_check(t, w->contact_count == 2 && w->contacts_dropped == 2 && bmf_phys_event_count(w) == 2, __FILE__, __LINE__, "2 kept, 2 dropped, 2 begin events");
    bmf_phys_event e0 = bmf_phys_event_at(w, 0), e1 = bmf_phys_event_at(w, 1);
    bmf_check(t, e0.shape_b < e1.shape_b, __FILE__, __LINE__, "events in pair order");
}
