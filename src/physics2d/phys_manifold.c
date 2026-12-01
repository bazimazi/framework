// phys_manifold.c: contact manifolds for every shape pair (task 1B-02). Contracts are in
// physics2d.h. Simulation code: deterministic math only (D-37).
//
// Every shape is handled as a "rounded polygon": a core point set (1 point for a circle, 2 for a
// capsule, segment or chain segment, 3..8 for a polygon) plus a radius, stored in a
// bmf_phys_polygon (count 1..8; a 2-point core has the two opposite edge normals). The work is
// done in A's local frame (B moved into it), then the points go to world space. Two routines
// cover all pairs:
// - phys_collide_rounded_segments: both cores have at most 2 points (circle, capsule, segment).
//   Closest points of the core segments; two points for near-parallel overlapping segments.
// - phys_collide_polygons: the first core has 3+ points. Separating axes over the edge normals
//   of both (a 3+ point core guarantees the separating axis theorem holds), reference face plus
//   clipping, and a vertex-vertex case for rounded corners.
// Chain segments run the two-sided segment pair, then a one-sided and ghost-vertex filter.
// Contact points sit midway between the two surfaces: with c the core point on the incident side,
// s its core separation from the reference face along n, the point is c + n (rRef - rInc - s) / 2
// and the separation s - rRef - rInc.

// A local manifold: points in the common frame, normal from the first shape to the second.
static bmf_phys_manifold phys_manifold_empty(void) {
    bmf_phys_manifold m = { 0 };
    return m;
}

static void phys_manifold_add(bmf_phys_manifold* m, bmf_v2 point, f32 separation, u32 id) {
    bmf_phys_manifold_point* p = &m->points[m->point_count++];
    p->point = point;
    p->separation = separation;
    p->id = id;
}

static bmf_phys_manifold phys_manifold_negate(bmf_phys_manifold m) {
    m.normal = bmf_v2_neg(m.normal);
    return m;
}

// The rounded-polygon form of a shape (its own local frame).
static bmf_phys_polygon phys_rounded_make(const bmf_phys_geometry* geometry) {
    bmf_phys_polygon p = { 0 };
    bmf_v2 point1, point2;
    f32 radius = 0.0f;
    switch (geometry->type) {
        case BMF_PHYS_SHAPE_POLYGON:
            return geometry->polygon;
        case BMF_PHYS_SHAPE_CIRCLE:
            p.count = 1;
            p.vertices[0] = geometry->circle.center;
            p.centroid = geometry->circle.center;
            p.radius = geometry->circle.radius;
            return p;
        case BMF_PHYS_SHAPE_CAPSULE:
            point1 = geometry->capsule.center1;
            point2 = geometry->capsule.center2;
            radius = geometry->capsule.radius;
            break;
        case BMF_PHYS_SHAPE_SEGMENT:
            point1 = geometry->segment.point1;
            point2 = geometry->segment.point2;
            break;
        default:
            point1 = geometry->chain_segment.segment.point1;
            point2 = geometry->chain_segment.segment.point2;
            break;
    }
    p.radius = radius;
    p.centroid = bmf_v2_scale(bmf_v2_add(point1, point2), 0.5f);
    bmf_v2 e = bmf_v2_sub(point2, point1);
    if (bmf_v2_dot(e, e) < 1e-12f) {   // degenerate: a point
        p.count = 1;
        p.vertices[0] = p.centroid;
        return p;
    }
    p.count = 2;
    p.vertices[0] = point1;
    p.vertices[1] = point2;
    p.normals[0] = bmf_v2_normalize_or_zero(bmf_v2_make(e.y, 0.0f - e.x));   // right of point1 -> point2
    p.normals[1] = bmf_v2_neg(p.normals[0]);
    return p;
}

// ---------------------------------------------------------------- circles, capsules, segments

