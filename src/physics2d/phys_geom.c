// phys_geom.c: shape geometry, convex hull, mass properties and bounding boxes (task 1B-01).
// Contracts are in physics2d.h. Simulation code: deterministic math only (D-37).

// ---------------------------------------------------------------- convex hull

static b32 phys_v2_is_finite(bmf_v2 p) {
    return (bmf_f32_bits(p.x) & 0x7F800000u) != 0x7F800000u && (bmf_f32_bits(p.y) & 0x7F800000u) != 0x7F800000u;
}

// Signed distance of p from the line a -> b (positive on the left). |b - a| > 0. A convex CCW
// vertex lies left of the line from its next neighbor to its previous one.
static f32 phys_line_distance(bmf_v2 a, bmf_v2 b, bmf_v2 p) {
    bmf_v2 d = bmf_v2_sub(b, a);
    return bmf_v2_cross(d, bmf_v2_sub(p, a)) / bmf_v2_length(d);
}

bmf_phys_hull bmf_phys_hull_compute(const bmf_v2* points, i32 count) {
    bmf_phys_hull hull = { 0 };
    if (count < 3 || count > BMF_PHYS_HULL_MAX_INPUT) return hull;

    // 1. Copy, rejecting non-finite points; + 0.0f turns -0 into +0 so the result does not depend
    //    on which of two equal points came first.
    bmf_v2 sorted[BMF_PHYS_HULL_MAX_INPUT];
    for (i32 i = 0; i < count; i++) {
        if (!phys_v2_is_finite(points[i])) return hull;
        sorted[i] = bmf_v2_make(points[i].x + 0.0f, points[i].y + 0.0f);
    }

    // 2. Sort by x, then y (insertion sort, n <= 64): makes the result independent of input order.
    for (i32 i = 1; i < count; i++) {
        bmf_v2 key = sorted[i];
        i32 j = i - 1;
        while (j >= 0 && (sorted[j].x > key.x || (sorted[j].x == key.x && sorted[j].y > key.y))) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }

    // 3. Weld: drop points within the slop of an already kept point (kept = earlier in sort order).
    bmf_v2 unique[BMF_PHYS_HULL_MAX_INPUT];
    i32 unique_count = 0;
    const f32 slop_sq = BMF_PHYS_LINEAR_SLOP * BMF_PHYS_LINEAR_SLOP;
    for (i32 i = 0; i < count; i++) {
        b32 duplicate = 0;
        for (i32 j = 0; j < unique_count && !duplicate; j++) duplicate = bmf_v2_distance_sq(sorted[i], unique[j]) < slop_sq;
        if (!duplicate) unique[unique_count++] = sorted[i];
    }
    if (unique_count < 3) return hull;

    // 4. Andrew's monotone chain: lower hull left to right, upper hull right to left. A turn
    //    that is not strictly left (cross <= 0) pops, so exactly collinear points are dropped.
    bmf_v2 chain[2 * BMF_PHYS_HULL_MAX_INPUT];
    i32 k = 0;
    for (i32 i = 0; i < unique_count; i++) {
        while (k >= 2 && bmf_v2_cross(bmf_v2_sub(chain[k - 1], chain[k - 2]), bmf_v2_sub(unique[i], chain[k - 2])) <= 0.0f) k--;
        chain[k++] = unique[i];
    }
    for (i32 i = unique_count - 2, lower_end = k + 1; i >= 0; i--) {
        while (k >= lower_end && bmf_v2_cross(bmf_v2_sub(chain[k - 1], chain[k - 2]), bmf_v2_sub(unique[i], chain[k - 2])) <= 0.0f) k--;
        chain[k++] = unique[i];
    }
    k--;   // the last point repeats the first
    if (k < 3) return hull;

    // 5. Drop nearly collinear vertices (closer than the slop to the line through their
    //    neighbors), the first one found each pass, until none is left.
    b32 removed = 1;
    while (removed && k >= 3) {
        removed = 0;
        for (i32 i = 0; i < k; i++) {
            bmf_v2 previous = chain[(i + k - 1) % k], next = chain[(i + 1) % k];
            if (phys_line_distance(next, previous, chain[i]) > BMF_PHYS_LINEAR_SLOP) continue;
            for (i32 j = i; j < k - 1; j++) chain[j] = chain[j + 1];
            k--;
            removed = 1;
            break;
        }
    }
    if (k < 3 || k > BMF_PHYS_MAX_POLYGON_VERTICES) return hull;

    // 6. Start at the lowest-x (then lowest-y) vertex; step 5 may have dropped the first one.
    i32 start = 0;
    for (i32 i = 1; i < k; i++) {
        if (chain[i].x < chain[start].x || (chain[i].x == chain[start].x && chain[i].y < chain[start].y)) start = i;
    }
    for (i32 i = 0; i < k; i++) hull.points[i] = chain[(start + i) % k];
    hull.count = k;
    return hull;
}

