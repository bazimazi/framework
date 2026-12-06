// test_phys_query.c: world queries (task 1B-09) against brute-force references: random worlds of
// every shape kind (circles, capsules, sharp, rounded and hull polygons, segments, chain segments)
// on static and dynamic bodies at random poses; rays, shape casts, points and boxes are checked
// against references that march and bisect with independent inside tests. Also filters, sensors,
// capacity truncation and result order. Uses tests/physics/test_phys_world.c's helpers.

typedef struct query_test_state {
    BMF_PHYS_DECL(64, 96, 0, 256) phys;
} query_test_state;
static query_test_state query_test_world;

// A random world of 40 shapes in [-10, 10]^2; the last few are sensors or of category 2.
static bmf_phys_world* query_test_build(bmf_rng* rng) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 64;
    d.max_shapes = 96;
    d.max_joints = 0;
    d.max_contacts = 256;
    bmf_phys_init(&query_test_world.phys.world, sizeof query_test_world.phys, &d);
    bmf_phys_world* w = &query_test_world.phys.world;
    for (i32 i = 0; i < 40; i++) {
        bmf_phys_body_desc bd = bmf_phys_body_desc_default();
        i32 kind = i % 7;
        bd.type = (kind >= 5 || i % 3 == 0) ? BMF_PHYS_BODY_STATIC : BMF_PHYS_BODY_DYNAMIC;   // segments and chains on static bodies
        f32 position_y = bmf_rng_range_f32(rng, -10.0f, 10.0f);   // y first: the order win64 always drew in (3-22c)
        f32 position_x = bmf_rng_range_f32(rng, -10.0f, 10.0f);
        bd.position = bmf_v2_make(position_x, position_y);
        bd.angle = bmf_rng_range_f32(rng, -BMF_PI, BMF_PI);
        bmf_handle body = bmf_phys_body_create(w, &bd);
        bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
        f32 size = bmf_rng_range_f32(rng, 0.3f, 1.5f);
        if (kind == 0) sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(bmf_rng_range_f32(rng, -0.5f, 0.5f), 0.0f), size);
        else if (kind == 1) sd.geometry = bmf_phys_geometry_capsule(bmf_v2_make(-size, 0.0f), bmf_v2_make(size, 0.2f), 0.3f * size);
        else if (kind == 2) sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(size, 0.5f * size));
        else if (kind == 3) sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_rounded_box(0.7f * size, 0.4f * size, 0.2f * size));
        else if (kind == 4) {
            bmf_v2 points[6];
            for (i32 k = 0; k < 6; k++) {
                f32 a = 2.0f * BMF_PI * (f32)k / 6.0f + bmf_rng_range_f32(rng, -0.3f, 0.3f);
                points[k] = bmf_v2_scale(bmf_v2_make(bmf_cosf(a), bmf_sinf(a)), size * bmf_rng_range_f32(rng, 0.7f, 1.0f));
            }
            bmf_phys_hull hull = bmf_phys_hull_compute(points, 6);
            sd.geometry = hull.count >= 3 ? bmf_phys_geometry_polygon(bmf_phys_polygon_make(&hull, 0.0f)) : bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), size);
        } else if (kind == 5) {
            sd.geometry = bmf_phys_geometry_segment(bmf_v2_make(-2.0f * size, 0.0f), bmf_v2_make(2.0f * size, 0.0f));
        } else {
            bmf_v2 points[3] = { { -2.0f * size, 0.0f }, { 0.0f, -0.3f * size }, { 2.0f * size, 0.0f } };
            bmf_phys_chain_create(w, body, points, 3, 0, &sd);
            continue;
        }
        sd.sensor = i >= 36 && i < 38;
        if (i >= 38) sd.filter.category = 2u;
        bmf_phys_shape_create(w, body, &sd);
    }
    return w;
}

