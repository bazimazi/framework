// phys_query.c: world queries (task 1B-09): raycasts, shape casts, point and box overlaps.
// Contracts in bmf.h (section Physics 2D, queries).
//
// Every query scans the live shapes in dense order with a box test first, then the exact test,
// and keeps the matches in the caller's array sorted by (fraction, shape slot) (overlaps: shape
// slot) with insertion, so the order never depends on creation history beyond the slots. Rays are
// exact in the shape's body frame (circles, capsules and rounded polygons as edges moved out by the
// radius plus vertex discs, sharp polygons by Cyrus-Beck clipping, segments); shape casts use
// conservative advancement (bmf_phys_shape_cast).
// Only IEEE basic operations and sqrt: deterministic, allowed in tick.
// bmf-lint: sim

static inline b32 phys_query_accepts(const bmf_phys_world* w, bmf_phys_filter query, i32 shape) {
    bmf_phys_filter f = phys_filters(w)[shape];
    if (query.group != 0 && query.group == f.group) return query.group > 0;
    return (query.category & f.mask) != 0 && (f.category & query.mask) != 0;
}

static inline bmf_phys_transform phys_query_shape_transform(const bmf_phys_world* w, i32 shape) {
    return phys_transforms(w)[phys_shape_bodies(w)[shape]];
}

// Inserts `hit` (of shape slot `slot`) into hits[0..*kept) sorted by (fraction, slot), keeping at
// most `capacity`.
static void phys_query_insert(const bmf_phys_world* w, bmf_phys_query_hit* hits, i32 capacity, i32* kept, bmf_phys_query_hit hit, i32 slot) {
    i32 at = *kept;
    while (at > 0) {
        const bmf_phys_query_hit* before = &hits[at - 1];
        i32 before_slot = bmf_pool_index(&w->shapes, phys_shape_slots(w), before->shape);
        if (before->fraction < hit.fraction || (before->fraction == hit.fraction && before_slot < slot)) break;
        at--;
    }
    if (at >= capacity) return;
    i32 last = *kept < capacity ? *kept : capacity - 1;
    for (i32 i = last; i > at; i--) hits[i] = hits[i - 1];
    hits[at] = hit;
    if (*kept < capacity) (*kept)++;
}

static void phys_query_insert_shape(const bmf_phys_world* w, bmf_handle* shapes, i32 capacity, i32* kept, i32 slot) {
    i32 at = *kept;
    while (at > 0 && bmf_pool_index(&w->shapes, phys_shape_slots(w), shapes[at - 1]) > slot) at--;
    if (at >= capacity) return;
    i32 last = *kept < capacity ? *kept : capacity - 1;
    for (i32 i = last; i > at; i--) shapes[i] = shapes[i - 1];
    shapes[at] = bmf_pool_handle_of(phys_shape_slots(w), slot);
    if (*kept < capacity) (*kept)++;
}

// Ray p + t d (t in [0, 1]) against a disc in the same frame: the entering t, or -1 (also when p
// is inside).
static f32 phys_ray_circle(bmf_v2 p, bmf_v2 d, bmf_v2 center, f32 radius) {
    bmf_v2 m = bmf_v2_sub(p, center);
    f32 c = bmf_v2_dot(m, m) - radius * radius;
    if (c <= 0.0f) return -1.0f;
    f32 a = bmf_v2_dot(d, d);
    if (a == 0.0f) return -1.0f;
    f32 b = bmf_v2_dot(m, d);
    f32 discriminant = b * b - a * c;
    if (b >= 0.0f || discriminant < 0.0f) return -1.0f;
    f32 t = (-b - bmf_sqrtf(discriminant)) / a;
    return t >= 0.0f && t <= 1.0f ? t : -1.0f;
}

