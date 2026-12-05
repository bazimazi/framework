// phys_world.c: world storage and the body, shape and joint API (task 1B-03, D-30). Contracts
// in bmf.h (Physics 2D); layout notes in README.md.
//
// Storage: BMF_PHYS_DECL gives the header plus one byte array; bmf_phys_init carves it into
// struct-of-arrays, each 64-byte aligned, and records each array's byte offset from the header
// in world->offsets. Everything is found from the header, so the world works at any address.
// Bodies, shapes, joints and contacts are bmf_pool slots; their data lives at the slot index in
// the arrays of their kind.
// bmf_phys_step integrates only (the broadphase, contacts and the solver arrive in 1B-04..1B-06).
// bmf-lint: sim

enum { PHYS_MAGIC = 0x50485953u };   // "PHYS"

enum { PHYS_KIND_BODY = 0, PHYS_KIND_SHAPE = 1, PHYS_KIND_JOINT = 2, PHYS_KIND_CONTACT = 3 };

enum { BODY_TYPE_MASK = 3u, BODY_BULLET = 1u << 4, BODY_FIXED_ROTATION = 1u << 5, BODY_MASS_OVERRIDE = 1u << 6, BODY_ASLEEP = 1u << 7 };
enum { SHAPE_SENSOR = 1u << 0 };

typedef struct phys_mass { f32 mass, inv_mass, inertia, inv_inertia; } phys_mass;
typedef struct phys_body_params { f32 gravity_scale, linear_damping, angular_damping, sleep_time; } phys_body_params;
typedef struct phys_material { f32 density, friction, restitution, rolling_resistance; } phys_material;
// Per joint, persistent (warm start): the relative angle at creation and the accumulated impulses.
typedef struct phys_joint_state {
    f32 reference_angle;      // angle of body_b relative to body_a at creation (revolute, weld)
    bmf_v2 linear_impulse;    // point constraint (revolute, weld, mouse)
    f32 impulse;              // distance: axial (rod or spring); revolute: spring; weld: angular; mouse: spin damping
    f32 motor_impulse, lower_impulse, upper_impulse;
    f32 unused;
} phys_joint_state;
// A persistent contact (1B-05): two shape slots (shape_a < shape_b), flags, mixed material and the
// manifold whose impulses carry over (warm start). The table is sorted by (shape_a, shape_b).
enum { PHYS_CONTACT_TOUCHING = 1u << 0, PHYS_CONTACT_SENSOR = 1u << 1 };
typedef struct phys_contact {
    i32 shape_a, shape_b;
    u32 flags;
    f32 friction, restitution;
    bmf_phys_manifold manifold;
} phys_contact;


// The storage arrays, in carving order: kind and element size.
static const struct { i32 kind; i32 size; } PHYS_ARRAYS[PHYS_ARRAY_COUNT] = {
    [PHYS_BODY_SLOTS] = { PHYS_KIND_BODY, (i32)sizeof(bmf_pool_slot) },
    [PHYS_BODY_TRANSFORM] = { PHYS_KIND_BODY, (i32)sizeof(bmf_phys_transform) },
    [PHYS_BODY_CENTER] = { PHYS_KIND_BODY, (i32)sizeof(bmf_v2) },
    [PHYS_BODY_LOCAL_CENTER] = { PHYS_KIND_BODY, (i32)sizeof(bmf_v2) },
    [PHYS_BODY_VELOCITY] = { PHYS_KIND_BODY, (i32)sizeof(bmf_v2) },
    [PHYS_BODY_ANGULAR_VELOCITY] = { PHYS_KIND_BODY, (i32)sizeof(f32) },
    [PHYS_BODY_FORCE] = { PHYS_KIND_BODY, (i32)sizeof(bmf_v2) },
    [PHYS_BODY_TORQUE] = { PHYS_KIND_BODY, (i32)sizeof(f32) },
    [PHYS_BODY_MASS] = { PHYS_KIND_BODY, (i32)sizeof(phys_mass) },
    [PHYS_BODY_PARAMS] = { PHYS_KIND_BODY, (i32)sizeof(phys_body_params) },
    [PHYS_BODY_FLAGS] = { PHYS_KIND_BODY, (i32)sizeof(u32) },
    [PHYS_BODY_USER] = { PHYS_KIND_BODY, (i32)sizeof(u32) },
    [PHYS_BODY_FIRST_SHAPE] = { PHYS_KIND_BODY, (i32)sizeof(i32) },
    [PHYS_BODY_SHAPE_COUNT] = { PHYS_KIND_BODY, (i32)sizeof(i32) },
    [PHYS_SHAPE_SLOTS] = { PHYS_KIND_SHAPE, (i32)sizeof(bmf_pool_slot) },
    [PHYS_SHAPE_GEOMETRY] = { PHYS_KIND_SHAPE, (i32)sizeof(bmf_phys_geometry) },
    [PHYS_SHAPE_BODY] = { PHYS_KIND_SHAPE, (i32)sizeof(i32) },
    [PHYS_SHAPE_NEXT] = { PHYS_KIND_SHAPE, (i32)sizeof(i32) },
    [PHYS_SHAPE_MATERIAL] = { PHYS_KIND_SHAPE, (i32)sizeof(phys_material) },
    [PHYS_SHAPE_FILTER] = { PHYS_KIND_SHAPE, (i32)sizeof(bmf_phys_filter) },
    [PHYS_SHAPE_FLAGS] = { PHYS_KIND_SHAPE, (i32)sizeof(u32) },
    [PHYS_SHAPE_USER] = { PHYS_KIND_SHAPE, (i32)sizeof(u32) },
    [PHYS_SHAPE_AABB] = { PHYS_KIND_SHAPE, (i32)sizeof(bmf_aabb) },
    [PHYS_JOINT_SLOTS] = { PHYS_KIND_JOINT, (i32)sizeof(bmf_pool_slot) },
    [PHYS_JOINT_DESC] = { PHYS_KIND_JOINT, (i32)sizeof(bmf_phys_joint_desc) },
    [PHYS_JOINT_STATE] = { PHYS_KIND_JOINT, (i32)sizeof(phys_joint_state) },
    [PHYS_CONTACT_DATA] = { PHYS_KIND_CONTACT, (i32)sizeof(phys_contact) },
    [PHYS_EVENT_DATA] = { PHYS_KIND_CONTACT, 2 * (i32)sizeof(bmf_phys_event) },   // events: 2 x max_contacts
};

// Per-kind element bytes must fit the public budgets that size BMF_PHYS_DECL's storage.
BMF_STATIC_ASSERT(sizeof(bmf_pool_slot) + sizeof(bmf_phys_transform) + 4 * sizeof(bmf_v2) + 2 * sizeof(f32) + sizeof(phys_mass) +
                  sizeof(phys_body_params) + 4 * 4 <= BMF_PHYS_BODY_BYTES, "body storage budget");
BMF_STATIC_ASSERT(sizeof(bmf_pool_slot) + sizeof(bmf_phys_geometry) + 2 * 4 + sizeof(phys_material) + sizeof(bmf_phys_filter) + 2 * 4 +
                  sizeof(bmf_aabb) <= BMF_PHYS_SHAPE_BYTES, "shape storage budget");
BMF_STATIC_ASSERT(sizeof(bmf_pool_slot) + sizeof(bmf_phys_joint_desc) + sizeof(phys_joint_state) <= BMF_PHYS_JOINT_BYTES, "joint storage budget");
BMF_STATIC_ASSERT(sizeof(phys_contact) + 2 * sizeof(bmf_phys_event) <= BMF_PHYS_CONTACT_BYTES, "contact storage budget");
BMF_STATIC_ASSERT(PHYS_ARRAY_COUNT <= BMF_PHYS_ARRAY_MAX && PHYS_ARRAY_COUNT * 63 <= BMF_PHYS_STORAGE_SLACK, "array table");
BMF_STATIC_ASSERT(sizeof(bmf_phys_world) % 64 == 0, "the header keeps the storage 64-byte aligned");

i64 phys_decl_size(i32 max_bodies, i32 max_shapes, i32 max_joints, i32 max_contacts) {
    i64 storage = (i64)max_bodies * BMF_PHYS_BODY_BYTES + (i64)max_shapes * BMF_PHYS_SHAPE_BYTES +
                  (i64)max_joints * BMF_PHYS_JOINT_BYTES + (i64)max_contacts * BMF_PHYS_CONTACT_BYTES + BMF_PHYS_STORAGE_SLACK;
    return ((i64)sizeof(bmf_phys_world) + storage + 63) & ~(i64)63;
}

