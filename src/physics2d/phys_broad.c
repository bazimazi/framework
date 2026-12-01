// phys_broad.c: the broadphase (task 1B-04): a uniform grid rebuilt from scratch every step.
// Contract in physics2d.h (phys_broadphase).
//
// 1. Fattened AABBs (grown by BMF_PHYS_SPECULATIVE_DISTANCE, then swept by the body's velocity x
//    dt) per shape slot.
// 2. Cell size: world->cell_size, or twice the median shape extent (max of AABB width and
//    height; median over the f32 bit patterns, which sort like the values for non-negative
//    floats).
// 3. One u64 key per covered cell: (cell y + 2^21) << 42 | (cell x + 2^21) << 20 | shape slot,
//    radix-sorted, so equal cells form runs ordered by shape slot. A shape covering more than
//    PHYS_BROAD_MAX_CELLS_PER_SHAPE cells is "large": tested against every shape instead.
// 4. Candidate pairs from every run (i < j) and from the large shapes, kept when one of the two
//    bodies is active (awake dynamic or moving kinematic, 1B-10), the fat boxes overlap and
//    phys_shapes_may_collide; the pair keys (min << 32 | max) are radix-sorted and
//    deduplicated (two shapes sharing several cells meet in each).
// Everything is integer keys and basic float compares: deterministic, independent of creation
// order beyond the slot numbers it reports.
// bmf-lint: sim

enum { PHYS_BROAD_CELL_BIAS = 1 << 21, PHYS_BROAD_SLOT_BITS = 20 };

static inline b32 phys_aabb_overlap(bmf_aabb a, bmf_aabb b) {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y;
}

b32 phys_shapes_may_collide(const bmf_phys_world* w, i32 a, i32 b) {
    i32 body_a = phys_shape_bodies(w)[a], body_b = phys_shape_bodies(w)[b];
    if (body_a == body_b) return 0;
    u32 type_a = phys_body_flags(w)[body_a] & BODY_TYPE_MASK, type_b = phys_body_flags(w)[body_b] & BODY_TYPE_MASK;
    if (type_a != BMF_PHYS_DYNAMIC && type_b != BMF_PHYS_DYNAMIC) return 0;
    bmf_phys_filter fa = phys_filters(w)[a], fb = phys_filters(w)[b];
    if (fa.group != 0 && fa.group == fb.group) return fa.group > 0;
    return (fa.category & fb.mask) != 0 && (fb.category & fa.mask) != 0;
}

// Grid coordinate of v, clamped to the 22 bits a key holds.
static inline i32 phys_cell(f32 v, f32 inverse_size) {
    i32 c = bmf_f32_to_i32(bmf_floorf(v * inverse_size));
    return c < -PHYS_BROAD_CELL_BIAS ? -PHYS_BROAD_CELL_BIAS : c > PHYS_BROAD_CELL_BIAS - 1 ? PHYS_BROAD_CELL_BIAS - 1 : c;
}

static inline u64 phys_pair_key(i32 a, i32 b) {
    return a < b ? ((u64)(u32)a << 32) | (u32)b : ((u64)(u32)b << 32) | (u32)a;
}