// Ray against one shape in the shape's body frame (p, d local). Returns the fraction or -1, with
// the local normal in *normal.
static f32 phys_ray_shape_local(const bmf_phys_geometry* g, bmf_v2 p, bmf_v2 d, bmf_v2* normal) {
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE: {
        f32 t = phys_ray_circle(p, d, g->circle.center, g->circle.radius);
        if (t >= 0.0f) *normal = bmf_v2_normalize_or_zero(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, t)), g->circle.center));
        return t;
    }
    case BMF_PHYS_SHAPE_CAPSULE: {
        bmf_v2 p1 = g->capsule.center1, p2 = g->capsule.center2;
        f32 r = g->capsule.radius;
        bmf_v2 axis = bmf_v2_sub(p2, p1);
        f32 length = bmf_v2_length(axis);
        // Inside (within r of the core segment): no hit.
        f32 along = length > 0.0f ? bmf_clampf(bmf_v2_dot(bmf_v2_sub(p, p1), axis) / (length * length), 0.0f, 1.0f) : 0.0f;
        bmf_v2 closest = bmf_v2_add(p1, bmf_v2_scale(axis, along));
        if (bmf_v2_length(bmf_v2_sub(p, closest)) <= r) return -1.0f;
        f32 best = -1.0f;
        bmf_v2 best_normal = bmf_v2_make(0.0f, 0.0f);
        bmf_v2 ends[2] = { p1, p2 };
        for (i32 i = 0; i < 2; i++) {
            f32 t = phys_ray_circle(p, d, ends[i], r);
            if (t >= 0.0f && (best < 0.0f || t < best)) {
                best = t;
                best_normal = bmf_v2_normalize_or_zero(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, t)), ends[i]));
            }
        }
        if (length > 0.0f) {
            bmf_v2 u = bmf_v2_scale(axis, 1.0f / length);
            for (i32 side = 0; side < 2; side++) {
                bmf_v2 n = side == 0 ? bmf_v2_make(-u.y, u.x) : bmf_v2_make(u.y, -u.x);
                f32 denominator = bmf_v2_dot(n, d);
                if (denominator >= 0.0f) continue;
                bmf_v2 q = bmf_v2_add(p1, bmf_v2_scale(n, r));
                f32 t = bmf_v2_dot(n, bmf_v2_sub(q, p)) / denominator;
                if (t < 0.0f || t > 1.0f) continue;
                f32 s = bmf_v2_dot(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, t)), p1), u);
                if (s < 0.0f || s > length) continue;
                if (best < 0.0f || t < best) {
                    best = t;
                    best_normal = n;
                }
            }
        }
        if (best >= 0.0f) *normal = best_normal;
        return best;
    }
    case BMF_PHYS_SHAPE_POLYGON: {
        const bmf_phys_polygon* poly = &g->polygon;
        if (poly->radius > 0.0f) {
            // Rounded: the core grown by r is bounded by the edges moved out by r and discs of r at
            // the vertices. Inside (in the core or within r of an edge): no hit.
            f32 r = poly->radius;
            b32 in_core = 1;
            for (i32 i = 0; i < poly->count; i++) in_core &= bmf_v2_dot(poly->normals[i], bmf_v2_sub(p, poly->vertices[i])) <= 0.0f;
            if (in_core) return -1.0f;
            f32 best = -1.0f;
            bmf_v2 best_normal = bmf_v2_make(0.0f, 0.0f);
            for (i32 i = 0; i < poly->count; i++) {
                bmf_v2 v1 = poly->vertices[i], v2 = poly->vertices[i + 1 < poly->count ? i + 1 : 0];
                bmf_v2 e = bmf_v2_sub(v2, v1);
                f32 along = bmf_clampf(bmf_v2_dot(bmf_v2_sub(p, v1), e) / bmf_v2_dot(e, e), 0.0f, 1.0f);
                if (bmf_v2_length(bmf_v2_sub(p, bmf_v2_add(v1, bmf_v2_scale(e, along)))) <= r) return -1.0f;
                f32 tc = phys_ray_circle(p, d, v1, r);
                if (tc >= 0.0f && (best < 0.0f || tc < best)) {
                    best = tc;
                    best_normal = bmf_v2_normalize_or_zero(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, tc)), v1));
                }
                bmf_v2 n = poly->normals[i];
                f32 denominator = bmf_v2_dot(n, d);
                if (denominator >= 0.0f) continue;
                f32 t = bmf_v2_dot(n, bmf_v2_sub(bmf_v2_add(v1, bmf_v2_scale(n, r)), p)) / denominator;
                if (t < 0.0f || t > 1.0f) continue;
                f32 sa = bmf_v2_dot(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, t)), v1), e) / bmf_v2_dot(e, e);
                if (sa < 0.0f || sa > 1.0f) continue;
                if (best < 0.0f || t < best) {
                    best = t;
                    best_normal = n;
                }
            }
            if (best >= 0.0f) *normal = best_normal;
            return best;
        }
        // Cyrus-Beck clipping against the edge half-planes; entering edge = the hit.
        f32 lower = 0.0f, upper = 1.0f;
        i32 index = -1;
        for (i32 i = 0; i < poly->count; i++) {
            f32 numerator = bmf_v2_dot(poly->normals[i], bmf_v2_sub(poly->vertices[i], p));
            f32 denominator = bmf_v2_dot(poly->normals[i], d);
            if (denominator == 0.0f) {
                if (numerator < 0.0f) return -1.0f;
            } else if (denominator < 0.0f && numerator < lower * denominator) {
                lower = numerator / denominator;
                index = i;
            } else if (denominator > 0.0f && numerator < upper * denominator) {
                upper = numerator / denominator;
            }
            if (upper < lower) return -1.0f;
        }
        if (index < 0) return -1.0f;   // the ray starts inside
        *normal = poly->normals[index];
        return lower;
    }
    default: {   // segment (two-sided) and chain segment (from its solid, left side only)
        b32 chain = g->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT;
        const bmf_phys_segment* segment = chain ? &g->chain_segment.segment : &g->segment;
        bmf_v2 e = bmf_v2_sub(segment->point2, segment->point1);
        f32 length = bmf_v2_length(e);
        if (length == 0.0f) return -1.0f;
        bmf_v2 n = bmf_v2_make(-e.y / length, e.x / length);   // left
        f32 denominator = bmf_v2_dot(n, d);
        if (denominator == 0.0f || (chain && denominator > 0.0f)) return -1.0f;
        f32 t = bmf_v2_dot(n, bmf_v2_sub(segment->point1, p)) / denominator;
        if (t < 0.0f || t > 1.0f) return -1.0f;
        f32 s = bmf_v2_dot(bmf_v2_sub(bmf_v2_add(p, bmf_v2_scale(d, t)), segment->point1), e) / (length * length);
        if (s < 0.0f || s > 1.0f) return -1.0f;
        *normal = denominator > 0.0f ? bmf_v2_scale(n, -1.0f) : n;
        return t;
    }
    }
}

