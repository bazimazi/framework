// phys_solver.c: the soft-step contact solver (task 1B-06), written from Erin Catto's published
// descriptions of substepping with soft constraints ("Solver2D", Box2D v3 design notes).
//
// One step of dt, h = dt / substeps:
//   prepare   one constraint per non-sensor contact with manifold points, in table order (the order
//             is the determinism): normal, mixed friction and restitution, per point the anchors
//             stored in each body's frame, the separation at the step start, effective masses,
//             the normal velocity before solving (restitution) and the warm-start impulses
//   substeps  integrate velocities (gravity * scale, forces, damping) -> warm start (apply the
//             stored impulses; joints first, phys_joint.c) -> solve with bias (contacts, then
//             joints) -> integrate positions -> relax (contacts, then joints, again without bias,
//             removing the velocity the bias added)
//   first     islands: an island an awake body touches wakes (phys_island.c)
//   finally   restitution (points that approached faster than the threshold and carried load),
//             impulses back into the contacts (warm start next step), continuous collision
//             (phys_toi.c), transforms and AABBs, then islands at rest long enough sleep.
// Sleeping bodies are skipped everywhere (no integration, constraints only with an awake body): the
// body loops walk a list of the moving bodies built once per step after the wake.
// Bounces: a restitution point still apart (s > 0) is reflected inside the substep that closes its
// gap (phys_solve_contacts, phys_finish_bounces), so a bounce loses no travel time; the step-end
// restitution handles points that were already touching (resting, pushed).
// Solve, per point: s = the current separation (from the moved centers and the core points rotated
// with the bodies); velocities and impulses use the contact anchors fixed at the step start;
// s > 0 is speculative: the constraint only removes the velocity that would close the gap within
// the substep (bias s / h, rigid); s <= 0 pushes out softly: bias = max(bias rate * s, -push
// speed) with the soft mass and impulse scales of a spring of contact_hertz (capped at a quarter
// of the substep rate) and contact_damping_ratio; contacts with a static or kinematic body use
// twice the stiffness. Normal impulses accumulate clamped at >= 0; friction is Coulomb, clamped
// to +-friction * normal impulse, along the tangent (normal rotated -90 degrees). Rolling
// resistance (2-06, pairs with a circle or capsule whose rolling_resistance > 0 only, a list of
// their own) is an angular impulse on the relative spin after each contact pass, clamped to
// +-(rolling_resistance x radius) * the contact's normal impulse, accumulated over the substeps of
// one step (warm started within the step, not across).
// Only IEEE basic operations and sqrt: deterministic.
// bmf-lint: sim

typedef struct phys_soft { f32 bias_rate, mass_scale, impulse_scale; } phys_soft;

// Soft constraint coefficients of a spring of `hertz` with damping ratio `zeta` over substep h.
static phys_soft phys_make_soft(f32 hertz, f32 zeta, f32 h) {
    phys_soft s = { 0.0f, 1.0f, 0.0f };
    if (hertz == 0.0f) return s;
    f32 omega = 2.0f * BMF_PI * hertz;
    f32 a1 = 2.0f * zeta + h * omega;
    f32 a2 = h * omega * a1;
    f32 a3 = 1.0f / (1.0f + a2);
    s.bias_rate = omega / a1;
    s.mass_scale = a2 * a3;
    s.impulse_scale = a3;
    return s;
}

typedef struct phys_constraint_point {
    bmf_v2 anchor_a, anchor_b;  // contact point from each body's center, world orientation at the step start
                                // (velocities and impulses; fixed for the step)
    bmf_v2 core_a, core_b;      // core point (the surface point moved in by the shape's radius) from each
                                // center, in the body's frame: rotates with the body (separation)
    f32 base_separation;        // separation - dot(center and core offset, normal) at the step start
    f32 normal_impulse, tangent_impulse, max_normal_impulse;
    f32 normal_mass, tangent_mass;
    f32 relative_velocity;      // normal velocity before solving
    f32 bounce_speed;           // outgoing normal speed of a bounce inside a substep (see phys_solve_contacts)
    i32 bounced;                // 0 none, 2 reflected in this substep (finish after the positions), 1 done this step
} phys_constraint_point;