static bmf_phys_manifold phys_collide_rounded_segments(const bmf_phys_polygon* a, const bmf_phys_polygon* b, f32 speculative_distance) {
    bmf_phys_manifold m = phys_manifold_empty();
    bmf_v2 p1 = a->vertices[0], q1 = a->count == 2 ? a->vertices[1] : p1;
    bmf_v2 p2 = b->vertices[0], q2 = b->count == 2 ? b->vertices[1] : p2;
    f32 radius_a = a->radius, radius_b = b->radius, radii = radius_a + radius_b;
    bmf_phys_segment_distance_result sd = bmf_phys_segment_distance(p1, q1, p2, q2);
    f32 distance = bmf_sqrtf(sd.distance_squared);
    if (distance - radii > speculative_distance) return m;

    // Two near-parallel segments: clip B's segment to A's extent and keep both ends.
    if (a->count == 2 && b->count == 2) {
        bmf_v2 d1 = bmf_v2_sub(q1, p1), d2 = bmf_v2_sub(q2, p2);
        f32 length1 = bmf_v2_length(d1);
        bmf_v2 u1 = bmf_v2_div(d1, length1), u2 = bmf_v2_normalize_or_zero(d2);
        const f32 parallel_sine = 0.05f;   // about 2.9 degrees
        if (bmf_fabsf(bmf_v2_cross(u1, u2)) < parallel_sine) {
            bmf_v2 n = bmf_v2_make(-u1.y, u1.x);
            f32 side = bmf_v2_dot(n, bmf_v2_sub(sd.closest2, sd.closest1));
            if (side == 0.0f) side = bmf_v2_dot(n, bmf_v2_sub(b->centroid, a->centroid));
            if (side < 0.0f) n = bmf_v2_neg(n);
            f32 sp = bmf_v2_dot(bmf_v2_sub(p2, p1), u1), sq = bmf_v2_dot(bmf_v2_sub(q2, p1), u1);
            b32 outside = (sp < 0.0f && sq < 0.0f) || (sp > length1 && sq > length1);
            if (!outside) {
                bmf_v2 wp = p2, wq = q2;
                if (sp < 0.0f) wp = bmf_v2_lerp(p2, q2, (0.0f - sp) / (sq - sp));
                else if (sp > length1) wp = bmf_v2_lerp(p2, q2, (length1 - sp) / (sq - sp));
                if (sq < 0.0f) wq = bmf_v2_lerp(q2, p2, (0.0f - sq) / (sp - sq));
                else if (sq > length1) wq = bmf_v2_lerp(q2, p2, (length1 - sq) / (sp - sq));
                if (bmf_v2_distance_sq(wp, wq) > BMF_PHYS_LINEAR_SLOP * BMF_PHYS_LINEAR_SLOP) {
                    bmf_v2 ends[2] = { wp, wq };
                    for (i32 k = 0; k < 2; k++) {
                        f32 core = bmf_v2_dot(bmf_v2_sub(ends[k], p1), n);
                        if (core - radii > speculative_distance) continue;
                        phys_manifold_add(&m, bmf_v2_add_scaled(ends[k], n, 0.5f * (radius_a - radius_b - core)), core - radii, 0x100u | (u32)k);
                    }
                    if (m.point_count > 0) { m.normal = n; return m; }
                }
            }
        }
    }

    // One point along the closest points; when the cores touch or cross, a perpendicular of a
    // segment (pointing toward B) with the deepest core separation along it.
    bmf_v2 n;
    f32 separation = distance - radii;
    if (distance > 1e-7f) {
        n = bmf_v2_div(bmf_v2_sub(sd.closest2, sd.closest1), distance);
    } else {
        bmf_v2 toward_b = bmf_v2_sub(b->centroid, a->centroid);
        if (a->count == 2) {
            n = a->normals[1];   // left of A's segment
            if (bmf_v2_dot(n, toward_b) < 0.0f) n = bmf_v2_neg(n);
            f32 deepest = bmf_fminf(bmf_v2_dot(bmf_v2_sub(p2, p1), n), bmf_v2_dot(bmf_v2_sub(q2, p1), n));
            separation = bmf_fminf(deepest, 0.0f) - radii;
        } else if (b->count == 2) {   // A's point on B's segment
            n = b->normals[1];
            if (bmf_v2_dot(n, toward_b) < 0.0f) n = bmf_v2_neg(n);
        } else {
            n = bmf_v2_normalize_or_zero(toward_b);
            if (n.x == 0.0f && n.y == 0.0f) n = bmf_v2_make(0.0f, 1.0f);
        }
    }
    if (separation > speculative_distance) return m;
    bmf_v2 point = bmf_v2_scale(bmf_v2_add_scaled(bmf_v2_add(sd.closest1, sd.closest2), n, radius_a - radius_b), 0.5f);
    phys_manifold_add(&m, point, separation, 0u);
    m.normal = n;
    return m;
}

