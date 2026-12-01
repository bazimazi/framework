// phys_distance.c: segment distance, GJK distance and shape casts (task 1B-02). Contracts are in
// physics2d.h. Simulation code: deterministic math only (D-37).
//
// GJK (Gilbert, Johnson, Keerthi 1988) as commonly described for 2D: the simplex (1..3 points of
// the Minkowski difference B - A) is reduced to the feature closest to the origin by Voronoi
// region tests on barycentric coordinates; the next support point is taken perpendicular to an
// edge simplex (more robust than the negated closest point). It stops when the simplex encloses
// the origin (overlap), the direction vanishes (touching) or a support pair repeats (converged).

bmf_phys_segment_distance_result bmf_phys_segment_distance(bmf_v2 p1, bmf_v2 q1, bmf_v2 p2, bmf_v2 q2) {
    bmf_phys_segment_distance_result result;
    bmf_v2 d1 = bmf_v2_sub(q1, p1), d2 = bmf_v2_sub(q2, p2), r = bmf_v2_sub(p1, p2);
    f32 dd1 = bmf_v2_dot(d1, d1), dd2 = bmf_v2_dot(d2, d2);
    f32 rd1 = bmf_v2_dot(r, d1), rd2 = bmf_v2_dot(r, d2);
    const f32 epsilon_sq = 1e-12f;   // squared length below which a segment counts as a point
    f32 f1 = 0.0f, f2 = 0.0f;
    if (dd1 < epsilon_sq && dd2 < epsilon_sq) {
        // two points
    } else if (dd1 < epsilon_sq) {
        f2 = bmf_clampf(rd2 / dd2, 0.0f, 1.0f);
    } else if (dd2 < epsilon_sq) {
        f1 = bmf_clampf(-rd1 / dd1, 0.0f, 1.0f);
    } else {
        // Minimize |p1 + f1 d1 - p2 - f2 d2|: f1 from the unclamped solution (0 when parallel),
        // then f2 from f1, re-solving f1 when f2 had to be clamped.
        f32 d12 = bmf_v2_dot(d1, d2);
        f32 denominator = dd1 * dd2 - d12 * d12;
        f1 = denominator > 0.0f ? bmf_clampf((d12 * rd2 - rd1 * dd2) / denominator, 0.0f, 1.0f) : 0.0f;
        f2 = (d12 * f1 + rd2) / dd2;
        if (f2 < 0.0f) {
            f2 = 0.0f;
            f1 = bmf_clampf(-rd1 / dd1, 0.0f, 1.0f);
        } else if (f2 > 1.0f) {
            f2 = 1.0f;
            f1 = bmf_clampf((d12 - rd1) / dd1, 0.0f, 1.0f);
        }
    }
    result.fraction1 = f1;
    result.fraction2 = f2;
    result.closest1 = bmf_v2_add_scaled(p1, d1, f1);
    result.closest2 = bmf_v2_add_scaled(p2, d2, f2);
    result.distance_squared = bmf_v2_distance_sq(result.closest1, result.closest2);
    return result;
}

bmf_phys_proxy bmf_phys_proxy_make(const bmf_phys_geometry* geometry) {
    bmf_phys_proxy proxy = { 0 };
    switch (geometry->type) {
        case BMF_PHYS_SHAPE_CIRCLE:
            proxy.points[0] = geometry->circle.center;
            proxy.count = 1;
            proxy.radius = geometry->circle.radius;
            break;
        case BMF_PHYS_SHAPE_CAPSULE:
            proxy.points[0] = geometry->capsule.center1;
            proxy.points[1] = geometry->capsule.center2;
            proxy.count = 2;
            proxy.radius = geometry->capsule.radius;
            break;
        case BMF_PHYS_SHAPE_POLYGON:
            for (i32 i = 0; i < geometry->polygon.count; i++) proxy.points[i] = geometry->polygon.vertices[i];
            proxy.count = geometry->polygon.count;
            proxy.radius = geometry->polygon.radius;
            break;
        case BMF_PHYS_SHAPE_SEGMENT:
            proxy.points[0] = geometry->segment.point1;
            proxy.points[1] = geometry->segment.point2;
            proxy.count = 2;
            break;
        default:
            proxy.points[0] = geometry->chain_segment.segment.point1;
            proxy.points[1] = geometry->chain_segment.segment.point2;
            proxy.count = 2;
            break;
    }
    return proxy;
}