typedef struct phys_constraint {
    i32 contact;                // index in the contact table
    i32 body_a, body_b;         // slots
    bmf_v2 normal;
    f32 friction, restitution;
    f32 inv_mass_a, inv_inertia_a, inv_mass_b, inv_inertia_b;
    phys_soft soft;
    i32 point_count;
    phys_constraint_point points[BMF_PHYS_MAX_MANIFOLD_POINTS];
} phys_constraint;

// Rolling resistance (2-06): one per contact constraint whose pair has a circle or capsule with
// rolling_resistance > 0, in constraint order, in a dense list of its own (empty in most worlds:
// then the solver does exactly what it did before, and the contact constraints keep their size).
typedef struct phys_rolling_constraint {
    i32 constraint;             // index in the contact constraints
    f32 lever;                  // the larger rolling_resistance x radius of the pair's circles and capsules
    f32 mass;                   // 1 / (inv_inertia_a + inv_inertia_b), 0 when neither turns
    f32 impulse;                // accumulated over this step's substeps (not carried to the next step)
} phys_rolling_constraint;

static inline f32 phys_cross(bmf_v2 a, bmf_v2 b) { return a.x * b.y - a.y * b.x; }
static inline bmf_v2 phys_cross_sv(f32 s, bmf_v2 v) { return bmf_v2_make(-s * v.y, s * v.x); }   // s x v

// Velocities and positions of the moving bodies (awake dynamic and kinematic, dense order; see
// phys_solve) in one step (applied to the world at the end).
static void phys_integrate_velocities(bmf_phys_world* w, const i32* moving, i32 moving_count, f32 h) {
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        if ((phys_body_flags(w)[b] & BODY_TYPE_MASK) != BMF_PHYS_BODY_DYNAMIC) continue;   // awake dynamic only
        const phys_mass* m = &phys_masses(w)[b];
        const phys_body_params* p = &phys_params(w)[b];
        bmf_v2 acceleration = bmf_v2_add(bmf_v2_scale(w->gravity, p->gravity_scale), bmf_v2_scale(phys_forces(w)[b], m->inv_mass));
        bmf_v2 v = bmf_v2_add(phys_velocities(w)[b], bmf_v2_scale(acceleration, h));
        f32 omega = phys_angular_velocities(w)[b] + h * m->inv_inertia * phys_torques(w)[b];
        phys_velocities(w)[b] = bmf_v2_scale(v, 1.0f / (1.0f + h * p->linear_damping));
        phys_angular_velocities(w)[b] = omega * (1.0f / (1.0f + h * p->angular_damping));
    }
}

static void phys_integrate_positions(bmf_phys_world* w, const i32* moving, i32 moving_count, f32 h) {
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        phys_centers(w)[b] = bmf_v2_add(phys_centers(w)[b], bmf_v2_scale(phys_velocities(w)[b], h));
        bmf_rot q = phys_transforms(w)[b].rotation;
        f32 turn = h * phys_angular_velocities(w)[b];
        bmf_rot q2 = { q.c - turn * q.s, q.s + turn * q.c };   // first order, then renormalized
        f32 length = bmf_sqrtf(q2.c * q2.c + q2.s * q2.s);
        q2.c /= length;
        q2.s /= length;
        phys_transforms(w)[b].rotation = q2;
    }
}

// The rounding radius of a shape (0 for segments): its surface is the core grown by this.
static inline f32 phys_shape_radius(const bmf_phys_geometry* g) {
    switch (g->type) {
    case BMF_PHYS_SHAPE_CIRCLE: return g->circle.radius;
    case BMF_PHYS_SHAPE_CAPSULE: return g->capsule.radius;
    case BMF_PHYS_SHAPE_POLYGON: return g->polygon.radius;
    default: return 0.0f;
    }
}