// ---------------------------------------------------------------- polygons

// The edge of p whose normal separates q the most: max over p's edges of min over q's vertices of
// dot(normal, vertex - edge start). -F32_MAX when p has no edges (1 point).
static f32 phys_max_separation(const bmf_phys_polygon* p, const bmf_phys_polygon* q, i32* edge_out) {
    f32 best = -BMF_F32_MAX;
    i32 best_edge = 0;
    i32 edge_count = p->count >= 2 ? p->count : 0;
    for (i32 i = 0; i < edge_count; i++) {
        bmf_v2 n = p->normals[i], v = p->vertices[i];
        f32 least = BMF_F32_MAX;
        for (i32 j = 0; j < q->count; j++) least = bmf_fminf(least, bmf_v2_dot(n, bmf_v2_sub(q->vertices[j], v)));
        if (least > best) { best = least; best_edge = i; }
    }
    *edge_out = best_edge;
    return best;
}

// Contact against reference edge `edge` of `reference` (normal n, from vertices[edge] to
// vertices[edge + 1]): the incident edge of `incident` (the one most anti-parallel to n, or its
// single point) clipped to the reference edge's extent. Normal from the reference to the
// incident shape; ids (edge << 8) | incident vertex | id_bits.
static bmf_phys_manifold phys_reference_contact(const bmf_phys_polygon* reference, i32 edge, const bmf_phys_polygon* incident, u32 id_bits, f32 speculative_distance) {
    bmf_phys_manifold m = phys_manifold_empty();
    i32 i1 = edge, i2 = (edge + 1) % reference->count;
    bmf_v2 v1 = reference->vertices[i1], v2 = reference->vertices[i2], n = reference->normals[i1];
    f32 radii = reference->radius + incident->radius;
    f32 half_radius_difference = 0.5f * (reference->radius - incident->radius);
    bmf_v2 tangent = bmf_v2_sub(v2, v1);
    f32 length = bmf_v2_length(tangent);
    tangent = bmf_v2_div(tangent, length);

    i32 j1 = 0, j2 = 0;
    if (incident->count >= 2) {
        f32 least = BMF_F32_MAX;
        for (i32 j = 0; j < incident->count; j++) {
            f32 d = bmf_v2_dot(n, incident->normals[j]);
            if (d < least) { least = d; j1 = j; }
        }
        j2 = (j1 + 1) % incident->count;
    }
    bmf_v2 w1 = incident->vertices[j1], w2 = incident->vertices[j2];
    f32 s1 = bmf_v2_dot(bmf_v2_sub(w1, v1), tangent), s2 = bmf_v2_dot(bmf_v2_sub(w2, v1), tangent);
    if ((s1 < 0.0f && s2 < 0.0f) || (s1 > length && s2 > length)) return m;

    bmf_v2 c1 = w1, c2 = w2;
    if (incident->count >= 2) {
        if (s1 < 0.0f) c1 = bmf_v2_lerp(w1, w2, (0.0f - s1) / (s2 - s1));
        else if (s1 > length) c1 = bmf_v2_lerp(w1, w2, (length - s1) / (s2 - s1));
        if (s2 < 0.0f) c2 = bmf_v2_lerp(w2, w1, (0.0f - s2) / (s1 - s2));
        else if (s2 > length) c2 = bmf_v2_lerp(w2, w1, (length - s2) / (s1 - s2));
    }
    bmf_v2 clipped[2] = { c1, c2 };
    i32 vertex[2] = { j1, j2 };
    i32 point_count = incident->count >= 2 ? 2 : 1;
    for (i32 k = 0; k < point_count; k++) {
        f32 core = bmf_v2_dot(bmf_v2_sub(clipped[k], v1), n);
        if (core - radii > speculative_distance) continue;
        phys_manifold_add(&m, bmf_v2_add_scaled(clipped[k], n, half_radius_difference - 0.5f * core), core - radii,
                          ((u32)i1 << 8) | (u32)vertex[k] | id_bits);
    }
    m.normal = n;
    return m;
}

