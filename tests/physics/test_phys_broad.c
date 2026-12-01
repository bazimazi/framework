// test_phys_broad.c: the broadphase (task 1B-04): pairs equal an O(n^2) reference on random
// scenes (every body type, shape type, size range, filter, group, multi-shape bodies, long
// static shapes that take the "large" path, automatic and fixed cell sizes), the result is
// deterministic, and 2 000 circles are timed. Uses tests/physics/test_phys_world.c's state.

static bmf_arena broad_test_arena_storage;
static bmf_arena* broad_test_arena(void) {
    if (!broad_test_arena_storage.base) {
        i64 reserved = 256ll << 20;
        u8* base = (u8*)bmf_platform_reserve(reserved + BMF_PAGE_GRANULE);
        BMF_ASSERT(base);
        bmf_arena_init(&broad_test_arena_storage, "broad_test", base, reserved);
    }
    bmf_arena_reset(&broad_test_arena_storage);
    return &broad_test_arena_storage;
}

typedef struct broad_test_state {
    BMF_PHYS_DECL(2048, 2400, 4, 16) phys;
} broad_test_state;
static broad_test_state broad_test_world;

static bmf_phys_world* broad_test_init(f32 cell_size) {
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 2048;
    d.max_shapes = 2400;
    d.max_joints = 4;
    d.max_contacts = 16;
    d.cell_size = cell_size;
    bmf_phys_init(&broad_test_world.phys.world, sizeof broad_test_world.phys, &d);
    return &broad_test_world.phys.world;
}

static f32 broad_test_float(u32* rng, f32 lo, f32 hi) {
    return lo + (hi - lo) * (f32)(decode_test_next(rng) >> 8) * (1.0f / 16777216.0f);
}

// A random scene of `bodies` bodies with 1..3 shapes each.
static void broad_test_scene(bmf_phys_world* w, i32 bodies, u32 seed, f32 spread) {
    u32 rng = seed;
    for (i32 i = 0; i < bodies; i++) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        u32 kind = decode_test_next(&rng) % 10;
        bd.type = kind < 6 ? BMF_PHYS_DYNAMIC : kind < 8 ? BMF_PHYS_STATIC : BMF_PHYS_KINEMATIC;
        bd.position = bmf_v2_make(broad_test_float(&rng, -spread, spread), broad_test_float(&rng, -spread, spread));
        bd.angle = broad_test_float(&rng, -3.0f, 3.0f);
        bmf_handle h = bmf_phys_body_create(w, &bd);
        if (!h) return;
        i32 shapes = 1 + (i32)(decode_test_next(&rng) % 3);
        for (i32 s = 0; s < shapes; s++) {
            bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
            f32 size = decode_test_next(&rng) % 8 == 0 ? broad_test_float(&rng, 1.0f, 4.0f) : broad_test_float(&rng, 0.05f, 0.6f);
            bmf_v2 offset = bmf_v2_make(broad_test_float(&rng, -0.5f, 0.5f), broad_test_float(&rng, -0.5f, 0.5f));
            u32 shape_kind = decode_test_next(&rng) % 4;
            if (bd.type == BMF_PHYS_STATIC && decode_test_next(&rng) % 6 == 0) {
                f32 length = broad_test_float(&rng, 2.0f, 40.0f);   // long ground pieces: often "large"
                sd.geometry = bmf_phys_geometry_segment(bmf_v2_make(-length, 0.0f), bmf_v2_make(length, 0.2f));
            } else if (shape_kind == 0) {
                sd.geometry = bmf_phys_geometry_circle(offset, size);
            } else if (shape_kind == 1) {
                sd.geometry = bmf_phys_geometry_capsule(offset, bmf_v2_add(offset, bmf_v2_make(size, size * 0.5f)), size * 0.3f);
            } else {
                sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(size, size * 0.6f, offset, broad_test_float(&rng, 0.0f, 3.0f)));
            }
            u32 filter_kind = decode_test_next(&rng) % 12;
            if (filter_kind == 0) { sd.filter.category = 2u; sd.filter.mask = 0xFFFFFFFDu; }   // twos ignore twos
            if (filter_kind == 1) sd.filter.group = -1;                                         // never with each other
            if (filter_kind == 2) { sd.filter.group = 3; sd.filter.mask = 0; }                  // only with group 3
            if (filter_kind == 3) sd.sensor = 1;
            bmf_phys_shape_create(w, h, &sd);
        }
    }
}

