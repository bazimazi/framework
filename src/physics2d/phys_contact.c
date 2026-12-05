// phys_contact.c: persistent contacts and events (task 1B-05). Contracts in physics2d.h
// (phys_update_contacts, phys_remove_shape_contacts) and bmf.h (events).
//
// The contact table (state) holds one phys_contact per broadphase pair, sorted by pair key
// (shape_a << 32 | shape_b, shape_a < shape_b). Each step merges it with the new, sorted pair list:
//   only in the table -> the pair is gone: END (or SENSOR_END) when it was touching
//   only in the pairs  -> a new contact (no warm start)
//   in both            -> updated; each new manifold point takes the impulses of the old point
//                         with the same feature id
// A contact touches while its manifold has points (surfaces within the speculative distance);
// a sensor pair touches while the shapes overlap (some point with separation < 0). Events follow
// the merge order, so they are deterministic. The merge runs in place (new contacts aside on the
// arena, merged in from the back); a step with no active shape (a world at rest) skips it.
// bmf-lint: sim

static inline u64 phys_contact_key(const phys_contact* c) { return ((u64)(u32)c->shape_a << 32) | (u32)c->shape_b; }

static void phys_emit(bmf_phys_world* w, bmf_phys_event_type type, i32 shape_a, i32 shape_b, const bmf_phys_manifold* m, f32 approach) {
    if (w->event_count >= 2 * w->max_contacts) {
        w->events_dropped++;
        return;
    }
    bmf_phys_event* e = &phys_events(w)[w->event_count++];
    bmf_memset(e, 0, sizeof *e);
    e->type = type;
    e->shape_a = bmf_pool_handle_of(phys_shape_slots(w), shape_a);
    e->shape_b = bmf_pool_handle_of(phys_shape_slots(w), shape_b);
    if (m && m->point_count > 0) {
        e->point = m->points[0].point;
        e->normal = m->normal;
    }
    e->approach_speed = approach;
}

// END or SENSOR_END for a contact that was touching (sensor events name the sensor first).
static void phys_emit_end(bmf_phys_world* w, const phys_contact* c) {
    if (!(c->flags & PHYS_CONTACT_TOUCHING)) return;
    if (c->flags & PHYS_CONTACT_SENSOR) {
        b32 a_is_sensor = (phys_shape_flags(w)[c->shape_a] & SHAPE_SENSOR) != 0;
        phys_emit(w, BMF_PHYS_EVENT_SENSOR_END, a_is_sensor ? c->shape_a : c->shape_b, a_is_sensor ? c->shape_b : c->shape_a, 0, 0.0f);
    } else {
        phys_emit(w, BMF_PHYS_EVENT_END_TOUCH, c->shape_a, c->shape_b, 0, 0.0f);
    }
}

// 1 when a joint without collide_connected links the two bodies.
static b32 phys_joint_excludes(const bmf_phys_world* w, i32 body_a, i32 body_b) {
    if (w->max_joints == 0 || w->joints.live_count == 0) return 0;
    bmf_handle a = bmf_pool_handle_of(phys_body_slots(w), body_a), b = bmf_pool_handle_of(phys_body_slots(w), body_b);
    const bmf_pool_slot* slots = phys_joint_slots(w);
    for (i32 i = 0; i < w->joints.live_count; i++) {
        const bmf_phys_joint_desc* d = &phys_joint_descs(w)[bmf_pool_dense_slot(slots, i)];
        if (!d->collide_connected && ((d->body_a == a && d->body_b == b) || (d->body_a == b && d->body_b == a))) return 1;
    }
    return 0;
}

