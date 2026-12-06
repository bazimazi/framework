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
        bd.type = kind < 6 ? BMF_PHYS_BODY_DYNAMIC : kind < 8 ? BMF_PHYS_BODY_STATIC : BMF_PHYS_BODY_KINEMATIC;
        // Drawn one at a time in win64's order, the last argument first (lint.arg_order: clang
        // evaluates arguments right to left on win64, left to right on Linux and wasm).
        f32 position_y = broad_test_float(&rng, -spread, spread);
        f32 position_x = broad_test_float(&rng, -spread, spread);
        bd.position = bmf_v2_make(position_x, position_y);
        bd.angle = broad_test_float(&rng, -3.0f, 3.0f);
        bmf_handle h = bmf_phys_body_create(w, &bd);
        if (!h) return;
        i32 shapes = 1 + (i32)(decode_test_next(&rng) % 3);
        for (i32 s = 0; s < shapes; s++) {
            bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
            f32 size = decode_test_next(&rng) % 8 == 0 ? broad_test_float(&rng, 1.0f, 4.0f) : broad_test_float(&rng, 0.05f, 0.6f);
            f32 offset_y = broad_test_float(&rng, -0.5f, 0.5f);   // win64's order, as above
            f32 offset_x = broad_test_float(&rng, -0.5f, 0.5f);
            bmf_v2 offset = bmf_v2_make(offset_x, offset_y);
            u32 shape_kind = decode_test_next(&rng) % 4;
            if (bd.type == BMF_PHYS_BODY_STATIC && decode_test_next(&rng) % 6 == 0) {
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
    if (bmf_phys_body_type_of(w, body_a) != BMF_PHYS_BODY_DYNAMIC && bmf_phys_body_type_of(w, body_b) != BMF_PHYS_BODY_DYNAMIC) return 0;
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
    bd.type = BMF_PHYS_BODY_STATIC;
    bmf_handle s1 = bmf_phys_body_create(w, &bd), s2 = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_create(w, s1, &sd);
    bmf_phys_shape_create(w, s2, &sd);
    bmf_check_eq_i64(t, phys_broadphase(w, 1.0f / 60.0f, broad_test_arena()).pair_count, 4, __FILE__, __LINE__, "two statics: no pair between them; each with both dynamic shapes");
    // Shapes just inside and just outside the speculative margin.
    w = broad_test_init(0.0f);
    bd.type = BMF_PHYS_BODY_DYNAMIC;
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

#if BMF_ARCH_X64   // the AVX2 twins exist on x86_64 only (the tests below note a skip elsewhere)
// ---------------------------------------------------------------- physics.broad.avx2_twin (task 2-50)
// phys_broad_cell_pairs_avx2 against phys_broad_cell_pairs (D-37 rule 7): on the same keys, fat
// boxes and active flags both give the same pair count and the same pairs in the same order.
// Runs of 0..100 keys around the 8-lane edges, every live shape of a full world in one cell,
// boxes from a palette that makes compares tie (a coarse grid, -0 against +0, denormals, the
// largest floats, point and inverted boxes, NaN), active flags all off, all on and mixed; then
// phys_broadphase itself on the reference scenes with each path. Skipped (noted) without AVX2.

static u32 broad_twin_rng;
static u32 broad_twin_next(void) {
    broad_twin_rng ^= broad_twin_rng << 13;
    broad_twin_rng ^= broad_twin_rng >> 17;
    broad_twin_rng ^= broad_twin_rng << 5;
    return broad_twin_rng;
}

// One coordinate: mostly a coarse grid (exact ties between boxes), sometimes a special value.
static f32 broad_twin_coordinate(b32 with_nan) {
    u32 r = broad_twin_next();
    switch (r % 16) {
    case 0: return -0.0f;
    case 1: return 0.0f;
    case 2: return bmf_f32_from_bits(1u);            // smallest denormal
    case 3: return -bmf_f32_from_bits(1u);
    case 4: return BMF_F32_MAX;
    case 5: return -BMF_F32_MAX;
    case 6: return with_nan ? bmf_f32_from_bits(0x7FC00000u) : 0.5f;
    case 7: return (f32)(i32)((r >> 8) % 2001u) * 0.001f - 1.0f;   // a fine grid
    default: return (f32)((i32)((r >> 8) % 9u) - 4) * 0.5f;       // -2..2 by 0.5
    }
}

// Boxes for slots 0..count-1. Mode 0: ordered boxes (point boxes when a size is 0); mode 1: a
// quarter of them with any corners (inverted boxes); mode 2: as 1 with NaN coordinates.
static void broad_twin_boxes(bmf_aabb* fat, i32 count, i32 mode) {
    for (i32 s = 0; s < count; s++) {
        bmf_aabb box;
        box.min = bmf_v2_make(broad_twin_coordinate(mode == 2), broad_twin_coordinate(mode == 2));
        if (mode == 0 || broad_twin_next() % 4 != 0) {
            f32 width = (f32)(broad_twin_next() % 5u) * 0.5f, height = (f32)(broad_twin_next() % 5u) * 0.5f;
            box.max = bmf_v2_make(box.min.x + width, box.min.y + height);
        } else {
            box.max = bmf_v2_make(broad_twin_coordinate(mode == 2), broad_twin_coordinate(mode == 2));
        }
        fat[s] = box;
    }
}

// Both paths on the same input; 1 when they agree. Pairs buffers from the test arena.
static b32 broad_twin_compare(const bmf_phys_world* w, const u64* keys, i64 key_count, const u8* active, const bmf_aabb* fat,
                              i64* pair_count, char* first, i32 first_capacity, const char* what) {
    i64 bound = 0;
    for (i64 start = 0; start < key_count;) {
        i64 end = start + 1;
        while (end < key_count && (keys[end] >> PHYS_BROAD_SLOT_BITS) == (keys[start] >> PHYS_BROAD_SLOT_BITS)) end++;
        bound += (end - start) * (end - start - 1) / 2;
        start = end;
    }
    bmf_arena* arena = &broad_test_arena_storage;
    u64* baseline = (u64*)bmf_arena_push(arena, (bound > 0 ? bound : 1) * 8);
    u64* vector = (u64*)bmf_arena_push(arena, (bound > 0 ? bound : 1) * 8);
    i64 n0 = phys_broad_cell_pairs(w, keys, key_count, active, fat, baseline);
    i64 n1 = phys_broad_cell_pairs_avx2(w, keys, key_count, active, fat, vector, arena);
    b32 same = n0 == n1 && bmf_memcmp(baseline, vector, n0 * 8) == 0;
    if (!same && !first[0]) {
        i64 at = 0;
        while (at < n0 && at < n1 && baseline[at] == vector[at]) at++;
        bmf_fmt_buf(first, first_capacity, "%s: %li keys: baseline %li pairs, avx2 %li, first difference at %li (%lx vs %lx)", what, key_count, n0, n1, at,
                    at < n0 ? baseline[at] : 0ull, at < n1 ? vector[at] : 0ull);
    }
    *pair_count = n0;
    return same;
}

#endif

static void test_phys_broad_avx2_twin(bmf_test* t) {
#if BMF_ARCH_X64
    if (!bmf_cpu.avx2_supported) {
        bmf_test_note(t, "no AVX2 on this CPU and OS: the twin is not run");
        return;
    }
    // A full world: 2400 shapes (max_shapes) on 1200 bodies of every type, with filters and groups.
    bmf_phys_world* w = broad_test_init(0.0f);
    broad_twin_rng = 2050u;
    for (i32 b = 0; b < 1200; b++) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        u32 kind = broad_twin_next() % 10;
        bd.type = kind < 6 ? BMF_PHYS_BODY_DYNAMIC : kind < 8 ? BMF_PHYS_BODY_STATIC : BMF_PHYS_BODY_KINEMATIC;
        bmf_handle body = bmf_phys_body_create(w, &bd);
        for (i32 s = 0; s < 2; s++) {
            bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
            sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
            u32 filter_kind = broad_twin_next() % 8;
            if (filter_kind == 0) { sd.filter.category = 2u; sd.filter.mask = 0xFFFFFFFDu; }
            if (filter_kind == 1) sd.filter.group = -1;
            if (filter_kind == 2) sd.filter.group = 3;
            bmf_phys_shape_create(w, body, &sd);
        }
    }
    i32 live = w->shapes.live_count;
    bmf_check_eq_i64(t, live, w->max_shapes, __FILE__, __LINE__, "the world is full");
    const bmf_pool_slot* slots = phys_shape_slots(w);
    bmf_arena* arena = broad_test_arena();
    bmf_aabb* fat = (bmf_aabb*)bmf_arena_push(arena, (i64)w->max_shapes * (i64)sizeof(bmf_aabb));
    u8* active = (u8*)bmf_arena_push(arena, w->max_shapes);
    u64* keys = (u64*)bmf_arena_push(arena, (i64)live * 8 + 16);
    i64 mark = bmf_arena_mark(arena);
    char first[256] = { 0 };
    i32 cases = 0, mismatches = 0;
    i64 total_pairs = 0;
    u64 cell0 = (u64)PHYS_BROAD_CELL_BIAS << 42 | (u64)PHYS_BROAD_CELL_BIAS << PHYS_BROAD_SLOT_BITS;
    u64 next_cell = (u64)1 << PHYS_BROAD_SLOT_BITS;

    // A run of each length 0..100 in cell 1, between one-key runs in cells 0 and 2 (lanes past the
    // run's end must not reach them); boxes in 3 modes, flags all off, all on, mixed.
    for (i32 length = 0; length <= 100; length++) {
        for (i32 mode = 0; mode < 9; mode++) {
            bmf_arena_pop_to(arena, mark);
            broad_twin_boxes(fat, w->max_shapes, mode % 3);
            for (i32 s = 0; s < w->max_shapes; s++) active[s] = mode / 3 == 0 ? 0 : mode / 3 == 1 ? 1 : (u8)(broad_twin_next() & 1u);
            i64 key_count = 0;
            i32 offset = (i32)(broad_twin_next() % (u32)live);
            if (length > 0) keys[key_count++] = cell0 | (u64)(u32)bmf_pool_dense_slot(slots, offset);
            i32 stride = 1 + (i32)(broad_twin_next() % 3u);
            i32 chosen = 0;
            for (i32 s = 0; s < w->max_shapes && chosen < length; s += stride) {   // ascending slots, as the key sort leaves them
                keys[key_count++] = (cell0 + next_cell) | (u64)(u32)s;
                chosen++;
            }
            if (length > 0) keys[key_count++] = (cell0 + 2 * next_cell) | (u64)(u32)bmf_pool_dense_slot(slots, (offset + 1) % live);
            i64 pairs = 0;
            mismatches += !broad_twin_compare(w, keys, key_count, active, fat, &pairs, first, (i32)sizeof first, "run lengths");
            total_pairs += pairs;
            cases++;
        }
    }
    // Every shape in one cell (the longest run a full world can make), and the whole world as
    // random cells of 1..40 shapes.
    for (i32 round = 0; round < 6; round++) {
        bmf_arena_pop_to(arena, mark);
        broad_twin_boxes(fat, w->max_shapes, round % 3);
        for (i32 s = 0; s < w->max_shapes; s++) active[s] = round < 2 ? 1 : (u8)(broad_twin_next() % 3u == 0);
        i64 key_count = 0;
        u64 cell = cell0;
        i32 left_in_cell = round < 3 ? live : 1 + (i32)(broad_twin_next() % 40u);
        for (i32 s = 0; s < w->max_shapes; s++) {
            keys[key_count++] = cell | (u64)(u32)s;
            if (--left_in_cell == 0) {
                cell += next_cell;
                left_in_cell = 1 + (i32)(broad_twin_next() % 40u);
            }
        }
        i64 pairs = 0;
        mismatches += !broad_twin_compare(w, keys, key_count, active, fat, &pairs, first, (i32)sizeof first, round < 3 ? "one cell" : "random cells");
        total_pairs += pairs;
        cases++;
    }
    bmf_check(t, mismatches == 0, __FILE__, __LINE__, mismatches ? first : "all cases");
    bmf_check(t, total_pairs > 100000, __FILE__, __LINE__, "the cases produce many pairs");

    // phys_broadphase itself with each path on the reference scenes (large shapes, churn).
    b32 saved = bmf_cpu.avx2;
    static u64 baseline_pairs[1 << 18];
    i32 scene_mismatches = 0;
    for (i32 scene = 0; scene < 60; scene++) {
        f32 fixed_cell = scene % 4 == 1 ? 0.3f : scene % 4 == 2 ? 5.0f : 0.0f;
        w = broad_test_init(fixed_cell);
        broad_test_scene(w, 20 + (scene * 37) % 400, (u32)scene * 2654435761u + 1u, 3.0f + (f32)(scene % 7) * 4.0f);
        bmf_cpu.avx2 = 0;
        phys_broad_result r0 = phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());
        bmf_memcpy(baseline_pairs, r0.pairs, (i64)r0.pair_count * 8);
        bmf_cpu.avx2 = 1;
        phys_broad_result r1 = phys_broadphase(w, 1.0f / 60.0f, broad_test_arena());
        scene_mismatches += r0.pair_count != r1.pair_count || bmf_memcmp(baseline_pairs, r1.pairs, (i64)r0.pair_count * 8) != 0;
    }
    bmf_cpu.avx2 = saved;
    bmf_check_eq_i64(t, scene_mismatches, 0, __FILE__, __LINE__, "phys_broadphase: the same pairs on both paths");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i kernel cases (%li pairs) and 60 broadphase scenes: identical on both paths", cases, total_pairs);
    bmf_test_note(t, note);
#else
    bmf_test_note(t, "not x64: the baseline path only");
#endif
}