// The pair rule written out again from bmf.h's contract (not phys_shapes_may_collide, so a
// bug there cannot hide in the reference).
static b32 broad_test_rule(const bmf_phys_world* w, i32 a, i32 b) {
    bmf_handle body_a = bmf_phys_shape_body(w, bmf_pool_handle_of(phys_shape_slots(w), a));
    bmf_handle body_b = bmf_phys_shape_body(w, bmf_pool_handle_of(phys_shape_slots(w), b));
    if (body_a == body_b) return 0;
    if (bmf_phys_body_type_of(w, body_a) != BMF_PHYS_DYNAMIC && bmf_phys_body_type_of(w, body_b) != BMF_PHYS_DYNAMIC) return 0;
    bmf_phys_filter fa = bmf_phys_shape_get(w, bmf_pool_handle_of(phys_shape_slots(w), a)).filter;
    bmf_phys_filter fb = bmf_phys_shape_get(w, bmf_pool_handle_of(phys_shape_slots(w), b)).filter;
    if (fa.group != 0 && fa.group == fb.group) return fa.group > 0;
    return (fa.category & fb.mask) != 0 && (fb.category & fa.mask) != 0;
}

// Every pair by the definition, ascending.
static i32 broad_test_reference(const bmf_phys_world* w, u64* out, i32 capacity) {
    i32 count = 0;
    const bmf_pool_slot* slots = phys_shape_slots(w);
    f32 m = BMF_PHYS_SPECULATIVE_DISTANCE;
    for (i32 a = 0; a < w->max_shapes; a++) {
        if (!(slots[a].generation & 0x80000000u)) continue;
        for (i32 b = a + 1; b < w->max_shapes; b++) {
            if (!(slots[b].generation & 0x80000000u)) continue;
            bmf_aabb x = phys_aabbs(w)[a], y = phys_aabbs(w)[b];
            b32 overlap = x.min.x - m <= y.max.x + m && y.min.x - m <= x.max.x + m && x.min.y - m <= y.max.y + m && y.min.y - m <= x.max.y + m;
            if (overlap && broad_test_rule(w, a, b) && count < capacity) out[count++] = ((u64)(u32)a << 32) | (u32)b;
        }
    }
    return count;
}

static void test_phys_broad_reference(bmf_test* t) {
    static u64 reference[1 << 18];
    i32 mismatches = 0, scenes = 0, total_pairs = 0, total_large = 0;
    char first[200] = { 0 };
    for (i32 scene = 0; scene < 120; scene++) {
        f32 fixed_cell = scene % 4 == 1 ? 0.3f : scene % 4 == 2 ? 5.0f : 0.0f;
        bmf_phys_world* w = broad_test_init(fixed_cell);
        i32 bodies = 20 + (scene * 37) % 400;
        f32 spread = 3.0f + (f32)(scene % 7) * 4.0f;
        broad_test_scene(w, bodies, (u32)scene * 2654435761u + 1u, spread);
        if (scene % 3 == 0) {   // churn: destroy a third, so slots and dense order differ
            for (i32 i = bmf_phys_body_count(w) - 1; i >= 0; i -= 3) bmf_phys_body_destroy(w, bmf_phys_body_at(w, i));
            broad_test_scene(w, bodies / 4, (u32)scene + 99u, spread);
        }
        phys_broad_result r = phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());
        i32 n = broad_test_reference(w, reference, 1 << 18);
        b32 same = r.pair_count == n;
        for (i32 i = 0; same && i < n; i++) same = r.pairs[i] == reference[i];
        if (!same && !mismatches) bmf_fmt_buf(first, (i32)sizeof first, "scene %i: %i pairs, reference %i (cell %f, large %i)", scene, r.pair_count, n, (f64)r.cell_size, r.large_count);
        mismatches += !same;
        scenes++;
        total_pairs += n;
        total_large += r.large_count;
    }
    bmf_check(t, mismatches == 0, __FILE__, __LINE__, mismatches ? first : "all scenes");
    bmf_check(t, total_large > 0 && total_pairs > 1000, __FILE__, __LINE__, "the scenes exercise large shapes and many pairs");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "%i scenes, %i pairs, %i large shapes: equal to the O(n^2) reference", scenes, total_pairs, total_large);
    bmf_test_note(t, note);
}