// ---------------------------------------------------------------- GJK

typedef struct phys_simplex_vertex {
    bmf_v2 wa, wb, w;   // support points of A and B (A's frame), w = wb - wa
    f32 a;              // barycentric weight of the closest point
    i32 index_a, index_b;
} phys_simplex_vertex;

typedef struct phys_simplex { phys_simplex_vertex v[3]; i32 count; } phys_simplex;

// Index of the point with the largest projection on d (the first one on ties).
static i32 phys_support_index(const bmf_v2* points, i32 count, bmf_v2 d) {
    i32 best = 0;
    f32 best_value = bmf_v2_dot(points[0], d);
    for (i32 i = 1; i < count; i++) {
        f32 value = bmf_v2_dot(points[i], d);
        if (value > best_value) { best = i; best_value = value; }
    }
    return best;
}

// Closest feature of the segment simplex w1 w2 to the origin.
static void phys_simplex_solve2(phys_simplex* s) {
    bmf_v2 w1 = s->v[0].w, w2 = s->v[1].w;
    bmf_v2 e12 = bmf_v2_sub(w2, w1);
    f32 d12_2 = -bmf_v2_dot(w1, e12);   // weight of w2 (unnormalized)
    if (d12_2 <= 0.0f) { s->v[0].a = 1.0f; s->count = 1; return; }   // w1 region
    f32 d12_1 = bmf_v2_dot(w2, e12);    // weight of w1
    if (d12_1 <= 0.0f) { s->v[1].a = 1.0f; s->v[0] = s->v[1]; s->count = 1; return; }   // w2 region
    f32 inverse = 1.0f / (d12_1 + d12_2);
    s->v[0].a = d12_1 * inverse;
    s->v[1].a = d12_2 * inverse;
    s->count = 2;
}

// Closest feature of the triangle simplex w1 w2 w3 to the origin: vertex, edge or interior.
static void phys_simplex_solve3(phys_simplex* s) {
    bmf_v2 w1 = s->v[0].w, w2 = s->v[1].w, w3 = s->v[2].w;
    bmf_v2 e12 = bmf_v2_sub(w2, w1);
    f32 d12_1 = bmf_v2_dot(w2, e12), d12_2 = -bmf_v2_dot(w1, e12);
    bmf_v2 e13 = bmf_v2_sub(w3, w1);
    f32 d13_1 = bmf_v2_dot(w3, e13), d13_2 = -bmf_v2_dot(w1, e13);
    bmf_v2 e23 = bmf_v2_sub(w3, w2);
    f32 d23_1 = bmf_v2_dot(w3, e23), d23_2 = -bmf_v2_dot(w2, e23);
    f32 n123 = bmf_v2_cross(e12, e13);
    f32 d123_1 = n123 * bmf_v2_cross(w2, w3);
    f32 d123_2 = n123 * bmf_v2_cross(w3, w1);
    f32 d123_3 = n123 * bmf_v2_cross(w1, w2);

    if (d12_2 <= 0.0f && d13_2 <= 0.0f) { s->v[0].a = 1.0f; s->count = 1; return; }   // w1
    if (d12_1 > 0.0f && d12_2 > 0.0f && d123_3 <= 0.0f) {                              // edge 12
        f32 inverse = 1.0f / (d12_1 + d12_2);
        s->v[0].a = d12_1 * inverse;
        s->v[1].a = d12_2 * inverse;
        s->count = 2;
        return;
    }
    if (d13_1 > 0.0f && d13_2 > 0.0f && d123_2 <= 0.0f) {                              // edge 13
        f32 inverse = 1.0f / (d13_1 + d13_2);
        s->v[0].a = d13_1 * inverse;
        s->v[2].a = d13_2 * inverse;
        s->v[1] = s->v[2];
        s->count = 2;
        return;
    }
    if (d12_1 <= 0.0f && d23_2 <= 0.0f) { s->v[1].a = 1.0f; s->v[0] = s->v[1]; s->count = 1; return; }   // w2
    if (d13_1 <= 0.0f && d23_1 <= 0.0f) { s->v[2].a = 1.0f; s->v[0] = s->v[2]; s->count = 1; return; }   // w3
    if (d23_1 > 0.0f && d23_2 > 0.0f && d123_1 <= 0.0f) {                              // edge 23
        f32 inverse = 1.0f / (d23_1 + d23_2);
        s->v[1].a = d23_1 * inverse;
        s->v[2].a = d23_2 * inverse;
        s->v[0] = s->v[2];   // slot 0 = w3, slot 1 = w2 (each with its weight)
        s->count = 2;
        return;
    }
    f32 inverse = 1.0f / (d123_1 + d123_2 + d123_3);                                     // interior
    s->v[0].a = d123_1 * inverse;
    s->v[1].a = d123_2 * inverse;
    s->v[2].a = d123_3 * inverse;
    s->count = 3;
}