// Normal speed at which the bodies approach at the manifold's first point (> 0: approaching).
static f32 phys_approach_speed(const bmf_phys_world* w, const phys_contact* c) {
    const bmf_phys_manifold* m = &c->manifold;
    i32 body_a = phys_shape_bodies(w)[c->shape_a], body_b = phys_shape_bodies(w)[c->shape_b];
    bmf_v2 p = m->points[0].point;
    bmf_v2 ra = bmf_v2_sub(p, phys_centers(w)[body_a]), rb = bmf_v2_sub(p, phys_centers(w)[body_b]);
    f32 wa = phys_angular_velocities(w)[body_a], wb = phys_angular_velocities(w)[body_b];
    bmf_v2 va = bmf_v2_add(phys_velocities(w)[body_a], bmf_v2_make(-wa * ra.y, wa * ra.x));
    bmf_v2 vb = bmf_v2_add(phys_velocities(w)[body_b], bmf_v2_make(-wb * rb.y, wb * rb.x));
    return -bmf_v2_dot(bmf_v2_sub(vb, va), m->normal);
}

// The narrowphase of every pair (1B-12): manifolds[j] for broadphase pair j, computed in parallel
// over the pair array (bmf_job_parallel_for); each job reads the world and writes only its own
// manifolds, so the result does not depend on the worker count. Pairs that make no contact (two
// sensors, joined bodies) get no points; phys_contact_update skips them anyway.
typedef struct phys_narrow_job {
    const bmf_phys_world* world;
    const u64* pairs;
    f32 dt;
    bmf_phys_manifold* manifolds;
} phys_narrow_job;
enum { PHYS_NARROW_CHUNK = 64 };   // pairs per job
// Fewer pairs run on the caller (waking workers costs more than they save; circles-2k-pile has
// about 7 700). A variable so tests can push small scenes through the parallel path.
static i32 phys_narrow_parallel_min = 512;

static void phys_narrow_range(void* user, i32 begin, i32 end) {
    const phys_narrow_job* job_data = (const phys_narrow_job*)user;
    const bmf_phys_world* w = job_data->world;
    for (i32 j = begin; j < end; j++) {
        i32 a = (i32)(job_data->pairs[j] >> 32), b = (i32)(job_data->pairs[j] & 0xFFFFFFFFu);
        i32 body_a = phys_shape_bodies(w)[a], body_b = phys_shape_bodies(w)[b];
        if ((phys_shape_flags(w)[a] & SHAPE_SENSOR) && (phys_shape_flags(w)[b] & SHAPE_SENSOR)) {
            bmf_memset(&job_data->manifolds[j], 0, sizeof job_data->manifolds[j]);
            continue;
        }
        f32 closing = bmf_v2_length(bmf_v2_sub(phys_velocities(w)[body_b], phys_velocities(w)[body_a])) * job_data->dt;
        job_data->manifolds[j] = bmf_phys_collide(&phys_geometries(w)[a], phys_transforms(w)[body_a], &phys_geometries(w)[b], phys_transforms(w)[body_b],
                                                  BMF_PHYS_SPECULATIVE_DISTANCE + closing);
    }
}

