// test_phys_manifold.c: narrowphase tests (task 1B-02): contact manifolds for every shape pair on
// hand-computed configurations (separated, touching, speculative, overlapping, deep, rotated),
// each also checked moved by a rigid transform and with the shapes swapped; feature-id stability
// under small motion; one-sided chains and ghost vertices; GJK distance against a brute-force
// reference; shape casts.

static bmf_phys_geometry phys_test_circle(f32 x, f32 y, f32 radius) {
    bmf_phys_geometry g = { 0 };
    g.type = BMF_PHYS_SHAPE_CIRCLE;
    g.circle.center = bmf_v2_make(x, y);
    g.circle.radius = radius;
    return g;
}
static bmf_phys_geometry phys_test_capsule(f32 x1, f32 y1, f32 x2, f32 y2, f32 radius) {
    bmf_phys_geometry g = { 0 };
    g.type = BMF_PHYS_SHAPE_CAPSULE;
    g.capsule.center1 = bmf_v2_make(x1, y1);
    g.capsule.center2 = bmf_v2_make(x2, y2);
    g.capsule.radius = radius;
    return g;
}
static bmf_phys_geometry phys_test_box(f32 half_width, f32 half_height, f32 radius) {
    bmf_phys_geometry g = { 0 };
    g.type = BMF_PHYS_SHAPE_POLYGON;
    g.polygon = bmf_phys_polygon_make_rounded_box(half_width, half_height, radius);
    return g;
}
static bmf_phys_geometry phys_test_segment(f32 x1, f32 y1, f32 x2, f32 y2) {
    bmf_phys_geometry g = { 0 };
    g.type = BMF_PHYS_SHAPE_SEGMENT;
    g.segment.point1 = bmf_v2_make(x1, y1);
    g.segment.point2 = bmf_v2_make(x2, y2);
    return g;
}
static bmf_phys_geometry phys_test_chain(const bmf_v2* points, i32 count, i32 index) {
    bmf_phys_geometry g = { 0 };
    g.type = BMF_PHYS_SHAPE_CHAIN_SEGMENT;
    g.chain_segment = bmf_phys_chain_segment_make(points, count, 0, index);
    return g;
}
static bmf_phys_transform phys_test_at(f32 x, f32 y, f32 angle) { return bmf_phys_transform_make(bmf_v2_make(x, y), angle); }

typedef struct phys_manifold_case {
    const char* name;
    bmf_phys_geometry a, b;
    bmf_phys_transform xa, xb;
    i32 count;
    bmf_v2 normal;                  // checked when count > 0
    f32 separation_min, separation_max;
    b32 degenerate;                 // coincident or crossing cores: any normal is valid, so the swapped order may pick another
} phys_manifold_case;

static f32 phys_test_min_separation(const bmf_phys_manifold* m) {
    f32 s = BMF_F32_MAX;
    for (i32 k = 0; k < m->point_count; k++) s = bmf_fminf(s, m->points[k].separation);
    return s;
}
static f32 phys_test_max_separation(const bmf_phys_manifold* m) {
    f32 s = -BMF_F32_MAX;
    for (i32 k = 0; k < m->point_count; k++) s = bmf_fmaxf(s, m->points[k].separation);
    return s;
}

// Checks count, normal and separation range; returns 1 when all match.
static b32 phys_check_manifold(bmf_test* t, const bmf_phys_manifold* m, i32 count, bmf_v2 normal, f32 separation_min, f32 separation_max,
                               const char* name, const char* variant) {
    b32 ok = m->point_count == count;
    if (ok && count > 0) {
        ok = phys_test_abs(m->normal.x - normal.x) <= 1e-5 && phys_test_abs(m->normal.y - normal.y) <= 1e-5
          && phys_test_abs(phys_test_min_separation(m) - separation_min) <= 1e-5
          && phys_test_abs(phys_test_max_separation(m) - separation_max) <= 1e-5;
    }
    char message[320];
    bmf_fmt_buf(message, (i32)sizeof message, "%s (%s): got %i points, normal (%f, %f), separation %f..%f; expected %i, (%f, %f), %f..%f",
                name, variant, m->point_count, m->normal.x, m->normal.y, m->point_count ? phys_test_min_separation(m) : 0.0f,
                m->point_count ? phys_test_max_separation(m) : 0.0f, count, normal.x, normal.y, separation_min, separation_max);
    bmf_check_at(t, ok, __FILE__, __LINE__, message);
    return ok;
}