static inline void* phys_array(const bmf_phys_world* w, i32 array) { return (u8*)w + w->offsets[array]; }
static inline bmf_pool_slot* phys_body_slots(const bmf_phys_world* w) { return (bmf_pool_slot*)phys_array(w, PHYS_BODY_SLOTS); }
static inline bmf_pool_slot* phys_shape_slots(const bmf_phys_world* w) { return (bmf_pool_slot*)phys_array(w, PHYS_SHAPE_SLOTS); }
static inline bmf_pool_slot* phys_joint_slots(const bmf_phys_world* w) { return (bmf_pool_slot*)phys_array(w, PHYS_JOINT_SLOTS); }
static inline bmf_phys_transform* phys_transforms(const bmf_phys_world* w) { return (bmf_phys_transform*)phys_array(w, PHYS_BODY_TRANSFORM); }
static inline bmf_v2* phys_centers(const bmf_phys_world* w) { return (bmf_v2*)phys_array(w, PHYS_BODY_CENTER); }
static inline bmf_v2* phys_local_centers(const bmf_phys_world* w) { return (bmf_v2*)phys_array(w, PHYS_BODY_LOCAL_CENTER); }
static inline bmf_v2* phys_velocities(const bmf_phys_world* w) { return (bmf_v2*)phys_array(w, PHYS_BODY_VELOCITY); }
static inline f32* phys_angular_velocities(const bmf_phys_world* w) { return (f32*)phys_array(w, PHYS_BODY_ANGULAR_VELOCITY); }
static inline bmf_v2* phys_forces(const bmf_phys_world* w) { return (bmf_v2*)phys_array(w, PHYS_BODY_FORCE); }
static inline f32* phys_torques(const bmf_phys_world* w) { return (f32*)phys_array(w, PHYS_BODY_TORQUE); }
static inline phys_mass* phys_masses(const bmf_phys_world* w) { return (phys_mass*)phys_array(w, PHYS_BODY_MASS); }
static inline phys_body_params* phys_params(const bmf_phys_world* w) { return (phys_body_params*)phys_array(w, PHYS_BODY_PARAMS); }
static inline u32* phys_body_flags(const bmf_phys_world* w) { return (u32*)phys_array(w, PHYS_BODY_FLAGS); }
static inline u32* phys_body_users(const bmf_phys_world* w) { return (u32*)phys_array(w, PHYS_BODY_USER); }
static inline i32* phys_first_shapes(const bmf_phys_world* w) { return (i32*)phys_array(w, PHYS_BODY_FIRST_SHAPE); }
static inline i32* phys_shape_counts(const bmf_phys_world* w) { return (i32*)phys_array(w, PHYS_BODY_SHAPE_COUNT); }
static inline bmf_phys_geometry* phys_geometries(const bmf_phys_world* w) { return (bmf_phys_geometry*)phys_array(w, PHYS_SHAPE_GEOMETRY); }
static inline i32* phys_shape_bodies(const bmf_phys_world* w) { return (i32*)phys_array(w, PHYS_SHAPE_BODY); }
static inline i32* phys_shape_next(const bmf_phys_world* w) { return (i32*)phys_array(w, PHYS_SHAPE_NEXT); }
static inline phys_material* phys_materials(const bmf_phys_world* w) { return (phys_material*)phys_array(w, PHYS_SHAPE_MATERIAL); }
static inline bmf_phys_filter* phys_filters(const bmf_phys_world* w) { return (bmf_phys_filter*)phys_array(w, PHYS_SHAPE_FILTER); }
static inline u32* phys_shape_flags(const bmf_phys_world* w) { return (u32*)phys_array(w, PHYS_SHAPE_FLAGS); }
static inline u32* phys_shape_users(const bmf_phys_world* w) { return (u32*)phys_array(w, PHYS_SHAPE_USER); }
static inline bmf_aabb* phys_aabbs(const bmf_phys_world* w) { return (bmf_aabb*)phys_array(w, PHYS_SHAPE_AABB); }
static inline bmf_phys_joint_desc* phys_joint_descs(const bmf_phys_world* w) { return (bmf_phys_joint_desc*)phys_array(w, PHYS_JOINT_DESC); }
static inline phys_joint_state* phys_joint_states(const bmf_phys_world* w) { return (phys_joint_state*)phys_array(w, PHYS_JOINT_STATE); }
static inline phys_contact* phys_contacts(const bmf_phys_world* w) { return (phys_contact*)phys_array(w, PHYS_CONTACT_DATA); }
static inline bmf_phys_event* phys_events(const bmf_phys_world* w) { return (bmf_phys_event*)phys_array(w, PHYS_EVENT_DATA); }

static inline void phys_check(const bmf_phys_world* w) {
    BMF_ASSERT(w && w->magic == PHYS_MAGIC && "physics: the world is not initialized (bmf_phys_init)");
    (void)w;
}
static inline i32 phys_body_slot(const bmf_phys_world* w, bmf_handle body) {
    phys_check(w);
    BMF_ASSERT(bmf_pool_valid(&w->bodies, phys_body_slots(w), body) && "physics: not a live body handle");
    return bmf_pool_index(&w->bodies, phys_body_slots(w), body);
}

// Sleeping (1B-10). A body is active when it is simulated this step: an awake dynamic body or a
// kinematic body that moves. Pairs of inactive bodies keep their contacts as they were.
static inline b32 phys_body_active(const bmf_phys_world* w, i32 b) {
    u32 flags = phys_body_flags(w)[b];
    u32 type = flags & BODY_TYPE_MASK;
    if (type == BMF_PHYS_BODY_DYNAMIC) return !(flags & BODY_ASLEEP);
    if (type == BMF_PHYS_BODY_KINEMATIC) {
        bmf_v2 v = phys_velocities(w)[b];
        return v.x != 0.0f || v.y != 0.0f || phys_angular_velocities(w)[b] != 0.0f;
    }
    return 0;
}

// Wakes a dynamic body (its sleep timer restarts); others are unaffected.
static inline void phys_wake(bmf_phys_world* w, i32 b) {
    if ((phys_body_flags(w)[b] & BODY_TYPE_MASK) != BMF_PHYS_BODY_DYNAMIC) return;
    phys_body_flags(w)[b] &= ~(u32)BODY_ASLEEP;
    phys_params(w)[b].sleep_time = 0.0f;
}

// Wakes every body with a contact with body b (its kept contacts are no longer valid). O(contacts).
static void phys_wake_touching(bmf_phys_world* w, i32 b) {
    for (i32 k = 0; k < w->contact_count; k++) {
        const phys_contact* c = &phys_contacts(w)[k];
        i32 body_a = phys_shape_bodies(w)[c->shape_a], body_b = phys_shape_bodies(w)[c->shape_b];
        if (body_a == b) phys_wake(w, body_b);
        if (body_b == b) phys_wake(w, body_a);
    }
}
static inline i32 phys_shape_slot(const bmf_phys_world* w, bmf_handle shape) {
    phys_check(w);
    BMF_ASSERT(bmf_pool_valid(&w->shapes, phys_shape_slots(w), shape) && "physics: not a live shape handle");
    return bmf_pool_index(&w->shapes, phys_shape_slots(w), shape);
}
static inline i32 phys_joint_slot(const bmf_phys_world* w, bmf_handle joint) {
    phys_check(w);
    BMF_ASSERT(w->max_joints > 0 && bmf_pool_valid(&w->joints, phys_joint_slots(w), joint) && "physics: not a live joint handle");
    return bmf_pool_index(&w->joints, phys_joint_slots(w), joint);
}
static inline b32 phys_finite(f32 x) { return x == x && x - x == 0.0f; }
static inline b32 phys_finite_v2(bmf_v2 v) { return phys_finite(v.x) && phys_finite(v.y); }

