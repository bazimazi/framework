// test_phys_geom.c: physics geometry tests (task 1B-01): convex hull on normal and degenerate
// input, polygon construction, mass properties against analytic values (relative error 1e-6),
// bounding boxes, transforms and chain segments.

static f64 phys_test_abs(f64 x) { return x < 0.0 ? -x : x; }

// Relative error check (absolute when expected is 0); keeps the largest error for the note.
static f64 phys_test_max_relative_error;
static void phys_check_relative(bmf_test* t, f64 actual, f64 expected, f64 tolerance, i32 line, const char* what) {
    f64 error = expected != 0.0 ? phys_test_abs((actual - expected) / expected) : phys_test_abs(actual);
    if (error > phys_test_max_relative_error) phys_test_max_relative_error = error;
    char message[256];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: got %f, expected %f (error %f)", what, actual, expected, error);
    bmf_check_at(t, error <= tolerance, __FILE__, line, message);
}

static void phys_check_near(bmf_test* t, f64 actual, f64 expected, f64 tolerance, i32 line, const char* what) {
    char message[256];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: got %f, expected %f", what, actual, expected);
    bmf_check_at(t, phys_test_abs(actual - expected) <= tolerance, __FILE__, line, message);
}

static const f64 PHYS_TEST_PI = 3.14159265358979323846;
static const f64 PHYS_TEST_MASS_TOLERANCE = 1e-6;

// ---------------------------------------------------------------- hull

static void test_phys_hull_basic(bmf_test* t) {
    // A square with interior points, exact edge midpoints and duplicated corners, shuffled.
    bmf_v2 points[] = {
        { 0.2f, 0.1f }, { 1.0f, 1.0f }, { 0.0f, -1.0f }, { -1.0f, -1.0f }, { 1.0f, -1.0f }, { -0.5f, 0.3f },
        { 1.0f, 0.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { -1.0f, -1.0f },
    };
    bmf_phys_hull hull = bmf_phys_hull_compute(points, (i32)(sizeof points / sizeof points[0]));
    bmf_check_eq_i64(t, hull.count, 4, __FILE__, __LINE__, "square hull has 4 points");
    bmf_v2 expected[4] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };   // CCW from lowest x, then y
    bmf_check_eq_mem(t, hull.points, expected, (i64)sizeof expected, __FILE__, __LINE__, "square hull points in CCW order from the lowest-x point");
    bmf_check(t, bmf_phys_hull_validate(&hull), __FILE__, __LINE__, "square hull validates");

    // Eight points on a circle: all kept; nine: more than 8, rejected.
    bmf_v2 ring[9];
    for (i32 i = 0; i < 8; i++) { f32 a = 2.0f * BMF_PI * (f32)i / 8.0f; ring[i] = bmf_v2_make(bmf_cosf(a), bmf_sinf(a)); }
    hull = bmf_phys_hull_compute(ring, 8);
    bmf_check_eq_i64(t, hull.count, 8, __FILE__, __LINE__, "octagon hull has 8 points");
    bmf_check(t, bmf_phys_hull_validate(&hull), __FILE__, __LINE__, "octagon hull validates");
    for (i32 i = 0; i < 9; i++) { f32 a = 2.0f * BMF_PI * (f32)i / 9.0f; ring[i] = bmf_v2_make(bmf_cosf(a), bmf_sinf(a)); }
    hull = bmf_phys_hull_compute(ring, 9);
    bmf_check_eq_i64(t, hull.count, 0, __FILE__, __LINE__, "a 9-vertex hull is rejected");

    // A plain triangle given clockwise comes back counter-clockwise.
    bmf_v2 triangle[3] = { { 0.0f, 0.0f }, { 0.0f, 2.0f }, { 3.0f, 0.0f } };
    hull = bmf_phys_hull_compute(triangle, 3);
    bmf_v2 triangle_ccw[3] = { { 0.0f, 0.0f }, { 3.0f, 0.0f }, { 0.0f, 2.0f } };
    bmf_check_eq_i64(t, hull.count, 3, __FILE__, __LINE__, "triangle hull has 3 points");
    bmf_check_eq_mem(t, hull.points, triangle_ccw, (i64)sizeof triangle_ccw, __FILE__, __LINE__, "triangle hull is CCW");
}