// Independent inside test (exact per kind, in the shape's frame): 1 when p is inside or on the surface.
static b32 query_test_inside(const bmf_phys_geometry* g, bmf_phys_transform x, bmf_v2 world_point) {
    bmf_v2 p = bmf_phys_transform_point_inverse(x, world_point);
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE: return bmf_v2_length(bmf_v2_sub(p, g->circle.center)) <= g->circle.radius;
    case BMF_PHYS_SHAPE_CAPSULE: {
        bmf_v2 a = g->capsule.center1, e = bmf_v2_sub(g->capsule.center2, a);
        f32 t = bmf_clampf(bmf_v2_dot(bmf_v2_sub(p, a), e) / bmf_v2_dot(e, e), 0.0f, 1.0f);
        return bmf_v2_length(bmf_v2_sub(p, bmf_v2_add(a, bmf_v2_scale(e, t)))) <= g->capsule.radius;
    }
    case BMF_PHYS_SHAPE_POLYGON: {
        const bmf_phys_polygon* poly = &g->polygon;
        b32 inside_core = 1;
        for (i32 i = 0; i < poly->count; i++) inside_core &= bmf_v2_dot(poly->normals[i], bmf_v2_sub(p, poly->vertices[i])) <= 0.0f;
        if (inside_core) return 1;
        if (poly->radius == 0.0f) return 0;
        for (i32 i = 0; i < poly->count; i++) {   // within the radius of an edge
            bmf_v2 a = poly->vertices[i], e = bmf_v2_sub(poly->vertices[(i + 1) % poly->count], a);
            f32 t = bmf_clampf(bmf_v2_dot(bmf_v2_sub(p, a), e) / bmf_v2_dot(e, e), 0.0f, 1.0f);
            if (bmf_v2_length(bmf_v2_sub(p, bmf_v2_add(a, bmf_v2_scale(e, t)))) <= poly->radius) return 1;
        }
        return 0;
    }
    default: return 0;   // segments have no area
    }
}