// ---------------------------------------------------------------- world
void bmf_phys_init(bmf_phys_world* world, i64 decl_size, const bmf_phys_world_desc* desc) {
    BMF_ASSERT(world && desc && "bmf_phys_init: world and desc are required");
    BMF_ASSERT(((u64)world & 63) == 0 && "bmf_phys_init: the world must be 64-byte aligned (declare it with BMF_PHYS_DECL)");
    BMF_ASSERT(desc->max_bodies >= 1 && desc->max_shapes >= 1 && desc->max_joints >= 0 && desc->max_contacts >= 0 &&
               desc->max_bodies <= BMF_POOL_MAX_CAPACITY && desc->max_shapes <= BMF_POOL_MAX_CAPACITY &&
               desc->max_joints <= BMF_POOL_MAX_CAPACITY && desc->max_contacts <= BMF_POOL_MAX_CAPACITY &&
               "bmf_phys_init: capacities out of range (bodies and shapes >= 1)");
    BMF_ASSERT(decl_size == phys_decl_size(desc->max_bodies, desc->max_shapes, desc->max_joints, desc->max_contacts) &&
               "bmf_phys_init: decl_size does not match the desc capacities (pass sizeof the BMF_PHYS_DECL field and its capacities)");
    BMF_ASSERT(phys_finite_v2(desc->gravity) && desc->substeps >= 1 && desc->substeps <= 16 && "bmf_phys_init: gravity finite, substeps 1..16");
    BMF_ASSERT(desc->cell_size >= 0.0f && phys_finite(desc->cell_size) && "bmf_phys_init: cell_size >= 0 (0 = automatic)");
    BMF_ASSERT(desc->hit_speed >= 0.0f && phys_finite(desc->hit_speed) && "bmf_phys_init: hit_speed >= 0");
    BMF_ASSERT(desc->contact_hertz > 0.0f && desc->contact_damping_ratio >= 0.0f && desc->contact_push_speed >= 0.0f &&
               desc->restitution_threshold >= 0.0f && desc->joint_hertz > 0.0f && desc->joint_damping_ratio >= 0.0f &&
               phys_finite(desc->contact_hertz) && phys_finite(desc->contact_damping_ratio) && phys_finite(desc->contact_push_speed) &&
               phys_finite(desc->restitution_threshold) && phys_finite(desc->joint_hertz) && phys_finite(desc->joint_damping_ratio) &&
               "bmf_phys_init: solver parameters finite, hertz > 0, the rest >= 0 (start from bmf_phys_world_desc_default)");
    BMF_ASSERT(desc->time_to_sleep >= 0.0f && phys_finite(desc->time_to_sleep) && "bmf_phys_init: time_to_sleep >= 0 (0 = never sleep)");
    bmf_memset(world, 0, decl_size);
    world->magic = PHYS_MAGIC;
    world->max_bodies = desc->max_bodies;
    world->max_shapes = desc->max_shapes;
    world->max_joints = desc->max_joints;
    world->max_contacts = desc->max_contacts;
    world->storage_size = decl_size - (i64)sizeof(bmf_phys_world);
    world->gravity = desc->gravity;
    world->substeps = desc->substeps;
    world->cell_size = desc->cell_size;
    world->hit_speed = desc->hit_speed;
    world->contact_hertz = desc->contact_hertz;
    world->contact_damping_ratio = desc->contact_damping_ratio;
    world->contact_push_speed = desc->contact_push_speed;
    world->restitution_threshold = desc->restitution_threshold;
    world->joint_hertz = desc->joint_hertz;
    world->joint_damping_ratio = desc->joint_damping_ratio;
    world->time_to_sleep = desc->time_to_sleep;
    i32 capacity_of[4] = { desc->max_bodies, desc->max_shapes, desc->max_joints, desc->max_contacts };
    i64 offset = (i64)sizeof(bmf_phys_world);
    for (i32 a = 0; a < PHYS_ARRAY_COUNT; a++) {
        offset = (offset + 63) & ~(i64)63;
        world->offsets[a] = (i32)offset;
        offset += (i64)capacity_of[PHYS_ARRAYS[a].kind] * PHYS_ARRAYS[a].size;
    }
    BMF_ASSERT(offset <= decl_size && "bmf_phys_init: storage budget exceeded (internal)");
    bmf_pool_init(&world->bodies, phys_body_slots(world), desc->max_bodies);
    bmf_pool_init(&world->shapes, phys_shape_slots(world), desc->max_shapes);
    if (desc->max_joints > 0) bmf_pool_init(&world->joints, phys_joint_slots(world), desc->max_joints);
}

void bmf_phys_set_gravity(bmf_phys_world* world, bmf_v2 gravity) {
    phys_check(world);
    BMF_ASSERT(phys_finite_v2(gravity) && "bmf_phys_set_gravity: gravity must be finite");
    if (gravity.x != world->gravity.x || gravity.y != world->gravity.y)
        for (i32 i = 0; i < world->bodies.live_count; i++) phys_wake(world, bmf_pool_dense_slot(phys_body_slots(world), i));
    world->gravity = gravity;
}

bmf_v2 bmf_phys_gravity(const bmf_phys_world* world) {
    phys_check(world);
    return world->gravity;
}

// World AABBs of every shape of the body at its current transform.
static void phys_update_aabbs(bmf_phys_world* w, i32 body) {
    bmf_phys_transform t = phys_transforms(w)[body];
    for (i32 s = phys_first_shapes(w)[body]; s >= 0; s = phys_shape_next(w)[s]) phys_aabbs(w)[s] = bmf_phys_geometry_aabb(&phys_geometries(w)[s], t);
}