bmf_phys_distance_result bmf_phys_distance(const bmf_phys_proxy* a, bmf_phys_transform xa, const bmf_phys_proxy* b, bmf_phys_transform xb, b32 use_radii) {
    BMF_ASSERT(a->count >= 1 && a->count <= BMF_PHYS_MAX_POLYGON_VERTICES && b->count >= 1 && b->count <= BMF_PHYS_MAX_POLYGON_VERTICES);
    bmf_phys_distance_result result = { 0 };
    // Work in A's frame: B's points moved there once.
    bmf_phys_transform relative = bmf_phys_transform_inverse_mul(xa, xb);
    bmf_v2 points_b[BMF_PHYS_MAX_POLYGON_VERTICES];
    for (i32 i = 0; i < b->count; i++) points_b[i] = bmf_phys_transform_point(relative, b->points[i]);

    phys_simplex s;
    s.v[0].index_a = 0;
    s.v[0].index_b = 0;
    s.v[0].wa = a->points[0];
    s.v[0].wb = points_b[0];
    s.v[0].w = bmf_v2_sub(s.v[0].wb, s.v[0].wa);
    s.v[0].a = 1.0f;
    s.count = 1;

    const i32 max_iterations = 20;
    i32 iteration = 0;
    while (iteration < max_iterations) {
        i32 saved_a[3], saved_b[3], saved_count = s.count;
        for (i32 i = 0; i < s.count; i++) { saved_a[i] = s.v[i].index_a; saved_b[i] = s.v[i].index_b; }

        if (s.count == 2) phys_simplex_solve2(&s);
        else if (s.count == 3) phys_simplex_solve3(&s);
        if (s.count == 3) break;   // the origin is inside: overlap

        bmf_v2 d;
        if (s.count == 1) {
            d = bmf_v2_neg(s.v[0].w);
        } else {
            bmf_v2 e = bmf_v2_sub(s.v[1].w, s.v[0].w);
            f32 side = bmf_v2_cross(e, bmf_v2_neg(s.v[0].w));
            d = side > 0.0f ? bmf_v2_make(-e.y, e.x) : bmf_v2_make(e.y, -e.x);   // toward the origin
        }
        if (bmf_v2_dot(d, d) < 1e-24f) break;   // the origin is on the simplex: touching

        phys_simplex_vertex* v = &s.v[s.count];
        v->index_a = phys_support_index(a->points, a->count, bmf_v2_neg(d));
        v->index_b = phys_support_index(points_b, b->count, d);
        v->wa = a->points[v->index_a];
        v->wb = points_b[v->index_b];
        v->w = bmf_v2_sub(v->wb, v->wa);
        iteration++;

        b32 duplicate = 0;
        for (i32 i = 0; i < saved_count; i++) duplicate |= saved_a[i] == v->index_a && saved_b[i] == v->index_b;
        if (duplicate) break;   // no progress: converged
        s.count++;
    }

    bmf_v2 pa, pb;
    if (s.count == 1) {
        pa = s.v[0].wa;
        pb = s.v[0].wb;
    } else if (s.count == 2) {
        pa = bmf_v2_add(bmf_v2_scale(s.v[0].wa, s.v[0].a), bmf_v2_scale(s.v[1].wa, s.v[1].a));
        pb = bmf_v2_add(bmf_v2_scale(s.v[0].wb, s.v[0].a), bmf_v2_scale(s.v[1].wb, s.v[1].a));
    } else {
        pa = bmf_v2_add(bmf_v2_add(bmf_v2_scale(s.v[0].wa, s.v[0].a), bmf_v2_scale(s.v[1].wa, s.v[1].a)), bmf_v2_scale(s.v[2].wa, s.v[2].a));
        pb = pa;
    }
    f32 distance = bmf_v2_distance(pa, pb);
    bmf_v2 normal = distance > 0.0f ? bmf_v2_div(bmf_v2_sub(pb, pa), distance) : bmf_v2_make(0.0f, 0.0f);
    if (use_radii) {
        f32 radii = a->radius + b->radius;
        if (distance > radii && distance > 0.0f) {
            distance -= radii;
            pa = bmf_v2_add_scaled(pa, normal, a->radius);
            pb = bmf_v2_add_scaled(pb, normal, -b->radius);
        } else {
            bmf_v2 middle = bmf_v2_scale(bmf_v2_add(pa, pb), 0.5f);
            pa = middle;
            pb = middle;
            distance = 0.0f;
        }
    }
    result.point_a = bmf_phys_transform_point(xa, pa);
    result.point_b = bmf_phys_transform_point(xa, pb);
    result.normal = bmf_rot_apply(xa.rotation, normal);
    result.distance = distance;
    result.iterations = iteration;
    return result;
}