// Reference ray fraction for one shape: area shapes by marching 2 000 samples and bisecting the
// first inside one (a ray starting inside: no hit); segments by the side change between samples
// (chains only from the solid, left side). -1 when no sample hits.
static f32 query_test_reference_ray(const bmf_phys_geometry* g, bmf_phys_transform x, bmf_v2 origin, bmf_v2 translation) {
    enum { SAMPLES = 2000 };
    if (g->type == BMF_PHYS_SHAPE_SEGMENT || g->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {
        const bmf_phys_segment* s = g->type == BMF_PHYS_SHAPE_SEGMENT ? &g->segment : &g->chain_segment.segment;
        bmf_v2 p1 = bmf_phys_transform_point(x, s->point1), p2 = bmf_phys_transform_point(x, s->point2);
        bmf_v2 e = bmf_v2_sub(p2, p1);
        f32 side0 = e.x * (origin.y - p1.y) - e.y * (origin.x - p1.x);
        if (g->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT && side0 <= 0.0f) return -1.0f;
        f32 lo = 0.0f;
        for (i32 k = 1; k <= SAMPLES; k++) {
            f32 t = (f32)k / (f32)SAMPLES;
            bmf_v2 q = bmf_v2_add(origin, bmf_v2_scale(translation, t));
            f32 side = e.x * (q.y - p1.y) - e.y * (q.x - p1.x);
            if ((side0 > 0.0f) != (side > 0.0f)) {
                f32 hi = t;
                for (i32 b = 0; b < 40; b++) {
                    f32 mid = 0.5f * (lo + hi);
                    bmf_v2 m = bmf_v2_add(origin, bmf_v2_scale(translation, mid));
                    f32 side_mid = e.x * (m.y - p1.y) - e.y * (m.x - p1.x);
                    if ((side0 > 0.0f) != (side_mid > 0.0f)) hi = mid; else lo = mid;
                }
                bmf_v2 hit = bmf_v2_add(origin, bmf_v2_scale(translation, hi));
                f32 along = bmf_v2_dot(bmf_v2_sub(hit, p1), e) / bmf_v2_dot(e, e);
                return along >= 0.0f && along <= 1.0f ? hi : -1.0f;
            }
            lo = t;
        }
        return -1.0f;
    }
    if (query_test_inside(g, x, origin)) return -1.0f;
    f32 lo = 0.0f;
    for (i32 k = 1; k <= SAMPLES; k++) {
        f32 t = (f32)k / (f32)SAMPLES;
        if (query_test_inside(g, x, bmf_v2_add(origin, bmf_v2_scale(translation, t)))) {
            f32 hi = t;
            for (i32 b = 0; b < 40; b++) {
                f32 mid = 0.5f * (lo + hi);
                if (query_test_inside(g, x, bmf_v2_add(origin, bmf_v2_scale(translation, mid)))) hi = mid; else lo = mid;
            }
            return hi;
        }
        lo = t;
    }
    return -1.0f;
}

static b32 query_test_filter_ok(const bmf_phys_world* w, i32 slot, bmf_phys_filter q) {
    bmf_phys_filter f = phys_filters(w)[slot];
    return (q.category & f.mask) != 0 && (f.category & q.mask) != 0;
}

// ---------------------------------------------------------------- physics.query.raycast
static void test_phys_query_raycast(bmf_test* t) {
    bmf_rng rng;
    bmf_rng_seed(&rng, 0x9A7u, 5u);
    i32 rays = 0, hits_checked = 0, grazes = 0, missing = 0, extra = 0, order_errors = 0, normal_errors = 0;
    f32 worst = 0.0f;
    for (i32 world_index = 0; world_index < 8; world_index++) {
        bmf_phys_world* w = query_test_build(&rng);
        for (i32 r = 0; r < 100; r++, rays++) {
            f32 origin_y = bmf_rng_range_f32(&rng, -12.0f, 12.0f);   // y first, as win64 always drew (3-22c)
            f32 origin_x = bmf_rng_range_f32(&rng, -12.0f, 12.0f);
            bmf_v2 origin = bmf_v2_make(origin_x, origin_y);
            f32 a = bmf_rng_range_f32(&rng, -BMF_PI, BMF_PI), length = bmf_rng_range_f32(&rng, 1.0f, 20.0f);
            bmf_v2 translation = bmf_v2_make(length * bmf_cosf(a), length * bmf_sinf(a));
            bmf_phys_filter filter = r % 4 == 0 ? (bmf_phys_filter){ 0xFFFFFFFFu, 1u, 0 } : bmf_phys_query_filter_all();
            bmf_phys_query_hit hits[96];
            i32 count = bmf_phys_raycast(w, origin, translation, filter, hits, 96);
            for (i32 i = 1; i < count; i++) order_errors += hits[i].fraction < hits[i - 1].fraction;
            bmf_phys_query_hit closest;
            b32 any = bmf_phys_raycast_closest(w, origin, translation, filter, &closest);
            order_errors += any != (count > 0) || (any && (closest.shape != hits[0].shape || closest.fraction != hits[0].fraction));
            // Every eligible shape against the reference.
            for (i32 i = 0; i < w->shapes.live_count; i++) {
                i32 s = bmf_pool_dense_slot(phys_shape_slots(w), i);
                if ((phys_shape_flags(w)[s] & SHAPE_SENSOR) || !query_test_filter_ok(w, s, filter)) continue;
                const bmf_phys_geometry* g = &phys_geometries(w)[s];
                bmf_phys_transform x = phys_transforms(w)[phys_shape_bodies(w)[s]];
                f32 reference = query_test_reference_ray(g, x, origin, translation);
                bmf_handle handle = bmf_pool_handle_of(phys_shape_slots(w), s);
                const bmf_phys_query_hit* found = 0;
                for (i32 k = 0; k < count; k++) if (hits[k].shape == handle) found = &hits[k];
                f32 tolerance = 2e-4f;
                if (reference >= 0.0f && !found) { missing++; continue; }
                if (!found) continue;
                if (reference < 0.0f && g->type > BMF_PHYS_SHAPE_POLYGON) { extra++; continue; }   // segment references are exact
                if (reference < 0.0f) {
                    // A graze the samples stepped over: the hit must be on the surface.
                    bmf_phys_proxy proxy = bmf_phys_proxy_make(g), dot;
                    bmf_memset(&dot, 0, sizeof dot);
                    dot.count = 1;
                    bmf_phys_transform at = { found->point, bmf_rot_identity() };
                    if (bmf_phys_distance(&proxy, x, &dot, at, 1).distance > 1e-3f) extra++; else grazes++;
                    continue;
                }
                hits_checked++;
                worst = bmf_fmaxf(worst, bmf_fabsf(found->fraction - reference) * length);
                if (bmf_fabsf(found->fraction - reference) > tolerance) missing++;
                // The normal points out of the surface: a point 1 cm along it is 1 cm away (area shapes).
                if (bmf_v2_dot(found->normal, translation) >= 0.0f) normal_errors++;   // faces the ray, every kind
                if (g->type <= BMF_PHYS_SHAPE_POLYGON) {
                    bmf_phys_proxy proxy = bmf_phys_proxy_make(g), dot;
                    bmf_memset(&dot, 0, sizeof dot);
                    dot.count = 1;
                    bmf_phys_transform at = { bmf_v2_add(found->point, bmf_v2_scale(found->normal, 0.01f)), bmf_rot_identity() };
                    f32 gap = bmf_phys_distance(&proxy, x, &dot, at, 1).distance;
                    if (bmf_fabsf(gap - 0.01f) > 2e-3f) normal_errors++;
                }
            }
        }
    }
    char note[260];
    bmf_fmt_buf(note, (i32)sizeof note, "%i rays in 8 random worlds: %i hits matched the reference (worst %f m), %i grazes on the surface, "
                "%i missing or off, %i wrong, %i order errors, %i normal errors", rays, hits_checked, (f64)worst, grazes, missing, extra, order_errors, normal_errors);
    bmf_check(t, hits_checked > 500 && missing == 0 && extra == 0 && order_errors == 0 && normal_errors == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.query.cast_shape
// Reference: the first of 1 000 samples (then bisected) at which the cast shape's rounded surface
// touches the shape (GJK distance 0). A hit must not lie past it, and the surfaces must be within
// BMF_PHYS_LINEAR_SLOP / 4 at the hit's fraction (the contract).
static void test_phys_query_cast_shape(bmf_test* t) {
    bmf_rng rng;
    bmf_rng_seed(&rng, 0xCA57u, 6u);
    i32 casts = 0, checked = 0, missing = 0, extra = 0, order_errors = 0;
    f32 worst = 0.0f;
    for (i32 world_index = 0; world_index < 6; world_index++) {
        bmf_phys_world* w = query_test_build(&rng);
        for (i32 c = 0; c < 40; c++, casts++) {
            f32 size = bmf_rng_range_f32(&rng, 0.1f, 0.8f);
            bmf_phys_geometry g = c % 3 == 0 ? bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), size)
                                : c % 3 == 1 ? bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(size, 0.5f * size))
                                             : bmf_phys_geometry_capsule(bmf_v2_make(-size, 0.0f), bmf_v2_make(size, 0.0f), 0.4f * size);
            f32 at_y = bmf_rng_range_f32(&rng, -12.0f, 12.0f);   // y, x, then the angle: win64's order (3-22c)
            f32 at_x = bmf_rng_range_f32(&rng, -12.0f, 12.0f);
            f32 at_angle = bmf_rng_range_f32(&rng, -BMF_PI, BMF_PI);
            bmf_phys_transform x = { bmf_v2_make(at_x, at_y), bmf_rot_from_angle(at_angle) };
            f32 a = bmf_rng_range_f32(&rng, -BMF_PI, BMF_PI), length = bmf_rng_range_f32(&rng, 1.0f, 15.0f);
            bmf_v2 translation = bmf_v2_make(length * bmf_cosf(a), length * bmf_sinf(a));
            bmf_phys_query_hit hits[96];
            i32 count = bmf_phys_cast_shape(w, &g, x, translation, bmf_phys_query_filter_all(), hits, 96);
            for (i32 i = 1; i < count; i++) order_errors += hits[i].fraction < hits[i - 1].fraction;
            bmf_phys_proxy cast_proxy = bmf_phys_proxy_make(&g);
            bmf_v2 centroid = bmf_v2_make(0.0f, 0.0f);
            for (i32 k = 0; k < cast_proxy.count; k++) centroid = bmf_v2_add(centroid, cast_proxy.points[k]);
            centroid = bmf_phys_transform_point(x, bmf_v2_scale(centroid, 1.0f / (f32)cast_proxy.count));
            for (i32 i = 0; i < w->shapes.live_count; i++) {
                i32 s = bmf_pool_dense_slot(phys_shape_slots(w), i);
                if (phys_shape_flags(w)[s] & SHAPE_SENSOR) continue;
                const bmf_phys_geometry* sg = &phys_geometries(w)[s];
                bmf_phys_transform sx = phys_transforms(w)[phys_shape_bodies(w)[s]];
                if (sg->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {   // one-sided: the query skips it from behind
                    bmf_v2 p1 = bmf_phys_transform_point(sx, sg->chain_segment.segment.point1), p2 = bmf_phys_transform_point(sx, sg->chain_segment.segment.point2);
                    bmf_v2 e = bmf_v2_sub(p2, p1);
                    if (e.x * (centroid.y - p1.y) - e.y * (centroid.x - p1.x) < 0.0f) {   // the cast starts behind it: no hit
                        bmf_handle behind = bmf_pool_handle_of(phys_shape_slots(w), s);
                        for (i32 k = 0; k < count; k++) extra += hits[k].shape == behind;
                        continue;
                    }
                }
                bmf_phys_proxy shape_proxy = bmf_phys_proxy_make(sg);
                f32 reference = -1.0f, lo = 0.0f;
                for (i32 k = 0; k <= 1000 && reference < 0.0f; k++) {
                    f32 f = (f32)k / 1000.0f;
                    bmf_phys_transform at = { bmf_v2_add(x.position, bmf_v2_scale(translation, f)), x.rotation };
                    if (bmf_phys_distance(&shape_proxy, sx, &cast_proxy, at, 1).distance <= 0.0f) {
                        f32 hi = f;
                        for (i32 b = 0; b < 30 && k > 0; b++) {
                            f32 mid = 0.5f * (lo + hi);
                            bmf_phys_transform m = { bmf_v2_add(x.position, bmf_v2_scale(translation, mid)), x.rotation };
                            if (bmf_phys_distance(&shape_proxy, sx, &cast_proxy, m, 1).distance <= 0.0f) hi = mid; else lo = mid;
                        }
                        reference = hi;
                    }
                    lo = f;
                }
                bmf_handle handle = bmf_pool_handle_of(phys_shape_slots(w), s);
                const bmf_phys_query_hit* found = 0;
                for (i32 k = 0; k < count; k++) if (hits[k].shape == handle) found = &hits[k];
                if (reference >= 0.0f && !found) { missing++; continue; }
                if (!found) continue;
                if (reference < 0.0f) {   // the samples stepped over a graze: the hit pose must touch
                    bmf_phys_transform at = { bmf_v2_add(x.position, bmf_v2_scale(translation, found->fraction)), x.rotation };
                    if (bmf_phys_distance(&shape_proxy, sx, &cast_proxy, at, 1).distance > BMF_PHYS_LINEAR_SLOP) extra++;
                    continue;
                }
                // The contract: never past the contact, and touching within slop / 4 at the hit.
                checked++;
                bmf_phys_transform at = { bmf_v2_add(x.position, bmf_v2_scale(translation, found->fraction)), x.rotation };
                f32 gap = bmf_phys_distance(&shape_proxy, sx, &cast_proxy, at, 1).distance;
                worst = bmf_fmaxf(worst, gap);
                if (found->fraction > reference + 1e-4f || gap > 0.25f * BMF_PHYS_LINEAR_SLOP + 1e-5f) missing++;
            }
        }
    }
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "%i shape casts in 6 random worlds: %i hits at or before the reference contact (largest gap at a hit %f m), %i missing or off, %i wrong, %i order errors",
                casts, checked, (f64)worst, missing, extra, order_errors);
    bmf_check(t, checked > 100 && missing == 0 && extra == 0 && order_errors == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.query.overlap
// Points against the exact inside test; boxes against the shapes' boxes computed from their
// geometry; filters, sensors (included), capacity truncation and slot order.
static void test_phys_query_overlap(bmf_test* t) {
    bmf_rng rng;
    bmf_rng_seed(&rng, 0x0E7u, 7u);
    i32 points = 0, point_hits = 0, point_errors = 0, box_hits = 0, box_errors = 0, order_errors = 0;
    for (i32 world_index = 0; world_index < 10; world_index++) {
        bmf_phys_world* w = query_test_build(&rng);
        for (i32 q = 0; q < 200; q++, points++) {
            f32 p_y = bmf_rng_range_f32(&rng, -11.0f, 11.0f);   // y first, as win64 always drew (3-22c)
            f32 p_x = bmf_rng_range_f32(&rng, -11.0f, 11.0f);
            bmf_v2 p = bmf_v2_make(p_x, p_y);
            bmf_handle found[96];
            i32 count = bmf_phys_overlap_point(w, p, bmf_phys_query_filter_all(), found, 96);
            i32 expected = 0;
            for (i32 i = 0; i < w->shapes.live_count; i++) {
                i32 s = bmf_pool_dense_slot(phys_shape_slots(w), i);
                const bmf_phys_geometry* g = &phys_geometries(w)[s];
                if (!query_test_inside(g, phys_transforms(w)[phys_shape_bodies(w)[s]], p)) continue;
                expected++;
                b32 listed = 0;
                for (i32 k = 0; k < count; k++) listed |= found[k] == bmf_pool_handle_of(phys_shape_slots(w), s);
                point_errors += !listed;
            }
            point_errors += count != expected;
            point_hits += count;
            for (i32 k = 1; k < count; k++)
                order_errors += bmf_pool_index(&w->shapes, phys_shape_slots(w), found[k - 1]) >= bmf_pool_index(&w->shapes, phys_shape_slots(w), found[k]);
            // Boxes.
            f32 box_height = bmf_rng_range_f32(&rng, 0.0f, 4.0f);   // height first, as win64 always drew (3-22c)
            f32 box_width = bmf_rng_range_f32(&rng, 0.0f, 4.0f);
            bmf_aabb box = { p, bmf_v2_add(p, bmf_v2_make(box_width, box_height)) };
            bmf_phys_filter only_two = { 0xFFFFFFFFu, 2u, 0 };
            b32 filtered = q % 5 == 0;
            count = bmf_phys_overlap_aabb(w, box, filtered ? only_two : bmf_phys_query_filter_all(), found, 96);
            expected = 0;
            for (i32 i = 0; i < w->shapes.live_count; i++) {
                i32 s = bmf_pool_dense_slot(phys_shape_slots(w), i);
                if (filtered && phys_filters(w)[s].category != 2u) continue;
                bmf_aabb sb = bmf_phys_geometry_aabb(&phys_geometries(w)[s], phys_transforms(w)[phys_shape_bodies(w)[s]]);
                if (box.max.x < sb.min.x || sb.max.x < box.min.x || box.max.y < sb.min.y || sb.max.y < box.min.y) continue;
                expected++;
            }
            box_errors += count != expected;
            box_hits += count;
        }
        // Capacity: the first 3 of the whole box, in slot order, and the total.
        bmf_aabb all = { { -100.0f, -100.0f }, { 100.0f, 100.0f } };
        bmf_handle every[96], three[3];
        i32 total = bmf_phys_overlap_aabb(w, all, bmf_phys_query_filter_all(), every, 96);
        i32 again = bmf_phys_overlap_aabb(w, all, bmf_phys_query_filter_all(), three, 3);
        order_errors += total != w->shapes.live_count || again != total || three[0] != every[0] || three[1] != every[1] || three[2] != every[2];
    }
    // Sensors: skipped by rays, found by points.
    bmf_rng_seed(&rng, 0x0E7u, 7u);
    bmf_phys_world* w = query_test_build(&rng);
    i32 sensor_slot = -1;
    for (i32 i = 0; i < w->shapes.live_count && sensor_slot < 0; i++) {
        i32 s = bmf_pool_dense_slot(phys_shape_slots(w), i);
        if (phys_shape_flags(w)[s] & SHAPE_SENSOR) sensor_slot = s;
    }
    bmf_v2 center = bmf_phys_transform_point(phys_transforms(w)[phys_shape_bodies(w)[sensor_slot]], bmf_v2_make(0.0f, 0.0f));
    bmf_handle sensor = bmf_pool_handle_of(phys_shape_slots(w), sensor_slot);
    bmf_handle inside[96];
    i32 n = bmf_phys_overlap_point(w, center, bmf_phys_query_filter_all(), inside, 96);
    b32 point_sees = 0;
    for (i32 k = 0; k < n; k++) point_sees |= inside[k] == sensor;
    bmf_phys_query_hit hits[96];
    i32 m = bmf_phys_raycast(w, bmf_v2_sub(center, bmf_v2_make(30.0f, 0.0f)), bmf_v2_make(60.0f, 0.0f), bmf_phys_query_filter_all(), hits, 96);
    b32 ray_sees = 0;
    for (i32 k = 0; k < m; k++) ray_sees |= hits[k].shape == sensor;
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "%i points: %i shape hits, %i errors; boxes: %i hits, %i errors; %i order or capacity errors; sensor: point %i, ray %i",
                points, point_hits, point_errors, box_hits, box_errors, order_errors, point_sees, ray_sees);
    bmf_check(t, point_hits > 100 && point_errors == 0 && box_errors == 0 && order_errors == 0 && point_sees && !ray_sees, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// A zero-translation cast is an overlap test of the exact geometry (2-10 friction): a disc of
// radius 0.5 against a 2 x 2 box at the origin (rotated 45 degrees: its corners reach 1.414) hits
// where it overlaps (or lies within BMF_PHYS_LINEAR_SLOP / 4 while the bounding boxes overlap),
// not where only the bounding boxes overlap; a hit has fraction 0. Also bmf_phys_shape_user_data.
static void test_phys_query_overlap_cast(bmf_test* t) {
    phys_test_memory();
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 64;
    d.max_shapes = 96;
    d.max_joints = 0;
    d.max_contacts = 256;
    bmf_phys_init(&query_test_world.phys.world, sizeof query_test_world.phys, &d);
    bmf_phys_world* w = &query_test_world.phys.world;
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = BMF_PHYS_BODY_STATIC;
    bd.angle = 0.25f * BMF_PI;
    bmf_handle body = bmf_phys_body_create(w, &bd);
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(1.0f, 1.0f));
    sd.user_data = 77u;
    bmf_handle box = bmf_phys_shape_create(w, body, &sd);
    bmf_check_eq_u64(t, bmf_phys_shape_user_data(w, box), 77u, __FILE__, __LINE__, "shape user data getter");

    bmf_phys_geometry disc = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    f32 slop = BMF_PHYS_LINEAR_SLOP;
    struct { bmf_v2 at; b32 hit; const char* what; } cases[] = {
        { { 0.0f, 0.0f }, 1, "inside" },
        { { 1.8f, 0.0f }, 1, "overlapping the corner (corner 1.414 + radius 0.5 > 1.8)" },
        { { 1.414214f + 0.5f + slop, 0.0f }, 0, "just apart from the corner" },
        { { (1.5f + 0.125f * slop) * 0.70710678f, (1.5f + 0.125f * slop) * 0.70710678f }, 1, "within slop / 4 of a face (the boxes overlap)" },
        { { (1.5f + slop) * 0.70710678f, (1.5f + slop) * 0.70710678f }, 0, "just apart from a face" },
        { { 1.25f, 1.25f }, 0, "inside the bounding box, apart from the rotated box (its edge is 1.414 from the center)" },
    };
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        bmf_phys_transform at = { cases[i].at, bmf_rot_identity() };
        bmf_phys_query_hit hits[4];
        i32 count = bmf_phys_cast_shape(w, &disc, at, bmf_v2_make(0.0f, 0.0f), bmf_phys_query_filter_all(), hits, 4);
        b32 ok = cases[i].hit ? count == 1 && hits[0].shape == box && hits[0].fraction == 0.0f : count == 0;
        bmf_check(t, ok, __FILE__, __LINE__, cases[i].what);
    }
}