// rolling_resistance x radius of a circle or capsule shape (slot s); 0 for every other shape.
static inline f32 phys_rolling_lever(const bmf_phys_world* w, i32 s) {
    f32 resistance = phys_materials(w)[s].rolling_resistance;
    if (resistance == 0.0f) return 0.0f;
    const bmf_phys_geometry* g = &phys_geometries(w)[s];
    if (g->type == BMF_PHYS_SHAPE_CIRCLE) return resistance * g->circle.radius;
    if (g->type == BMF_PHYS_SHAPE_CAPSULE) return resistance * g->capsule.radius;
    return 0.0f;
}

static i32 phys_prepare(bmf_phys_world* w, phys_constraint* constraints, f32 h, phys_rolling_constraint* rolling, i32* rolling_count) {
    phys_soft soft = phys_make_soft(bmf_fminf(w->contact_hertz, 0.25f / h), w->contact_damping_ratio, h);
    phys_soft static_soft = phys_make_soft(2.0f * bmf_fminf(w->contact_hertz, 0.25f / h), w->contact_damping_ratio, h);
    i32 count = 0;
    for (i32 k = 0; k < w->contact_count; k++) {
        const phys_contact* contact = &phys_contacts(w)[k];
        if ((contact->flags & PHYS_CONTACT_SENSOR) || contact->manifold.point_count == 0) continue;   // speculative points count too
        u32 flags_a = phys_body_flags(w)[phys_shape_bodies(w)[contact->shape_a]], flags_b = phys_body_flags(w)[phys_shape_bodies(w)[contact->shape_b]];
        if ((flags_a & (BODY_TYPE_MASK | BODY_ASLEEP)) != BMF_PHYS_BODY_DYNAMIC && (flags_b & (BODY_TYPE_MASK | BODY_ASLEEP)) != BMF_PHYS_BODY_DYNAMIC) continue;   // nothing awake
        phys_constraint* c = &constraints[count++];
        c->contact = k;
        c->body_a = phys_shape_bodies(w)[contact->shape_a];
        c->body_b = phys_shape_bodies(w)[contact->shape_b];
        c->normal = contact->manifold.normal;
        c->friction = contact->friction;
        c->restitution = contact->restitution;
        const phys_mass* ma = &phys_masses(w)[c->body_a];
        const phys_mass* mb = &phys_masses(w)[c->body_b];
        c->inv_mass_a = ma->inv_mass;
        c->inv_inertia_a = ma->inv_inertia;
        c->inv_mass_b = mb->inv_mass;
        c->inv_inertia_b = mb->inv_inertia;
        b32 dynamic_pair = c->inv_mass_a > 0.0f && c->inv_mass_b > 0.0f;
        c->soft = dynamic_pair ? soft : static_soft;
        c->point_count = contact->manifold.point_count;
        f32 lever = bmf_fmaxf(phys_rolling_lever(w, contact->shape_a), phys_rolling_lever(w, contact->shape_b));
        if (lever > 0.0f) {
            phys_rolling_constraint* r = &rolling[(*rolling_count)++];
            f32 k_rolling = c->inv_inertia_a + c->inv_inertia_b;
            r->constraint = count - 1;
            r->lever = lever;
            r->mass = k_rolling > 0.0f ? 1.0f / k_rolling : 0.0f;
            r->impulse = 0.0f;
        }
        bmf_v2 center_a = phys_centers(w)[c->body_a], center_b = phys_centers(w)[c->body_b];
        bmf_rot qa = phys_transforms(w)[c->body_a].rotation, qb = phys_transforms(w)[c->body_b].rotation;
        bmf_v2 va = phys_velocities(w)[c->body_a], vb = phys_velocities(w)[c->body_b];
        f32 wa = phys_angular_velocities(w)[c->body_a], wb = phys_angular_velocities(w)[c->body_b];
        bmf_v2 tangent = bmf_v2_make(c->normal.y, -c->normal.x);
        f32 radius_a = phys_shape_radius(&phys_geometries(w)[contact->shape_a]);
        f32 radius_b = phys_shape_radius(&phys_geometries(w)[contact->shape_b]);
        for (i32 i = 0; i < c->point_count; i++) {
            const bmf_phys_manifold_point* mp = &contact->manifold.points[i];
            phys_constraint_point* cp = &c->points[i];
            bmf_v2 ra = bmf_v2_sub(mp->point, center_a), rb = bmf_v2_sub(mp->point, center_b);
            cp->anchor_a = ra;
            cp->anchor_b = rb;
            // Core points: the surfaces are half the separation either side of the midway point, the
            // cores a radius further in. A disc's core is its center, so its spin never changes the
            // separation (a surface anchor turning with a fast-spinning ball would open a false gap).
            bmf_v2 core_a = bmf_v2_sub(ra, bmf_v2_scale(c->normal, 0.5f * mp->separation + radius_a));
            bmf_v2 core_b = bmf_v2_add(rb, bmf_v2_scale(c->normal, 0.5f * mp->separation + radius_b));
            cp->core_a = bmf_rot_apply_inverse(qa, core_a);
            cp->core_b = bmf_rot_apply_inverse(qb, core_b);
            bmf_v2 offset = bmf_v2_add(bmf_v2_sub(center_b, center_a), bmf_v2_sub(core_b, core_a));
            cp->base_separation = mp->separation - bmf_v2_dot(offset, c->normal);
            cp->normal_impulse = mp->normal_impulse;
            cp->tangent_impulse = mp->tangent_impulse;
            cp->max_normal_impulse = 0.0f;
            f32 rna = phys_cross(ra, c->normal), rnb = phys_cross(rb, c->normal);
            f32 normal_k = c->inv_mass_a + c->inv_mass_b + c->inv_inertia_a * rna * rna + c->inv_inertia_b * rnb * rnb;
            cp->normal_mass = normal_k > 0.0f ? 1.0f / normal_k : 0.0f;
            f32 rta = phys_cross(ra, tangent), rtb = phys_cross(rb, tangent);
            f32 tangent_k = c->inv_mass_a + c->inv_mass_b + c->inv_inertia_a * rta * rta + c->inv_inertia_b * rtb * rtb;
            cp->tangent_mass = tangent_k > 0.0f ? 1.0f / tangent_k : 0.0f;
            bmf_v2 dv = bmf_v2_sub(bmf_v2_add(vb, phys_cross_sv(wb, rb)), bmf_v2_add(va, phys_cross_sv(wa, ra)));
            cp->relative_velocity = bmf_v2_dot(c->normal, dv);
            cp->bounce_speed = 0.0f;
            cp->bounced = 0;
        }
    }
    return count;
}

