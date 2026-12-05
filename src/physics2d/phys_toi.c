// phys_toi.c: continuous collision (task 1B-08). Contract in physics2d.h (phys_continuous).
//
// Speculative contacts stop bodies that approach a surface along its step-start normal, but a fast
// spinning body (a thin stick at 100+ m/s turning 200 rad/s) can still pass through a thin wall
// within one step: 8.7 % of such shots tunnel without this pass, 0 with it. After the solver:
//   1. every dynamic body whose shape moved more than half its smallest extent this step is swept
//      against the static shapes its motion reaches;
//   2. then bullets are swept the same way against non-bullet dynamic and kinematic bodies at their
//      final poses.
// A sweep is conservative advancement (GJK distance, bmf_phys_distance) along the step's motion:
// the center moves linearly from its step-start position to its end position and the angle by the
// step's turn (the relative angle, with whole turns from the angular velocity); each iteration
// advances by the gap over a bound on the approach speed (linear motion along the normal plus the
// turn times the shape's largest reach from the center of mass), so it never passes the surface.
// It stops BMF_PHYS_LINEAR_SLOP short of it. A body that hits is put at the earliest hit pose
// (center and angle; the rest of its motion this step is dropped, its velocity kept, and the next
// step's speculative contact stops it). A sweep that starts touching (a body resting on the
// surface) is retried with a small disc at the shape's centroid, then with the bare centroid, so
// contact alone does not freeze a body while its center still never reaches the surface. A hit
// whose end pose is only a shallow landing (overlap under the speculative distance, normal
// against the motion: the contacts stopped it) is ignored, so landing bodies and jointed limbs
// keep their solved poses. Segments and chain segments only stop a centroid that crosses their line (chains: from
// the solid side), so bodies slide along them. Pass 1 finds its static candidates with each fast
// shape's box over its actual motion (start and end center grown by the shape's reach), tested
// against every static shape's box: O(fast shapes x static shapes) box tests, so a body deflected
// within the step (another fast body hit it) still finds the wall it now heads for. Pass 2 takes
// its candidates from the contact table (boxes swept at the step start). Deterministic: dense
// orders, minimum fraction per body.
// bmf-lint: sim

enum { PHYS_TOI_MAX_ITERATIONS = 32 };

// Half the smallest extent of a shape from its centroid: a body moving less than this in a step
// cannot pass through anything thicker than the slop.
static f32 phys_toi_half_extent(const bmf_phys_geometry* g, bmf_v2* centroid) {
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE:
        *centroid = g->circle.center;
        return 0.5f * g->circle.radius;
    case BMF_PHYS_SHAPE_CAPSULE:
        *centroid = bmf_v2_scale(bmf_v2_add(g->capsule.center1, g->capsule.center2), 0.5f);
        return 0.5f * g->capsule.radius;
    case BMF_PHYS_SHAPE_POLYGON: {
        const bmf_phys_polygon* p = &g->polygon;
        f32 smallest = BMF_F32_MAX;
        for (i32 i = 0; i < p->count; i++) smallest = bmf_fminf(smallest, bmf_v2_dot(p->normals[i], bmf_v2_sub(p->vertices[i], p->centroid)));
        *centroid = p->centroid;
        return 0.5f * (smallest + p->radius);
    }
    default:   // segments on a moving body: no extent, always swept
        *centroid = bmf_v2_scale(bmf_v2_add(g->segment.point1, g->segment.point2), 0.5f);
        return 0.0f;
    }
}