static bmf_phys_manifold phys_collide_polygons(const bmf_phys_polygon* a, const bmf_phys_polygon* b, f32 speculative_distance) {
    BMF_ASSERT(a->count >= 3);
    i32 edge_a = 0, edge_b = 0;
    f32 separation_a = phys_max_separation(a, b, &edge_a);
    f32 separation_b = phys_max_separation(b, a, &edge_b);
    f32 radii = a->radius + b->radius;
    if (separation_a > speculative_distance + radii || separation_b > speculative_distance + radii) return phys_manifold_empty();

    // Reference face: B's only when better by more than half the slop. A wins near ties, so a
    // resting pair keeps its reference face (and its feature ids) while it jitters.
    b32 flip = separation_b > separation_a + 0.5f * BMF_PHYS_LINEAR_SLOP;
    const bmf_phys_polygon* reference = flip ? b : a;
    const bmf_phys_polygon* incident = flip ? a : b;
    i32 edge = flip ? edge_b : edge_a;
    f32 separation = flip ? separation_b : separation_a;

    // Cores apart, or a single incident point: closest points of the reference edge and the
    // incident feature decide between a vertex-vertex contact and a face contact. Two vertices
    // whose connecting line is the face normal (parallel edges) are a face contact.
    if (separation > 0.1f * BMF_PHYS_LINEAR_SLOP || incident->count == 1) {
        i32 i1 = edge, i2 = (edge + 1) % reference->count;
        bmf_v2 n = reference->normals[i1];
        i32 j1 = 0, j2 = 0;
        if (incident->count >= 2) {
            f32 least = BMF_F32_MAX;
            for (i32 j = 0; j < incident->count; j++) {
                f32 d = bmf_v2_dot(n, incident->normals[j]);
                if (d < least) { least = d; j1 = j; }
            }
            j2 = (j1 + 1) % incident->count;
        }
        bmf_phys_segment_distance_result sd = bmf_phys_segment_distance(reference->vertices[i1], reference->vertices[i2], incident->vertices[j1], incident->vertices[j2]);
        i32 vertex_reference = sd.fraction1 == 0.0f ? i1 : (sd.fraction1 == 1.0f ? i2 : -1);
        i32 vertex_incident = incident->count == 1 ? j1 : (sd.fraction2 == 0.0f ? j1 : (sd.fraction2 == 1.0f ? j2 : -1));
        f32 distance = bmf_sqrtf(sd.distance_squared);
        bmf_v2 nn = distance > 0.0f ? bmf_v2_div(bmf_v2_sub(sd.closest2, sd.closest1), distance) : n;
        // Parallel edges facing each other: the segment distance picks an arbitrary pair of end
        // vertices, so their connecting line (the face normal) means a face contact, not a corner.
        b32 parallel_faces = 0;
        if (incident->count >= 2) {
            bmf_v2 reference_direction = bmf_v2_normalize_or_zero(bmf_v2_sub(reference->vertices[i2], reference->vertices[i1]));
            bmf_v2 incident_direction = bmf_v2_normalize_or_zero(bmf_v2_sub(incident->vertices[j2], incident->vertices[j1]));
            parallel_faces = bmf_fabsf(bmf_v2_cross(reference_direction, incident_direction)) < 0.005f && bmf_v2_dot(nn, n) >= 0.9999f;
        }
        if (vertex_reference >= 0 && vertex_incident >= 0 && distance > 0.0f && !parallel_faces) {
            bmf_phys_manifold m = phys_manifold_empty();
            if (distance - radii > speculative_distance) return m;
            bmf_v2 point = bmf_v2_scale(bmf_v2_add_scaled(bmf_v2_add(sd.closest1, sd.closest2), nn, reference->radius - incident->radius), 0.5f);
            i32 vertex_a = flip ? vertex_incident : vertex_reference, vertex_b = flip ? vertex_reference : vertex_incident;
            phys_manifold_add(&m, point, distance - radii, 0x20000u | ((u32)vertex_a << 8) | (u32)vertex_b);
            m.normal = flip ? bmf_v2_neg(nn) : nn;
            return m;
        }
        if (incident->count == 1) {
            // A point in the face region (or inside the core): the face normal, no clipping.
            bmf_phys_manifold m = phys_manifold_empty();
            bmf_v2 c = incident->vertices[0];
            f32 core = bmf_v2_dot(bmf_v2_sub(c, reference->vertices[i1]), n);
            if (core - radii > speculative_distance) return m;
            phys_manifold_add(&m, bmf_v2_add_scaled(c, n, 0.5f * (reference->radius - incident->radius - core)), core - radii, ((u32)i1 << 8) | (flip ? 0x10000u : 0u));
            m.normal = flip ? bmf_v2_neg(n) : n;
            return m;
        }
    }
    bmf_phys_manifold m = phys_reference_contact(reference, edge, incident, flip ? 0x10000u : 0u, speculative_distance);
    if (flip) m = phys_manifold_negate(m);
    return m;
}