static inline void phys_apply(bmf_phys_world* w, const phys_constraint* c, bmf_v2 ra, bmf_v2 rb, bmf_v2 impulse) {
    phys_velocities(w)[c->body_a] = bmf_v2_sub(phys_velocities(w)[c->body_a], bmf_v2_scale(impulse, c->inv_mass_a));
    phys_angular_velocities(w)[c->body_a] -= c->inv_inertia_a * phys_cross(ra, impulse);
    phys_velocities(w)[c->body_b] = bmf_v2_add(phys_velocities(w)[c->body_b], bmf_v2_scale(impulse, c->inv_mass_b));
    phys_angular_velocities(w)[c->body_b] += c->inv_inertia_b * phys_cross(rb, impulse);
}

static void phys_warm_start(bmf_phys_world* w, phys_constraint* constraints, i32 count) {
    for (i32 k = 0; k < count; k++) {
        const phys_constraint* c = &constraints[k];
        bmf_v2 tangent = bmf_v2_make(c->normal.y, -c->normal.x);
        for (i32 i = 0; i < c->point_count; i++) {
            const phys_constraint_point* cp = &c->points[i];
            if (cp->bounced) continue;
            bmf_v2 impulse = bmf_v2_add(bmf_v2_scale(c->normal, cp->normal_impulse), bmf_v2_scale(tangent, cp->tangent_impulse));
            phys_apply(w, c, cp->anchor_a, cp->anchor_b, impulse);
        }
    }
}