// Largest distance of a shape's surface from `center` (body-local).
static f32 phys_toi_reach(const bmf_phys_geometry* g, bmf_v2 center) {
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE: return bmf_v2_length(bmf_v2_sub(g->circle.center, center)) + g->circle.radius;
    case BMF_PHYS_SHAPE_CAPSULE:
        return bmf_fmaxf(bmf_v2_length(bmf_v2_sub(g->capsule.center1, center)), bmf_v2_length(bmf_v2_sub(g->capsule.center2, center))) + g->capsule.radius;
    case BMF_PHYS_SHAPE_POLYGON: {
        f32 reach = 0.0f;
        for (i32 i = 0; i < g->polygon.count; i++) reach = bmf_fmaxf(reach, bmf_v2_length(bmf_v2_sub(g->polygon.vertices[i], center)));
        return reach + g->polygon.radius;
    }
    default: {
        const bmf_phys_segment* segment = g->type == BMF_PHYS_SHAPE_SEGMENT ? &g->segment : &g->chain_segment.segment;
        return bmf_fmaxf(bmf_v2_length(bmf_v2_sub(segment->point1, center)), bmf_v2_length(bmf_v2_sub(segment->point2, center)));
    }
    }
}

// The step's motion of a fast body: center c0 -> c0 + delta, rotation q0 turned by `turn` radians.
typedef struct phys_toi_motion {
    bmf_v2 start, delta, local_center;
    bmf_rot rotation;   // at the start
    f32 turn;
} phys_toi_motion;

static inline bmf_rot phys_toi_rotation(const phys_toi_motion* m, f32 t) { return bmf_rot_mul(m->rotation, bmf_rot_from_angle(t * m->turn)); }

static inline bmf_phys_transform phys_toi_pose_at(const phys_toi_motion* m, f32 t) {
    bmf_rot q = phys_toi_rotation(m, t);
    bmf_phys_transform x = { bmf_v2_sub(bmf_v2_add(m->start, bmf_v2_scale(m->delta, t)), bmf_rot_apply(q, m->local_center)), q };
    return x;
}

// Conservative advancement of `moving` (along m) against `fixed` at xa: the first fraction in [0, 1]
// at which the rounded surfaces come within BMF_PHYS_LINEAR_SLOP, or 1 when they do not. 0 means
// they are that close at the start.
static f32 phys_toi_sweep(const bmf_phys_proxy* fixed, bmf_phys_transform xa, const bmf_phys_proxy* moving, const phys_toi_motion* m) {
    f32 reach = 0.0f;   // largest distance of the moving surface from the center of mass
    for (i32 i = 0; i < moving->count; i++) reach = bmf_fmaxf(reach, bmf_v2_length(bmf_v2_sub(moving->points[i], m->local_center)));
    reach += moving->radius;
    f32 angular = bmf_fabsf(m->turn) * reach;
    f32 target = BMF_PHYS_LINEAR_SLOP, tolerance = 0.25f * BMF_PHYS_LINEAR_SLOP;
    f32 t = 0.0f;
    for (i32 iteration = 0; iteration < PHYS_TOI_MAX_ITERATIONS; iteration++) {
        bmf_phys_distance_result d = bmf_phys_distance(fixed, xa, moving, phys_toi_pose_at(m, t), 1);
        if (d.distance < target + tolerance) return t;
        f32 approach = -bmf_v2_dot(m->delta, d.normal) + angular;   // bound on how fast the gap closes (per unit t)
        if (approach <= 0.0f) return 1.0f;
        t += (d.distance - target) / approach;
        if (t >= 1.0f) return 1.0f;
    }
    return t;   // still approaching after the cap: stop here (conservative)
}

