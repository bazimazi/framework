// phys_joint.c: joints in the soft-step solver (task 1B-07), written from Erin Catto's published
// descriptions of soft constraints and substepping (Solver2D, Box2D v3 design notes). Contracts in
// physics2d.h (phys_joints_*) and bmf.h (joint types and desc).
//
// phys_solve calls, per step: phys_joints_prepare (constraint data on the scratch arena, in the
// joints' dense order: the determinism), then per substep phys_joints_warm_start before the
// contacts' warm start, phys_joints_solve(use_bias 1) after the contact solve, and after the
// positions phys_joints_solve(use_bias 0) after the contact relax (joints last: the last solved
// constraints keep the smallest error, and limbs pulling apart look worse than a few millimeters
// of soft ground contact; a thrown ragdoll's worst anchor gap fell from 6.8 to 3.8 cm). Accumulated
// impulses live in the joint state (phys_joint_state), so they carry over to the next step.
// Soft constraints (phys_make_soft): "rigid" parts use the world's joint stiffness (joint_hertz
// capped at half the substep rate, joint_damping_ratio) and only with use_bias (relax removes the
// bias velocity); springs (desc hertz > 0) use their own stiffness in every pass. Limits are
// speculative while not reached (bias = gap / h: only the velocity that would cross the limit in
// this substep is removed) and, once crossed, removed at full mass with the joint bias rate;
// limit impulses are one-sided (>= 0). Errors
// are measured from the current centers and rotations, so a joint corrects drift each substep.
// Only IEEE basic operations, sqrt and bmf_atan2f: deterministic.
// bmf-lint: sim

struct phys_joint_constraint {
    i32 joint;                       // joint slot
    bmf_phys_joint_type type;
    i32 body_a, body_b;              // body slots; body_a is -1 for a mouse joint
    bmf_v2 frame_a, frame_b;         // anchors from each body's center, in the body's frame
    f32 inv_mass_a, inv_inertia_a, inv_mass_b, inv_inertia_b;
    phys_soft rigid, spring, spin;   // world joint stiffness; the desc's spring; mouse spin damping
};

phys_joint_constraint* phys_joints_prepare(bmf_phys_world* w, f32 h, bmf_arena* arena, i32* count) {
    *count = 0;
    if (w->max_joints == 0 || w->joints.live_count == 0) return 0;
    phys_joint_constraint* out = (phys_joint_constraint*)bmf_arena_push(arena, (i64)w->joints.live_count * (i64)sizeof(phys_joint_constraint));
    phys_soft rigid = phys_make_soft(bmf_fminf(w->joint_hertz, 0.5f / h), w->joint_damping_ratio, h);
    const bmf_pool_slot* slots = phys_joint_slots(w);
    for (i32 i = 0; i < w->joints.live_count; i++) {
        i32 j = bmf_pool_dense_slot(slots, i);
        const bmf_phys_joint_desc* d = &phys_joint_descs(w)[j];
        phys_joint_constraint* c = &out[*count];
        bmf_memset(c, 0, sizeof *c);
        c->joint = j;
        c->type = d->type;
        c->body_a = d->type == BMF_PHYS_JOINT_MOUSE ? -1 : phys_body_slot(w, d->body_a);
        c->body_b = phys_body_slot(w, d->body_b);
        if (c->body_a >= 0) {
            c->frame_a = bmf_v2_sub(d->local_anchor_a, phys_local_centers(w)[c->body_a]);
            c->inv_mass_a = phys_masses(w)[c->body_a].inv_mass;
            c->inv_inertia_a = phys_masses(w)[c->body_a].inv_inertia;
        }
        c->frame_b = bmf_v2_sub(d->local_anchor_b, phys_local_centers(w)[c->body_b]);
        c->inv_mass_b = phys_masses(w)[c->body_b].inv_mass;
        c->inv_inertia_b = phys_masses(w)[c->body_b].inv_inertia;
        if (c->inv_mass_a + c->inv_mass_b + c->inv_inertia_a + c->inv_inertia_b == 0.0f) continue;   // nothing can move
        b32 awake_a = c->body_a >= 0 && (phys_body_flags(w)[c->body_a] & (BODY_TYPE_MASK | BODY_ASLEEP)) == BMF_PHYS_BODY_DYNAMIC;
        b32 awake_b = (phys_body_flags(w)[c->body_b] & (BODY_TYPE_MASK | BODY_ASLEEP)) == BMF_PHYS_BODY_DYNAMIC;
        if (!awake_a && !awake_b) continue;   // asleep (1B-10)
        c->rigid = rigid;
        c->spring = phys_make_soft(d->hertz, d->damping_ratio, h);
        c->spin = phys_make_soft(0.5f, 0.1f, h);
        (*count)++;
    }
    return out;
}