// Mass, inertia and center of mass from the shapes (or the override); keeps the velocity of the
// body's material points when the center moves (v += w x (new - old)).
static void phys_update_mass(bmf_phys_world* w, i32 body) {
    u32 flags = phys_body_flags(w)[body];
    phys_mass* m = &phys_masses(w)[body];
    bmf_v2 old_center = phys_centers(w)[body];
    if ((flags & BODY_TYPE_MASK) != BMF_PHYS_BODY_DYNAMIC) {
        m->mass = m->inv_mass = m->inertia = m->inv_inertia = 0.0f;
        phys_local_centers(w)[body] = bmf_v2_make(0.0f, 0.0f);
    } else if (!(flags & BODY_MASS_OVERRIDE)) {
        f32 mass = 0.0f, inertia_origin = 0.0f;
        bmf_v2 moment = { 0.0f, 0.0f };
        for (i32 s = phys_first_shapes(w)[body]; s >= 0; s = phys_shape_next(w)[s]) {
            f32 density = phys_materials(w)[s].density;
            if (density == 0.0f) continue;
            bmf_phys_mass_data d = bmf_phys_geometry_mass(&phys_geometries(w)[s], density);
            mass += d.mass;
            moment = bmf_v2_add(moment, bmf_v2_scale(d.center, d.mass));
            inertia_origin += d.rotational_inertia + d.mass * bmf_v2_dot(d.center, d.center);   // about the body origin
        }
        if (mass > 0.0f) {
            bmf_v2 center = bmf_v2_scale(moment, 1.0f / mass);
            m->mass = mass;
            m->inertia = inertia_origin - mass * bmf_v2_dot(center, center);
            phys_local_centers(w)[body] = center;
        } else {
            m->mass = 1.0f;
            m->inertia = 1.0f;
            phys_local_centers(w)[body] = bmf_v2_make(0.0f, 0.0f);
        }
    }
    if ((flags & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC) {
        m->inv_mass = 1.0f / m->mass;
        if ((flags & BODY_FIXED_ROTATION) || m->inertia <= 0.0f) { m->inertia = 0.0f; m->inv_inertia = 0.0f; }
        else m->inv_inertia = 1.0f / m->inertia;
    }
    bmf_phys_transform t = phys_transforms(w)[body];
    bmf_v2 center = bmf_phys_transform_point(t, phys_local_centers(w)[body]);
    phys_centers(w)[body] = center;
    bmf_v2 shift = bmf_v2_sub(center, old_center);
    f32 omega = phys_angular_velocities(w)[body];
    phys_velocities(w)[body] = bmf_v2_add(phys_velocities(w)[body], bmf_v2_make(-omega * shift.y, omega * shift.x));
}

void bmf_phys_step(bmf_phys_world* world, f32 dt) {
    phys_check(world);
    BMF_ASSERT(dt > 0.0f && phys_finite(dt) && "bmf_phys_step: dt must be > 0");
    bmf_phys_world* w = world;
    // Contacts at the current positions, then the solver; derived data on a scratch arena. The
    // phys_* zones (task 2-06) time the parts for `profile`; they never touch the world.
    bmf_zone_begin(BMF_ZONE_PHYS_STEP);
    bmf_scratch scratch = bmf_scratch_begin(0);
    phys_update_contacts(w, dt, scratch.arena);
    phys_solve(w, dt, scratch.arena);
    bmf_scratch_end(scratch);
    w->step_count++;
    bmf_zone_end(BMF_ZONE_PHYS_STEP);
}

// ---------------------------------------------------------------- bodies
bmf_handle bmf_phys_body_create(bmf_phys_world* world, const bmf_phys_body_desc* desc) {
    phys_check(world);
    BMF_ASSERT(desc && (u32)desc->type <= BMF_PHYS_BODY_DYNAMIC && phys_finite_v2(desc->position) && phys_finite(desc->angle) &&
               phys_finite_v2(desc->velocity) && phys_finite(desc->angular_velocity) && phys_finite(desc->gravity_scale) &&
               desc->linear_damping >= 0.0f && desc->angular_damping >= 0.0f && phys_finite(desc->linear_damping) && phys_finite(desc->angular_damping) &&
               "bmf_phys_body_create: type 0..2, finite values, damping >= 0");
    bmf_handle h = bmf_pool_alloc(&world->bodies, phys_body_slots(world));
    if (!h) return 0;
    i32 b = bmf_pool_index(&world->bodies, phys_body_slots(world), h);
    phys_transforms(world)[b] = bmf_phys_transform_make(desc->position, desc->angle);
    phys_centers(world)[b] = desc->position;
    phys_local_centers(world)[b] = bmf_v2_make(0.0f, 0.0f);
    b32 moves = desc->type != BMF_PHYS_BODY_STATIC;
    phys_velocities(world)[b] = moves ? desc->velocity : bmf_v2_make(0.0f, 0.0f);
    phys_angular_velocities(world)[b] = moves ? desc->angular_velocity : 0.0f;
    phys_forces(world)[b] = bmf_v2_make(0.0f, 0.0f);
    phys_torques(world)[b] = 0.0f;
    phys_params(world)[b] = (phys_body_params){ desc->gravity_scale, desc->linear_damping, desc->angular_damping, 0.0f };
    phys_body_flags(world)[b] = (u32)desc->type | (desc->bullet ? BODY_BULLET : 0u) | (desc->fixed_rotation ? BODY_FIXED_ROTATION : 0u);
    phys_body_users(world)[b] = desc->user_data;
    phys_first_shapes(world)[b] = -1;
    phys_shape_counts(world)[b] = 0;
    phys_update_mass(world, b);
    return h;
}

// Frees one shape: ends its contacts and unlinks it from its body (no mass update).
static void phys_shape_free(bmf_phys_world* w, i32 shape) {
    phys_remove_shape_contacts(w, shape);
    i32 body = phys_shape_bodies(w)[shape];
    i32* link = &phys_first_shapes(w)[body];
    while (*link != shape) link = &phys_shape_next(w)[*link];
    *link = phys_shape_next(w)[shape];
    phys_shape_counts(w)[body]--;
    bmf_pool_free(&w->shapes, phys_shape_slots(w), bmf_pool_handle_of(phys_shape_slots(w), shape));
}

void bmf_phys_body_destroy(bmf_phys_world* world, bmf_handle body) {
    i32 b = phys_body_slot(world, body);
    while (phys_first_shapes(world)[b] >= 0) phys_shape_free(world, phys_first_shapes(world)[b]);
    if (world->max_joints > 0) {
        const bmf_pool_slot* slots = phys_joint_slots(world);
        for (i32 i = world->joints.live_count - 1; i >= 0; i--) {   // backwards: a free moves the last one into the hole
            i32 j = bmf_pool_dense_slot(slots, i);
            const bmf_phys_joint_desc* d = &phys_joint_descs(world)[j];
            if (d->body_a == body || d->body_b == body) bmf_pool_free(&world->joints, phys_joint_slots(world), bmf_pool_handle_of(slots, j));
        }
    }
    bmf_pool_free(&world->bodies, phys_body_slots(world), body);
}

b32 bmf_phys_body_valid(const bmf_phys_world* world, bmf_handle body) {
    phys_check(world);
    return body != 0 && bmf_pool_valid(&world->bodies, phys_body_slots(world), body);
}

i32 bmf_phys_body_count(const bmf_phys_world* world) {
    phys_check(world);
    return world->bodies.live_count;
}

bmf_handle bmf_phys_body_at(const bmf_phys_world* world, i32 i) {
    phys_check(world);
    BMF_ASSERT(i >= 0 && i < world->bodies.live_count && "bmf_phys_body_at: i out of range");
    return bmf_pool_handle_of(phys_body_slots(world), bmf_pool_dense_slot(phys_body_slots(world), i));
}

bmf_phys_body_type bmf_phys_body_type_of(const bmf_phys_world* world, bmf_handle body) {
    return (bmf_phys_body_type)(phys_body_flags(world)[phys_body_slot(world, body)] & BODY_TYPE_MASK);
}
bmf_v2 bmf_phys_body_position(const bmf_phys_world* world, bmf_handle body) { return phys_transforms(world)[phys_body_slot(world, body)].position; }
f32 bmf_phys_body_angle(const bmf_phys_world* world, bmf_handle body) { return bmf_rot_angle(phys_transforms(world)[phys_body_slot(world, body)].rotation); }
bmf_phys_transform bmf_phys_body_transform(const bmf_phys_world* world, bmf_handle body) { return phys_transforms(world)[phys_body_slot(world, body)]; }
bmf_v2 bmf_phys_body_world_center(const bmf_phys_world* world, bmf_handle body) { return phys_centers(world)[phys_body_slot(world, body)]; }
bmf_v2 bmf_phys_body_velocity(const bmf_phys_world* world, bmf_handle body) { return phys_velocities(world)[phys_body_slot(world, body)]; }
f32 bmf_phys_body_angular_velocity(const bmf_phys_world* world, bmf_handle body) { return phys_angular_velocities(world)[phys_body_slot(world, body)]; }
u32 bmf_phys_body_user_data(const bmf_phys_world* world, bmf_handle body) { return phys_body_users(world)[phys_body_slot(world, body)]; }
u32 bmf_phys_shape_user_data(const bmf_phys_world* world, bmf_handle shape) { return phys_shape_users(world)[phys_shape_slot(world, shape)]; }

bmf_phys_mass_data bmf_phys_body_mass(const bmf_phys_world* world, bmf_handle body) {
    i32 b = phys_body_slot(world, body);
    bmf_phys_mass_data d = { phys_masses(world)[b].mass, phys_local_centers(world)[b], phys_masses(world)[b].inertia };
    return d;
}

void bmf_phys_body_set_transform(bmf_phys_world* world, bmf_handle body, bmf_v2 position, f32 angle) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite_v2(position) && phys_finite(angle) && "bmf_phys_body_set_transform: finite values");
    phys_transforms(world)[b] = bmf_phys_transform_make(position, angle);
    phys_centers(world)[b] = bmf_phys_transform_point(phys_transforms(world)[b], phys_local_centers(world)[b]);
    phys_update_aabbs(world, b);
    phys_wake(world, b);
    phys_wake_touching(world, b);   // its kept contacts are stale now
}

void bmf_phys_body_set_velocity(bmf_phys_world* world, bmf_handle body, bmf_v2 velocity) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite_v2(velocity) && "bmf_phys_body_set_velocity: finite values");
    if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) != BMF_PHYS_BODY_STATIC) phys_velocities(world)[b] = velocity;
    phys_wake(world, b);
}

void bmf_phys_body_set_angular_velocity(bmf_phys_world* world, bmf_handle body, f32 angular_velocity) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite(angular_velocity) && "bmf_phys_body_set_angular_velocity: finite value");
    if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) != BMF_PHYS_BODY_STATIC) phys_angular_velocities(world)[b] = angular_velocity;
    phys_wake(world, b);
}

void bmf_phys_body_set_mass(bmf_phys_world* world, bmf_handle body, bmf_phys_mass_data mass) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT((phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC && "bmf_phys_body_set_mass: dynamic bodies only");
    BMF_ASSERT(mass.mass > 0.0f && phys_finite(mass.mass) && mass.rotational_inertia >= 0.0f && phys_finite(mass.rotational_inertia) &&
               phys_finite_v2(mass.center) && "bmf_phys_body_set_mass: mass > 0, inertia >= 0, finite center");
    phys_body_flags(world)[b] |= BODY_MASS_OVERRIDE;
    phys_masses(world)[b].mass = mass.mass;
    phys_masses(world)[b].inertia = mass.rotational_inertia;
    phys_local_centers(world)[b] = mass.center;
    phys_update_mass(world, b);
    phys_wake(world, b);
}

void bmf_phys_body_set_gravity_scale(bmf_phys_world* world, bmf_handle body, f32 scale) {
    BMF_ASSERT(phys_finite(scale) && "bmf_phys_body_set_gravity_scale: finite value");
    i32 b = phys_body_slot(world, body);
    phys_params(world)[b].gravity_scale = scale;
    phys_wake(world, b);
}