// A point that bounces (restitution > 0, approaching faster than the threshold at the step start)
// and would close its speculative gap s within this substep is reflected here instead of at the
// end of the step: the substep velocity takes it from gap s to the mirrored gap e d (d = how far
// it would have passed the surface), and phys_finish_bounces then gives it the outgoing speed
// -e vn. The step-end restitution would lose the rest of the step at the surface (about one
// step of travel per bounce). Bounce impulses are not accumulated (warm starting applies
// accumulated impulses every substep) and the point is not solved again in this step. The relax
// pass leaves such a point alone, or it would stop it short of the surface without a bounce.
static void phys_solve_contacts(bmf_phys_world* w, phys_constraint* constraints, i32 count, f32 h, f32 inv_h, b32 use_bias) {
    f32 push_speed = w->contact_push_speed;
    f32 threshold = w->restitution_threshold;
    for (i32 k = 0; k < count; k++) {
        phys_constraint* c = &constraints[k];
        bmf_v2 tangent = bmf_v2_make(c->normal.y, -c->normal.x);
        bmf_rot qa = phys_transforms(w)[c->body_a].rotation, qb = phys_transforms(w)[c->body_b].rotation;
        bmf_v2 center_offset = bmf_v2_sub(phys_centers(w)[c->body_b], phys_centers(w)[c->body_a]);
        f32 total_normal_impulse = 0.0f;
        for (i32 i = 0; i < c->point_count; i++) {
            phys_constraint_point* cp = &c->points[i];
            if (cp->bounced) continue;
            bmf_v2 ra = cp->anchor_a, rb = cp->anchor_b;
            f32 s = bmf_v2_dot(bmf_v2_add(center_offset, bmf_v2_sub(bmf_rot_apply(qb, cp->core_b), bmf_rot_apply(qa, cp->core_a))), c->normal) + cp->base_separation;
            if (s > 0.0f && c->restitution > 0.0f && cp->relative_velocity < -threshold) {
                if (!use_bias) continue;   // relax must not stop it short of the surface: the next substep bounces it
                bmf_v2 dv0 = bmf_v2_sub(bmf_v2_add(phys_velocities(w)[c->body_b], phys_cross_sv(phys_angular_velocities(w)[c->body_b], rb)),
                                        bmf_v2_add(phys_velocities(w)[c->body_a], phys_cross_sv(phys_angular_velocities(w)[c->body_a], ra)));
                f32 vn0 = bmf_v2_dot(dv0, c->normal);
                if (vn0 * h + s < 0.0f) {
                    f32 past = -(vn0 * h + s);
                    f32 substep_speed = (c->restitution * past - s) * inv_h;
                    phys_apply(w, c, ra, rb, bmf_v2_scale(c->normal, cp->normal_mass * (substep_speed - vn0)));
                    cp->bounce_speed = -c->restitution * vn0;
                    cp->bounced = 2;
                    cp->max_normal_impulse = 1.0f;
                    continue;
                }
            }
            f32 bias = 0.0f, mass_scale = 1.0f, impulse_scale = 0.0f;
            if (s > 0.0f) {
                bias = s * inv_h;   // speculative: close the gap, no more
            } else if (use_bias) {
                bias = bmf_fmaxf(c->soft.bias_rate * s, -push_speed);
                mass_scale = c->soft.mass_scale;
                impulse_scale = c->soft.impulse_scale;
            }
            bmf_v2 dv = bmf_v2_sub(bmf_v2_add(phys_velocities(w)[c->body_b], phys_cross_sv(phys_angular_velocities(w)[c->body_b], rb)),
                                   bmf_v2_add(phys_velocities(w)[c->body_a], phys_cross_sv(phys_angular_velocities(w)[c->body_a], ra)));
            f32 vn = bmf_v2_dot(dv, c->normal);
            f32 impulse = -cp->normal_mass * mass_scale * (vn + bias) - impulse_scale * cp->normal_impulse;
            f32 new_impulse = bmf_fmaxf(cp->normal_impulse + impulse, 0.0f);
            impulse = new_impulse - cp->normal_impulse;
            cp->normal_impulse = new_impulse;
            cp->max_normal_impulse = bmf_fmaxf(cp->max_normal_impulse, impulse);
            total_normal_impulse += new_impulse;
            phys_apply(w, c, ra, rb, bmf_v2_scale(c->normal, impulse));
        }
        for (i32 i = 0; i < c->point_count; i++) {
            phys_constraint_point* cp = &c->points[i];
            if (cp->bounced) continue;
            bmf_v2 ra = cp->anchor_a, rb = cp->anchor_b;
            bmf_v2 dv = bmf_v2_sub(bmf_v2_add(phys_velocities(w)[c->body_b], phys_cross_sv(phys_angular_velocities(w)[c->body_b], rb)),
                                   bmf_v2_add(phys_velocities(w)[c->body_a], phys_cross_sv(phys_angular_velocities(w)[c->body_a], ra)));
            f32 vt = bmf_v2_dot(dv, tangent);
            f32 impulse = -cp->tangent_mass * vt;
            f32 limit = c->friction * cp->normal_impulse;
            f32 new_impulse = bmf_clampf(cp->tangent_impulse + impulse, -limit, limit);
            impulse = new_impulse - cp->tangent_impulse;
            cp->tangent_impulse = new_impulse;
            phys_apply(w, c, ra, rb, bmf_v2_scale(tangent, impulse));
        }
        (void)total_normal_impulse;
    }
}