// Angle of body_b relative to body_a minus the joint's reference angle, in [-pi, pi].
static f32 phys_joint_angle(bmf_rot qa, bmf_rot qb, f32 reference_angle) {
    f32 angle = bmf_atan2f(qa.c * qb.s - qa.s * qb.c, qa.c * qb.c + qa.s * qb.s) - reference_angle;
    if (angle > BMF_PI) angle -= 2.0f * BMF_PI;
    if (angle < -BMF_PI) angle += 2.0f * BMF_PI;
    return angle;
}

// x with K x = b for the 2x2 matrix [k11 k12; k12 k22] (0 when singular).
static inline bmf_v2 phys_solve22(f32 k11, f32 k12, f32 k22, bmf_v2 b) {
    f32 det = k11 * k22 - k12 * k12;
    if (det != 0.0f) det = 1.0f / det;
    return bmf_v2_make(det * (k22 * b.x - k12 * b.y), det * (k11 * b.y - k12 * b.x));
}

void phys_joints_warm_start(bmf_phys_world* w, phys_joint_constraint* joints, i32 count) {
    for (i32 k = 0; k < count; k++) {
        const phys_joint_constraint* c = &joints[k];
        const phys_joint_state* st = &phys_joint_states(w)[c->joint];
        i32 a = c->body_a, b = c->body_b;
        bmf_v2 rb = bmf_rot_apply(phys_transforms(w)[b].rotation, c->frame_b);
        if (c->type == BMF_PHYS_JOINT_MOUSE) {
            phys_velocities(w)[b] = bmf_v2_add(phys_velocities(w)[b], bmf_v2_scale(st->linear_impulse, c->inv_mass_b));
            phys_angular_velocities(w)[b] += c->inv_inertia_b * (phys_cross(rb, st->linear_impulse) + st->impulse);
            continue;
        }
        bmf_v2 ra = bmf_rot_apply(phys_transforms(w)[a].rotation, c->frame_a);
        bmf_v2 linear = st->linear_impulse;
        f32 angular = 0.0f;
        if (c->type == BMF_PHYS_JOINT_DISTANCE) {
            bmf_v2 delta = bmf_v2_sub(bmf_v2_add(phys_centers(w)[b], rb), bmf_v2_add(phys_centers(w)[a], ra));
            f32 length = bmf_v2_length(delta);
            bmf_v2 axis = length > 1e-6f ? bmf_v2_scale(delta, 1.0f / length) : bmf_v2_make(0.0f, 0.0f);
            linear = bmf_v2_scale(axis, st->impulse + st->lower_impulse - st->upper_impulse);
        } else if (c->type == BMF_PHYS_JOINT_REVOLUTE) {
            angular = st->impulse + st->motor_impulse + st->lower_impulse - st->upper_impulse;
        } else {   // weld
            angular = st->impulse;
        }
        phys_velocities(w)[a] = bmf_v2_sub(phys_velocities(w)[a], bmf_v2_scale(linear, c->inv_mass_a));
        phys_angular_velocities(w)[a] -= c->inv_inertia_a * (phys_cross(ra, linear) + angular);
        phys_velocities(w)[b] = bmf_v2_add(phys_velocities(w)[b], bmf_v2_scale(linear, c->inv_mass_b));
        phys_angular_velocities(w)[b] += c->inv_inertia_b * (phys_cross(rb, linear) + angular);
    }
}