void bmf_phys_body_set_damping(bmf_phys_world* world, bmf_handle body, f32 linear, f32 angular) {
    BMF_ASSERT(linear >= 0.0f && angular >= 0.0f && phys_finite(linear) && phys_finite(angular) && "bmf_phys_body_set_damping: finite, >= 0");
    phys_body_params* p = &phys_params(world)[phys_body_slot(world, body)];
    p->linear_damping = linear;
    p->angular_damping = angular;
}

void bmf_phys_body_set_bullet(bmf_phys_world* world, bmf_handle body, b32 bullet) {
    u32* flags = &phys_body_flags(world)[phys_body_slot(world, body)];
    *flags = bullet ? (*flags | BODY_BULLET) : (*flags & ~(u32)BODY_BULLET);
}

void bmf_phys_body_set_user_data(bmf_phys_world* world, bmf_handle body, u32 user_data) {
    phys_body_users(world)[phys_body_slot(world, body)] = user_data;
}

void bmf_phys_body_apply_force(bmf_phys_world* world, bmf_handle body, bmf_v2 force) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite_v2(force) && "bmf_phys_body_apply_force: finite value");
    if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC) phys_forces(world)[b] = bmf_v2_add(phys_forces(world)[b], force);
    phys_wake(world, b);
}

void bmf_phys_body_apply_torque(bmf_phys_world* world, bmf_handle body, f32 torque) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite(torque) && "bmf_phys_body_apply_torque: finite value");
    if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC) phys_torques(world)[b] += torque;
    phys_wake(world, b);
}

void bmf_phys_body_apply_impulse(bmf_phys_world* world, bmf_handle body, bmf_v2 impulse, bmf_v2 world_point) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(phys_finite_v2(impulse) && phys_finite_v2(world_point) && "bmf_phys_body_apply_impulse: finite values");
    if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) != BMF_PHYS_BODY_DYNAMIC) return;
    const phys_mass* m = &phys_masses(world)[b];
    phys_velocities(world)[b] = bmf_v2_add(phys_velocities(world)[b], bmf_v2_scale(impulse, m->inv_mass));
    bmf_v2 r = bmf_v2_sub(world_point, phys_centers(world)[b]);
    phys_angular_velocities(world)[b] += m->inv_inertia * (r.x * impulse.y - r.y * impulse.x);
    phys_wake(world, b);
}