static void test_phys_manifold_pairs(bmf_test* t) {
    const f32 spec = BMF_PHYS_SPECULATIVE_DISTANCE;   // 0.02
    const f32 s45 = 0.70710678f;
    bmf_phys_transform origin = bmf_phys_transform_identity();
    bmf_v2 flat_points[4] = { { -2.0f, 0.0f }, { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 4.0f, 0.0f } };
    bmf_v2 hill_points[3] = { { -2.0f, -1.0f }, { 0.0f, 0.0f }, { 2.0f, -1.0f } };
    bmf_v2 corner_points[3] = { { -2.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 2.0f } };
    f32 c1 = bmf_cosf(1.0f), s1 = bmf_sinf(1.0f);
    bmf_phys_geometry capsule_x = phys_test_capsule(-1.0f, 0.0f, 1.0f, 0.0f, 0.5f);
    bmf_phys_geometry box = phys_test_box(1.0f, 1.0f, 0.0f);
    bmf_phys_geometry ground = phys_test_segment(-2.0f, 0.0f, 2.0f, 0.0f);
    bmf_phys_geometry flat_chain = phys_test_chain(flat_points, 4, 1);

    phys_manifold_case cases[] = {
        // circle - circle (A r 1 at the origin, B r 0.5)
        { "circle-circle separated", phys_test_circle(0, 0, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(2.0f, 0, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "circle-circle touching", phys_test_circle(0, 0, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.5f, 0, 0), 1, { 1, 0 }, 0, 0 , 0 },
        { "circle-circle speculative", phys_test_circle(0, 0, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.51f, 0, 0), 1, { 1, 0 }, 0.01f, 0.01f , 0 },
        { "circle-circle overlap", phys_test_circle(0, 0, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.2f, 0, 0), 1, { 1, 0 }, -0.3f, -0.3f , 0 },
        { "circle-circle coincident", phys_test_circle(0, 0, 1), phys_test_circle(0, 0, 0.5f), origin, origin, 1, { 0, 1 }, -1.5f, -1.5f, 1 },
        { "circle-circle rotated", phys_test_circle(0.2f, 0, 1), phys_test_circle(0, 0, 0.5f), phys_test_at(3, 1, 1.0f),
          phys_test_at(3 + 0.2f * c1 + 1.2f * c1, 1 + 0.2f * s1 + 1.2f * s1, 0.3f), 1, { c1, s1 }, -0.3f, -0.3f , 0 },
        // capsule (A, along x) - circle (B r 0.5)
        { "capsule-circle separated", capsule_x, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 1.5f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "capsule-circle end touching", capsule_x, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(2.0f, 0, 0), 1, { 1, 0 }, 0, 0 , 0 },
        { "capsule-circle side overlap", capsule_x, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 0.9f, 0), 1, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "capsule-circle deep", capsule_x, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0.5f, 0, 0), 1, { 0, 1 }, -1.0f, -1.0f, 1 },
        // capsule - capsule
        { "capsule-capsule parallel stacked", capsule_x, phys_test_capsule(-0.5f, 0.9f, 1.5f, 0.9f, 0.5f), origin, origin, 2, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "capsule-capsule parallel separated", capsule_x, phys_test_capsule(-0.5f, 1.1f, 1.5f, 1.1f, 0.5f), origin, origin, 0, { 0, 0 }, 0, 0 , 0 },
        { "capsule-capsule crossed", capsule_x, phys_test_capsule(0, 0.2f, 0, 2.2f, 0.5f), origin, origin, 1, { 0, 1 }, -0.8f, -0.8f , 0 },
        { "capsule-capsule cores crossing", capsule_x, phys_test_capsule(0, -1.0f, 0, 1.0f, 0.5f), origin, origin, 1, { 0, 1 }, -2.0f, -2.0f, 1 },
        { "capsule-capsule collinear ends", capsule_x, phys_test_capsule(1.8f, 0, 3.8f, 0, 0.5f), origin, origin, 1, { 1, 0 }, -0.2f, -0.2f , 0 },
        // polygon (A box 2 x 2) - circle
        { "polygon-circle separated", box, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 2.0f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "polygon-circle face", box, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 1.4f, 0), 1, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "polygon-circle corner touching", box, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.3f, 1.4f, 0), 1, { 0.6f, 0.8f }, 0, 0 , 0 },
        { "polygon-circle corner overlap", box, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.2f, 1.15f, 0), 1, { 0.8f, 0.6f }, -0.25f, -0.25f , 0 },
        { "polygon-circle deep", box, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0.5f, 0.2f, 0), 1, { 1, 0 }, -1.0f, -1.0f , 0 },
        { "polygon-circle rounded box", phys_test_box(1, 1, 0.1f), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 1.5f, 0), 1, { 0, 1 }, -0.1f, -0.1f , 0 },
        // polygon - capsule
        { "polygon-capsule flat on top", box, phys_test_capsule(-0.5f, 1.4f, 0.5f, 1.4f, 0.5f), origin, origin, 2, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "polygon-capsule end on side", box, phys_test_capsule(1.5f, 0, 3.5f, 0, 0.5f), origin, origin, 1, { 1, 0 }, 0, 0 , 0 },
        { "polygon-capsule corner to end", box, phys_test_capsule(1.3f, 1.3f, 2.3f, 2.3f, 0.5f), origin, origin, 1, { s45, s45 }, 0.42426407f - 0.5f, 0.42426407f - 0.5f , 0 },
        // polygon - polygon
        { "polygon-polygon separated", box, box, origin, phys_test_at(2.5f, 0, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "polygon-polygon speculative", box, box, origin, phys_test_at(2.01f, 0, 0), 2, { 1, 0 }, 0.01f, 0.01f , 0 },
        { "polygon-polygon stacked", box, phys_test_box(1, 0.5f, 0), origin, phys_test_at(0.5f, 1.4f, 0), 2, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "polygon-polygon corner down", box, phys_test_box(0.5f, 0.5f, 0), origin, phys_test_at(0, 1.0f + s45 - 0.05f, 0.25f * BMF_PI), 1, { 0, 1 }, -0.05f, -0.05f , 0 },
        { "polygon-polygon rounded vertex-vertex", phys_test_box(1, 1, 0.1f), phys_test_box(1, 1, 0.1f), origin, phys_test_at(2.1f, 2.1f, 0), 1, { s45, s45 }, 0.14142136f - 0.2f, 0.14142136f - 0.2f , 0 },
        { "polygon-polygon deep", box, box, origin, phys_test_at(0.3f, 0, 0), 2, { 1, 0 }, -1.7f, -1.7f , 0 },
        // segment (two-sided) - shapes
        { "segment-circle above", ground, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 0.4f, 0), 1, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "segment-circle below", ground, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, -0.4f, 0), 1, { 0, -1 }, -0.1f, -0.1f , 0 },
        { "segment-polygon", ground, phys_test_box(1, 0.5f, 0), origin, phys_test_at(0, 0.4f, 0), 2, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "segment-capsule", ground, phys_test_capsule(-0.5f, 0.4f, 0.5f, 0.4f, 0.5f), origin, origin, 2, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "segment-segment (static pair)", ground, phys_test_segment(-1, -1, 1, 1), origin, origin, 0, { 0, 0 }, 0, 0 , 0 },
        // chain segment 1 of the flat open chain -2..4 (one-sided, free side up)
        { "chain-circle front", flat_chain, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.0f, 0.4f, 0), 1, { 0, 1 }, -0.1f, -0.1f , 0 },
        { "chain-circle behind", flat_chain, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(1.0f, -0.4f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "chain-polygon", flat_chain, phys_test_box(1, 0.5f, 0), origin, phys_test_at(1.0f, 0.45f, 0), 2, { 0, 1 }, -0.05f, -0.05f , 0 },
        { "chain-capsule", flat_chain, phys_test_capsule(0.5f, 0.45f, 1.5f, 0.45f, 0.5f), origin, origin, 2, { 0, 1 }, -0.05f, -0.05f , 0 },
        { "chain-polygon straddling the joint", flat_chain, phys_test_box(0.5f, 0.5f, 0), origin, phys_test_at(0, 0.49f, 0), 2, { 0, 1 }, -0.01f, -0.01f , 0 },
        { "chain-polygon before the flat joint (no catch)", flat_chain, phys_test_box(0.5f, 0.5f, 0), origin, phys_test_at(-0.51f, 0.49f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "chain-circle past the flat joint (no catch)", flat_chain, phys_test_circle(0, 0, 0.5f), origin, phys_test_at(-0.3f, 0.3f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "chain-circle on a convex peak", phys_test_chain(hill_points, 3, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(0, 0.45f, 0), 1, { 0, 1 }, -0.05f, -0.05f , 0 },
        { "chain-circle in the neighbor's region", phys_test_chain(hill_points, 3, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(-0.4f, 0.21f, 0), 0, { 0, 0 }, 0, 0 , 0 },
        { "chain-circle against a concave wall", phys_test_chain(corner_points, 3, 1), phys_test_circle(0, 0, 0.5f), origin, phys_test_at(-0.4f, 0.4f, 0), 1, { -1, 0 }, -0.1f, -0.1f , 0 },
    };
    i32 case_count = (i32)(sizeof cases / sizeof cases[0]);
    bmf_phys_transform moved_frame = phys_test_at(2.0f, -3.0f, 0.8f);
    for (i32 i = 0; i < case_count; i++) {
        const phys_manifold_case* c = &cases[i];
        bmf_phys_manifold m = bmf_phys_collide(&c->a, c->xa, &c->b, c->xb, spec);
        if (!phys_check_manifold(t, &m, c->count, c->normal, c->separation_min, c->separation_max, c->name, "as given")) continue;

        // Anchors are the point relative to each transform's position.
        for (i32 k = 0; k < m.point_count; k++) {
            bmf_v2 da = bmf_v2_sub(bmf_v2_add(c->xa.position, m.points[k].anchor_a), m.points[k].point);
            bmf_v2 db = bmf_v2_sub(bmf_v2_add(c->xb.position, m.points[k].anchor_b), m.points[k].point);
            bmf_check(t, bmf_v2_length(da) <= 1e-5f && bmf_v2_length(db) <= 1e-5f, __FILE__, __LINE__, c->name);
        }

        // The whole configuration moved: same separations, normal and points moved with it.
        bmf_phys_manifold mm = bmf_phys_collide(&c->a, bmf_phys_transform_mul(moved_frame, c->xa), &c->b, bmf_phys_transform_mul(moved_frame, c->xb), spec);
        if (phys_check_manifold(t, &mm, c->count, bmf_rot_apply(moved_frame.rotation, c->normal), c->separation_min, c->separation_max, c->name, "moved")) {
            for (i32 k = 0; k < m.point_count; k++) {
                bmf_v2 expected = bmf_phys_transform_point(moved_frame, m.points[k].point);
                bmf_check(t, bmf_v2_distance(expected, mm.points[k].point) <= 1e-4f && mm.points[k].id == m.points[k].id, __FILE__, __LINE__, c->name);
            }
        }

        // Swapped: the same contact seen from B (normal negated).
        bmf_phys_manifold ms = bmf_phys_collide(&c->b, c->xb, &c->a, c->xa, spec);
        if (c->degenerate) {
            b32 unit = bmf_fabsf(bmf_v2_length(ms.normal) - 1.0f) <= 1e-6f;
            phys_check_manifold(t, &ms, c->count, ms.normal, c->separation_min, c->separation_max, c->name, unit ? "swapped, degenerate" : "swapped, degenerate: normal not unit");
            bmf_check(t, unit, __FILE__, __LINE__, c->name);
        } else {
            phys_check_manifold(t, &ms, c->count, bmf_v2_neg(c->normal), c->separation_min, c->separation_max, c->name, "swapped");
        }
    }

    // Points of a few cases, by hand.
    bmf_phys_manifold m = bmf_phys_collide(&cases[3].a, cases[3].xa, &cases[3].b, cases[3].xb, spec);   // circle overlap
    bmf_check(t, bmf_v2_distance(m.points[0].point, bmf_v2_make(0.85f, 0.0f)) <= 1e-6f, __FILE__, __LINE__, "circle-circle point midway between the surfaces");
    m = bmf_phys_collide(&cases[10].a, cases[10].xa, &cases[10].b, cases[10].xb, spec);                  // parallel capsules
    b32 ends = m.point_count == 2 && bmf_v2_distance(m.points[0].point, bmf_v2_make(-0.5f, 0.45f)) <= 1e-6f && bmf_v2_distance(m.points[1].point, bmf_v2_make(1.0f, 0.45f)) <= 1e-6f;
    bmf_check(t, ends, __FILE__, __LINE__, "parallel capsules: B clipped to A's extent, points midway");
    m = bmf_phys_collide(&cases[26].a, cases[26].xa, &cases[26].b, cases[26].xb, spec);                  // stacked boxes
    ends = m.point_count == 2 && bmf_v2_distance(m.points[0].point, bmf_v2_make(-0.5f, 0.95f)) <= 1e-6f && bmf_v2_distance(m.points[1].point, bmf_v2_make(1.0f, 0.95f)) <= 1e-6f;
    bmf_check(t, ends, __FILE__, __LINE__, "stacked boxes: incident edge clipped to the reference face, points midway");
}

// Small motions of a resting shape keep the feature ids (warm starting depends on it).
static void test_phys_manifold_feature_ids(bmf_test* t) {
    const f32 spec = BMF_PHYS_SPECULATIVE_DISTANCE;
    bmf_v2 flat_points[4] = { { -2.0f, 0.0f }, { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 4.0f, 0.0f } };
    struct { const char* name; bmf_phys_geometry a, b; bmf_phys_transform xb; } setups[] = {
        { "box on box", phys_test_box(1, 1, 0), phys_test_box(1, 0.5f, 0), phys_test_at(0.5f, 1.45f, 0) },
        { "box corner down", phys_test_box(1, 1, 0), phys_test_box(0.5f, 0.5f, 0), phys_test_at(0, 1.0f + 0.70710678f - 0.01f, 0.25f * BMF_PI) },
        { "circle on box", phys_test_box(1, 1, 0), phys_test_circle(0, 0, 0.5f), phys_test_at(0.3f, 1.45f, 0) },
        { "capsule on box", phys_test_box(1, 1, 0), phys_test_capsule(-0.5f, 0, 0.5f, 0, 0.5f), phys_test_at(0, 1.45f, 0) },
        { "capsule on capsule", phys_test_capsule(-1, 0, 1, 0, 0.5f), phys_test_capsule(-0.5f, 0, 0.5f, 0, 0.5f), phys_test_at(0, 0.95f, 0) },
        { "box on chain", phys_test_chain(flat_points, 4, 1), phys_test_box(0.5f, 0.5f, 0), phys_test_at(1.0f, 0.495f, 0) },
    };
    bmf_rng rng;
    bmf_rng_seed(&rng, 0x1B02u, 3u);
    for (i32 s = 0; s < (i32)(sizeof setups / sizeof setups[0]); s++) {
        bmf_phys_manifold base = bmf_phys_collide(&setups[s].a, bmf_phys_transform_identity(), &setups[s].b, setups[s].xb, spec);
        bmf_check(t, base.point_count > 0, __FILE__, __LINE__, setups[s].name);
        b32 stable = 1;
        for (i32 trial = 0; trial < 200 && stable; trial++) {
            bmf_phys_transform xb = setups[s].xb;
            xb.position.x += (bmf_rng_f32(&rng) - 0.5f) * 0.01f;
            xb.position.y += (bmf_rng_f32(&rng) - 0.5f) * 0.01f;
            xb.rotation = bmf_rot_mul(xb.rotation, bmf_rot_from_angle((bmf_rng_f32(&rng) - 0.5f) * 0.002f));
            bmf_phys_manifold m = bmf_phys_collide(&setups[s].a, bmf_phys_transform_identity(), &setups[s].b, xb, spec);
            stable = m.point_count == base.point_count;
            for (i32 k = 0; k < m.point_count && stable; k++) stable = m.points[k].id == base.points[k].id;
        }
        char message[128];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: feature ids stable under motions of +-5 mm and +-0.001 rad", setups[s].name);
        bmf_check(t, stable, __FILE__, __LINE__, message);
    }
    // Ids within one manifold differ.
    bmf_phys_geometry a = phys_test_box(1, 1, 0), b = phys_test_box(1, 0.5f, 0);
    bmf_phys_manifold m = bmf_phys_collide(&a, bmf_phys_transform_identity(), &b, phys_test_at(0.5f, 1.45f, 0), spec);
    bmf_check(t, m.point_count == 2 && m.points[0].id != m.points[1].id, __FILE__, __LINE__, "the two points of a manifold have different ids");
}

// ---------------------------------------------------------------- GJK distance

// Brute force distance of two convex polygons (world vertices, CCW): 0 when no face normal of
// either separates them, else the least distance over all edge pairs.
static f32 phys_test_brute_distance(const bmf_v2* a, i32 na, const bmf_v2* b, i32 nb) {
    f32 best_separation = -BMF_F32_MAX;
    for (i32 pass = 0; pass < 2; pass++) {
        const bmf_v2* p = pass == 0 ? a : b; i32 np = pass == 0 ? na : nb;
        const bmf_v2* q = pass == 0 ? b : a; i32 nq = pass == 0 ? nb : na;
        for (i32 i = 0; i < np; i++) {
            bmf_v2 e = bmf_v2_sub(p[(i + 1) % np], p[i]);
            bmf_v2 n = bmf_v2_normalize_or_zero(bmf_v2_make(e.y, -e.x));
            f32 least = BMF_F32_MAX;
            for (i32 j = 0; j < nq; j++) least = bmf_fminf(least, bmf_v2_dot(n, bmf_v2_sub(q[j], p[i])));
            best_separation = bmf_fmaxf(best_separation, least);
        }
    }
    if (best_separation <= 0.0f) return 0.0f;
    f32 best = BMF_F32_MAX;
    for (i32 i = 0; i < na; i++) {
        for (i32 j = 0; j < nb; j++) {
            bmf_phys_segment_distance_result sd = bmf_phys_segment_distance(a[i], a[(i + 1) % na], b[j], b[(j + 1) % nb]);
            best = bmf_fminf(best, sd.distance_squared);
        }
    }
    return bmf_sqrtf(best);
}

static void test_phys_distance_gjk(bmf_test* t) {
    bmf_rng rng;
    bmf_rng_seed(&rng, 0x61C4u, 1u);
    i32 compared = 0, overlapping = 0, max_iterations = 0;
    f32 max_error = 0.0f;
    for (i32 round = 0; round < 3000; round++) {
        bmf_phys_geometry shapes[2];
        bmf_phys_transform transforms[2];
        for (i32 s = 0; s < 2; s++) {
            bmf_v2 points[8];
            i32 n = bmf_rng_range_i32(&rng, 3, 8);
            for (i32 i = 0; i < n; i++) {
                f32 y = bmf_rng_f32(&rng) * 2.0f - 1.0f;   // y first, as win64 always drew (3-22c)
                f32 x = bmf_rng_f32(&rng) * 2.0f - 1.0f;
                points[i] = bmf_v2_make(x, y);
            }
            bmf_phys_hull hull = bmf_phys_hull_compute(points, n);
            if (hull.count == 0) { s--; continue; }
            shapes[s].type = BMF_PHYS_SHAPE_POLYGON;
            shapes[s].polygon = bmf_phys_polygon_make(&hull, 0.0f);
            f32 angle = bmf_rng_f32(&rng) * 6.2831853f;   // angle, y, x: win64's order (3-22c)
            f32 y = bmf_rng_f32(&rng) * 6.0f - 3.0f;
            f32 x = bmf_rng_f32(&rng) * 6.0f - 3.0f;
            transforms[s] = phys_test_at(x, y, angle);
        }
        bmf_phys_proxy pa = bmf_phys_proxy_make(&shapes[0]), pb = bmf_phys_proxy_make(&shapes[1]);
        bmf_phys_distance_result d = bmf_phys_distance(&pa, transforms[0], &pb, transforms[1], 0);
        bmf_v2 wa[8], wb[8];
        for (i32 i = 0; i < pa.count; i++) wa[i] = bmf_phys_transform_point(transforms[0], pa.points[i]);
        for (i32 i = 0; i < pb.count; i++) wb[i] = bmf_phys_transform_point(transforms[1], pb.points[i]);
        f32 reference = phys_test_brute_distance(wa, pa.count, wb, pb.count);
        f32 error = bmf_fabsf(d.distance - reference);
        max_error = bmf_fmaxf(max_error, error);
        if (d.iterations > max_iterations) max_iterations = d.iterations;
        compared++;
        if (reference == 0.0f) overlapping++;
        if (error > 1e-4f) {
            char message[200];
            bmf_fmt_buf(message, (i32)sizeof message, "round %i: GJK %f, brute force %f", round, d.distance, reference);
            bmf_check(t, 0, __FILE__, __LINE__, message);
            return;
        }
        // Witness points: their distance is the distance; the normal points from A to B.
        if (reference > 1e-3f) {
            f32 witness = bmf_v2_distance(d.point_a, d.point_b);
            if (bmf_fabsf(witness - d.distance) > 1e-4f || bmf_v2_dot(d.normal, bmf_v2_sub(d.point_b, d.point_a)) < 0.0f) {
                bmf_check(t, 0, __FILE__, __LINE__, "witness points match the distance and the normal");
                return;
            }
        }
    }
    bmf_check(t, overlapping > 100 && compared - overlapping > 100, __FILE__, __LINE__, "both overlapping and separated cases were compared");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i cases (%i overlapping), max |GJK - brute force| %f m, max iterations %i", compared, overlapping, max_error, max_iterations);
    bmf_test_note(t, note);

    // Radii: circles 3 m apart with radii 1 and 0.5 are 1.5 m apart; overlapping ones are 0.
    bmf_phys_geometry ca = phys_test_circle(0, 0, 1.0f), cb = phys_test_circle(0, 0, 0.5f);
    bmf_phys_proxy pa = bmf_phys_proxy_make(&ca), pb = bmf_phys_proxy_make(&cb);
    bmf_phys_distance_result d = bmf_phys_distance(&pa, bmf_phys_transform_identity(), &pb, phys_test_at(0, 3.0f, 0), 1);
    bmf_check(t, bmf_fabsf(d.distance - 1.5f) <= 1e-6f && bmf_v2_distance(d.point_a, bmf_v2_make(0, 1)) <= 1e-6f && bmf_v2_distance(d.point_b, bmf_v2_make(0, 2.5f)) <= 1e-6f,
              __FILE__, __LINE__, "rounded distance and surface witness points");
    d = bmf_phys_distance(&pa, bmf_phys_transform_identity(), &pb, phys_test_at(0, 1.2f, 0), 1);
    bmf_check(t, d.distance == 0.0f && bmf_v2_equal(d.point_a, d.point_b), __FILE__, __LINE__, "overlapping rounded shapes: distance 0, points at the middle");

    // Segment distance: crossing, parallel, point cases.
    bmf_phys_segment_distance_result sd = bmf_phys_segment_distance(bmf_v2_make(-1, 0), bmf_v2_make(1, 0), bmf_v2_make(0, -1), bmf_v2_make(0, 1));
    bmf_check(t, sd.distance_squared == 0.0f && sd.fraction1 == 0.5f && sd.fraction2 == 0.5f, __FILE__, __LINE__, "crossing segments");
    sd = bmf_phys_segment_distance(bmf_v2_make(0, 0), bmf_v2_make(2, 0), bmf_v2_make(3, 1), bmf_v2_make(5, 1));
    bmf_check(t, sd.distance_squared == 2.0f && sd.fraction1 == 1.0f && sd.fraction2 == 0.0f, __FILE__, __LINE__, "parallel disjoint segments: end to end");
    sd = bmf_phys_segment_distance(bmf_v2_make(0, 0), bmf_v2_make(2, 0), bmf_v2_make(1, 3), bmf_v2_make(1, 3));
    bmf_check(t, sd.distance_squared == 9.0f && sd.fraction1 == 0.5f, __FILE__, __LINE__, "segment to point");
}

static void test_phys_shape_cast(bmf_test* t) {
    bmf_phys_geometry box = phys_test_box(1, 1, 0), circle = phys_test_circle(0, 0, 0.5f);
    bmf_phys_proxy pa = bmf_phys_proxy_make(&box), pb = bmf_phys_proxy_make(&circle);
    bmf_phys_transform origin = bmf_phys_transform_identity();

    // Circle from x = -5 moving +10: touches when its center is at -1.5 (fraction 0.35).
    bmf_phys_shape_cast_result r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 0, 0), bmf_v2_make(10, 0), 1.0f, 0.0f);
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "circle cast: hit %i, fraction %f, normal (%f, %f), point (%f, %f), iterations %i",
                r.hit, r.fraction, r.normal.x, r.normal.y, r.point.x, r.point.y, r.iterations);
    b32 ok = r.hit && r.fraction <= 0.35f && r.fraction >= 0.35f - 0.25f * BMF_PHYS_LINEAR_SLOP / 10.0f
          && bmf_v2_distance(r.normal, bmf_v2_make(-1, 0)) <= 1e-5f && bmf_v2_distance(r.point, bmf_v2_make(-1, 0)) <= 1e-3f;
    bmf_check(t, ok, __FILE__, __LINE__, message);
    // With a target separation of 0.1 it stops 0.1 m earlier.
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 0, 0), bmf_v2_make(10, 0), 1.0f, 0.1f);
    bmf_check(t, r.hit && r.fraction <= 0.34f && r.fraction >= 0.34f - 0.25f * BMF_PHYS_LINEAR_SLOP / 10.0f, __FILE__, __LINE__, "target separation");
    // Missing, moving away, out of range, already touching.
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 2.0f, 0), bmf_v2_make(10, 0), 1.0f, 0.0f);
    bmf_check(t, !r.hit, __FILE__, __LINE__, "passing above: no hit");
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 0, 0), bmf_v2_make(-10, 0), 1.0f, 0.0f);
    bmf_check(t, !r.hit, __FILE__, __LINE__, "moving away: no hit");
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 0, 0), bmf_v2_make(10, 0), 0.3f, 0.0f);
    bmf_check(t, !r.hit, __FILE__, __LINE__, "contact beyond max_fraction: no hit");
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(0.5f, 0, 0), bmf_v2_make(10, 0), 1.0f, 0.0f);
    bmf_check(t, r.hit && r.fraction == 0.0f, __FILE__, __LINE__, "initially overlapping: hit at 0");

    // A 45-degree box falling onto a box: its corner (0.7071 below its center) touches the top
    // face (y = 1) when the center is at 1.7071: from y = 5 moving -10, fraction 0.32929.
    bmf_phys_geometry small = phys_test_box(0.5f, 0.5f, 0);
    bmf_phys_proxy ps = bmf_phys_proxy_make(&small);
    r = bmf_phys_shape_cast(&pa, origin, &ps, phys_test_at(0.2f, 5.0f, 0.25f * BMF_PI), bmf_v2_make(0, -10), 1.0f, 0.0f);
    f32 expected = (5.0f - 1.70710678f) / 10.0f;
    bmf_check(t, r.hit && r.fraction <= expected + 1e-6f && r.fraction >= expected - 0.25f * BMF_PHYS_LINEAR_SLOP / 10.0f - 1e-6f
              && bmf_v2_distance(r.normal, bmf_v2_make(0, 1)) <= 1e-4f, __FILE__, __LINE__, "rotated box cast onto a box face");
    // Grazing: a circle passing exactly at touching distance converges or stays within the slop.
    r = bmf_phys_shape_cast(&pa, origin, &pb, phys_test_at(-5.0f, 1.5f, 0), bmf_v2_make(10, 0), 1.0f, 0.0f);
    bmf_check(t, r.iterations <= 33, __FILE__, __LINE__, "grazing cast terminates");
}