// One-sided limit along a scalar velocity: C >= 0 is the gap to the limit, cdot its rate, mass the
// effective mass. Returns the impulse to apply (accumulated in *accumulated, kept >= 0). A crossed
// limit removes the whole closing velocity (full mass) and corrects at the joint bias rate: with
// the soft mass and impulse scales, impacts pushed a ragdoll's limits 0.109 rad past (0.043 now).
static inline f32 phys_joint_limit(const phys_joint_constraint* c, f32 C, f32 cdot, f32 mass, f32* accumulated, f32 inv_h, b32 use_bias) {
    f32 bias = 0.0f, mass_scale = 1.0f, impulse_scale = 0.0f;
    if (C > 0.0f) {
        bias = C * inv_h;   // speculative
    } else if (use_bias) {
        bias = c->rigid.bias_rate * C;
    }
    f32 impulse = -mass * mass_scale * (cdot + bias) - impulse_scale * *accumulated;
    f32 new_impulse = bmf_fmaxf(*accumulated + impulse, 0.0f);
    impulse = new_impulse - *accumulated;
    *accumulated = new_impulse;
    return impulse;
}

void phys_joints_solve(bmf_phys_world* w, phys_joint_constraint* joints, i32 count, f32 h, f32 inv_h, b32 use_bias) {
    for (i32 k = 0; k < count; k++) {
        const phys_joint_constraint* c = &joints[k];
        const bmf_phys_joint_desc* d = &phys_joint_descs(w)[c->joint];
        phys_joint_state* st = &phys_joint_states(w)[c->joint];
        i32 a = c->body_a, b = c->body_b;
        f32 ma = c->inv_mass_a, ia = c->inv_inertia_a, mb = c->inv_mass_b, ib = c->inv_inertia_b;
        bmf_rot qb = phys_transforms(w)[b].rotation;
        bmf_v2 rb = bmf_rot_apply(qb, c->frame_b);
        bmf_v2 vb = phys_velocities(w)[b];
        f32 wb = phys_angular_velocities(w)[b];

        if (c->type == BMF_PHYS_JOINT_MOUSE) {
            // Spin damping (no bias), then the point pulled to the target with at most max_force.
            f32 angular_mass = ib > 0.0f ? 1.0f / ib : 0.0f;
            f32 spin_impulse = -angular_mass * c->spin.mass_scale * wb - c->spin.impulse_scale * st->impulse;
            st->impulse += spin_impulse;
            wb += ib * spin_impulse;
            phys_soft soft = d->hertz > 0.0f ? c->spring : c->rigid;
            bmf_v2 cdot = bmf_v2_add(vb, phys_cross_sv(wb, rb));
            bmf_v2 separation = bmf_v2_sub(bmf_v2_add(phys_centers(w)[b], rb), d->target);
            bmf_v2 bias = bmf_v2_scale(separation, soft.bias_rate);
            f32 k11 = mb + rb.y * rb.y * ib, k12 = -rb.y * rb.x * ib, k22 = mb + rb.x * rb.x * ib;
            bmf_v2 x = phys_solve22(k11, k12, k22, bmf_v2_add(cdot, bias));
            bmf_v2 impulse = bmf_v2_make(-soft.mass_scale * x.x - soft.impulse_scale * st->linear_impulse.x,
                                         -soft.mass_scale * x.y - soft.impulse_scale * st->linear_impulse.y);
            bmf_v2 old = st->linear_impulse;
            st->linear_impulse = bmf_v2_add(st->linear_impulse, impulse);
            f32 max_impulse = d->max_force * h;
            f32 magnitude = bmf_v2_length(st->linear_impulse);
            if (magnitude > max_impulse) st->linear_impulse = bmf_v2_scale(st->linear_impulse, max_impulse / magnitude);
            impulse = bmf_v2_sub(st->linear_impulse, old);
            vb = bmf_v2_add(vb, bmf_v2_scale(impulse, mb));
            wb += ib * phys_cross(rb, impulse);
            phys_velocities(w)[b] = vb;
            phys_angular_velocities(w)[b] = wb;
            continue;
        }

        bmf_rot qa = phys_transforms(w)[a].rotation;
        bmf_v2 ra = bmf_rot_apply(qa, c->frame_a);
        bmf_v2 va = phys_velocities(w)[a];
        f32 wa = phys_angular_velocities(w)[a];
        bmf_v2 ca = phys_centers(w)[a], cb = phys_centers(w)[b];

        if (c->type == BMF_PHYS_JOINT_DISTANCE) {
            bmf_v2 delta = bmf_v2_sub(bmf_v2_add(cb, rb), bmf_v2_add(ca, ra));
            f32 length = bmf_v2_length(delta);
            bmf_v2 axis = length > 1e-6f ? bmf_v2_scale(delta, 1.0f / length) : bmf_v2_make(0.0f, 0.0f);
            f32 cra = phys_cross(ra, axis), crb = phys_cross(rb, axis);
            f32 axial_k = ma + mb + ia * cra * cra + ib * crb * crb;
            f32 axial_mass = axial_k > 0.0f ? 1.0f / axial_k : 0.0f;
            // The rod or spring along the axis (no rod while limits are on: a rope or a limited spring).
            if (d->hertz > 0.0f || !d->enable_limit) {
                f32 C = length - d->length;
                f32 bias = 0.0f, mass_scale = 1.0f, impulse_scale = 0.0f;
                if (d->hertz > 0.0f) {
                    bias = c->spring.bias_rate * C;
                    mass_scale = c->spring.mass_scale;
                    impulse_scale = c->spring.impulse_scale;
                } else if (use_bias) {
                    bias = c->rigid.bias_rate * C;
                    mass_scale = c->rigid.mass_scale;
                    impulse_scale = c->rigid.impulse_scale;
                }
                bmf_v2 vr = bmf_v2_sub(bmf_v2_add(vb, phys_cross_sv(wb, rb)), bmf_v2_add(va, phys_cross_sv(wa, ra)));
                f32 impulse = -mass_scale * axial_mass * (bmf_v2_dot(axis, vr) + bias) - impulse_scale * st->impulse;
                st->impulse += impulse;
                bmf_v2 p = bmf_v2_scale(axis, impulse);
                va = bmf_v2_sub(va, bmf_v2_scale(p, ma));
                wa -= ia * phys_cross(ra, p);
                vb = bmf_v2_add(vb, bmf_v2_scale(p, mb));
                wb += ib * phys_cross(rb, p);
            }
            if (d->enable_limit) {
                bmf_v2 vr = bmf_v2_sub(bmf_v2_add(vb, phys_cross_sv(wb, rb)), bmf_v2_add(va, phys_cross_sv(wa, ra)));
                f32 impulse = phys_joint_limit(c, length - d->min_length, bmf_v2_dot(axis, vr), axial_mass, &st->lower_impulse, inv_h, use_bias);
                bmf_v2 p = bmf_v2_scale(axis, impulse);
                va = bmf_v2_sub(va, bmf_v2_scale(p, ma));
                wa -= ia * phys_cross(ra, p);
                vb = bmf_v2_add(vb, bmf_v2_scale(p, mb));
                wb += ib * phys_cross(rb, p);
                vr = bmf_v2_sub(bmf_v2_add(vb, phys_cross_sv(wb, rb)), bmf_v2_add(va, phys_cross_sv(wa, ra)));
                impulse = phys_joint_limit(c, d->max_length - length, -bmf_v2_dot(axis, vr), axial_mass, &st->upper_impulse, inv_h, use_bias);
                p = bmf_v2_scale(axis, -impulse);
                va = bmf_v2_sub(va, bmf_v2_scale(p, ma));
                wa -= ia * phys_cross(ra, p);
                vb = bmf_v2_add(vb, bmf_v2_scale(p, mb));
                wb += ib * phys_cross(rb, p);
            }
        } else {   // revolute and weld: angular parts, then the point constraint
            f32 axial_mass = ia + ib > 0.0f ? 1.0f / (ia + ib) : 0.0f;
            f32 angle = phys_joint_angle(qa, qb, st->reference_angle);
            b32 weld = c->type == BMF_PHYS_JOINT_WELD;
            if (weld) {
                f32 bias = 0.0f, mass_scale = 1.0f, impulse_scale = 0.0f;
                if (d->hertz > 0.0f || use_bias) {
                    phys_soft soft = d->hertz > 0.0f ? c->spring : c->rigid;
                    bias = soft.bias_rate * angle;
                    mass_scale = soft.mass_scale;
                    impulse_scale = soft.impulse_scale;
                }
                f32 impulse = -axial_mass * mass_scale * (wb - wa + bias) - impulse_scale * st->impulse;
                st->impulse += impulse;
                wa -= ia * impulse;
                wb += ib * impulse;
            } else {
                if (d->hertz > 0.0f) {   // spring toward the creation angle
                    f32 impulse = -axial_mass * c->spring.mass_scale * (wb - wa + c->spring.bias_rate * angle) - c->spring.impulse_scale * st->impulse;
                    st->impulse += impulse;
                    wa -= ia * impulse;
                    wb += ib * impulse;
                }
                if (d->enable_motor) {
                    f32 impulse = -axial_mass * (wb - wa - d->motor_speed);
                    f32 old = st->motor_impulse, max_impulse = d->max_motor_torque * h;
                    st->motor_impulse = bmf_clampf(old + impulse, -max_impulse, max_impulse);
                    impulse = st->motor_impulse - old;
                    wa -= ia * impulse;
                    wb += ib * impulse;
                }
                if (d->enable_limit) {
                    f32 impulse = phys_joint_limit(c, angle - d->lower_angle, wb - wa, axial_mass, &st->lower_impulse, inv_h, use_bias);
                    wa -= ia * impulse;
                    wb += ib * impulse;
                    impulse = phys_joint_limit(c, d->upper_angle - angle, wa - wb, axial_mass, &st->upper_impulse, inv_h, use_bias);
                    wa += ia * impulse;
                    wb -= ib * impulse;
                }
            }
            // Point: the anchors together.
            bmf_v2 cdot = bmf_v2_sub(bmf_v2_add(vb, phys_cross_sv(wb, rb)), bmf_v2_add(va, phys_cross_sv(wa, ra)));
            bmf_v2 bias = bmf_v2_make(0.0f, 0.0f);
            f32 mass_scale = 1.0f, impulse_scale = 0.0f;
            if (use_bias || (weld && d->hertz > 0.0f)) {
                phys_soft soft = weld && d->hertz > 0.0f ? c->spring : c->rigid;
                bmf_v2 separation = bmf_v2_sub(bmf_v2_add(cb, rb), bmf_v2_add(ca, ra));
                bias = bmf_v2_scale(separation, soft.bias_rate);
                mass_scale = soft.mass_scale;
                impulse_scale = soft.impulse_scale;
            }
            f32 k11 = ma + mb + ra.y * ra.y * ia + rb.y * rb.y * ib;
            f32 k12 = -ra.y * ra.x * ia - rb.y * rb.x * ib;
            f32 k22 = ma + mb + ra.x * ra.x * ia + rb.x * rb.x * ib;
            bmf_v2 x = phys_solve22(k11, k12, k22, bmf_v2_add(cdot, bias));
            bmf_v2 impulse = bmf_v2_make(-mass_scale * x.x - impulse_scale * st->linear_impulse.x,
                                         -mass_scale * x.y - impulse_scale * st->linear_impulse.y);
            st->linear_impulse = bmf_v2_add(st->linear_impulse, impulse);
            va = bmf_v2_sub(va, bmf_v2_scale(impulse, ma));
            wa -= ia * phys_cross(ra, impulse);
            vb = bmf_v2_add(vb, bmf_v2_scale(impulse, mb));
            wb += ib * phys_cross(rb, impulse);
        }
        phys_velocities(w)[a] = va;
        phys_angular_velocities(w)[a] = wa;
        phys_velocities(w)[b] = vb;
        phys_angular_velocities(w)[b] = wb;
    }
}