// Fraction of the fast body's motion at which its shape `fast_shape` first comes within the slop
// of `other_shape` (at its body's current pose); 1 when it does not.
static f32 phys_toi_fraction(const bmf_phys_world* w, i32 fast_shape, i32 other_shape, const phys_toi_motion* m) {
    i32 other_body = phys_shape_bodies(w)[other_shape];
    const bmf_phys_geometry* fast_geometry = &phys_geometries(w)[fast_shape];
    const bmf_phys_geometry* other_geometry = &phys_geometries(w)[other_shape];
    bmf_v2 centroid_local;
    f32 half_extent = phys_toi_half_extent(fast_geometry, &centroid_local);
    bmf_phys_proxy fast_proxy = bmf_phys_proxy_make(fast_geometry);
    f32 reach = 0.0f;   // the turn moves the shape's farthest point too
    for (i32 k = 0; k < fast_proxy.count; k++) reach = bmf_fmaxf(reach, bmf_v2_length(bmf_v2_sub(fast_proxy.points[k], m->local_center)));
    f32 travel = bmf_v2_length(m->delta) + bmf_fabsf(m->turn) * (reach + fast_proxy.radius);
    if (travel <= half_extent) return 1.0f;   // slow for this shape
    bmf_rot qo = phys_transforms(w)[other_body].rotation;
    bmf_phys_transform other_pose = { bmf_v2_sub(phys_centers(w)[other_body], bmf_rot_apply(qo, phys_local_centers(w)[other_body])), qo };
    bmf_v2 centroid1 = bmf_phys_transform_point(phys_toi_pose_at(m, 0.0f), centroid_local);
    bmf_v2 centroid2 = bmf_phys_transform_point(phys_toi_pose_at(m, 1.0f), centroid_local);
    if (other_geometry->type == BMF_PHYS_SHAPE_SEGMENT || other_geometry->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {
        const bmf_phys_segment* segment = other_geometry->type == BMF_PHYS_SHAPE_SEGMENT ? &other_geometry->segment : &other_geometry->chain_segment.segment;
        bmf_v2 p1 = bmf_phys_transform_point(other_pose, segment->point1), p2 = bmf_phys_transform_point(other_pose, segment->point2);
        bmf_v2 edge = bmf_v2_sub(p2, p1);
        f32 side1 = edge.x * (centroid1.y - p1.y) - edge.y * (centroid1.x - p1.x);   // > 0: left of p1 -> p2
        f32 side2 = edge.x * (centroid2.y - p1.y) - edge.y * (centroid2.x - p1.x);
        if (other_geometry->type == BMF_PHYS_SHAPE_CHAIN_SEGMENT) {
            if (side1 < 0.0f || side2 > 0.0f) return 1.0f;   // started behind the solid side, or did not cross
        } else if ((side1 > 0.0f && side2 > 0.0f) || (side1 < 0.0f && side2 < 0.0f) || side1 == side2) {
            return 1.0f;   // did not cross the line
        }
    }
    bmf_phys_proxy other_proxy = bmf_phys_proxy_make(other_geometry);
    f32 t = phys_toi_sweep(&other_proxy, other_pose, &fast_proxy, m);
    if (t == 0.0f) {
        // Touching at the start: sweep a small disc at the centroid instead.
        bmf_phys_proxy core;
        bmf_memset(&core, 0, sizeof core);
        core.points[0] = centroid_local;
        core.count = 1;
        core.radius = BMF_PHYS_SPECULATIVE_DISTANCE;
        t = phys_toi_sweep(&other_proxy, other_pose, &core, m);
        if (t == 0.0f) {
            // Already that deep (pushed into the surface by a crowd): the bare centroid must still
            // not reach it, or the center could pass the middle of a thin wall and be pushed out beyond.
            core.radius = 0.0f;
            t = phys_toi_sweep(&other_proxy, other_pose, &core, m);
        }
        if (t == 0.0f) return 1.0f;
    }
    if (t >= 1.0f) return 1.0f;
    // A landing the contacts already handled: the end pose overlaps by less than the speculative
    // distance on the side the body came from (the normal opposes the motion). Moving such a body
    // back would only cost motion (and pull a jointed limb away from its partners). Passing
    // through (normal along the motion), ending apart (no points) or deep overlap keep the hit.
    bmf_phys_manifold end = bmf_phys_collide(other_geometry, other_pose, fast_geometry, phys_toi_pose_at(m, 1.0f), BMF_PHYS_SPECULATIVE_DISTANCE);
    f32 deepest = 0.0f;
    for (i32 i = 0; i < end.point_count; i++) deepest = bmf_fminf(deepest, end.points[i].separation);
    if (end.point_count > 0 && deepest > -BMF_PHYS_SPECULATIVE_DISTANCE && bmf_v2_dot(end.normal, m->delta) < 0.0f) return 1.0f;
    return t;
}

// The step's motion of body b: the turn is the relative angle plus the whole turns the angular
// velocity implies (a body may spin more than half a turn per step).
static phys_toi_motion phys_toi_motion_of(const bmf_phys_world* w, i32 b, const bmf_v2* start_centers, const bmf_rot* start_rotations, f32 dt) {
    phys_toi_motion m;
    m.start = start_centers[b];
    m.delta = bmf_v2_sub(phys_centers(w)[b], m.start);
    m.local_center = phys_local_centers(w)[b];
    m.rotation = start_rotations[b];
    bmf_rot q1 = phys_transforms(w)[b].rotation;
    f32 relative = bmf_atan2f(m.rotation.c * q1.s - m.rotation.s * q1.c, m.rotation.c * q1.c + m.rotation.s * q1.s);
    f32 turns = bmf_floorf((phys_angular_velocities(w)[b] * dt - relative) / (2.0f * BMF_PI) + 0.5f);
    m.turn = relative + 2.0f * BMF_PI * turns;
    return m;
}

void phys_continuous(bmf_phys_world* w, const i32* moving, i32 moving_count, const bmf_v2* start_centers, const bmf_rot* start_rotations, f32 dt,
                     bmf_arena* arena) {
    f32* fractions = (f32*)bmf_arena_push(arena, (i64)w->max_bodies * (i64)sizeof(f32));   // set and read for moving bodies only
    const bmf_pool_slot* shape_slots = phys_shape_slots(w);
    // The static shapes (dense order) with their boxes, packed for the swept-box tests; gathered
    // when the first fast body needs them (most steps have none).
    i32* statics = 0;
    bmf_aabb* static_boxes = 0;
    i32 static_count = -1;   // not gathered yet
    // Pass 2 only matters with an awake bullet.
    b32 any_bullet = 0;
    for (i32 i = 0; i < moving_count; i++) any_bullet |= (phys_body_flags(w)[moving[i]] & (BODY_TYPE_MASK | BODY_BULLET)) == (BMF_PHYS_BODY_DYNAMIC | BODY_BULLET);
    for (i32 pass = 0; pass < (any_bullet ? 2 : 1); pass++) {
        for (i32 i = 0; i < moving_count; i++) fractions[moving[i]] = 1.0f;
        b32 any = 0;
        if (pass == 0) {
            // Dynamic bodies against the static shapes their actual motion reaches (a body deflected
            // within the step still finds the wall it is now heading for).
            for (i32 i = 0; i < moving_count && static_count != 0; i++) {
                i32 b = moving[i];
                if ((phys_body_flags(w)[b] & (BODY_TYPE_MASK | BODY_ASLEEP)) != BMF_PHYS_BODY_DYNAMIC) continue;   // awake dynamic
                // Cheap reject first (most bodies are slow): the travel from the center's motion and the
                // end angular velocity, without the turn's atan2 or a proxy.
                f32 linear = bmf_v2_length(bmf_v2_sub(phys_centers(w)[b], start_centers[b]));
                f32 spin = bmf_fabsf(phys_angular_velocities(w)[b]) * dt;
                b32 have_motion = 0;
                phys_toi_motion m;
                for (i32 shape = phys_first_shapes(w)[b]; shape >= 0; shape = phys_shape_next(w)[shape]) {
                    if (phys_shape_flags(w)[shape] & SHAPE_SENSOR) continue;
                    const bmf_phys_geometry* g = &phys_geometries(w)[shape];
                    bmf_v2 centroid_local;
                    f32 half_extent = phys_toi_half_extent(g, &centroid_local);
                    if (linear + spin * phys_toi_reach(g, phys_local_centers(w)[b]) <= half_extent) continue;
                    if (!have_motion) {
                        m = phys_toi_motion_of(w, b, start_centers, start_rotations, dt);
                        have_motion = 1;
                    }
                    if (static_count < 0) {
                        statics = (i32*)bmf_arena_push(arena, (i64)(w->shapes.live_count + 1) * (i64)sizeof(i32));
                        static_boxes = (bmf_aabb*)bmf_arena_push(arena, (i64)(w->shapes.live_count + 1) * (i64)sizeof(bmf_aabb));
                        static_count = 0;
                        for (i32 k = 0; k < w->shapes.live_count; k++) {
                            i32 static_shape = bmf_pool_dense_slot(shape_slots, k);
                            if ((phys_body_flags(w)[phys_shape_bodies(w)[static_shape]] & BODY_TYPE_MASK) != BMF_PHYS_BODY_STATIC ||
                                (phys_shape_flags(w)[static_shape] & SHAPE_SENSOR))
                                continue;
                            statics[static_count] = static_shape;
                            static_boxes[static_count] = phys_aabbs(w)[static_shape];
                            static_count++;
                        }
                    }
                    f32 reach = phys_toi_reach(g, m.local_center);   // largest distance of the surface from the center of mass
                    if (bmf_v2_length(m.delta) + bmf_fabsf(m.turn) * reach <= half_extent) continue;   // slow for this shape
                    bmf_v2 end = bmf_v2_add(m.start, m.delta);
                    f32 grow = reach + BMF_PHYS_LINEAR_SLOP;
                    bmf_aabb box = { bmf_v2_sub(bmf_v2_min(m.start, end), bmf_v2_make(grow, grow)), bmf_v2_add(bmf_v2_max(m.start, end), bmf_v2_make(grow, grow)) };
                    for (i32 k = 0; k < static_count; k++) {
                        bmf_aabb other = static_boxes[k];
                        if (box.max.x < other.min.x || other.max.x < box.min.x || box.max.y < other.min.y || other.max.y < box.min.y) continue;
                        i32 other_shape = statics[k];
                        if (!phys_shapes_may_collide(w, shape, other_shape) || phys_joint_excludes(w, b, phys_shape_bodies(w)[other_shape])) continue;
                        f32 fraction = phys_toi_fraction(w, shape, other_shape, &m);
                        if (fraction < fractions[b]) {
                            fractions[b] = fraction;
                            any = 1;
                        }
                    }
                }
            }
        } else {
            // Bullets against non-bullet moving bodies paired with them in the contact table.
            for (i32 k = 0; k < w->contact_count; k++) {
                const phys_contact* c = &phys_contacts(w)[k];
                if (c->flags & PHYS_CONTACT_SENSOR) continue;
                for (i32 side = 0; side < 2; side++) {
                    i32 fast_shape = side == 0 ? c->shape_a : c->shape_b, other_shape = side == 0 ? c->shape_b : c->shape_a;
                    i32 fast_body = phys_shape_bodies(w)[fast_shape], other_body = phys_shape_bodies(w)[other_shape];
                    u32 fast_flags = phys_body_flags(w)[fast_body], other_flags = phys_body_flags(w)[other_body];
                    if ((fast_flags & (BODY_TYPE_MASK | BODY_ASLEEP)) != BMF_PHYS_BODY_DYNAMIC || !(fast_flags & BODY_BULLET)) continue;
                    if ((other_flags & BODY_TYPE_MASK) == BMF_PHYS_BODY_STATIC || (other_flags & BODY_BULLET)) continue;
                    phys_toi_motion m = phys_toi_motion_of(w, fast_body, start_centers, start_rotations, dt);
                    f32 fraction = phys_toi_fraction(w, fast_shape, other_shape, &m);
                    if (fraction < fractions[fast_body]) {
                        fractions[fast_body] = fraction;
                        any = 1;
                    }
                }
            }
        }
        if (!any) continue;
        for (i32 i = 0; i < moving_count; i++) {
            i32 b = moving[i];
            if (fractions[b] >= 1.0f) continue;
            phys_toi_motion m = phys_toi_motion_of(w, b, start_centers, start_rotations, dt);   // back to the hit pose
            phys_centers(w)[b] = bmf_v2_add(m.start, bmf_v2_scale(m.delta, fractions[b]));
            phys_transforms(w)[b].rotation = phys_toi_rotation(&m, fractions[b]);
        }
    }
}