// ---------------------------------------------------------------- shape cast

bmf_phys_shape_cast_result bmf_phys_shape_cast(const bmf_phys_proxy* a, bmf_phys_transform xa, const bmf_phys_proxy* b, bmf_phys_transform xb,
                                               bmf_v2 translation_b, f32 max_fraction, f32 target_separation) {
    bmf_phys_shape_cast_result result = { 0 };
    const f32 tolerance = 0.25f * BMF_PHYS_LINEAR_SLOP;
    const i32 max_iterations = 32;
    f32 radii = a->radius + b->radius;
    f32 fraction = 0.0f;
    for (i32 iteration = 0; iteration <= max_iterations; iteration++) {
        bmf_phys_transform moved = xb;
        moved.position = bmf_v2_add_scaled(xb.position, translation_b, fraction);
        bmf_phys_distance_result d = bmf_phys_distance(a, xa, b, moved, 0);
        f32 gap = d.distance - radii;
        b32 converged = gap <= target_separation + tolerance;
        if (iteration == max_iterations) converged = gap < target_separation + BMF_PHYS_LINEAR_SLOP;   // cap: only if close
        result.iterations = iteration + 1;
        if (converged) {
            bmf_v2 normal = d.normal;
            if (d.distance == 0.0f) normal = bmf_v2_neg(bmf_v2_normalize_or_zero(translation_b));   // cores overlap
            result.hit = 1;
            result.fraction = fraction;
            result.normal = normal;
            result.point = bmf_v2_add_scaled(d.point_a, normal, a->radius);
            return result;
        }
        if (iteration == max_iterations) break;
        // The gap shrinks at rate -dot(translation, normal) per unit fraction (at most, as the gap
        // is convex in the fraction): advance so the linearized gap reaches the target.
        f32 approach = -bmf_v2_dot(translation_b, d.normal);
        if (approach <= 0.0f) break;   // moving apart or sideways: no hit
        fraction += (gap - target_separation) / approach;
        if (fraction > max_fraction) break;
    }
    result.hit = 0;
    result.fraction = 0.0f;
    return result;
}