phys_broad_result phys_broadphase(const bmf_phys_world* w, f32 dt, bmf_arena* arena) {
    phys_check(w);
    phys_broad_result r;
    bmf_memset(&r, 0, sizeof r);
    i32 n = w->shapes.live_count;
    r.pairs = (u64*)bmf_arena_push(arena, 8);
    if (n < 2) return r;
    const bmf_pool_slot* slots = phys_shape_slots(w);
    const bmf_aabb* boxes = phys_aabbs(w);

    // 1, 2: fat boxes by slot, extents for the median.
    bmf_aabb* fat = (bmf_aabb*)bmf_arena_push(arena, (i64)w->max_shapes * (i64)sizeof(bmf_aabb));
    u8* active = (u8*)bmf_arena_push(arena, (i64)w->max_shapes);   // the shape's body is simulated this step (1B-10)
    u32* extents = (u32*)bmf_arena_push(arena, (i64)n * 4);
    u32* extents_tmp = (u32*)bmf_arena_push(arena, (i64)n * 4);
    f32 margin = BMF_PHYS_SPECULATIVE_DISTANCE;
    for (i32 i = 0; i < n; i++) {
        i32 s = bmf_pool_dense_slot(slots, i);
        bmf_aabb box = boxes[s];
        box.min = bmf_v2_sub(box.min, bmf_v2_make(margin, margin));
        box.max = bmf_v2_add(box.max, bmf_v2_make(margin, margin));
        bmf_v2 sweep = bmf_v2_scale(phys_velocities(w)[phys_shape_bodies(w)[s]], dt);   // static bodies have velocity 0
        box.min = bmf_v2_add(box.min, bmf_v2_min(sweep, bmf_v2_make(0.0f, 0.0f)));
        box.max = bmf_v2_add(box.max, bmf_v2_max(sweep, bmf_v2_make(0.0f, 0.0f)));
        fat[s] = box;
        active[s] = (u8)phys_body_active(w, phys_shape_bodies(w)[s]);
        f32 extent = bmf_fmaxf(box.max.x - box.min.x, box.max.y - box.min.y);
        extents[i] = bmf_f32_bits(extent);
    }
    f32 cell = w->cell_size;
    if (cell <= 0.0f) {
        bmf_sort_u32(extents, 0, n, extents_tmp, 0);
        cell = 2.0f * bmf_f32_from_bits(extents[n / 2]);
        if (cell < 4.0f * margin) cell = 4.0f * margin;
    }
    f32 inverse = 1.0f / cell;
    r.cell_size = cell;

    // 3: cell ranges and keys; large shapes apart.
    i32* range = (i32*)bmf_arena_push(arena, (i64)n * 4 * 4);   // x0, x1, y0, y1 per dense index
    i32* large = (i32*)bmf_arena_push(arena, (i64)n * 4);
    i32 large_count = 0;
    i64 key_count = 0;
    for (i32 i = 0; i < n; i++) {
        bmf_aabb box = fat[bmf_pool_dense_slot(slots, i)];
        i32* q = range + i * 4;
        q[0] = phys_cell(box.min.x, inverse);
        q[1] = phys_cell(box.max.x, inverse);
        q[2] = phys_cell(box.min.y, inverse);
        q[3] = phys_cell(box.max.y, inverse);
        i64 cells = ((i64)q[1] - q[0] + 1) * ((i64)q[3] - q[2] + 1);
        if (cells > PHYS_BROAD_MAX_CELLS_PER_SHAPE) large[large_count++] = bmf_pool_dense_slot(slots, i);
        else key_count += cells;
    }
    BMF_ASSERT(key_count < (1ll << 30) && "phys_broadphase: too many grid keys");
    u64* keys = (u64*)bmf_arena_push(arena, (key_count > 0 ? key_count : 1) * 8);
    u64* keys_tmp = (u64*)bmf_arena_push(arena, (key_count > 0 ? key_count : 1) * 8);
    i64 k = 0;
    for (i32 i = 0; i < n; i++) {
        const i32* q = range + i * 4;
        if (((i64)q[1] - q[0] + 1) * ((i64)q[3] - q[2] + 1) > PHYS_BROAD_MAX_CELLS_PER_SHAPE) continue;
        u64 slot = (u64)(u32)bmf_pool_dense_slot(slots, i);
        for (i32 y = q[2]; y <= q[3]; y++)
            for (i32 x = q[0]; x <= q[1]; x++)
                keys[k++] = ((u64)(u32)(y + PHYS_BROAD_CELL_BIAS) << 42) | ((u64)(u32)(x + PHYS_BROAD_CELL_BIAS) << PHYS_BROAD_SLOT_BITS) | slot;
    }
    bmf_sort_u64(keys, 0, (i32)key_count, keys_tmp, 0);

    // 4: candidate pairs (upper bound first, so one push holds them), then sort and dedupe.
    i64 bound = (i64)large_count * n;
    for (i64 start = 0; start < key_count;) {
        i64 end = start + 1;
        while (end < key_count && (keys[end] >> PHYS_BROAD_SLOT_BITS) == (keys[start] >> PHYS_BROAD_SLOT_BITS)) end++;
        i64 run = end - start;
        bound += run * (run - 1) / 2;
        start = end;
    }
    BMF_ASSERT(bound < (1ll << 30) && "phys_broadphase: too many candidate pairs");
    u64* pairs = (u64*)bmf_arena_push(arena, (bound > 0 ? bound : 1) * 8);
    u64* pairs_tmp = (u64*)bmf_arena_push(arena, (bound > 0 ? bound : 1) * 8);
    i64 count = 0;
    u64 slot_mask = ((u64)1 << PHYS_BROAD_SLOT_BITS) - 1;
    for (i64 start = 0; start < key_count;) {
        i64 end = start + 1;
        while (end < key_count && (keys[end] >> PHYS_BROAD_SLOT_BITS) == (keys[start] >> PHYS_BROAD_SLOT_BITS)) end++;
        for (i64 i = start; i < end; i++) {
            i32 a = (i32)(keys[i] & slot_mask);
            for (i64 j = i + 1; j < end; j++) {
                i32 b = (i32)(keys[j] & slot_mask);
                if ((active[a] | active[b]) && phys_aabb_overlap(fat[a], fat[b]) && phys_shapes_may_collide(w, a, b)) pairs[count++] = phys_pair_key(a, b);
            }
        }
        start = end;
    }
    for (i32 l = 0; l < large_count; l++) {
        i32 a = large[l];
        for (i32 i = 0; i < n; i++) {
            i32 b = bmf_pool_dense_slot(slots, i);
            if (b == a) continue;
            if ((active[a] | active[b]) && phys_aabb_overlap(fat[a], fat[b]) && phys_shapes_may_collide(w, a, b)) pairs[count++] = phys_pair_key(a, b);
        }
    }
    BMF_ASSERT(count < (1ll << 31));
    bmf_sort_u64(pairs, 0, (i32)count, pairs_tmp, 0);
    i32 unique = 0;
    for (i64 i = 0; i < count; i++)
        if (unique == 0 || pairs[unique - 1] != pairs[i]) pairs[unique++] = pairs[i];
    r.pairs = pairs;
    r.pair_count = unique;
    r.large_count = large_count;
    return r;
}