i32 bmf_phys_raycast(const bmf_phys_world* world, bmf_v2 origin, bmf_v2 translation, bmf_phys_filter filter, bmf_phys_query_hit* hits, i32 capacity) {
    phys_check(world);
    BMF_ASSERT(phys_finite_v2(origin) && phys_finite_v2(translation) && capacity >= 0 && (hits || capacity == 0) && "bmf_phys_raycast: finite ray, capacity >= 0");
    bmf_v2 end = bmf_v2_add(origin, translation);
    bmf_aabb ray_box = { bmf_v2_min(origin, end), bmf_v2_max(origin, end) };
    const bmf_pool_slot* slots = phys_shape_slots(world);
    i32 total = 0, kept = 0;
    for (i32 i = 0; i < world->shapes.live_count; i++) {
        i32 s = bmf_pool_dense_slot(slots, i);
        bmf_aabb box = phys_aabbs(world)[s];
        if (ray_box.max.x < box.min.x || box.max.x < ray_box.min.x || ray_box.max.y < box.min.y || box.max.y < ray_box.min.y) continue;
        if ((phys_shape_flags(world)[s] & SHAPE_SENSOR) || !phys_query_accepts(world, filter, s)) continue;
        const bmf_phys_geometry* g = &phys_geometries(world)[s];
        bmf_phys_transform x = phys_query_shape_transform(world, s);
        bmf_phys_query_hit hit;
        bmf_v2 p = bmf_phys_transform_point_inverse(x, origin);
        bmf_v2 d = bmf_rot_apply_inverse(x.rotation, translation);
        bmf_v2 normal_local;
        f32 t = phys_ray_shape_local(g, p, d, &normal_local);
        if (t < 0.0f) continue;
        hit.point = bmf_v2_add(origin, bmf_v2_scale(translation, t));
        hit.normal = bmf_rot_apply(x.rotation, normal_local);
        hit.fraction = t;
        hit.shape = bmf_pool_handle_of(slots, s);
        hit.body = bmf_pool_handle_of(phys_body_slots(world), phys_shape_bodies(world)[s]);
        total++;
        phys_query_insert(world, hits, capacity, &kept, hit, s);
    }
    return total;
}