// Random pairs of circles, capsules, polygons (sharp or rounded) and segments, checked against
// GJK: no missed contact (overlapping or closer than the speculative distance gives points), the
// deepest point's separation equals the rounded distance when the shapes are apart, and the
// normal is GJK's or the reference face physics2d.h's tie rule allows (see the loop).
// The random numbers are drawn one statement at a time, in a fixed order (task 3-22b): C leaves
// the order of argument evaluation open, and clang evaluates right to left for the Windows ABI
// but left to right for Linux and wasm, so draws inside one argument list made different shapes
// on each target. The test runs both orders on every target (task 3-22c): `last_first` is the
// order the Windows runner always used (last argument first: the pairs this test was written and
// tuned with), the other is the one Linux and wasm used before 3-22b (it holds round 8025 of seed
// 0x1B02/9, the tie-rule case in the loop below).
static bmf_phys_geometry phys_test_random_shape(bmf_rng* rng, b32 allow_segment, b32 last_first) {
    for (;;) {
        i32 kind = bmf_rng_range_i32(rng, 0, allow_segment ? 3 : 2);
        f32 radius = bmf_rng_f32(rng) < 0.5f ? 0.0f : 0.05f + 0.3f * bmf_rng_f32(rng);
        f32 v[5];   // the shape's numbers in argument order, drawn last first or first first
        i32 count = kind == 0 ? 3 : kind == 1 ? 5 : kind == 3 ? 4 : 0;
        for (i32 k = 0; k < count; k++) v[last_first ? count - 1 - k : k] = bmf_rng_f32(rng);
        if (kind == 0) return phys_test_circle(v[0] * 0.4f - 0.2f, v[1] * 0.4f - 0.2f, 0.1f + 0.5f * v[2]);
        if (kind == 1) return phys_test_capsule(-0.2f - v[0], v[1] * 0.4f - 0.2f, 0.2f + v[2], v[3] * 0.4f - 0.2f, 0.05f + 0.4f * v[4]);
        if (kind == 3) return phys_test_segment(-1.0f - v[0], v[1] - 0.5f, 1.0f + v[2], v[3] - 0.5f);
        bmf_v2 points[8];
        i32 n = bmf_rng_range_i32(rng, 3, 8);
        for (i32 i = 0; i < n; i++) {
            f32 first = bmf_rng_f32(rng);
            f32 second = bmf_rng_f32(rng);
            f32 x = last_first ? second : first, y = last_first ? first : second;
            points[i] = bmf_v2_make(x * 2.0f - 1.0f, y * 2.0f - 1.0f);
        }
        bmf_phys_hull hull = bmf_phys_hull_compute(points, n);
        if (hull.count == 0) continue;
        bmf_phys_geometry g = { 0 };
        g.type = BMF_PHYS_SHAPE_POLYGON;
        g.polygon = bmf_phys_polygon_make(&hull, radius);
        return g;
    }
}