b32 bmf_phys_hull_validate(const bmf_phys_hull* hull) {
    i32 n = hull->count;
    if (n < 3 || n > BMF_PHYS_MAX_POLYGON_VERTICES) return 0;
    for (i32 i = 0; i < n; i++) {
        if (!phys_v2_is_finite(hull->points[i])) return 0;
    }
    for (i32 i = 0; i < n; i++) {
        bmf_v2 a = hull->points[i], b = hull->points[(i + 1) % n];
        if (bmf_v2_distance_sq(a, b) <= BMF_PHYS_LINEAR_SLOP * BMF_PHYS_LINEAR_SLOP) return 0;
        // Strictly convex and counter-clockwise: every other point strictly left of each edge.
        for (i32 j = 0; j < n; j++) {
            if (j == i || j == (i + 1) % n) continue;
            if (bmf_v2_cross(bmf_v2_sub(b, a), bmf_v2_sub(hull->points[j], a)) <= 0.0f) return 0;
        }
        // Not nearly collinear with its neighbors.
        bmf_v2 previous = hull->points[(i + n - 1) % n];
        if (phys_line_distance(b, previous, a) <= BMF_PHYS_LINEAR_SLOP) return 0;
    }
    return 1;
}

// ---------------------------------------------------------------- area moments
// Accumulated in f64 relative to a reference point: area, first moment (area * centroid) and
// polar second moment about the reference (all per unit density).

static const f64 PHYS_PI_F64 = 3.14159265358979323846;

typedef struct phys_area_moments { f64 area, moment_x, moment_y, polar; } phys_area_moments;

// Triangle a, b, c (relative to the reference, any winding: the signed area is used, so a
// counter-clockwise triangle adds). Polar moment about the reference:
// area / 6 * (a.a + b.b + c.c + a.b + b.c + c.a).
static void phys_add_triangle(phys_area_moments* m, f64 ax, f64 ay, f64 bx, f64 by, f64 cx, f64 cy) {
    f64 area = 0.5 * ((bx - ax) * (cy - ay) - (by - ay) * (cx - ax));
    m->area += area;
    m->moment_x += area * (ax + bx + cx) / 3.0;
    m->moment_y += area * (ay + by + cy) / 3.0;
    m->polar += area / 6.0 * (ax * ax + ay * ay + bx * bx + by * by + cx * cx + cy * cy + ax * bx + ay * by + bx * cx + by * cy + cx * ax + cy * ay);
}

// Moments to mass data: mass = density * area, center = reference + first moment / area,
// inertia about the center = density * (polar - area * |center - reference|^2).
static bmf_phys_mass_data phys_mass_from_moments(const phys_area_moments* m, f64 reference_x, f64 reference_y, f32 density) {
    bmf_phys_mass_data data = { 0 };
    if (m->area <= 0.0) return data;
    f64 cx = m->moment_x / m->area, cy = m->moment_y / m->area;
    data.mass = (f32)((f64)density * m->area);
    data.center = bmf_v2_make((f32)(reference_x + cx), (f32)(reference_y + cy));
    data.rotational_inertia = (f32)((f64)density * (m->polar - m->area * (cx * cx + cy * cy)));
    return data;
}

// ---------------------------------------------------------------- polygon construction