b32 bmf_phys_raycast_closest(const bmf_phys_world* world, bmf_v2 origin, bmf_v2 translation, bmf_phys_filter filter, bmf_phys_query_hit* hit) {
    BMF_ASSERT(hit && "bmf_phys_raycast_closest: hit");
    bmf_phys_query_hit first;
    if (bmf_phys_raycast(world, origin, translation, filter, &first, 1) == 0) return 0;
    *hit = first;
    return 1;
}

i32 bmf_phys_cast_shape(const bmf_phys_world* world, const bmf_phys_geometry* geometry, bmf_phys_transform transform, bmf_v2 translation,
                        bmf_phys_filter filter, bmf_phys_query_hit* hits, i32 capacity) {
    phys_check(world);
    BMF_ASSERT(geometry && phys_finite_v2(transform.position) && phys_finite_v2(translation) && capacity >= 0 && (hits || capacity == 0) &&
               "bmf_phys_cast_shape: geometry, finite pose and translation, capacity >= 0");
    bmf_aabb start = bmf_phys_geometry_aabb(geometry, transform);
    bmf_phys_transform moved = { bmf_v2_add(transform.position, translation), transform.rotation };
    bmf_aabb sweep = bmf_aabb_union(start, bmf_phys_geometry_aabb(geometry, moved));
    bmf_phys_proxy cast_proxy = bmf_phys_proxy_make(geometry);
    bmf_v2 centroid = bmf_v2_make(0.0f, 0.0f);   // of the cast shape's core points, at the start
    for (i32 k = 0; k < cast_proxy.count; k++) centroid = bmf_v2_add(centroid, cast_proxy.points[k]);
    centroid = bmf_phys_transform_point(transform, bmf_v2_scale(centroid, 1.0f / (f32)cast_proxy.count));
    const bmf_pool_slot* slots = phys_shape_slots(world);
    i32 total = 0, kept = 0;
    for (i32 i = 0; i < world->shapes.live_count; i++) {
        i32 s = bmf_pool_dense_slot(slots, i);
        bmf_aabb box = phys_aabbs(world)[s];
        if (sweep.max.x < box.min.x || box.max.x < sweep.min.x || sweep.max.y < box.min.y || box.max.y < sweep.min.y) continue;
        if ((phys_shape_flags(world)[s] & SHAPE_SENSOR) || !phys_query_accepts(world, filter, s)) continue;
        const bmf_phys_geometry* g = &phys_geometries(world)[s];
        bmf_phys_transform x = phys_query_shape_transform(world, s);
        if (g->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {   // one-sided: skip when starting behind it
            bmf_v2 p1 = bmf_phys_transform_point(x, g->chain_segment.segment.point1), p2 = bmf_phys_transform_point(x, g->chain_segment.segment.point2);
            bmf_v2 e = bmf_v2_sub(p2, p1);
            if (e.x * (centroid.y - p1.y) - e.y * (centroid.x - p1.x) < 0.0f) continue;
        }
        bmf_phys_proxy shape_proxy = bmf_phys_proxy_make(g);
        bmf_phys_shape_cast_result cast = bmf_phys_shape_cast(&shape_proxy, x, &cast_proxy, transform, translation, 1.0f, 0.0f);
        if (!cast.hit) continue;
        bmf_phys_query_hit hit;
        hit.shape = bmf_pool_handle_of(slots, s);
        hit.body = bmf_pool_handle_of(phys_body_slots(world), phys_shape_bodies(world)[s]);
        hit.point = cast.point;
        hit.normal = cast.normal;
        hit.fraction = cast.fraction;
        total++;
        phys_query_insert(world, hits, capacity, &kept, hit, s);
    }
    return total;
}

i32 bmf_phys_overlap_point(const bmf_phys_world* world, bmf_v2 point, bmf_phys_filter filter, bmf_handle* shapes, i32 capacity) {
    phys_check(world);
    BMF_ASSERT(phys_finite_v2(point) && capacity >= 0 && (shapes || capacity == 0) && "bmf_phys_overlap_point: finite point, capacity >= 0");
    bmf_phys_proxy dot;
    bmf_memset(&dot, 0, sizeof dot);
    dot.count = 1;
    bmf_phys_transform at = { point, bmf_rot_identity() };
    const bmf_pool_slot* slots = phys_shape_slots(world);
    i32 total = 0, kept = 0;
    for (i32 i = 0; i < world->shapes.live_count; i++) {
        i32 s = bmf_pool_dense_slot(slots, i);
        bmf_aabb box = phys_aabbs(world)[s];
        if (point.x < box.min.x || point.x > box.max.x || point.y < box.min.y || point.y > box.max.y) continue;
        if (!phys_query_accepts(world, filter, s)) continue;
        bmf_phys_proxy shape_proxy = bmf_phys_proxy_make(&phys_geometries(world)[s]);
        if (bmf_phys_distance(&shape_proxy, phys_query_shape_transform(world, s), &dot, at, 1).distance > 0.0f) continue;
        total++;
        phys_query_insert_shape(world, shapes, capacity, &kept, s);
    }
    return total;
}

i32 bmf_phys_overlap_aabb(const bmf_phys_world* world, bmf_aabb query, bmf_phys_filter filter, bmf_handle* shapes, i32 capacity) {
    phys_check(world);
    BMF_ASSERT(phys_finite_v2(query.min) && phys_finite_v2(query.max) && query.min.x <= query.max.x && query.min.y <= query.max.y &&
               capacity >= 0 && (shapes || capacity == 0) && "bmf_phys_overlap_aabb: finite box with min <= max, capacity >= 0");
    const bmf_pool_slot* slots = phys_shape_slots(world);
    i32 total = 0, kept = 0;
    for (i32 i = 0; i < world->shapes.live_count; i++) {
        i32 s = bmf_pool_dense_slot(slots, i);
        bmf_aabb box = phys_aabbs(world)[s];
        if (query.max.x < box.min.x || box.max.x < query.min.x || query.max.y < box.min.y || box.max.y < query.min.y) continue;
        if (!phys_query_accepts(world, filter, s)) continue;
        total++;
        phys_query_insert_shape(world, shapes, capacity, &kept, s);
    }
    return total;
}

// Joint picking (2-06): joints are not shapes, so this scans the live joints in dense order and
// keeps the matches sorted by (squared distance from the point to the link, joint slot).
i32 bmf_phys_overlap_joints(const bmf_phys_world* world, bmf_v2 point, f32 radius, bmf_handle* joints, i32 capacity) {
    phys_check(world);
    BMF_ASSERT(phys_finite_v2(point) && radius >= 0.0f && phys_finite(radius) && capacity >= 0 && (joints || capacity == 0) &&
               "bmf_phys_overlap_joints: finite point, radius >= 0, capacity >= 0");
    if (world->max_joints == 0) return 0;
    const bmf_pool_slot* slots = phys_joint_slots(world);
    f32 limit = radius * radius;
    i32 total = 0, kept = 0;
    for (i32 i = 0; i < world->joints.live_count; i++) {
        i32 j = bmf_pool_dense_slot(slots, i);
        bmf_v2 a, b;
        phys_joint_anchors(world, j, &a, &b);
        f32 d2 = bmf_phys_segment_distance(a, b, point, point).distance_squared;
        if (d2 > limit) continue;
        total++;
        // Insert by (d2, slot); the kept ones' distances are recomputed (O(capacity) per match).
        i32 at = kept;
        while (at > 0) {
            i32 before = bmf_pool_index(&world->joints, slots, joints[at - 1]);
            bmf_v2 ba, bb;
            phys_joint_anchors(world, before, &ba, &bb);
            f32 before_d2 = bmf_phys_segment_distance(ba, bb, point, point).distance_squared;
            if (before_d2 < d2 || (before_d2 == d2 && before < j)) break;
            at--;
        }
        if (at >= capacity) continue;
        i32 last = kept < capacity ? kept : capacity - 1;
        for (i32 k = last; k > at; k--) joints[k] = joints[k - 1];
        joints[at] = bmf_pool_handle_of(slots, j);
        if (kept < capacity) kept++;
    }
    return total;
}