// Builds the contact of pair (a, b) into *out from the previous one (or 0), its narrowphase
// manifold and emits its events. Returns 0 when the pair makes no contact at all (joined bodies,
// two sensors).
static b32 phys_contact_update(bmf_phys_world* w, i32 a, i32 b, const bmf_phys_manifold* manifold, const phys_contact* previous, phys_contact* out) {
    b32 sensor_a = (phys_shape_flags(w)[a] & SHAPE_SENSOR) != 0, sensor_b = (phys_shape_flags(w)[b] & SHAPE_SENSOR) != 0;
    i32 body_a = phys_shape_bodies(w)[a], body_b = phys_shape_bodies(w)[b];
    if ((sensor_a && sensor_b) || phys_joint_excludes(w, body_a, body_b)) {
        if (previous) phys_emit_end(w, previous);
        return 0;
    }
    bmf_memset(out, 0, sizeof *out);
    out->shape_a = a;
    out->shape_b = b;
    out->manifold = *manifold;
    b32 sensor = sensor_a || sensor_b;
    b32 touching = 0;
    for (i32 i = 0; i < out->manifold.point_count; i++) touching |= out->manifold.points[i].separation < BMF_PHYS_SPECULATIVE_DISTANCE;
    if (sensor) {
        touching = 0;
        for (i32 i = 0; i < out->manifold.point_count; i++) touching |= out->manifold.points[i].separation < 0.0f;
        out->flags |= PHYS_CONTACT_SENSOR;
    }
    if (touching) out->flags |= PHYS_CONTACT_TOUCHING;
    const phys_material* ma = &phys_materials(w)[a];
    const phys_material* mb = &phys_materials(w)[b];
    out->friction = bmf_sqrtf(ma->friction * mb->friction);
    out->restitution = bmf_fmaxf(ma->restitution, mb->restitution);
    // Warm start: impulses follow feature ids.
    if (previous && !sensor) {
        for (i32 i = 0; i < out->manifold.point_count; i++) {
            bmf_phys_manifold_point* p = &out->manifold.points[i];
            for (i32 k = 0; k < previous->manifold.point_count; k++) {
                if (previous->manifold.points[k].id != p->id) continue;
                p->normal_impulse = previous->manifold.points[k].normal_impulse;
                p->tangent_impulse = previous->manifold.points[k].tangent_impulse;
                break;
            }
        }
    }
    b32 was_touching = previous && (previous->flags & PHYS_CONTACT_TOUCHING);
    if (touching && !was_touching) {
        if (sensor) phys_emit(w, BMF_PHYS_EVENT_SENSOR_BEGIN, sensor_a ? a : b, sensor_a ? b : a, 0, 0.0f);
        else {
            phys_emit(w, BMF_PHYS_EVENT_BEGIN_TOUCH, a, b, &out->manifold, 0.0f);
            f32 approach = phys_approach_speed(w, out);
            if (approach >= w->hit_speed) phys_emit(w, BMF_PHYS_EVENT_HIT, a, b, &out->manifold, approach);
        }
    } else if (!touching && was_touching) {
        phys_emit_end(w, previous);
    }
    return 1;
}