// The rounded gap between the two proxies along unit axis n (from A to B): min over B of n.b minus
// max over A of n.a, minus both radii. Never more than their distance (it is a projection of it).
static f32 phys_test_axis_gap(const bmf_phys_proxy* pa, bmf_phys_transform xa, const bmf_phys_proxy* pb, bmf_phys_transform xb, bmf_v2 n) {
    f32 a_max = -BMF_F32_MAX, b_min = BMF_F32_MAX;
    for (i32 i = 0; i < pa->count; i++) a_max = bmf_fmaxf(a_max, bmf_v2_dot(n, bmf_phys_transform_point(xa, pa->points[i])));
    for (i32 i = 0; i < pb->count; i++) b_min = bmf_fminf(b_min, bmf_v2_dot(n, bmf_phys_transform_point(xb, pb->points[i])));
    return b_min - a_max - pa->radius - pb->radius;
}

static void test_phys_manifold_random(bmf_test* t) {
    const f32 spec = BMF_PHYS_SPECULATIVE_DISTANCE;
    char note[512];
    i32 note_length = 0;
    for (i32 order = 0; order < 2; order++) {
        b32 last_first = order == 0;
        bmf_rng rng;
        bmf_rng_seed(&rng, 0x1B02u, 9u);
        i32 overlapping = 0, near = 0, apart = 0, tie_faces = 0;
        f32 worst_separation_error = 0.0f, worst_dot = 1.0f;
        for (i32 round = 0; round < 20000; round++) {
            bmf_phys_geometry a = phys_test_random_shape(&rng, 1, last_first);
            bmf_phys_geometry b = phys_test_random_shape(&rng, a.type != BMF_PHYS_SHAPE_SEGMENT, last_first);
            f32 v[6];   // xa: x, y, angle, then xb: x, y, angle (each transform's three drawn last first or first first)
            for (i32 k = 0; k < 3; k++) v[last_first ? 2 - k : k] = bmf_rng_f32(&rng);
            for (i32 k = 0; k < 3; k++) v[last_first ? 5 - k : 3 + k] = bmf_rng_f32(&rng);
            bmf_phys_transform xa = phys_test_at(v[0] - 0.5f, v[1] - 0.5f, v[2] * 6.2831853f);
            bmf_phys_transform xb = phys_test_at(v[3] * 4.0f - 2.0f, v[4] * 4.0f - 2.0f, v[5] * 6.2831853f);
            bmf_phys_proxy pa = bmf_phys_proxy_make(&a), pb = bmf_phys_proxy_make(&b);
            bmf_phys_distance_result d = bmf_phys_distance(&pa, xa, &pb, xb, 1);
            bmf_phys_manifold m = bmf_phys_collide(&a, xa, &b, xb, spec);
            char message[320];
            b32 ok = m.point_count <= 2;
            if (m.point_count > 0) ok = ok && bmf_fabsf(bmf_v2_length(m.normal) - 1.0f) <= 1e-5f && phys_test_max_separation(&m) <= spec + 1e-6f;
            if (d.distance == 0.0f) {
                overlapping++;
                ok = ok && m.point_count > 0 && phys_test_min_separation(&m) <= 1e-4f;
            } else if (d.distance < spec - 1e-4f) {
                near++;
                ok = ok && m.point_count > 0;
            } else {
                apart++;
            }
            f32 gap = 0.0f;
            if (ok && m.point_count > 0 && d.distance > 1e-3f) {
                f32 error = bmf_fabsf(phys_test_min_separation(&m) - d.distance);
                worst_separation_error = bmf_fmaxf(worst_separation_error, error);
                f32 dot = bmf_v2_dot(m.normal, d.normal);
                worst_dot = bmf_fminf(worst_dot, dot);
                // The normal (task 3-22c). physics2d.h's tie rule keeps the first polygon's
                // reference face unless the other's separates more by over BMF_PHYS_LINEAR_SLOP / 2,
                // so the face stays the same from speculative to touching (warm starting keeps its
                // ids). When the closest features are a vertex of the first shape and the inside of
                // the other's face, the first shape's face can win although it is not GJK's axis
                // (round 8025, first first: a polygon vertex 17.4 mm from a segment, 4.5 mm from its
                // end; dot 0.9795). Its axis gap g is then at least d - slop / 2 (d: the distance,
                // which the other face's axis gives exactly; no axis gives more), and the face can
                // tilt by up to acos(1 - slop / (2 d)) when the segment's end is that close: no
                // fixed angle bounds it. So: every normal's axis gap is within half the slop of d,
                // and a normal more than 8 degrees from GJK's (dot <= 0.99) must be such a face,
                // its gap visibly below d.
                gap = phys_test_axis_gap(&pa, xa, &pb, xb, m.normal);
                b32 tie_face = dot <= 0.99f;
                tie_faces += tie_face ? 1 : 0;
                ok = error <= 1e-3f && gap >= d.distance - 0.5f * BMF_PHYS_LINEAR_SLOP - 1e-5f && gap <= d.distance + 1e-5f &&
                     (!tie_face || gap < d.distance - 1e-4f);
            }
            if (!ok) {
                bmf_fmt_buf(message, (i32)sizeof message, "%s, round %i: types %i/%i, GJK distance %f, %i points, min separation %f, normal (%f, %f) vs GJK (%f, %f), axis gap %f",
                            last_first ? "last first" : "first first", round, a.type, b.type, d.distance, m.point_count, m.point_count ? phys_test_min_separation(&m) : 0.0f,
                            m.normal.x, m.normal.y, d.normal.x, d.normal.y, gap);
                bmf_check(t, 0, __FILE__, __LINE__, message);
                return;
            }
        }
        note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length,
                                   "%s%s: %i overlapping, %i within the speculative distance, %i apart; max |separation - distance| %f m; min normal dot %f (%i tie-rule faces)",
                                   order ? "; " : "", last_first ? "last first" : "first first", overlapping, near, apart, worst_separation_error, worst_dot, tie_faces);
        bmf_check(t, overlapping > 1000 && near > 50, __FILE__, __LINE__, "the random pairs cover overlap and near contact");
    }
    bmf_test_note(t, note);
}