// Rolling resistance, after the contacts of a pass (and its warm start after theirs): an angular
// impulse against the relative spin of the pair, at most lever x the constraint's normal impulse
// (its points that did not bounce). Friction ties a rolling ball's spin to its speed, so braking
// the spin slows the ball.
static void phys_warm_start_rolling(bmf_phys_world* w, const phys_constraint* constraints, const phys_rolling_constraint* rolling, i32 count) {
    for (i32 k = 0; k < count; k++) {
        const phys_rolling_constraint* r = &rolling[k];
        const phys_constraint* c = &constraints[r->constraint];
        phys_angular_velocities(w)[c->body_a] -= c->inv_inertia_a * r->impulse;
        phys_angular_velocities(w)[c->body_b] += c->inv_inertia_b * r->impulse;
    }
}

static void phys_solve_rolling(bmf_phys_world* w, const phys_constraint* constraints, phys_rolling_constraint* rolling, i32 count) {
    for (i32 k = 0; k < count; k++) {
        phys_rolling_constraint* r = &rolling[k];
        const phys_constraint* c = &constraints[r->constraint];
        f32 normal_impulse = 0.0f;
        for (i32 i = 0; i < c->point_count; i++)
            if (!c->points[i].bounced) normal_impulse += c->points[i].normal_impulse;
        f32 relative_spin = phys_angular_velocities(w)[c->body_b] - phys_angular_velocities(w)[c->body_a];
        f32 max_impulse = r->lever * normal_impulse;
        f32 new_impulse = bmf_clampf(r->impulse - r->mass * relative_spin, -max_impulse, max_impulse);
        f32 impulse = new_impulse - r->impulse;
        r->impulse = new_impulse;
        phys_angular_velocities(w)[c->body_a] -= c->inv_inertia_a * impulse;
        phys_angular_velocities(w)[c->body_b] += c->inv_inertia_b * impulse;
    }
}

// After a substep's positions: bounced points get their outgoing normal speed.
static void phys_finish_bounces(bmf_phys_world* w, phys_constraint* constraints, i32 count) {
    for (i32 k = 0; k < count; k++) {
        phys_constraint* c = &constraints[k];
        for (i32 i = 0; i < c->point_count; i++) {
            phys_constraint_point* cp = &c->points[i];
            if (cp->bounced != 2) continue;
            bmf_v2 ra = cp->anchor_a, rb = cp->anchor_b;
            bmf_v2 dv = bmf_v2_sub(bmf_v2_add(phys_velocities(w)[c->body_b], phys_cross_sv(phys_angular_velocities(w)[c->body_b], rb)),
                                   bmf_v2_add(phys_velocities(w)[c->body_a], phys_cross_sv(phys_angular_velocities(w)[c->body_a], ra)));
            f32 vn = bmf_v2_dot(dv, c->normal);
            phys_apply(w, c, ra, rb, bmf_v2_scale(c->normal, cp->normal_mass * (cp->bounce_speed - vn)));
            cp->bounced = 1;
        }
    }
}