// ---------------------------------------------------------------- chain segments

// Unit left normal of d (the free side of a chain segment).
static bmf_v2 phys_left_normal(bmf_v2 d) { return bmf_v2_normalize_or_zero(bmf_v2_make(0.0f - d.y, d.x)); }

// `chain` and `other` in the same frame; normal from the chain segment to the other shape.
static bmf_phys_manifold phys_collide_chain(const bmf_phys_chain_segment* chain, const bmf_phys_polygon* other, f32 speculative_distance) {
    bmf_v2 p1 = chain->segment.point1, p2 = chain->segment.point2;
    bmf_v2 e = bmf_v2_sub(p2, p1);
    bmf_v2 n0 = phys_left_normal(e);
    // One-sided: a shape whose center is behind the segment passes through.
    if (bmf_v2_dot(n0, bmf_v2_sub(other->centroid, p1)) < 0.0f) return phys_manifold_empty();

    bmf_phys_geometry segment_geometry = { 0 };
    segment_geometry.type = BMF_PHYS_SHAPE_SEGMENT;
    segment_geometry.segment = chain->segment;
    bmf_phys_polygon segment = phys_rounded_make(&segment_geometry);
    bmf_phys_manifold m;
    if (other->count >= 3) m = phys_manifold_negate(phys_collide_polygons(other, &segment, speculative_distance));
    else m = phys_collide_rounded_segments(&segment, other, speculative_distance);
    if (m.point_count == 0) return m;

    // Ghost filter. A normal tilted toward an end is allowed only up to that end's neighbor normal
    // at a convex joint (beyond it the neighbor owns the contact); at a concave or flat joint the
    // face normal is used instead (no catching on joints). A normal within about 3 degrees of the
    // face normal also becomes the face contact, so resting shapes keep one kind of contact (and
    // their feature ids) whichever reference face the polygon routine picked.
    bmf_v2 e_previous = bmf_v2_sub(p1, chain->ghost1), e_next = bmf_v2_sub(chain->ghost2, p2);
    b32 convex1 = bmf_v2_cross(e_previous, e) < 0.0f;
    b32 convex2 = bmf_v2_cross(e, e_next) < 0.0f;
    bmf_v2 t = m.normal;
    b32 use_face = 0;
    if (bmf_v2_dot(t, n0) <= 0.0f) {
        use_face = 1;
    } else {
        f32 tilt = bmf_v2_cross(n0, t);   // > 0: toward point1, < 0: toward point2
        if (bmf_fabsf(tilt) < 0.05f) {
            use_face = 1;
        } else if (tilt > 0.0f) {
            if (!convex1) use_face = 1;
            else if (bmf_v2_cross(t, phys_left_normal(e_previous)) < 0.0f) return phys_manifold_empty();
        } else if (tilt < 0.0f) {
            if (!convex2) use_face = 1;
            else if (bmf_v2_cross(phys_left_normal(e_next), t) < 0.0f) return phys_manifold_empty();
        }
    }
    if (!use_face) return m;
    // Face contact on the free side: segment edge 1 (point2 -> point1) has the left normal n0.
    return phys_reference_contact(&segment, 1, other, 0x40000u, speculative_distance);
}