bmf_phys_polygon bmf_phys_polygon_make(const bmf_phys_hull* hull, f32 radius) {
    BMF_ASSERT(bmf_phys_hull_validate(hull));
    BMF_ASSERT(radius >= 0.0f);
    bmf_phys_polygon polygon = { 0 };
    i32 n = hull->count;
    polygon.count = n;
    polygon.radius = radius;
    for (i32 i = 0; i < n; i++) polygon.vertices[i] = hull->points[i];
    for (i32 i = 0; i < n; i++) {
        bmf_v2 edge = bmf_v2_sub(polygon.vertices[(i + 1) % n], polygon.vertices[i]);
        // Right of a CCW edge = outward; 0.0f - x gives +0 for x = 0 (the same bits as make_box).
        polygon.normals[i] = bmf_v2_normalize_or_zero(bmf_v2_make(edge.y, 0.0f - edge.x));
    }
    // Area centroid by a triangle fan from the vertex average, in f64 (symmetric shapes come out
    // exactly centered).
    f64 reference_x = 0.0, reference_y = 0.0;
    for (i32 i = 0; i < n; i++) { reference_x += polygon.vertices[i].x; reference_y += polygon.vertices[i].y; }
    reference_x /= (f64)n;
    reference_y /= (f64)n;
    phys_area_moments m = { 0.0, 0.0, 0.0, 0.0 };
    for (i32 i = 0; i < n; i++) {
        bmf_v2 a = polygon.vertices[i], b = polygon.vertices[(i + 1) % n];
        phys_add_triangle(&m, 0.0, 0.0, (f64)a.x - reference_x, (f64)a.y - reference_y, (f64)b.x - reference_x, (f64)b.y - reference_y);
    }
    polygon.centroid = bmf_v2_make((f32)(reference_x + m.moment_x / m.area), (f32)(reference_y + m.moment_y / m.area));
    return polygon;
}

bmf_phys_polygon bmf_phys_polygon_make_rounded_box(f32 half_width, f32 half_height, f32 radius) {
    BMF_ASSERT(half_width > 0.0f && half_height > 0.0f && radius >= 0.0f);
    bmf_phys_polygon polygon = { 0 };
    polygon.count = 4;
    polygon.radius = radius;
    polygon.vertices[0] = bmf_v2_make(-half_width, -half_height);
    polygon.vertices[1] = bmf_v2_make(half_width, -half_height);
    polygon.vertices[2] = bmf_v2_make(half_width, half_height);
    polygon.vertices[3] = bmf_v2_make(-half_width, half_height);
    polygon.normals[0] = bmf_v2_make(0.0f, -1.0f);
    polygon.normals[1] = bmf_v2_make(1.0f, 0.0f);
    polygon.normals[2] = bmf_v2_make(0.0f, 1.0f);
    polygon.normals[3] = bmf_v2_make(-1.0f, 0.0f);
    polygon.centroid = bmf_v2_make(0.0f, 0.0f);
    return polygon;
}

bmf_phys_polygon bmf_phys_polygon_make_box(f32 half_width, f32 half_height) {
    return bmf_phys_polygon_make_rounded_box(half_width, half_height, 0.0f);
}

bmf_phys_polygon bmf_phys_polygon_make_offset_box(f32 half_width, f32 half_height, bmf_v2 center, f32 angle) {
    bmf_phys_polygon box = bmf_phys_polygon_make_box(half_width, half_height);
    return bmf_phys_polygon_transform(&box, bmf_phys_transform_make(center, angle));
}

bmf_phys_polygon bmf_phys_polygon_transform(const bmf_phys_polygon* polygon, bmf_phys_transform t) {
    bmf_phys_polygon out = *polygon;
    for (i32 i = 0; i < polygon->count; i++) {
        out.vertices[i] = bmf_phys_transform_point(t, polygon->vertices[i]);
        out.normals[i] = bmf_rot_apply(t.rotation, polygon->normals[i]);
    }
    out.centroid = bmf_phys_transform_point(t, polygon->centroid);
    return out;
}

bmf_phys_chain_segment bmf_phys_chain_segment_make(const bmf_v2* points, i32 count, b32 loop, i32 index) {
    BMF_ASSERT(loop ? (count >= 3 && index >= 0 && index < count) : (count >= 2 && index >= 0 && index < count - 1));
    bmf_phys_chain_segment s;
    bmf_v2 p1 = points[index];
    bmf_v2 p2 = points[loop ? (index + 1) % count : index + 1];
    s.segment.point1 = p1;
    s.segment.point2 = p2;
    if (loop) {
        s.ghost1 = points[(index + count - 1) % count];
        s.ghost2 = points[(index + 2) % count];
    } else {
        s.ghost1 = index > 0 ? points[index - 1] : bmf_v2_sub(bmf_v2_scale(p1, 2.0f), p2);
        s.ghost2 = index + 2 < count ? points[index + 2] : bmf_v2_sub(bmf_v2_scale(p2, 2.0f), p1);
    }
    return s;
}

// ---------------------------------------------------------------- mass

bmf_phys_mass_data bmf_phys_circle_mass(const bmf_phys_circle* circle, f32 density) {
    f64 r = circle->radius;
    f64 mass = (f64)density * PHYS_PI_F64 * r * r;
    bmf_phys_mass_data data = { (f32)mass, circle->center, (f32)(mass * 0.5 * r * r) };
    return data;
}