static void test_phys_hull_degenerate(bmf_test* t) {
    // Collinear points: no hull.
    bmf_v2 line[5] = { { 0.0f, 0.0f }, { 1.0f, 1.0f }, { 2.0f, 2.0f }, { -3.0f, -3.0f }, { 0.5f, 0.5f } };
    bmf_check_eq_i64(t, bmf_phys_hull_compute(line, 5).count, 0, __FILE__, __LINE__, "collinear points give no hull");
    // Nearly collinear (within the slop): no hull.
    bmf_v2 thin[3] = { { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 1.0f, 0.004f } };
    bmf_check_eq_i64(t, bmf_phys_hull_compute(thin, 3).count, 0, __FILE__, __LINE__, "a triangle thinner than the slop gives no hull");
    // Coincident points: no hull.
    bmf_v2 same[4] = { { 1.0f, 2.0f }, { 1.0f, 2.0f }, { 1.0f, 2.0f }, { 1.0f, 2.0f } };
    bmf_check_eq_i64(t, bmf_phys_hull_compute(same, 4).count, 0, __FILE__, __LINE__, "coincident points give no hull");
    // Three points within the slop of each other: welded to one, no hull.
    bmf_v2 tiny[3] = { { 0.0f, 0.0f }, { 0.001f, 0.0f }, { 0.0f, 0.001f } };
    bmf_check_eq_i64(t, bmf_phys_hull_compute(tiny, 3).count, 0, __FILE__, __LINE__, "points closer than the slop give no hull");
    // Too few or too many inputs.
    bmf_check_eq_i64(t, bmf_phys_hull_compute(line, 2).count, 0, __FILE__, __LINE__, "2 points give no hull");
    bmf_check_eq_i64(t, bmf_phys_hull_compute(line, 0).count, 0, __FILE__, __LINE__, "0 points give no hull");
    bmf_v2 many[BMF_PHYS_HULL_MAX_INPUT + 1];
    for (i32 i = 0; i < BMF_PHYS_HULL_MAX_INPUT + 1; i++) many[i] = bmf_v2_make((f32)(i % 2), (f32)(i / 2 % 2));
    bmf_check_eq_i64(t, bmf_phys_hull_compute(many, BMF_PHYS_HULL_MAX_INPUT + 1).count, 0, __FILE__, __LINE__, "more than 64 inputs are rejected");
    bmf_check_eq_i64(t, bmf_phys_hull_compute(many, BMF_PHYS_HULL_MAX_INPUT).count, 4, __FILE__, __LINE__, "64 inputs (a duplicated unit square) give 4 points");
    // Non-finite points: no hull.
    bmf_v2 bad[3] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
    bad[1].x = bmf_f32_from_bits(0x7FC00000u);   // NaN
    bmf_check_eq_i64(t, bmf_phys_hull_compute(bad, 3).count, 0, __FILE__, __LINE__, "a NaN point gives no hull");
    bad[1].x = bmf_f32_from_bits(0x7F800000u);   // +Inf
    bmf_check_eq_i64(t, bmf_phys_hull_compute(bad, 3).count, 0, __FILE__, __LINE__, "an infinite point gives no hull");

    // Duplicates and near-duplicates (within the slop) of a square's corners: 4 points.
    bmf_v2 fuzzy[12] = {
        { 0.0f, 0.0f }, { 0.002f, 0.001f }, { 0.0f, 0.0f },
        { 2.0f, 0.0f }, { 1.998f, -0.001f }, { 2.0f, 0.0f },
        { 2.0f, 2.0f }, { 2.003f, 2.0f }, { 2.0f, 2.0f },
        { 0.0f, 2.0f }, { 0.0f, 2.004f }, { 0.0f, 2.0f },
    };
    bmf_phys_hull hull = bmf_phys_hull_compute(fuzzy, 12);
    bmf_check_eq_i64(t, hull.count, 4, __FILE__, __LINE__, "near-duplicate corners weld to 4 points");
    bmf_check(t, bmf_phys_hull_validate(&hull), __FILE__, __LINE__, "welded hull validates");

    // A point 0.001 outside an edge's middle is nearly collinear: dropped.
    bmf_v2 bump[5] = { { 0.0f, 0.0f }, { 1.0f, -0.001f }, { 2.0f, 0.0f }, { 2.0f, 2.0f }, { 0.0f, 2.0f } };
    hull = bmf_phys_hull_compute(bump, 5);
    bmf_check_eq_i64(t, hull.count, 4, __FILE__, __LINE__, "a vertex within the slop of its neighbors' line is dropped");
    // ... but 0.01 outside (twice the slop) stays.
    bump[1].y = -0.01f;
    hull = bmf_phys_hull_compute(bump, 5);
    bmf_check_eq_i64(t, hull.count, 5, __FILE__, __LINE__, "a vertex beyond the slop stays");

    // -0 and +0 give the same bits whichever comes first.
    bmf_v2 zero_a[4] = { { -0.0f, 0.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
    bmf_v2 zero_b[4] = { { 0.0f, 0.0f }, { -0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
    bmf_phys_hull ha = bmf_phys_hull_compute(zero_a, 4), hb = bmf_phys_hull_compute(zero_b, 4);
    bmf_check_eq_mem(t, &ha, &hb, (i64)sizeof ha, __FILE__, __LINE__, "signed zeros do not change the hull bits");

    // validate rejects broken hulls.
    bmf_phys_hull cw = { { { 0.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f } }, 3 };
    bmf_check(t, !bmf_phys_hull_validate(&cw), __FILE__, __LINE__, "a clockwise hull does not validate");
    bmf_phys_hull flat = { { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 2.0f, 0.001f }, { 0.0f, 1.0f } }, 4 };
    bmf_check(t, !bmf_phys_hull_validate(&flat), __FILE__, __LINE__, "a nearly collinear vertex does not validate");
    bmf_phys_hull concave = { { { 0.0f, 0.0f }, { 2.0f, 0.0f }, { 1.0f, 0.5f }, { 2.0f, 2.0f }, { 0.0f, 2.0f } }, 5 };
    bmf_check(t, !bmf_phys_hull_validate(&concave), __FILE__, __LINE__, "a concave hull does not validate");
}

// Random point sets: the hull is valid, contains every input point (within the slop) and is
// bit-identical for every permutation of the input.
static void test_phys_hull_random(bmf_test* t) {
    bmf_rng rng;
    bmf_rng_seed(&rng, 0x1B01u, 7u);
    i32 valid_hulls = 0;
    for (i32 round = 0; round < 2000; round++) {
        i32 n = bmf_rng_range_i32(&rng, 3, 12);
        bmf_v2 points[16];
        for (i32 i = 0; i < n; i++) {
            f32 x = bmf_rng_f32(&rng) * 2.0f - 1.0f;
            f32 y = bmf_rng_f32(&rng) * 2.0f - 1.0f;
            points[i] = bmf_v2_make(x, y);
        }
        if (round % 5 == 0) points[n - 1] = points[0];   // exact duplicates
        bmf_phys_hull hull = bmf_phys_hull_compute(points, n);
        if (hull.count != 0) {
            valid_hulls++;
            if (!bmf_phys_hull_validate(&hull)) { bmf_check(t, 0, __FILE__, __LINE__, "random hull validates"); return; }
            for (i32 i = 0; i < n; i++) {
                for (i32 e = 0; e < hull.count; e++) {
                    bmf_v2 a = hull.points[e], b = hull.points[(e + 1) % hull.count];
                    f32 distance = bmf_v2_cross(bmf_v2_sub(b, a), bmf_v2_sub(points[i], a)) / bmf_v2_length(bmf_v2_sub(b, a));
                    if (distance < -2.0f * BMF_PHYS_LINEAR_SLOP) { bmf_check(t, 0, __FILE__, __LINE__, "every input point lies inside the hull"); return; }
                }
            }
        }
        for (i32 permutation = 0; permutation < 4; permutation++) {
            for (i32 i = n - 1; i > 0; i--) {
                i32 j = bmf_rng_range_i32(&rng, 0, i);
                bmf_v2 swap = points[i]; points[i] = points[j]; points[j] = swap;
            }
            bmf_phys_hull again = bmf_phys_hull_compute(points, n);
            if (__builtin_memcmp(&again, &hull, sizeof hull) != 0) { bmf_check(t, 0, __FILE__, __LINE__, "hull bits do not depend on input order"); return; }
        }
    }
    bmf_check(t, valid_hulls > 1000, __FILE__, __LINE__, "most random sets have a hull of at most 8 points");
}

// ---------------------------------------------------------------- polygons

static void test_phys_polygon_make(bmf_test* t) {
    bmf_v2 points[5] = { { 0.0f, 0.0f }, { 2.0f, -1.0f }, { 3.0f, 1.0f }, { 1.5f, 3.0f }, { -0.5f, 1.5f } };
    bmf_phys_hull hull = bmf_phys_hull_compute(points, 5);
    bmf_check_eq_i64(t, hull.count, 5, __FILE__, __LINE__, "pentagon hull");
    bmf_phys_polygon polygon = bmf_phys_polygon_make(&hull, 0.25f);
    bmf_check_eq_i64(t, polygon.count, 5, __FILE__, __LINE__, "pentagon count");
    bmf_check(t, polygon.radius == 0.25f, __FILE__, __LINE__, "radius kept");
    for (i32 i = 0; i < 5; i++) {
        bmf_v2 n = polygon.normals[i];
        bmf_v2 edge = bmf_v2_sub(polygon.vertices[(i + 1) % 5], polygon.vertices[i]);
        phys_check_near(t, bmf_v2_length(n), 1.0, 1e-6, __LINE__, "normal is unit length");
        phys_check_near(t, bmf_v2_dot(n, edge), 0.0, 1e-6, __LINE__, "normal is perpendicular to its edge");
        bmf_check(t, bmf_v2_dot(n, bmf_v2_sub(polygon.vertices[i], polygon.centroid)) > 0.0f, __FILE__, __LINE__, "normal points outward");
    }
    for (i32 i = 5; i < BMF_PHYS_MAX_POLYGON_VERTICES; i++) {
        bmf_check(t, polygon.vertices[i].x == 0.0f && polygon.normals[i].y == 0.0f, __FILE__, __LINE__, "unused slots are zero (state hashing)");
    }

    // Triangle centroid is the vertex average.
    bmf_v2 tri[3] = { { 1.0f, 1.0f }, { 4.0f, 1.0f }, { 2.0f, 5.0f } };
    hull = bmf_phys_hull_compute(tri, 3);
    polygon = bmf_phys_polygon_make(&hull, 0.0f);
    phys_check_near(t, polygon.centroid.x, 7.0 / 3.0, 1e-6, __LINE__, "triangle centroid x");
    phys_check_near(t, polygon.centroid.y, 7.0 / 3.0, 1e-6, __LINE__, "triangle centroid y");

    // Box helpers.
    bmf_phys_polygon box = bmf_phys_polygon_make_box(2.0f, 1.0f);
    bmf_phys_hull box_hull = bmf_phys_hull_compute(box.vertices, 4);
    bmf_phys_polygon box_from_hull = bmf_phys_polygon_make(&box_hull, 0.0f);
    bmf_check_eq_mem(t, &box, &box_from_hull, (i64)sizeof box, __FILE__, __LINE__, "make_box equals make(hull of its corners)");
    bmf_phys_polygon offset = bmf_phys_polygon_make_offset_box(2.0f, 1.0f, bmf_v2_make(3.0f, -1.0f), 0.5f * BMF_PI);
    phys_check_near(t, offset.centroid.x, 3.0, 1e-6, __LINE__, "offset box centroid x");
    phys_check_near(t, offset.centroid.y, -1.0, 1e-6, __LINE__, "offset box centroid y");
    phys_check_near(t, offset.vertices[0].x, 4.0, 1e-6, __LINE__, "offset box rotated corner x");   // (-2,-1) rotated 90 deg = (1,-2)
    phys_check_near(t, offset.vertices[0].y, -3.0, 1e-6, __LINE__, "offset box rotated corner y");
    phys_check_near(t, offset.normals[0].x, 1.0, 1e-6, __LINE__, "offset box rotated normal x");    // (0,-1) rotated 90 deg = (1,0)
    phys_check_near(t, offset.normals[0].y, 0.0, 1e-6, __LINE__, "offset box rotated normal y");
}

// ---------------------------------------------------------------- mass

static void test_phys_mass_analytic(bmf_test* t) {
    phys_test_max_relative_error = 0.0;
    const f32 density = 2.5f;
    const f64 rho = density;

    // Circle: m = rho pi r^2, I = m r^2 / 2 about its center.
    bmf_phys_circle circle = { { 1.5f, -2.0f }, 0.75f };
    bmf_phys_mass_data md = bmf_phys_circle_mass(&circle, density);
    f64 r = 0.75, mass = rho * PHYS_TEST_PI * r * r;
    phys_check_relative(t, md.mass, mass, PHYS_TEST_MASS_TOLERANCE, __LINE__, "circle mass");
    phys_check_relative(t, md.rotational_inertia, mass * r * r / 2.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "circle inertia");
    bmf_check(t, md.center.x == 1.5f && md.center.y == -2.0f, __FILE__, __LINE__, "circle center");

    // Capsule along a rotated axis, off the origin: rectangle 2r x L plus a disc split in two
    // halves at the rectangle ends; each half's polar moment about the capsule center is
    // A_half (h^2 + 2 h lc) + pi r^4 / 4 (half of a disc's pi r^4 / 2), lc = 4 r / (3 pi).
    bmf_v2 c1 = { 1.0f, 2.0f }, c2 = { 4.0f, 6.0f };   // length 5
    bmf_phys_capsule capsule = { c1, c2, 0.5f };
    md = bmf_phys_capsule_mass(&capsule, density);
    r = 0.5;
    f64 length = 5.0, h = length / 2.0, lc = 4.0 * r / (3.0 * PHYS_TEST_PI);
    f64 area = 2.0 * r * length + PHYS_TEST_PI * r * r;
    f64 polar = (2.0 * r * length) * (length * length + 4.0 * r * r) / 12.0
              + 2.0 * ((PHYS_TEST_PI * r * r / 2.0) * (h * h + 2.0 * h * lc) + PHYS_TEST_PI * r * r * r * r / 4.0);
    phys_check_relative(t, md.mass, rho * area, PHYS_TEST_MASS_TOLERANCE, __LINE__, "capsule mass");
    phys_check_relative(t, md.rotational_inertia, rho * polar, PHYS_TEST_MASS_TOLERANCE, __LINE__, "capsule inertia");
    phys_check_near(t, md.center.x, 2.5, 1e-6, __LINE__, "capsule center x");
    phys_check_near(t, md.center.y, 4.0, 1e-6, __LINE__, "capsule center y");

    // Box w x h: m = rho w h, I = m (w^2 + h^2) / 12.
    bmf_phys_polygon box = bmf_phys_polygon_make_box(1.5f, 0.5f);
    md = bmf_phys_polygon_mass(&box, density);
    f64 w = 3.0, hh = 1.0;
    phys_check_relative(t, md.mass, rho * w * hh, PHYS_TEST_MASS_TOLERANCE, __LINE__, "box mass");
    phys_check_relative(t, md.rotational_inertia, rho * w * hh * (w * w + hh * hh) / 12.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "box inertia");
    phys_check_near(t, md.center.x, 0.0, 1e-6, __LINE__, "box center x");
    phys_check_near(t, md.center.y, 0.0, 1e-6, __LINE__, "box center y");

    // The same box rotated (vertices near the origin: rounding them to f32 changes the box by
    // about 1e-7 relative): same mass and inertia, center moved.
    bmf_phys_polygon rotated_box = bmf_phys_polygon_make_offset_box(1.5f, 0.5f, bmf_v2_make(0.5f, -0.25f), 0.3f);
    md = bmf_phys_polygon_mass(&rotated_box, density);
    phys_check_relative(t, md.mass, rho * w * hh, PHYS_TEST_MASS_TOLERANCE, __LINE__, "rotated box mass");
    phys_check_relative(t, md.rotational_inertia, rho * w * hh * (w * w + hh * hh) / 12.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "rotated box inertia");
    phys_check_near(t, md.center.x, 0.5, 1e-6, __LINE__, "rotated box center x");
    phys_check_near(t, md.center.y, -0.25, 1e-6, __LINE__, "rotated box center y");

    // The box far from the origin (exactly representable vertices): the f64 accumulation about
    // the vertex average loses nothing to the offset.
    bmf_phys_polygon far_box = bmf_phys_polygon_make_offset_box(1.5f, 0.5f, bmf_v2_make(100.0f, -50.0f), 0.0f);
    md = bmf_phys_polygon_mass(&far_box, density);
    phys_check_relative(t, md.mass, rho * w * hh, PHYS_TEST_MASS_TOLERANCE, __LINE__, "far box mass");
    phys_check_relative(t, md.rotational_inertia, rho * w * hh * (w * w + hh * hh) / 12.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "far box inertia");
    phys_check_relative(t, md.center.x, 100.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "far box center x");
    phys_check_relative(t, md.center.y, -50.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "far box center y");

    // Triangle: area from the cross product, centroid = vertex average, polar moment about the
    // centroid = A (a^2 + b^2 + c^2) / 36 with a, b, c the side lengths.
    bmf_v2 tri[3] = { { 1.0f, 1.0f }, { 4.0f, 1.0f }, { 2.0f, 5.0f } };
    bmf_phys_hull tri_hull = bmf_phys_hull_compute(tri, 3);
    bmf_phys_polygon triangle = bmf_phys_polygon_make(&tri_hull, 0.0f);
    md = bmf_phys_polygon_mass(&triangle, density);
    f64 tri_area = 0.5 * (3.0 * 4.0 - 0.0 * 1.0);
    f64 sides_sq = 9.0 + (4.0 + 16.0) + (1.0 + 16.0);
    phys_check_relative(t, md.mass, rho * tri_area, PHYS_TEST_MASS_TOLERANCE, __LINE__, "triangle mass");
    phys_check_relative(t, md.rotational_inertia, rho * tri_area * sides_sq / 36.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "triangle inertia");
    phys_check_relative(t, md.center.x, 7.0 / 3.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "triangle center x");
    phys_check_relative(t, md.center.y, 7.0 / 3.0, PHYS_TEST_MASS_TOLERANCE, __LINE__, "triangle center y");

    // Rounded box (core w x h, radius r): core + 4 edge rectangles + 4 quarter discs at the
    // corners. Quarter disc at corner a (|a|^2 = (w^2 + h^2) / 4): polar moment about the center
    // = A_q |a|^2 + 2 A_q (a . q) + pi r^4 / 8, q = 4 r / (3 pi) (+-1, +-1) pointing outward.
    bmf_phys_polygon rounded = bmf_phys_polygon_make_rounded_box(1.5f, 0.5f, 0.25f);
    md = bmf_phys_polygon_mass(&rounded, density);
    r = 0.25;
    f64 quarter = PHYS_TEST_PI * r * r / 4.0, q = 4.0 * r / (3.0 * PHYS_TEST_PI);
    f64 rounded_area = w * hh + 2.0 * r * (w + hh) + PHYS_TEST_PI * r * r;
    f64 rounded_polar = w * hh * (w * w + hh * hh) / 12.0
                      + 2.0 * (w * r * (w * w + r * r) / 12.0 + w * r * (hh / 2.0 + r / 2.0) * (hh / 2.0 + r / 2.0))
                      + 2.0 * (r * hh * (r * r + hh * hh) / 12.0 + r * hh * (w / 2.0 + r / 2.0) * (w / 2.0 + r / 2.0))
                      + 4.0 * (quarter * (w * w + hh * hh) / 4.0 + 2.0 * quarter * q * (w / 2.0 + hh / 2.0) + PHYS_TEST_PI * r * r * r * r / 8.0);
    phys_check_relative(t, md.mass, rho * rounded_area, PHYS_TEST_MASS_TOLERANCE, __LINE__, "rounded box mass");
    phys_check_relative(t, md.rotational_inertia, rho * rounded_polar, PHYS_TEST_MASS_TOLERANCE, __LINE__, "rounded box inertia");
    phys_check_near(t, md.center.x, 0.0, 1e-6, __LINE__, "rounded box center x");
    phys_check_near(t, md.center.y, 0.0, 1e-6, __LINE__, "rounded box center y");

    // Rounded triangle: area = A + perimeter r + pi r^2 (Steiner formula).
    bmf_phys_polygon rounded_triangle = bmf_phys_polygon_make(&tri_hull, 0.3f);
    md = bmf_phys_polygon_mass(&rounded_triangle, density);
    r = 0.3;
    f64 perimeter = 3.0 + __builtin_sqrt(20.0) + __builtin_sqrt(17.0);
    phys_check_relative(t, md.mass, rho * (tri_area + perimeter * r + PHYS_TEST_PI * r * r), PHYS_TEST_MASS_TOLERANCE, __LINE__, "rounded triangle mass");

    // A rounded polygon with radius -> 0 approaches the sharp one; segments have no mass.
    bmf_phys_geometry geometry = { 0 };
    geometry.type = BMF_PHYS_SHAPE_SEGMENT;
    geometry.segment.point1 = bmf_v2_make(0.0f, 0.0f);
    geometry.segment.point2 = bmf_v2_make(2.0f, 4.0f);
    md = bmf_phys_geometry_mass(&geometry, density);
    bmf_check(t, md.mass == 0.0f && md.rotational_inertia == 0.0f && md.center.x == 1.0f && md.center.y == 2.0f, __FILE__, __LINE__, "segment has no mass, center at the midpoint");
    geometry.type = BMF_PHYS_SHAPE_POLYGON;
    geometry.polygon = box;
    bmf_phys_mass_data via_geometry = bmf_phys_geometry_mass(&geometry, density);
    bmf_phys_mass_data direct = bmf_phys_polygon_mass(&box, density);
    bmf_check_eq_mem(t, &via_geometry, &direct, (i64)sizeof direct, __FILE__, __LINE__, "geometry dispatch equals the direct call");

    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "max relative error %f (limit 1e-6)", phys_test_max_relative_error);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- bounding boxes, transforms, chains

static void phys_check_aabb(bmf_test* t, bmf_aabb box, f32 min_x, f32 min_y, f32 max_x, f32 max_y, i32 line, const char* what) {
    b32 ok = phys_test_abs(box.min.x - min_x) <= 1e-5 && phys_test_abs(box.min.y - min_y) <= 1e-5
          && phys_test_abs(box.max.x - max_x) <= 1e-5 && phys_test_abs(box.max.y - max_y) <= 1e-5;
    char message[256];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: got (%f, %f)..(%f, %f)", what, box.min.x, box.min.y, box.max.x, box.max.y);
    bmf_check_at(t, ok, __FILE__, line, message);
}

static void test_phys_aabb(bmf_test* t) {
    bmf_phys_transform moved = bmf_phys_transform_make(bmf_v2_make(10.0f, 20.0f), 0.5f * BMF_PI);
    bmf_phys_circle circle = { { 1.0f, 0.0f }, 0.5f };   // local (1, 0) rotated 90 deg -> (0, 1)
    phys_check_aabb(t, bmf_phys_circle_aabb(&circle, moved), 9.5f, 20.5f, 10.5f, 21.5f, __LINE__, "circle");
    bmf_phys_capsule capsule = { { -1.0f, 0.0f }, { 1.0f, 0.0f }, 0.25f };   // horizontal -> vertical
    phys_check_aabb(t, bmf_phys_capsule_aabb(&capsule, moved), 9.75f, 18.75f, 10.25f, 21.25f, __LINE__, "capsule");
    bmf_phys_polygon box = bmf_phys_polygon_make_box(1.0f, 1.0f);
    f32 diagonal = bmf_sqrtf(2.0f);
    phys_check_aabb(t, bmf_phys_polygon_aabb(&box, bmf_phys_transform_make(bmf_v2_make(0.0f, 0.0f), 0.25f * BMF_PI)),
                    -diagonal, -diagonal, diagonal, diagonal, __LINE__, "box at 45 degrees");
    bmf_phys_polygon rounded = bmf_phys_polygon_make_rounded_box(1.0f, 2.0f, 0.5f);
    phys_check_aabb(t, bmf_phys_polygon_aabb(&rounded, bmf_phys_transform_identity()), -1.5f, -2.5f, 1.5f, 2.5f, __LINE__, "rounded box");
    bmf_phys_segment segment = { { 3.0f, -1.0f }, { -2.0f, 4.0f } };
    phys_check_aabb(t, bmf_phys_segment_aabb(&segment, bmf_phys_transform_identity()), -2.0f, -1.0f, 3.0f, 4.0f, __LINE__, "segment");

    bmf_phys_geometry geometry = { 0 };
    geometry.type = BMF_PHYS_SHAPE_CHAIN_SEGMENT;
    geometry.chain_segment.ghost1 = bmf_v2_make(-100.0f, -100.0f);   // ghosts are not part of the shape
    geometry.chain_segment.segment = segment;
    geometry.chain_segment.ghost2 = bmf_v2_make(100.0f, 100.0f);
    phys_check_aabb(t, bmf_phys_geometry_aabb(&geometry, bmf_phys_transform_identity()), -2.0f, -1.0f, 3.0f, 4.0f, __LINE__, "chain segment ignores ghosts");
    geometry.type = BMF_PHYS_SHAPE_CIRCLE;
    geometry.circle = circle;
    phys_check_aabb(t, bmf_phys_geometry_aabb(&geometry, moved), 9.5f, 20.5f, 10.5f, 21.5f, __LINE__, "geometry dispatch (circle)");
}

static void test_phys_transform(bmf_test* t) {
    bmf_phys_transform a = bmf_phys_transform_make(bmf_v2_make(3.0f, -2.0f), 0.7f);
    bmf_phys_transform b = bmf_phys_transform_make(bmf_v2_make(-1.0f, 5.0f), -1.9f);
    bmf_v2 p = bmf_v2_make(0.25f, 1.5f);
    bmf_v2 back = bmf_phys_transform_point_inverse(a, bmf_phys_transform_point(a, p));
    phys_check_near(t, back.x, p.x, 1e-6, __LINE__, "inverse undoes the transform (x)");
    phys_check_near(t, back.y, p.y, 1e-6, __LINE__, "inverse undoes the transform (y)");
    // (a * b)(p) == a(b(p)).
    bmf_v2 composed = bmf_phys_transform_point(bmf_phys_transform_mul(a, b), p);
    bmf_v2 nested = bmf_phys_transform_point(a, bmf_phys_transform_point(b, p));
    phys_check_near(t, composed.x, nested.x, 1e-5, __LINE__, "mul composes (x)");
    phys_check_near(t, composed.y, nested.y, 1e-5, __LINE__, "mul composes (y)");
    // a * (inverse(a) * b) == b.
    bmf_phys_transform relative = bmf_phys_transform_inverse_mul(a, b);
    bmf_phys_transform rebuilt = bmf_phys_transform_mul(a, relative);
    phys_check_near(t, rebuilt.position.x, b.position.x, 1e-5, __LINE__, "inverse_mul round trip (position x)");
    phys_check_near(t, rebuilt.position.y, b.position.y, 1e-5, __LINE__, "inverse_mul round trip (position y)");
    phys_check_near(t, rebuilt.rotation.c, b.rotation.c, 1e-6, __LINE__, "inverse_mul round trip (cos)");
    phys_check_near(t, rebuilt.rotation.s, b.rotation.s, 1e-6, __LINE__, "inverse_mul round trip (sin)");
}

static void test_phys_chain_segment(bmf_test* t) {
    bmf_v2 points[4] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 2.0f, 1.0f }, { 3.0f, 1.0f } };
    // Loop: segment 3 joins point 3 to point 0; its ghosts are points 2 and 1.
    bmf_phys_chain_segment s = bmf_phys_chain_segment_make(points, 4, 1, 3);
    bmf_check(t, bmf_v2_equal(s.segment.point1, points[3]) && bmf_v2_equal(s.segment.point2, points[0]), __FILE__, __LINE__, "loop closing segment");
    bmf_check(t, bmf_v2_equal(s.ghost1, points[2]) && bmf_v2_equal(s.ghost2, points[1]), __FILE__, __LINE__, "loop ghosts wrap");
    // Open: inner segment has real neighbors, the end segments get straight continuations.
    s = bmf_phys_chain_segment_make(points, 4, 0, 1);
    bmf_check(t, bmf_v2_equal(s.ghost1, points[0]) && bmf_v2_equal(s.ghost2, points[3]), __FILE__, __LINE__, "open inner ghosts");
    s = bmf_phys_chain_segment_make(points, 4, 0, 0);
    bmf_check(t, bmf_v2_equal(s.ghost1, bmf_v2_make(-1.0f, 0.0f)) && bmf_v2_equal(s.ghost2, points[2]), __FILE__, __LINE__, "open first segment ghost continues straight");
    s = bmf_phys_chain_segment_make(points, 4, 0, 2);
    bmf_check(t, bmf_v2_equal(s.ghost1, points[1]) && bmf_v2_equal(s.ghost2, bmf_v2_make(4.0f, 1.0f)), __FILE__, __LINE__, "open last segment ghost continues straight");
}