// ---------------------------------------------------------------- dispatch

bmf_phys_manifold bmf_phys_collide(const bmf_phys_geometry* a, bmf_phys_transform xa, const bmf_phys_geometry* b, bmf_phys_transform xb,
                                   f32 speculative_distance) {
    i32 type_a = a->type, type_b = b->type;
    b32 static_a = type_a == BMF_PHYS_SHAPE_SEGMENT || type_a == BMF_PHYS_SHAPE_CHAIN_SEGMENT;
    b32 static_b = type_b == BMF_PHYS_SHAPE_SEGMENT || type_b == BMF_PHYS_SHAPE_CHAIN_SEGMENT;
    if (static_a && static_b) return phys_manifold_empty();

    // Everything in A's frame.
    bmf_phys_transform relative = bmf_phys_transform_inverse_mul(xa, xb);
    bmf_phys_polygon shape_a = phys_rounded_make(a);
    bmf_phys_polygon local_b = phys_rounded_make(b);
    bmf_phys_polygon shape_b = bmf_phys_polygon_transform(&local_b, relative);

    bmf_phys_manifold m;
    if (type_a == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {
        m = phys_collide_chain(&a->chain_segment, &shape_b, speculative_distance);
    } else if (type_b == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {
        bmf_phys_chain_segment chain;
        chain.ghost1 = bmf_phys_transform_point(relative, b->chain_segment.ghost1);
        chain.segment.point1 = bmf_phys_transform_point(relative, b->chain_segment.segment.point1);
        chain.segment.point2 = bmf_phys_transform_point(relative, b->chain_segment.segment.point2);
        chain.ghost2 = bmf_phys_transform_point(relative, b->chain_segment.ghost2);
        m = phys_manifold_negate(phys_collide_chain(&chain, &shape_a, speculative_distance));
    } else if (shape_a.count >= 3) {
        m = phys_collide_polygons(&shape_a, &shape_b, speculative_distance);
    } else if (shape_b.count >= 3) {
        m = phys_manifold_negate(phys_collide_polygons(&shape_b, &shape_a, speculative_distance));
    } else {
        m = phys_collide_rounded_segments(&shape_a, &shape_b, speculative_distance);
    }

    // To world space.
    m.normal = bmf_rot_apply(xa.rotation, m.normal);
    for (i32 k = 0; k < m.point_count; k++) {
        bmf_phys_manifold_point* p = &m.points[k];
        p->point = bmf_phys_transform_point(xa, p->point);
        p->anchor_a = bmf_v2_sub(p->point, xa.position);
        p->anchor_b = bmf_v2_sub(p->point, xb.position);
    }
    if (m.point_count == 0) m.normal = bmf_v2_make(0.0f, 0.0f);
    return m;
}