#if BMF_ARCH_X64
// ---------------------------------------------------------------- physics.broad.avx2_simulation (task 2-50)
// A falling pile (circles, boxes, capsules; static walls taking the large-shape path; sleeping)
// stepped 240 ticks with each path: the world's bytes hash the same after every tick.
typedef struct broad_sim_state {
    BMF_PHYS_DECL(700, 720, 4, 4096) phys;
} broad_sim_state;
static broad_sim_state broad_sim_world;

static u64 broad_sim_run(void) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 700;
    d.max_shapes = 720;
    d.max_joints = 4;
    d.max_contacts = 4096;
    bmf_memset(&broad_sim_world, 0, sizeof broad_sim_world);
    bmf_phys_init(&broad_sim_world.phys.world, sizeof broad_sim_world.phys, &d);
    bmf_phys_world* w = &broad_sim_world.phys.world;
    bmf_phys_body_desc ground = bmf_phys_body_desc_default();
    ground.type = BMF_PHYS_BODY_STATIC;
    bmf_handle ground_body = bmf_phys_body_create(w, &ground);
    bmf_phys_shape_desc wall = bmf_phys_shape_desc_default();
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(12.0f, 1.0f, bmf_v2_make(0.0f, -1.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(1.0f, 30.0f, bmf_v2_make(-12.0f, 28.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    wall.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(1.0f, 30.0f, bmf_v2_make(12.0f, 28.0f), 0.0f));
    bmf_phys_shape_create(w, ground_body, &wall);
    u32 rng = 2051u;
    for (i32 i = 0; i < 600; i++) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        bd.position = bmf_v2_make(-10.5f + (f32)(i % 30) * 0.72f + broad_test_float(&rng, -0.05f, 0.05f), 0.6f + (f32)(i / 30) * 0.75f);
        bd.angle = broad_test_float(&rng, -1.0f, 1.0f);
        bmf_handle body = bmf_phys_body_create(w, &bd);
        bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
        u32 kind = decode_test_next(&rng) % 3;
        if (kind == 0) sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), broad_test_float(&rng, 0.15f, 0.33f));
        else if (kind == 1) {
            f32 half_height = broad_test_float(&rng, 0.15f, 0.32f);   // win64's order, the last argument first
            f32 half_width = broad_test_float(&rng, 0.15f, 0.32f);
            sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(half_width, half_height, bmf_v2_make(0.0f, 0.0f), 0.0f));
        }
        else sd.geometry = bmf_phys_geometry_capsule(bmf_v2_make(-0.15f, 0.0f), bmf_v2_make(0.15f, 0.0f), 0.15f);
        bmf_phys_shape_create(w, body, &sd);
    }
    u64 chain = 0;
    for (i32 tick = 0; tick < 240; tick++) {
        bmf_phys_step(w, 1.0f / 60.0f);
        chain = bmf_hash(&broad_sim_world, sizeof broad_sim_world, chain);
    }
    return chain;
}

#endif

static void test_phys_broad_avx2_simulation(bmf_test* t) {
#if BMF_ARCH_X64
    if (!bmf_cpu.avx2_supported) {
        bmf_test_note(t, "no AVX2 on this CPU and OS: the twin is not run");
        return;
    }
    b32 saved = bmf_cpu.avx2;
    bmf_cpu.avx2 = 0;
    u64 baseline = broad_sim_run();
    i32 contacts = broad_sim_world.phys.world.contact_count;
    bmf_cpu.avx2 = 1;
    u64 vector = broad_sim_run();
    bmf_cpu.avx2 = saved;
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "600 bodies, 240 ticks, %i contacts at the end: hash chain %016lx baseline, %016lx avx2", contacts, baseline, vector);
    bmf_check(t, baseline == vector && contacts > 500, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
#else
    bmf_test_note(t, "not x64: the baseline path only");
#endif
}