// A capsule is a 2r x L rectangle plus two half discs (a full disc of radius r split at the
// rectangle's ends). Each half disc's centroid lies lc = 4r / (3 pi) beyond its rectangle end, so
// its inertia about its centroid is (m/2) (r^2/2 - lc^2), and about the capsule center
// (m/2) (r^2/2 - lc^2 + (h + lc)^2) = (m/2) (r^2/2 + h^2 + 2 h lc), h = L / 2.
bmf_phys_mass_data bmf_phys_capsule_mass(const bmf_phys_capsule* capsule, f32 density) {
    f64 r = capsule->radius;
    f64 dx = (f64)capsule->center2.x - capsule->center1.x, dy = (f64)capsule->center2.y - capsule->center1.y;
    f64 length = __builtin_sqrt(dx * dx + dy * dy);
    f64 h = 0.5 * length;
    f64 rectangle_mass = (f64)density * 2.0 * r * length;
    f64 disc_mass = (f64)density * PHYS_PI_F64 * r * r;
    f64 lc = 4.0 * r / (3.0 * PHYS_PI_F64);
    f64 inertia = rectangle_mass * (length * length + 4.0 * r * r) / 12.0 + disc_mass * (0.5 * r * r + h * h + 2.0 * h * lc);
    bmf_phys_mass_data data;
    data.mass = (f32)(rectangle_mass + disc_mass);
    data.center = bmf_v2_make((f32)(0.5 * ((f64)capsule->center1.x + capsule->center2.x)), (f32)(0.5 * ((f64)capsule->center1.y + capsule->center2.y)));
    data.rotational_inertia = (f32)inertia;
    return data;
}

// A rounded polygon (the core polygon swept by a disc of `radius`) is exactly: the core polygon,
// one radius-thick rectangle outside each edge, and one circular sector at each vertex between
// the normals of its two edges (the sector angles add up to 2 pi). Sector of angle theta at apex
// v: area theta r^2 / 2, polar moment about v theta r^4 / 4, centroid on the bisector at
// d = 4 r sin(theta / 2) / (3 theta) from v.
bmf_phys_mass_data bmf_phys_polygon_mass(const bmf_phys_polygon* polygon, f32 density) {
    i32 n = polygon->count;
    BMF_ASSERT(n >= 3 && n <= BMF_PHYS_MAX_POLYGON_VERTICES);
    // Reference: the vertex average (inside the polygon, near the centroid: small cancellation).
    f64 reference_x = 0.0, reference_y = 0.0;
    for (i32 i = 0; i < n; i++) { reference_x += polygon->vertices[i].x; reference_y += polygon->vertices[i].y; }
    reference_x /= (f64)n;
    reference_y /= (f64)n;
    f64 vx[BMF_PHYS_MAX_POLYGON_VERTICES], vy[BMF_PHYS_MAX_POLYGON_VERTICES];
    for (i32 i = 0; i < n; i++) { vx[i] = (f64)polygon->vertices[i].x - reference_x; vy[i] = (f64)polygon->vertices[i].y - reference_y; }

    phys_area_moments m = { 0.0, 0.0, 0.0, 0.0 };
    for (i32 i = 0; i < n; i++) {
        i32 j = (i + 1) % n;
        phys_add_triangle(&m, 0.0, 0.0, vx[i], vy[i], vx[j], vy[j]);
    }
    f64 r = polygon->radius;
    if (r > 0.0) {
        for (i32 i = 0; i < n; i++) {
            i32 j = (i + 1) % n;
            // Edge rectangle i outside the edge: v_i, v_i + r n_i, v_j + r n_i, v_j (counter-clockwise:
            // the normal is right of v_i -> v_j), as two triangles.
            f64 ox = r * polygon->normals[i].x, oy = r * polygon->normals[i].y;
            phys_add_triangle(&m, vx[i], vy[i], vx[i] + ox, vy[i] + oy, vx[j] + ox, vy[j] + oy);
            phys_add_triangle(&m, vx[i], vy[i], vx[j] + ox, vy[j] + oy, vx[j], vy[j]);
            // Sector at v_j between n_i and n_j.
            bmf_v2 n0 = polygon->normals[i], n1 = polygon->normals[j];
            f64 theta = bmf_atan2f(bmf_v2_cross(n0, n1), bmf_v2_dot(n0, n1));
            if (theta <= 0.0) continue;
            f64 chord_x = (f64)n1.x - n0.x, chord_y = (f64)n1.y - n0.y;
            f64 sin_half = 0.5 * __builtin_sqrt(chord_x * chord_x + chord_y * chord_y);
            f64 bisector_x = (f64)n0.x + n1.x, bisector_y = (f64)n0.y + n1.y;
            f64 bisector_length = __builtin_sqrt(bisector_x * bisector_x + bisector_y * bisector_y);
            bisector_x /= bisector_length;
            bisector_y /= bisector_length;
            f64 sector_area = 0.5 * theta * r * r;
            f64 d = 4.0 * r * sin_half / (3.0 * theta);
            f64 sx = vx[j] + d * bisector_x, sy = vy[j] + d * bisector_y;
            m.area += sector_area;
            m.moment_x += sector_area * sx;
            m.moment_y += sector_area * sy;
            m.polar += 0.25 * theta * r * r * r * r - sector_area * d * d + sector_area * (sx * sx + sy * sy);
        }
    }
    return phys_mass_from_moments(&m, reference_x, reference_y, density);
}