void phys_update_contacts(bmf_phys_world* w, f32 dt, bmf_arena* arena) {
    w->event_count = 0;
    bmf_zone_begin(BMF_ZONE_PHYS_BROADPHASE);
    phys_broad_result broad = phys_broadphase(w, dt, arena);
    bmf_zone_end(BMF_ZONE_PHYS_BROADPHASE);
    if (w->max_contacts == 0) {
        w->contacts_dropped += broad.pair_count;
        return;
    }
    // No shape on an active body (a world at rest, 1B-10): no pairs, and every contact is between
    // two inactive bodies, so the merge below would keep the whole table as it is, without events.
    if (broad.active_count == 0) return;
    bmf_zone_begin(BMF_ZONE_PHYS_NARROWPHASE);   // manifolds and the merge into the contact table
    bmf_phys_manifold* manifolds = (bmf_phys_manifold*)bmf_arena_push(arena, (i64)(broad.pair_count > 0 ? broad.pair_count : 1) * (i64)sizeof(bmf_phys_manifold));
    phys_narrow_job narrow = { w, broad.pairs, dt, manifolds };
    if (broad.pair_count >= phys_narrow_parallel_min) bmf_job_parallel_for(broad.pair_count, PHYS_NARROW_CHUNK, phys_narrow_range, &narrow);
    else phys_narrow_range(&narrow, 0, broad.pair_count);   // too little work to wake workers for
    // The merge, in place (key order: the same decisions, events and counts as building a new
    // table). Pass 1 walks the table and the pairs together: kept and updated contacts are
    // compacted to the front of the table (the write index never passes the read index, so
    // nothing unread is overwritten), new contacts go to `fresh`. Pass 2 merges `fresh` in from
    // the back. Contacts that stay where they are (a sleeping pile) are not copied.
    phys_contact* table = phys_contacts(w);
    i32 old_count = w->contact_count;
    phys_contact* fresh = (phys_contact*)bmf_arena_push(arena, (i64)(broad.pair_count > 0 ? broad.pair_count : 1) * (i64)sizeof(phys_contact));
    i32 kept = 0, fresh_count = 0;   // kept + fresh_count = the contacts so far (at most max_contacts)
    i32 i = 0, j = 0;
    while (i < old_count || j < broad.pair_count) {
        u64 old_key = i < old_count ? phys_contact_key(&table[i]) : ~(u64)0;
        u64 new_key = j < broad.pair_count ? broad.pairs[j] : ~(u64)0;
        if (old_key < new_key) {   // not paired this step
            // Two inactive bodies (asleep or static, 1B-10) are not paired by the broadphase: their
            // contact is kept as it was (manifold and impulses for the wake, no events).
            if (!phys_body_active(w, phys_shape_bodies(w)[table[i].shape_a]) && !phys_body_active(w, phys_shape_bodies(w)[table[i].shape_b]) &&
                kept + fresh_count < w->max_contacts) {
                if (kept != i) table[kept] = table[i];
                kept++;
            } else {
                phys_emit_end(w, &table[i]);
            }
            i++;
            continue;
        }
        const phys_contact* previous = old_key == new_key ? &table[i] : 0;
        i32 a = (i32)(new_key >> 32), b = (i32)(new_key & 0xFFFFFFFFu);
        if (kept + fresh_count < w->max_contacts) {
            if (previous) {
                phys_contact updated;   // built aside: table[kept] may be the previous contact itself
                if (phys_contact_update(w, a, b, &manifolds[j], previous, &updated)) table[kept++] = updated;
            } else if (phys_contact_update(w, a, b, &manifolds[j], 0, &fresh[fresh_count])) {
                fresh_count++;
            }
        } else {
            w->contacts_dropped++;
            if (previous) phys_emit_end(w, previous);
        }
        if (previous) i++;
        j++;
    }
    // Pass 2: both runs are sorted and their keys distinct (fresh pairs were not in the table).
    i32 t = kept - 1, f = fresh_count - 1;
    for (i32 o = kept + fresh_count - 1; f >= 0; o--) {
        if (t >= 0 && phys_contact_key(&table[t]) > phys_contact_key(&fresh[f])) table[o] = table[t--];
        else table[o] = fresh[f--];
    }
    w->contact_count = kept + fresh_count;
    bmf_zone_end(BMF_ZONE_PHYS_NARROWPHASE);
}

void phys_remove_shape_contacts(bmf_phys_world* w, i32 shape) {
    phys_contact* contacts = phys_contacts(w);
    i32 kept = 0;
    for (i32 i = 0; i < w->contact_count; i++) {
        if (contacts[i].shape_a == shape || contacts[i].shape_b == shape) {
            phys_emit_end(w, &contacts[i]);
            phys_wake(w, phys_shape_bodies(w)[contacts[i].shape_a]);   // what rested on it falls
            phys_wake(w, phys_shape_bodies(w)[contacts[i].shape_b]);
            continue;
        }
        contacts[kept++] = contacts[i];
    }
    w->contact_count = kept;
}

// ---------------------------------------------------------------- public queries
i32 bmf_phys_event_count(const bmf_phys_world* world) {
    phys_check(world);
    return world->event_count;
}

bmf_phys_event bmf_phys_event_at(const bmf_phys_world* world, i32 i) {
    phys_check(world);
    BMF_ASSERT(i >= 0 && i < world->event_count && "bmf_phys_event_at: i out of range");
    return phys_events(world)[i];
}

i32 bmf_phys_contact_count(const bmf_phys_world* world) {
    phys_check(world);
    i32 touching = 0;
    for (i32 i = 0; i < world->contact_count; i++)
        touching += (phys_contacts(world)[i].flags & (PHYS_CONTACT_TOUCHING | PHYS_CONTACT_SENSOR)) == PHYS_CONTACT_TOUCHING;
    return touching;
}