static void test_phys_broad_deterministic(bmf_test* t) {
    static u64 first[1 << 16];
    bmf_phys_world* w = broad_test_init(0.0f);
    broad_test_scene(w, 300, 777u, 10.0f);
    phys_broad_result r = phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());
    i32 n = r.pair_count;
    bmf_memcpy(first, r.pairs, (i64)n * 8);
    // The same world copied elsewhere, and the same scene built again: identical output.
    static broad_test_state copy;
    bmf_memcpy(&copy, &broad_test_world, sizeof copy);
    phys_broad_result again = phys_broadphase(&copy.phys.world, 1.0f / 60.0f, broad_test_arena());
    b32 same = again.pair_count == n && bmf_memcmp(again.pairs, first, (i64)n * 8) == 0;
    w = broad_test_init(0.0f);
    broad_test_scene(w, 300, 777u, 10.0f);
    phys_broad_result rebuilt = phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());
    same &= rebuilt.pair_count == n && bmf_memcmp(rebuilt.pairs, first, (i64)n * 8) == 0 && rebuilt.cell_size == r.cell_size;
    b32 ascending = 1;
    for (i32 i = 1; i < n; i++) ascending &= first[i - 1] < first[i];
    bmf_check(t, same && ascending && n > 0, __FILE__, __LINE__, "identical, ascending, unique pairs across copies and rebuilds");
    // Edge cases: no shapes, one shape, two shapes on the same body, two statics.
    w = broad_test_init(0.0f);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 0, __FILE__, __LINE__, "empty world");
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_handle a = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 1.0f);
    bmf_phys_shape_create(w, a, &sd);
    bmf_phys_shape_create(w, a, &sd);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 0, __FILE__, __LINE__, "two shapes of one body: no pair");
    bd.type = BMF_PHYS_STATIC;
    bmf_handle s1 = bmf_phys_body_create(w, &bd), s2 = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_create(w, s1, &sd);
    bmf_phys_shape_create(w, s2, &sd);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 4, __FILE__, __LINE__, "two statics: no pair between them; each with both dynamic shapes");
    // Shapes just inside and just outside the speculative margin.
    w = broad_test_init(0.0f);
    bd.type = BMF_PHYS_DYNAMIC;
    bmf_handle p = bmf_phys_body_create(w, &bd);
    bd.position = bmf_v2_make(2.0f + 2.0f * BMF_PHYS_SPECULATIVE_DISTANCE - 0.001f, 0.0f);
    bmf_handle q = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_create(w, p, &sd);
    bmf_phys_shape_create(w, q, &sd);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 1, __FILE__, __LINE__, "gap below twice the margin: a pair");
    bmf_phys_body_set_transform(w, q, bmf_v2_make(2.0f + 2.0f * BMF_PHYS_SPECULATIVE_DISTANCE + 0.001f, 0.0f), 0.0f);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 0, __FILE__, __LINE__, "gap above: none");
}

static void test_phys_broad_circles_2k(bmf_test* t) {
    bmf_phys_world* w = broad_test_init(0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    u32 rng = 2000u;
    for (i32 i = 0; i < 2000; i++) {   // a pile: 40 columns, touching neighbors, a little jitter
        bd.position = bmf_v2_make((f32)(i % 40) * 1.0f + broad_test_float(&rng, -0.02f, 0.02f), (f32)(i / 40) * 0.98f);
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &bd), &sd);
    }
    phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());   // warm up (commits the arena)
    i64 best = 0;
    i32 pairs = 0;
    for (i32 run = 0; run < 20; run++) {
        bmf_arena* arena = broad_test_arena();
        i64 start = bmf_platform_time_ns();
        phys_broad_result r = phys_broadphase(w, 1.0f / 60.0f, arena);
        i64 elapsed = bmf_platform_time_ns() - start;
        if (run == 0 || elapsed < best) best = elapsed;
        pairs = r.pair_count;
    }
    bmf_check(t, pairs > 4000, __FILE__, __LINE__, "the pile has thousands of pairs");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "2000 circles: %i pairs in %li us (best of 20, this build)", pairs, best / 1000);
    bmf_test_note(t, note);
}