static void phys_apply_restitution(bmf_phys_world* w, phys_constraint* constraints, i32 count) {
    f32 threshold = w->restitution_threshold;
    for (i32 k = 0; k < count; k++) {
        phys_constraint* c = &constraints[k];
        if (c->restitution == 0.0f) continue;
        for (i32 i = 0; i < c->point_count; i++) {
            phys_constraint_point* cp = &c->points[i];
            if (cp->bounced || cp->relative_velocity > -threshold || cp->max_normal_impulse == 0.0f) continue;
            bmf_v2 ra = cp->anchor_a, rb = cp->anchor_b;
            bmf_v2 dv = bmf_v2_sub(bmf_v2_add(phys_velocities(w)[c->body_b], phys_cross_sv(phys_angular_velocities(w)[c->body_b], rb)),
                                   bmf_v2_add(phys_velocities(w)[c->body_a], phys_cross_sv(phys_angular_velocities(w)[c->body_a], ra)));
            f32 vn = bmf_v2_dot(dv, c->normal);
            f32 impulse = -cp->normal_mass * (vn + c->restitution * cp->relative_velocity);
            f32 new_impulse = bmf_fmaxf(cp->normal_impulse + impulse, 0.0f);
            impulse = new_impulse - cp->normal_impulse;
            cp->normal_impulse = new_impulse;
            cp->max_normal_impulse = bmf_fmaxf(cp->max_normal_impulse, impulse);
            phys_apply(w, c, ra, rb, bmf_v2_scale(c->normal, impulse));
        }
    }
}