// A box and a circle slid across a flat chain of 8 segments (7 joints), resting 5 mm deep: at
// every position the contacts from all segments push straight up (no catching on the joints).
static void test_phys_chain_sweep(bmf_test* t) {
    const f32 spec = BMF_PHYS_SPECULATIVE_DISTANCE;
    bmf_v2 points[9];
    for (i32 i = 0; i < 9; i++) points[i] = bmf_v2_make(-4.0f + (f32)i, 0.0f);
    bmf_phys_geometry shapes[3] = { phys_test_box(0.5f, 0.5f, 0), phys_test_circle(0, 0, 0.5f), phys_test_box(0.3f, 0.3f, 0.1f) };
    f32 heights[3] = { 0.495f, 0.495f, 0.395f };
    for (i32 s = 0; s < 3; s++) {
        i32 contact_positions = 0;
        for (i32 step = 0; step <= 600; step++) {
            f32 x = -3.0f + (f32)step * 0.01f;
            bmf_phys_transform xb = phys_test_at(x, heights[s], 0);
            i32 points_here = 0;
            for (i32 segment = 0; segment < 8; segment++) {
                bmf_phys_geometry chain = phys_test_chain(points, 9, segment);
                bmf_phys_manifold m = bmf_phys_collide(&chain, bmf_phys_transform_identity(), &shapes[s], xb, spec);
                if (m.point_count == 0) continue;
                points_here += m.point_count;
                if (bmf_fabsf(m.normal.x) > 1e-6f || m.normal.y < 0.999999f || bmf_fabsf(phys_test_min_separation(&m) + 0.005f) > 1e-5f) {
                    char message[160];
                    bmf_fmt_buf(message, (i32)sizeof message, "shape %i at x %f, segment %i: normal (%f, %f), separation %f", s, x, segment, m.normal.x, m.normal.y, phys_test_min_separation(&m));
                    bmf_check(t, 0, __FILE__, __LINE__, message);
                    return;
                }
            }
            if (points_here > 0) contact_positions++;
        }
        bmf_check(t, contact_positions == 601, __FILE__, __LINE__, "the sliding shape touches the chain at every position");
    }
}