b32 bmf_phys_body_awake(const bmf_phys_world* world, bmf_handle body) {
    i32 b = phys_body_slot(world, body);
    return (phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC && !(phys_body_flags(world)[b] & BODY_ASLEEP);
}

void bmf_phys_body_set_awake(bmf_phys_world* world, bmf_handle body, b32 awake) {
    i32 b = phys_body_slot(world, body);
    if (awake) {
        phys_wake(world, b);
    } else if ((phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC) {
        phys_body_flags(world)[b] |= BODY_ASLEEP;
        phys_velocities(world)[b] = bmf_v2_make(0.0f, 0.0f);
        phys_angular_velocities(world)[b] = 0.0f;
    }
}

i32 bmf_phys_awake_body_count(const bmf_phys_world* world) {
    phys_check(world);
    i32 awake = 0;
    for (i32 i = 0; i < world->bodies.live_count; i++) {
        u32 flags = phys_body_flags(world)[bmf_pool_dense_slot(phys_body_slots(world), i)];
        awake += (flags & BODY_TYPE_MASK) == BMF_PHYS_BODY_DYNAMIC && !(flags & BODY_ASLEEP);
    }
    return awake;
}

// ---------------------------------------------------------------- shapes
static void phys_check_shape_desc(const bmf_phys_shape_desc* d) {
    BMF_ASSERT(d && d->density >= 0.0f && phys_finite(d->density) && d->friction >= 0.0f && phys_finite(d->friction) &&
               d->restitution >= 0.0f && d->restitution <= 1.0f && d->rolling_resistance >= 0.0f && phys_finite(d->rolling_resistance) &&
               "physics shape: density >= 0, friction >= 0, restitution 0..1, rolling_resistance >= 0");
    (void)d;
}

// Creates one shape (capacity checked by the caller) and links it first in the body's list.
static bmf_handle phys_shape_add(bmf_phys_world* w, i32 body, const bmf_phys_geometry* geometry, const bmf_phys_shape_desc* d) {
    bmf_handle h = bmf_pool_alloc(&w->shapes, phys_shape_slots(w));
    if (!h) return 0;
    i32 s = bmf_pool_index(&w->shapes, phys_shape_slots(w), h);
    phys_geometries(w)[s] = *geometry;
    phys_shape_bodies(w)[s] = body;
    phys_shape_next(w)[s] = phys_first_shapes(w)[body];
    phys_first_shapes(w)[body] = s;
    phys_shape_counts(w)[body]++;
    phys_materials(w)[s] = (phys_material){ d->density, d->friction, d->restitution, d->rolling_resistance };
    phys_filters(w)[s] = d->filter;
    phys_shape_flags(w)[s] = d->sensor ? SHAPE_SENSOR : 0u;
    phys_shape_users(w)[s] = d->user_data;
    phys_aabbs(w)[s] = bmf_phys_geometry_aabb(geometry, phys_transforms(w)[body]);
    return h;
}

bmf_handle bmf_phys_shape_create(bmf_phys_world* world, bmf_handle body, const bmf_phys_shape_desc* desc) {
    i32 b = phys_body_slot(world, body);
    phys_check_shape_desc(desc);
    const bmf_phys_geometry* g = &desc->geometry;
    BMF_ASSERT((u32)g->type < BMF_PHYS_SHAPE_TYPE_COUNT && "bmf_phys_shape_create: unknown geometry type (use bmf_phys_geometry_*)");
    BMF_ASSERT((g->type != BMF_PHYS_SHAPE_SEGMENT && g->type != BMF_PHYS_SHAPE_CHAIN_SEGMENT) ||
               (phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_STATIC);
    BMF_ASSERT((g->type != BMF_PHYS_SHAPE_CIRCLE || (g->circle.radius > 0.0f && phys_finite_v2(g->circle.center))) &&
               (g->type != BMF_PHYS_SHAPE_CAPSULE || g->capsule.radius > 0.0f) &&
               (g->type != BMF_PHYS_SHAPE_POLYGON || (g->polygon.count >= 3 && g->polygon.count <= BMF_PHYS_MAX_POLYGON_VERTICES)) &&
               "bmf_phys_shape_create: radius > 0, polygons from bmf_phys_polygon_make*");
    bmf_handle h = phys_shape_add(world, b, g, desc);
    if (h) phys_update_mass(world, b);
    phys_wake(world, b);
    return h;
}

i32 bmf_phys_chain_create(bmf_phys_world* world, bmf_handle body, const bmf_v2* points, i32 count, b32 loop, const bmf_phys_shape_desc* desc) {
    i32 b = phys_body_slot(world, body);
    phys_check_shape_desc(desc);
    BMF_ASSERT(points && (phys_body_flags(world)[b] & BODY_TYPE_MASK) == BMF_PHYS_BODY_STATIC && "bmf_phys_chain_create: static bodies only");
    BMF_ASSERT((loop ? count >= 3 : count >= 2) && "bmf_phys_chain_create: count >= 2 (open) or >= 3 (loop)");
    i32 segments = loop ? count : count - 1;
    if (world->shapes.capacity - world->shapes.live_count < segments) return 0;
    for (i32 i = 0; i < segments; i++) {
        bmf_phys_geometry g;
        bmf_memset(&g, 0, sizeof g);
        g.type = BMF_PHYS_SHAPE_CHAIN_SEGMENT;
        g.chain_segment = bmf_phys_chain_segment_make(points, count, loop, i);
        phys_shape_add(world, b, &g, desc);
    }
    phys_wake(world, b);
    return segments;
}

void bmf_phys_shape_destroy(bmf_phys_world* world, bmf_handle shape) {
    i32 s = phys_shape_slot(world, shape);
    i32 body = phys_shape_bodies(world)[s];
    phys_shape_free(world, s);
    phys_update_mass(world, body);
    phys_wake(world, body);
}

b32 bmf_phys_shape_valid(const bmf_phys_world* world, bmf_handle shape) {
    phys_check(world);
    return shape != 0 && bmf_pool_valid(&world->shapes, phys_shape_slots(world), shape);
}

bmf_handle bmf_phys_shape_body(const bmf_phys_world* world, bmf_handle shape) {
    return bmf_pool_handle_of(phys_body_slots(world), phys_shape_bodies(world)[phys_shape_slot(world, shape)]);
}

i32 bmf_phys_body_shape_count(const bmf_phys_world* world, bmf_handle body) { return phys_shape_counts(world)[phys_body_slot(world, body)]; }

bmf_handle bmf_phys_body_shape(const bmf_phys_world* world, bmf_handle body, i32 i) {
    i32 b = phys_body_slot(world, body);
    BMF_ASSERT(i >= 0 && i < phys_shape_counts(world)[b] && "bmf_phys_body_shape: i out of range");
    i32 s = phys_first_shapes(world)[b];
    for (i32 k = 0; k < i; k++) s = phys_shape_next(world)[s];
    return bmf_pool_handle_of(phys_shape_slots(world), s);
}

bmf_aabb bmf_phys_shape_aabb(const bmf_phys_world* world, bmf_handle shape) { return phys_aabbs(world)[phys_shape_slot(world, shape)]; }

bmf_phys_shape_desc bmf_phys_shape_get(const bmf_phys_world* world, bmf_handle shape) {
    i32 s = phys_shape_slot(world, shape);
    bmf_phys_shape_desc d;
    bmf_memset(&d, 0, sizeof d);
    d.geometry = phys_geometries(world)[s];
    d.density = phys_materials(world)[s].density;
    d.friction = phys_materials(world)[s].friction;
    d.restitution = phys_materials(world)[s].restitution;
    d.rolling_resistance = phys_materials(world)[s].rolling_resistance;
    d.filter = phys_filters(world)[s];
    d.sensor = (phys_shape_flags(world)[s] & SHAPE_SENSOR) != 0;
    d.user_data = phys_shape_users(world)[s];
    return d;
}

void bmf_phys_shape_set(bmf_phys_world* world, bmf_handle shape, const bmf_phys_shape_desc* desc) {
    i32 s = phys_shape_slot(world, shape);
    phys_check_shape_desc(desc);
    phys_materials(world)[s] = (phys_material){ desc->density, desc->friction, desc->restitution, desc->rolling_resistance };
    phys_filters(world)[s] = desc->filter;
    phys_shape_flags(world)[s] = desc->sensor ? SHAPE_SENSOR : 0u;
    phys_shape_users(world)[s] = desc->user_data;
    phys_update_mass(world, phys_shape_bodies(world)[s]);
    phys_wake(world, phys_shape_bodies(world)[s]);
    phys_wake_touching(world, phys_shape_bodies(world)[s]);   // filters or sensing may have changed
}

// ---------------------------------------------------------------- joints
bmf_handle bmf_phys_joint_create(bmf_phys_world* world, const bmf_phys_joint_desc* desc) {
    phys_check(world);
    BMF_ASSERT(desc && (u32)desc->type <= BMF_PHYS_JOINT_MOUSE && "bmf_phys_joint_create: unknown joint type");
    BMF_ASSERT((desc->type == BMF_PHYS_JOINT_MOUSE && desc->body_a == 0) || bmf_phys_body_valid(world, desc->body_a));
    BMF_ASSERT(bmf_phys_body_valid(world, desc->body_b) && desc->body_a != desc->body_b && "bmf_phys_joint_create: two different live bodies");
    BMF_ASSERT(phys_finite_v2(desc->local_anchor_a) && phys_finite_v2(desc->local_anchor_b) && phys_finite_v2(desc->target) &&
               phys_finite(desc->length) && desc->hertz >= 0.0f && desc->damping_ratio >= 0.0f && desc->max_force >= 0.0f &&
               desc->max_motor_torque >= 0.0f && (desc->type != BMF_PHYS_JOINT_DISTANCE || desc->length > 0.0f) &&
               phys_finite(desc->min_length) && phys_finite(desc->max_length) && phys_finite(desc->lower_angle) &&
               phys_finite(desc->upper_angle) && phys_finite(desc->motor_speed) && phys_finite(desc->hertz) &&
               phys_finite(desc->damping_ratio) && phys_finite(desc->max_force) && phys_finite(desc->max_motor_torque) &&
               "bmf_phys_joint_create: finite values, length > 0 (distance), hertz/damping/forces >= 0");
    BMF_ASSERT((!desc->enable_limit || desc->type != BMF_PHYS_JOINT_DISTANCE || (desc->min_length >= 0.0f && desc->min_length <= desc->max_length)) &&
               (!desc->enable_limit || desc->type != BMF_PHYS_JOINT_REVOLUTE ||
                (desc->lower_angle <= desc->upper_angle && desc->lower_angle >= -BMF_PI && desc->upper_angle <= BMF_PI)) &&
               "bmf_phys_joint_create: limits in order (0 <= min_length <= max_length; -pi <= lower_angle <= upper_angle <= pi)");
    if (world->max_joints == 0) return 0;
    bmf_handle h = bmf_pool_alloc(&world->joints, phys_joint_slots(world));
    if (!h) return 0;
    i32 j = bmf_pool_index(&world->joints, phys_joint_slots(world), h);
    phys_joint_descs(world)[j] = *desc;
    phys_joint_state* state = &phys_joint_states(world)[j];
    bmf_memset(state, 0, sizeof *state);
    if (desc->type != BMF_PHYS_JOINT_MOUSE) {
        bmf_rot qa = phys_transforms(world)[phys_body_slot(world, desc->body_a)].rotation;
        bmf_rot qb = phys_transforms(world)[phys_body_slot(world, desc->body_b)].rotation;
        state->reference_angle = bmf_atan2f(qa.c * qb.s - qa.s * qb.c, qa.c * qb.c + qa.s * qb.s);
        phys_wake(world, phys_body_slot(world, desc->body_a));
    }
    phys_wake(world, phys_body_slot(world, desc->body_b));
    return h;
}

void bmf_phys_joint_destroy(bmf_phys_world* world, bmf_handle joint) {
    const bmf_phys_joint_desc* d = &phys_joint_descs(world)[phys_joint_slot(world, joint)];
    if (d->body_a) phys_wake(world, phys_body_slot(world, d->body_a));
    phys_wake(world, phys_body_slot(world, d->body_b));
    bmf_pool_free(&world->joints, phys_joint_slots(world), joint);
}

b32 bmf_phys_joint_valid(const bmf_phys_world* world, bmf_handle joint) {
    phys_check(world);
    return joint != 0 && world->max_joints > 0 && bmf_pool_valid(&world->joints, phys_joint_slots(world), joint);
}

bmf_phys_joint_desc bmf_phys_joint_get(const bmf_phys_world* world, bmf_handle joint) { return phys_joint_descs(world)[phys_joint_slot(world, joint)]; }

// World anchors of joint slot j: body_a's anchor (a mouse joint without body_a: its target) and
// body_b's, at the bodies' current transforms.
static void phys_joint_anchors(const bmf_phys_world* w, i32 j, bmf_v2* anchor_a, bmf_v2* anchor_b) {
    const bmf_phys_joint_desc* d = &phys_joint_descs(w)[j];
    i32 a = d->body_a ? bmf_pool_index(&w->bodies, phys_body_slots(w), d->body_a) : -1;
    i32 b = bmf_pool_index(&w->bodies, phys_body_slots(w), d->body_b);
    *anchor_a = a >= 0 ? bmf_phys_transform_point(phys_transforms(w)[a], d->local_anchor_a) : d->target;
    *anchor_b = bmf_phys_transform_point(phys_transforms(w)[b], d->local_anchor_b);
}

void bmf_phys_joint_world_anchors(const bmf_phys_world* world, bmf_handle joint, bmf_v2* anchor_a, bmf_v2* anchor_b) {
    BMF_ASSERT(anchor_a && anchor_b && "bmf_phys_joint_world_anchors: anchor_a and anchor_b");
    phys_joint_anchors(world, phys_joint_slot(world, joint), anchor_a, anchor_b);
}

void bmf_phys_joint_set_target(bmf_phys_world* world, bmf_handle joint, bmf_v2 target) {
    i32 j = phys_joint_slot(world, joint);
    BMF_ASSERT(phys_joint_descs(world)[j].type == BMF_PHYS_JOINT_MOUSE && phys_finite_v2(target) && "bmf_phys_joint_set_target: mouse joints, finite target");
    phys_joint_descs(world)[j].target = target;
    phys_wake(world, phys_body_slot(world, phys_joint_descs(world)[j].body_b));
}

// ---------------------------------------------------------------- reflection (paths below a BMF_FIELD_PHYS field)
static const char* const PHYS_BODY_TYPE_NAMES[3] = { "static", "kinematic", "dynamic" };
static const char* const PHYS_SHAPE_TYPE_NAMES[BMF_PHYS_SHAPE_TYPE_COUNT] = { "circle", "capsule", "polygon", "segment", "chain_segment" };
static const char* const PHYS_BODY_PROPS[] = { "handle", "type", "position", "angle", "velocity", "angular_velocity", "mass", "shape_count", "user_data", "awake" };
static const char* const PHYS_SHAPE_PROPS[] = { "handle", "body", "type", "aabb", "friction", "restitution", "sensor", "user_data", "rolling_resistance" };
static const char* const PHYS_JOINT_TYPE_NAMES[4] = { "distance", "revolute", "weld", "mouse" };
static const char* const PHYS_JOINT_PROPS[] = { "handle", "type", "body_a", "body_b", "anchor_a", "anchor_b", "gap", "angle", "user_data" };
enum { PHYS_BODY_PROP_COUNT = 10, PHYS_SHAPE_PROP_COUNT = 9, PHYS_JOINT_PROP_COUNT = 9 };
// Element kinds of the reflected paths: body[i], shape[i], joint[i].
enum { PHYS_KIND_BODY_PATH = 0, PHYS_KIND_SHAPE_PATH = 1, PHYS_KIND_JOINT_PATH = 2 };
static const char* const PHYS_PATH_NAMES[3] = { "body", "shape", "joint" };

static void phys_json_v2(bmf_json_writer* j, bmf_v2 v) {
    bmf_json_array_begin(j);
    bmf_json_f32(j, v.x);
    bmf_json_f32(j, v.y);
    bmf_json_array_end(j);
}

static void phys_write_body_prop(const bmf_phys_world* w, i32 b, i32 prop, bmf_json_writer* j) {
    switch (prop) {
    case 0: bmf_json_u64(j, bmf_pool_handle_of(phys_body_slots(w), b)); break;
    case 1: bmf_json_string(j, PHYS_BODY_TYPE_NAMES[phys_body_flags(w)[b] & BODY_TYPE_MASK]); break;
    case 2: phys_json_v2(j, phys_transforms(w)[b].position); break;
    case 3: bmf_json_f32(j, bmf_rot_angle(phys_transforms(w)[b].rotation)); break;
    case 4: phys_json_v2(j, phys_velocities(w)[b]); break;
    case 5: bmf_json_f32(j, phys_angular_velocities(w)[b]); break;
    case 6: bmf_json_f32(j, phys_masses(w)[b].mass); break;
    case 7: bmf_json_i64(j, phys_shape_counts(w)[b]); break;
    case 8: bmf_json_u64(j, phys_body_users(w)[b]); break;
    default: bmf_json_bool(j, (phys_body_flags(w)[b] & (BODY_TYPE_MASK | BODY_ASLEEP)) == BMF_PHYS_BODY_DYNAMIC); break;
    }
}

static void phys_write_shape_prop(const bmf_phys_world* w, i32 s, i32 prop, bmf_json_writer* j) {
    switch (prop) {
    case 0: bmf_json_u64(j, bmf_pool_handle_of(phys_shape_slots(w), s)); break;
    case 1: bmf_json_u64(j, bmf_pool_handle_of(phys_body_slots(w), phys_shape_bodies(w)[s])); break;
    case 2: bmf_json_string(j, PHYS_SHAPE_TYPE_NAMES[phys_geometries(w)[s].type]); break;
    case 3: {
        bmf_aabb box = phys_aabbs(w)[s];
        bmf_json_array_begin(j);
        bmf_json_f32(j, box.min.x);
        bmf_json_f32(j, box.min.y);
        bmf_json_f32(j, box.max.x);
        bmf_json_f32(j, box.max.y);
        bmf_json_array_end(j);
        break;
    }
    case 4: bmf_json_f32(j, phys_materials(w)[s].friction); break;
    case 5: bmf_json_f32(j, phys_materials(w)[s].restitution); break;
    case 6: bmf_json_bool(j, (phys_shape_flags(w)[s] & SHAPE_SENSOR) != 0); break;
    case 7: bmf_json_u64(j, phys_shape_users(w)[s]); break;
    default: bmf_json_f32(j, phys_materials(w)[s].rolling_resistance); break;
    }
}

// Joint properties: the anchors in world space, their distance (gap: 0 for a perfect revolute or
// weld joint; the length for a distance joint) and the angle relative to the creation pose.
static void phys_write_joint_prop(const bmf_phys_world* w, i32 joint, i32 prop, bmf_json_writer* j) {
    const bmf_phys_joint_desc* d = &phys_joint_descs(w)[joint];
    i32 a = d->body_a ? bmf_pool_index(&w->bodies, phys_body_slots(w), d->body_a) : -1;
    i32 b = bmf_pool_index(&w->bodies, phys_body_slots(w), d->body_b);
    bmf_v2 anchor_a, anchor_b;
    phys_joint_anchors(w, joint, &anchor_a, &anchor_b);
    switch (prop) {
    case 0: bmf_json_u64(j, bmf_pool_handle_of(phys_joint_slots(w), joint)); break;
    case 1: bmf_json_string(j, PHYS_JOINT_TYPE_NAMES[d->type]); break;
    case 2: bmf_json_u64(j, d->body_a); break;
    case 3: bmf_json_u64(j, d->body_b); break;
    case 4: phys_json_v2(j, anchor_a); break;
    case 5: phys_json_v2(j, anchor_b); break;
    case 6: bmf_json_f32(j, bmf_v2_length(bmf_v2_sub(anchor_b, anchor_a))); break;
    case 7: {
        f32 angle = 0.0f;
        if (a >= 0) {
            bmf_rot qa = phys_transforms(w)[a].rotation, qb = phys_transforms(w)[b].rotation;
            angle = bmf_atan2f(qa.c * qb.s - qa.s * qb.c, qa.c * qb.c + qa.s * qb.s) - phys_joint_states(w)[joint].reference_angle;
            if (angle > BMF_PI) angle -= 2.0f * BMF_PI;
            if (angle < -BMF_PI) angle += 2.0f * BMF_PI;
        }
        bmf_json_f32(j, angle);
        break;
    }
    default: bmf_json_u64(j, d->user_data); break;
    }
}

// One element: an object of every property (prop -1), or one property.
static void phys_write_element(const bmf_phys_world* w, i32 kind, i32 slot, i32 prop, bmf_json_writer* j) {
    static const char* const* const props[3] = { PHYS_BODY_PROPS, PHYS_SHAPE_PROPS, PHYS_JOINT_PROPS };
    static const i32 counts[3] = { PHYS_BODY_PROP_COUNT, PHYS_SHAPE_PROP_COUNT, PHYS_JOINT_PROP_COUNT };
    i32 first = prop >= 0 ? prop : 0, last = prop >= 0 ? prop + 1 : counts[kind];
    if (prop < 0) bmf_json_object_begin(j);
    for (i32 p = first; p < last; p++) {
        if (prop < 0) bmf_json_key(j, props[kind][p]);
        if (kind == PHYS_KIND_BODY_PATH) phys_write_body_prop(w, slot, p, j);
        else if (kind == PHYS_KIND_SHAPE_PATH) phys_write_shape_prop(w, slot, p, j);
        else phys_write_joint_prop(w, slot, p, j);
    }
    if (prop < 0) bmf_json_object_end(j);
}

static i32 phys_live_count(const bmf_phys_world* w, i32 kind) {
    if (kind == PHYS_KIND_BODY_PATH) return w->bodies.live_count;
    if (kind == PHYS_KIND_SHAPE_PATH) return w->shapes.live_count;
    return w->max_joints > 0 ? w->joints.live_count : 0;
}

static const bmf_pool_slot* phys_kind_slots(const bmf_phys_world* w, i32 kind) {
    return kind == PHYS_KIND_BODY_PATH ? phys_body_slots(w) : kind == PHYS_KIND_SHAPE_PATH ? phys_shape_slots(w) : phys_joint_slots(w);
}

static void phys_write_all(const bmf_phys_world* w, i32 kind, i32 prop, bmf_json_writer* j) {
    bmf_json_array_begin(j);
    for (i32 i = 0; i < phys_live_count(w, kind); i++) phys_write_element(w, kind, bmf_pool_dense_slot(phys_kind_slots(w, kind), i), prop, j);
    bmf_json_array_end(j);
}

// The last step's events: [{type, shape_a, shape_b, point, normal, approach_speed}...].
static void phys_write_events(const bmf_phys_world* w, bmf_json_writer* j) {
    static const char* const names[5] = { "begin_touch", "end_touch", "hit", "sensor_begin", "sensor_end" };
    bmf_json_array_begin(j);
    for (i32 i = 0; i < w->event_count; i++) {
        const bmf_phys_event* e = &phys_events(w)[i];
        bmf_json_object_begin(j);
        bmf_json_key(j, "type"); bmf_json_string(j, names[e->type]);
        bmf_json_key(j, "shape_a"); bmf_json_u64(j, e->shape_a);
        bmf_json_key(j, "shape_b"); bmf_json_u64(j, e->shape_b);
        if (e->type != BMF_PHYS_EVENT_SENSOR_BEGIN && e->type != BMF_PHYS_EVENT_SENSOR_END && e->type != BMF_PHYS_EVENT_END_TOUCH) {
            bmf_json_key(j, "point"); phys_json_v2(j, e->point);
            bmf_json_key(j, "normal"); phys_json_v2(j, e->normal);
        }
        if (e->type == BMF_PHYS_EVENT_HIT) { bmf_json_key(j, "approach_speed"); bmf_json_f32(j, e->approach_speed); }
        bmf_json_object_end(j);
    }
    bmf_json_array_end(j);
}

bmf_reflect_status phys_reflect_get(const bmf_phys_world* w, bmf_str rest, bmf_json_writer* j, char* detail, i32 detail_capacity) {
    if (w->magic != PHYS_MAGIC) {
        bmf_fmt_buf(detail, detail_capacity, "the physics world is not initialized (bmf_phys_init in init)");
        return BMF_REFLECT_BAD_PATH;
    }
    if (rest.len == 0) {
        bmf_json_object_begin(j);
        bmf_json_key(j, "body_count"); bmf_json_i64(j, w->bodies.live_count);
        bmf_json_key(j, "shape_count"); bmf_json_i64(j, w->shapes.live_count);
        bmf_json_key(j, "joint_count"); bmf_json_i64(j, w->max_joints > 0 ? w->joints.live_count : 0);
        bmf_json_key(j, "gravity"); phys_json_v2(j, w->gravity);
        bmf_json_key(j, "step_count"); bmf_json_u64(j, w->step_count);
        bmf_json_key(j, "awake_count"); bmf_json_i64(j, bmf_phys_awake_body_count(w));
        bmf_json_key(j, "contact_count"); bmf_json_i64(j, bmf_phys_contact_count(w));
        bmf_json_key(j, "events"); phys_write_events(w, j);
        bmf_json_key(j, "body"); phys_write_all(w, PHYS_KIND_BODY_PATH, -1, j);
        bmf_json_key(j, "joint"); phys_write_all(w, PHYS_KIND_JOINT_PATH, -1, j);
        bmf_json_object_end(j);
        return BMF_REFLECT_OK;
    }
    bmf_str tail = bmf_str_slice(rest, 1, rest.len);   // after the '.'
    if (bmf_str_eq_cstr(tail, "body_count")) { bmf_json_i64(j, w->bodies.live_count); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "shape_count")) { bmf_json_i64(j, w->shapes.live_count); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "joint_count")) { bmf_json_i64(j, w->max_joints > 0 ? w->joints.live_count : 0); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "gravity")) { phys_json_v2(j, w->gravity); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "step_count")) { bmf_json_u64(j, w->step_count); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "awake_count")) { bmf_json_i64(j, bmf_phys_awake_body_count(w)); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "contact_count")) { bmf_json_i64(j, bmf_phys_contact_count(w)); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "contacts_dropped")) { bmf_json_i64(j, w->contacts_dropped); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "events_dropped")) { bmf_json_i64(j, w->events_dropped); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "event_count")) { bmf_json_i64(j, w->event_count); return BMF_REFLECT_OK; }
    if (bmf_str_eq_cstr(tail, "events")) { phys_write_events(w, j); return BMF_REFLECT_OK; }
    i32 kind = -1;
    for (i32 k = 0; k < 3 && kind < 0; k++) if (bmf_str_starts_with(tail, bmf_str_from_cstr(PHYS_PATH_NAMES[k]))) kind = k;
    if (kind < 0) {
        bmf_fmt_buf(detail, detail_capacity, "no physics path '%S' (body_count, shape_count, joint_count, contact_count, event_count, events, "
                                              "contacts_dropped, events_dropped, gravity, step_count, awake_count, body[i], shape[i], joint[i])", tail);
        return BMF_REFLECT_UNKNOWN_PATH;
    }
    const char* kind_name = PHYS_PATH_NAMES[kind];
    bmf_str after = bmf_str_slice(tail, (i32)bmf_cstr_len(kind_name), tail.len);
    if (after.len == 0) { phys_write_all(w, kind, -1, j); return BMF_REFLECT_OK; }
    if (after.ptr[0] != 0x5B) {   // '['
        bmf_fmt_buf(detail, detail_capacity, "bad physics path '%S': use %s[i] or %s[i].property", tail, kind_name, kind_name);
        return BMF_REFLECT_BAD_PATH;
    }
    i32 close = bmf_str_find_byte(after, 0x5D, 0);   // ']'
    if (close < 2) {
        bmf_fmt_buf(detail, detail_capacity, "bad index in '%S'", tail);
        return BMF_REFLECT_BAD_PATH;
    }
    bmf_str index_text = bmf_str_slice(after, 1, close);
    i32 index = -1;
    if (!bmf_str_eq_cstr(index_text, "*") && (bmf_parse_i32(index_text, &index) != BMF_OK || index < 0)) {
        bmf_fmt_buf(detail, detail_capacity, "bad index '%S' in '%S': a number from 0 or *", index_text, tail);
        return BMF_REFLECT_BAD_PATH;
    }
    i32 live = phys_live_count(w, kind);
    if (index >= live) {
        static const char* const plurals[3] = { "bodies", "shapes", "joints" };
        bmf_fmt_buf(detail, detail_capacity, "%S: index %i out of range: %i live %s", tail, index, live, plurals[kind]);
        return BMF_REFLECT_INDEX_OUT_OF_RANGE;
    }
    i32 prop = -1;
    bmf_str prop_text = bmf_str_slice(after, close + 1, after.len);
    if (prop_text.len > 0) {
        bmf_str name = bmf_str_slice(prop_text, 1, prop_text.len);
        const char* const* props = kind == PHYS_KIND_BODY_PATH ? PHYS_BODY_PROPS : kind == PHYS_KIND_SHAPE_PATH ? PHYS_SHAPE_PROPS : PHYS_JOINT_PROPS;
        i32 count = kind == PHYS_KIND_BODY_PATH ? PHYS_BODY_PROP_COUNT : kind == PHYS_KIND_SHAPE_PATH ? PHYS_SHAPE_PROP_COUNT : PHYS_JOINT_PROP_COUNT;
        for (i32 p = 0; p < count && prop_text.ptr[0] == 0x2E; p++) if (bmf_str_eq_cstr(name, props[p])) prop = p;   // '.'
        if (prop < 0) {
            static const char* const lists[3] = {
                "handle, type, position, angle, velocity, angular_velocity, mass, shape_count, user_data, awake",
                "handle, body, type, aabb, friction, restitution, sensor, user_data, rolling_resistance",
                "handle, type, body_a, body_b, anchor_a, anchor_b, gap, angle, user_data",
            };
            bmf_fmt_buf(detail, detail_capacity, "no %s property '%S' (%s)", kind_name, name, lists[kind]);
            return BMF_REFLECT_UNKNOWN_PATH;
        }
    }
    if (index < 0) { phys_write_all(w, kind, prop, j); return BMF_REFLECT_OK; }
    phys_write_element(w, kind, bmf_pool_dense_slot(phys_kind_slots(w, kind), index), prop, j);
    return BMF_REFLECT_OK;
}

b32 phys_reflect_find_nonfinite(const bmf_phys_world* w, const char* name, char* path, i32 path_capacity) {
    if (w->magic != PHYS_MAGIC) return 0;
    for (i32 i = 0; i < w->bodies.live_count; i++) {
        i32 b = bmf_pool_dense_slot(phys_body_slots(w), i);
        bmf_phys_transform t = phys_transforms(w)[b];
        bmf_v2 v = phys_velocities(w)[b];
        const char* bad = !phys_finite_v2(t.position) ? "position" : (!phys_finite(t.rotation.c) || !phys_finite(t.rotation.s)) ? "angle"
                        : !phys_finite_v2(v) ? "velocity" : !phys_finite(phys_angular_velocities(w)[b]) ? "angular_velocity" : 0;
        if (bad) {
            bmf_fmt_buf(path, path_capacity, "%s.body[%i].%s", name, i, bad);
            return 1;
        }
    }
    return 0;
}