void phys_solve(bmf_phys_world* w, f32 dt, bmf_arena* arena) {
    i32 substeps = w->substeps;
    f32 h = dt / (f32)substeps;
    f32 inv_h = 1.0f / h;
    const bmf_pool_slot* slots = phys_body_slots(w);
    // Islands (1B-10): wake every island an awake body (or a moving kinematic one) touches. With no
    // active body nothing can wake (and nothing is awake to sleep): no islands.
    b32 any_active = 0;
    for (i32 i = 0; i < w->bodies.live_count && !any_active; i++) any_active = phys_body_active(w, bmf_pool_dense_slot(slots, i));
    i32* islands = 0;
    if (any_active) {
        bmf_zone_begin(BMF_ZONE_PHYS_ISLANDS);
        islands = phys_islands_build(w, arena);
        phys_islands_wake(w, islands, arena);
        bmf_zone_end(BMF_ZONE_PHYS_ISLANDS);
    }
    bmf_zone_begin(BMF_ZONE_PHYS_SOLVER);   // the moving list, constraint setup, substeps, restitution
    // The moving bodies after the wake (awake dynamic, and kinematic even at rest: its rotation is
    // renormalized like a moving one's), dense order: the only ones integrated, swept and given new
    // boxes. Sleeping and static bodies cost this one pass (forces: see the end).
    i32* moving = (i32*)bmf_arena_push(arena, (i64)(w->bodies.live_count > 0 ? w->bodies.live_count : 1) * (i64)sizeof(i32));
    i32 moving_count = 0, awake_count = 0;
    b32 resting_force = 0;   // a body outside the list holds a force or torque (bits: -0 counts)
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(slots, i);
        u32 flags = phys_body_flags(w)[b];
        if ((flags & BODY_TYPE_MASK) == BMF_PHYS_BODY_STATIC || (flags & BODY_ASLEEP)) {
            bmf_v2 force = phys_forces(w)[b];
            resting_force |= (bmf_f32_bits(force.x) | bmf_f32_bits(force.y) | bmf_f32_bits(phys_torques(w)[b])) != 0;
            continue;
        }
        moving[moving_count++] = b;
        awake_count += (flags & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC;
    }
    phys_constraint* constraints = (phys_constraint*)bmf_arena_push(arena, (i64)(w->contact_count > 0 ? w->contact_count : 1) * (i64)sizeof(phys_constraint));
    phys_rolling_constraint* rolling = (phys_rolling_constraint*)bmf_arena_push(arena, (i64)(w->contact_count > 0 ? w->contact_count : 1) * (i64)sizeof(phys_rolling_constraint));
    i32 rolling_count = 0;
    i32 count = awake_count > 0 ? phys_prepare(w, constraints, h, rolling, &rolling_count) : 0;   // a constraint needs an awake dynamic body
    i32 joint_count = 0;
    phys_joint_constraint* joints = phys_joints_prepare(w, h, arena, &joint_count);
    // The step-start poses of the moving bodies, for continuous collision.
    bmf_v2* start_centers = (bmf_v2*)bmf_arena_push(arena, (i64)w->max_bodies * (i64)sizeof(bmf_v2));
    bmf_rot* start_rotations = (bmf_rot*)bmf_arena_push(arena, (i64)w->max_bodies * (i64)sizeof(bmf_rot));
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        start_centers[b] = phys_centers(w)[b];
        start_rotations[b] = phys_transforms(w)[b].rotation;
    }
    for (i32 step = 0; step < substeps; step++) {
        phys_integrate_velocities(w, moving, moving_count, h);
        phys_joints_warm_start(w, joints, joint_count);
        phys_warm_start(w, constraints, count);
        phys_warm_start_rolling(w, constraints, rolling, rolling_count);
        phys_solve_contacts(w, constraints, count, h, inv_h, 1);
        phys_solve_rolling(w, constraints, rolling, rolling_count);
        phys_joints_solve(w, joints, joint_count, h, inv_h, 1);
        phys_integrate_positions(w, moving, moving_count, h);
        phys_finish_bounces(w, constraints, count);
        phys_solve_contacts(w, constraints, count, h, inv_h, 0);    // relax
        phys_solve_rolling(w, constraints, rolling, rolling_count);
        phys_joints_solve(w, joints, joint_count, h, inv_h, 0);
    }
    phys_apply_restitution(w, constraints, count);
    for (i32 k = 0; k < count; k++) {   // impulses back for the next step's warm start
        const phys_constraint* c = &constraints[k];
        phys_contact* contact = &phys_contacts(w)[c->contact];
        for (i32 i = 0; i < c->point_count; i++) {
            contact->manifold.points[i].normal_impulse = c->points[i].normal_impulse;
            contact->manifold.points[i].tangent_impulse = c->points[i].tangent_impulse;
        }
    }
    bmf_zone_end(BMF_ZONE_PHYS_SOLVER);
    if (awake_count > 0) {   // sweeps awake dynamic bodies only
        bmf_zone_begin(BMF_ZONE_PHYS_TOI);
        phys_continuous(w, moving, moving_count, start_centers, start_rotations, dt, arena);
        bmf_zone_end(BMF_ZONE_PHYS_TOI);
    }
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        phys_forces(w)[b] = bmf_v2_make(0.0f, 0.0f);
        phys_torques(w)[b] = 0.0f;
        bmf_rot q = phys_transforms(w)[b].rotation;
        phys_transforms(w)[b].position = bmf_v2_sub(phys_centers(w)[b], bmf_rot_apply(q, phys_local_centers(w)[b]));
        phys_update_aabbs(w, b);
    }
    // Forces are cleared on every body each step. Only dynamic bodies take forces, and the setters
    // wake them, so a body outside the list holds one only when put to sleep after a force in the
    // same tick (bmf_phys_body_set_awake): then every body is cleared, as always.
    if (resting_force) {
        for (i32 i = 0; i < w->bodies.live_count; i++) {
            i32 b = bmf_pool_dense_slot(slots, i);
            phys_forces(w)[b] = bmf_v2_make(0.0f, 0.0f);
            phys_torques(w)[b] = 0.0f;
        }
    }
    if (awake_count > 0) {   // islands at rest long enough sleep
        bmf_zone_begin(BMF_ZONE_PHYS_SLEEP);
        phys_islands_sleep(w, islands, moving, moving_count, dt, arena);
        bmf_zone_end(BMF_ZONE_PHYS_SLEEP);
    }
}