bmf_phys_mass_data bmf_phys_geometry_mass(const bmf_phys_geometry* geometry, f32 density) {
    switch (geometry->type) {
        case BMF_PHYS_SHAPE_CIRCLE: return bmf_phys_circle_mass(&geometry->circle, density);
        case BMF_PHYS_SHAPE_CAPSULE: return bmf_phys_capsule_mass(&geometry->capsule, density);
        case BMF_PHYS_SHAPE_POLYGON: return bmf_phys_polygon_mass(&geometry->polygon, density);
        default: break;
    }
    const bmf_phys_segment* s = geometry->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT ? &geometry->chain_segment.segment : &geometry->segment;
    bmf_phys_mass_data data = { 0 };
    data.center = bmf_v2_scale(bmf_v2_add(s->point1, s->point2), 0.5f);
    return data;
}

// ---------------------------------------------------------------- bounding boxes

bmf_aabb bmf_phys_circle_aabb(const bmf_phys_circle* circle, bmf_phys_transform t) {
    bmf_v2 c = bmf_phys_transform_point(t, circle->center);
    bmf_v2 r = bmf_v2_make(circle->radius, circle->radius);
    return bmf_aabb_make(bmf_v2_sub(c, r), bmf_v2_add(c, r));
}

bmf_aabb bmf_phys_capsule_aabb(const bmf_phys_capsule* capsule, bmf_phys_transform t) {
    bmf_v2 a = bmf_phys_transform_point(t, capsule->center1), b = bmf_phys_transform_point(t, capsule->center2);
    bmf_v2 r = bmf_v2_make(capsule->radius, capsule->radius);
    return bmf_aabb_make(bmf_v2_sub(bmf_v2_min(a, b), r), bmf_v2_add(bmf_v2_max(a, b), r));
}

bmf_aabb bmf_phys_polygon_aabb(const bmf_phys_polygon* polygon, bmf_phys_transform t) {
    bmf_v2 lo = bmf_phys_transform_point(t, polygon->vertices[0]), hi = lo;
    for (i32 i = 1; i < polygon->count; i++) {
        bmf_v2 v = bmf_phys_transform_point(t, polygon->vertices[i]);
        lo = bmf_v2_min(lo, v);
        hi = bmf_v2_max(hi, v);
    }
    bmf_v2 r = bmf_v2_make(polygon->radius, polygon->radius);
    return bmf_aabb_make(bmf_v2_sub(lo, r), bmf_v2_add(hi, r));
}

bmf_aabb bmf_phys_segment_aabb(const bmf_phys_segment* segment, bmf_phys_transform t) {
    bmf_v2 a = bmf_phys_transform_point(t, segment->point1), b = bmf_phys_transform_point(t, segment->point2);
    return bmf_aabb_make(bmf_v2_min(a, b), bmf_v2_max(a, b));
}

bmf_aabb bmf_phys_geometry_aabb(const bmf_phys_geometry* geometry, bmf_phys_transform t) {
    switch (geometry->type) {
        case BMF_PHYS_SHAPE_CIRCLE: return bmf_phys_circle_aabb(&geometry->circle, t);
        case BMF_PHYS_SHAPE_CAPSULE: return bmf_phys_capsule_aabb(&geometry->capsule, t);
        case BMF_PHYS_SHAPE_POLYGON: return bmf_phys_polygon_aabb(&geometry->polygon, t);
        case BMF_PHYS_SHAPE_SEGMENT: return bmf_phys_segment_aabb(&geometry->segment, t);
        default: break;
    }
    return bmf_phys_segment_aabb(&geometry->chain_segment.segment, t);
}
