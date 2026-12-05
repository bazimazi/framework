// phys_island.c: islands and sleeping (task 1B-10, D-40). Contracts in physics2d.h
// (phys_islands_*) and bmf.h (sleeping).
//
// Islands are rebuilt every step (derived data on the scratch arena): union-find over the dynamic
// bodies, joining the two bodies of every touching non-sensor contact in contact-table order and
// of every joint in dense order (static and kinematic bodies join nothing, so a floor does not
// merge everything on it). The union keeps the smaller slot as the root and finds halve paths:
// the result depends only on the state. Per step:
//   wake   (before solving)  an island with an awake body, or one touching a moving kinematic
//                            body, is all awake;
//   sleep  (after solving)   each awake dynamic body's timer grows while it moves slower than
//                            PHYS_SLEEP_LINEAR (m/s) and PHYS_SLEEP_ANGULAR (rad/s), else
//                            restarts; an island whose smallest timer reached time_to_sleep
//                            sleeps (velocities zeroed).
// Sleeping bodies keep their contacts (phys_update_contacts does not pair two inactive bodies),
// so waking finds the warm-start impulses where they were.
// bmf-lint: sim

enum { PHYS_ISLAND_NONE = -1 };
static const f32 PHYS_SLEEP_LINEAR = 0.05f;      // m/s
static const f32 PHYS_SLEEP_ANGULAR = 0.0349f;   // rad/s (2 degrees per second)

static inline i32 phys_island_find(i32* parent, i32 b) {
    while (parent[b] != b) {
        parent[b] = parent[parent[b]];
        b = parent[b];
    }
    return b;
}

static inline void phys_island_union(i32* parent, i32 a, i32 b) {
    a = phys_island_find(parent, a);
    b = phys_island_find(parent, b);
    if (a == b) return;
    if (a < b) parent[b] = a;
    else parent[a] = b;
}

static inline b32 phys_island_dynamic(const bmf_phys_world* w, i32 b) { return (phys_body_flags(w)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC; }

i32* phys_islands_build(const bmf_phys_world* w, bmf_arena* arena) {
    i32* parent = (i32*)bmf_arena_push(arena, (i64)w->max_bodies * (i64)sizeof(i32));
    const bmf_pool_slot* slots = phys_body_slots(w);
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(slots, i);
        parent[b] = phys_island_dynamic(w, b) ? b : PHYS_ISLAND_NONE;
    }
    for (i32 k = 0; k < w->contact_count; k++) {
        const phys_contact* c = &phys_contacts(w)[k];
        if ((c->flags & (PHYS_CONTACT_TOUCHING | PHYS_CONTACT_SENSOR)) != PHYS_CONTACT_TOUCHING) continue;
        i32 a = phys_shape_bodies(w)[c->shape_a], b = phys_shape_bodies(w)[c->shape_b];
        if (parent[a] != PHYS_ISLAND_NONE && parent[b] != PHYS_ISLAND_NONE) phys_island_union(parent, a, b);
    }
    if (w->max_joints > 0) {
        for (i32 i = 0; i < w->joints.live_count; i++) {
            const bmf_phys_joint_desc* d = &phys_joint_descs(w)[bmf_pool_dense_slot(phys_joint_slots(w), i)];
            if (!d->body_a) continue;
            i32 a = bmf_pool_index(&w->bodies, slots, d->body_a), b = bmf_pool_index(&w->bodies, slots, d->body_b);
            if (parent[a] != PHYS_ISLAND_NONE && parent[b] != PHYS_ISLAND_NONE) phys_island_union(parent, a, b);
        }
    }
    return parent;
}

void phys_islands_wake(bmf_phys_world* w, i32* parent, bmf_arena* arena) {
    u8* island_awake = (u8*)bmf_arena_push(arena, (i64)w->max_bodies);
    const bmf_pool_slot* slots = phys_body_slots(w);
    b32 any_asleep = 0;
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(slots, i);
        island_awake[b] = 0;
        any_asleep |= phys_island_dynamic(w, b) && (phys_body_flags(w)[b] & BODY_ASLEEP);
    }
    if (!any_asleep) return;
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(slots, i);
        if (phys_island_dynamic(w, b) && !(phys_body_flags(w)[b] & BODY_ASLEEP)) island_awake[phys_island_find(parent, b)] = 1;
    }
    // Touching a moving kinematic body wakes too (it pushes).
    for (i32 k = 0; k < w->contact_count; k++) {
        const phys_contact* c = &phys_contacts(w)[k];
        if ((c->flags & (PHYS_CONTACT_TOUCHING | PHYS_CONTACT_SENSOR)) != PHYS_CONTACT_TOUCHING) continue;
        i32 a = phys_shape_bodies(w)[c->shape_a], b = phys_shape_bodies(w)[c->shape_b];
        b32 a_pushes = (phys_body_flags(w)[a] & BODY_TYPE_MASK) == BMF_PHYS_BODY_KINEMATIC && phys_body_active(w, a);
        b32 b_pushes = (phys_body_flags(w)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_KINEMATIC && phys_body_active(w, b);
        if (a_pushes && parent[b] != PHYS_ISLAND_NONE) island_awake[phys_island_find(parent, b)] = 1;
        if (b_pushes && parent[a] != PHYS_ISLAND_NONE) island_awake[phys_island_find(parent, a)] = 1;
    }
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(slots, i);
        if (phys_island_dynamic(w, b) && (phys_body_flags(w)[b] & BODY_ASLEEP) && island_awake[phys_island_find(parent, b)]) phys_wake(w, b);
    }
}

void phys_islands_sleep(bmf_phys_world* w, i32* parent, const i32* moving, i32 moving_count, f32 dt, bmf_arena* arena) {
    if (w->time_to_sleep <= 0.0f) return;
    // After the wake an island is all awake or all asleep, so the awake bodies (the dynamic ones of
    // `moving`) and their roots are all this needs.
    f32* island_time = (f32*)bmf_arena_push(arena, (i64)w->max_bodies * (i64)sizeof(f32));
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        if (phys_island_dynamic(w, b)) island_time[phys_island_find(parent, b)] = BMF_F32_MAX;
    }
    b32 any = 0;
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        if (!phys_island_dynamic(w, b)) continue;
        bmf_v2 v = phys_velocities(w)[b];
        f32 omega = phys_angular_velocities(w)[b];
        f32* timer = &phys_params(w)[b].sleep_time;
        if (bmf_v2_dot(v, v) > PHYS_SLEEP_LINEAR * PHYS_SLEEP_LINEAR || omega * omega > PHYS_SLEEP_ANGULAR * PHYS_SLEEP_ANGULAR) *timer = 0.0f;
        else *timer += dt;
        i32 root = phys_island_find(parent, b);
        island_time[root] = bmf_fminf(island_time[root], *timer);
        any |= *timer >= w->time_to_sleep;
    }
    if (!any) return;
    for (i32 i = 0; i < moving_count; i++) {
        i32 b = moving[i];
        if (!phys_island_dynamic(w, b)) continue;
        if (island_time[phys_island_find(parent, b)] < w->time_to_sleep) continue;
        phys_body_flags(w)[b] |= BODY_ASLEEP;
        phys_velocities(w)[b] = bmf_v2_make(0.0f, 0.0f);
        phys_angular_velocities(w)[b] = 0.0f;
    }
}
