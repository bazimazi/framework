// physics2d.h: deterministic 2D rigid-body physics, engine side (SPEC §14.1, D-30, D-40).
// The public part (geometry types and builders, mass, the world API) is in bmf.h, section
// Physics 2D. This header holds what only the engine uses: bounding boxes, distance and shape
// casts, manifolds (1B-01, 1B-02) and the world's storage layout (1B-03).
//
// Units: meters, kilograms, seconds, radians (counter-clockwise positive), y up (D-19 world
// space). Shapes are stored in body-local coordinates; a bmf_phys_transform places them.
//
// Every function here is simulation code (SPEC §6, D-37): deterministic math only, no fast
// tier, no float-to-int casts. Results are bit-identical on every target for the same inputs.
// Thread rule: any thread; the functions read only their arguments.
#ifndef BMF_PHYSICS2D_H
#define BMF_PHYSICS2D_H

#include "../bmf.h"

// The geometry types and builders (constants, transform, shapes, hull, polygon construction,
// mass) are public: see the Physics 2D section of bmf.h (moved there by 1B-03).

// ---------------------------------------------------------------- geometry helpers (engine side)
// a * b: applies b, then a (b's local frame into a's parent frame).
static inline bmf_phys_transform bmf_phys_transform_mul(bmf_phys_transform a, bmf_phys_transform b) {
    bmf_phys_transform t = { bmf_v2_add(bmf_rot_apply(a.rotation, b.position), a.position), bmf_rot_mul(b.rotation, a.rotation) };
    return t;
}

// inverse(a) * b: b expressed in a's local frame (relative pose of two bodies).
static inline bmf_phys_transform bmf_phys_transform_inverse_mul(bmf_phys_transform a, bmf_phys_transform b) {
    bmf_phys_transform t = { bmf_rot_apply_inverse(a.rotation, bmf_v2_sub(b.position, a.position)), bmf_rot_mul(b.rotation, bmf_rot_inverse(a.rotation)) };
    return t;
}

// 1 when hull has 3..8 points, is strictly convex and counter-clockwise, and every vertex is
// farther than BMF_PHYS_LINEAR_SLOP from the line through its neighbors. Cost O(n^2).
b32 bmf_phys_hull_validate(const bmf_phys_hull* hull);

// The polygon moved by transform t (vertices, normals and centroid). O(n).
bmf_phys_polygon bmf_phys_polygon_transform(const bmf_phys_polygon* polygon, bmf_phys_transform t);

// Segment `index` (0-based) of the chain through points[0..count) (count >= 2 open, >= 3 loop),
// with its ghost vertices. A loop also joins points[count - 1] to points[0] (segments 0..count-1);
// an open chain has segments 0..count-2, and its two end ghosts continue the end segments in a
// straight line (no neighbor to catch on). O(1).
bmf_phys_chain_segment bmf_phys_chain_segment_make(const bmf_v2* points, i32 count, b32 loop, i32 index);

// Exact for each shape, including the rounded parts (capsule caps, polygon radius); computed in
// f64 (IEEE basic operations, deterministic) and rounded to f32. density >= 0. O(1) / O(n).
bmf_phys_mass_data bmf_phys_circle_mass(const bmf_phys_circle* circle, f32 density);
bmf_phys_mass_data bmf_phys_capsule_mass(const bmf_phys_capsule* capsule, f32 density);
bmf_phys_mass_data bmf_phys_polygon_mass(const bmf_phys_polygon* polygon, f32 density);
// By type; segments and chain segments have no mass (all zero, center at the segment midpoint).
bmf_phys_mass_data bmf_phys_geometry_mass(const bmf_phys_geometry* geometry, f32 density);


// ---------------------------------------------------------------- bounding boxes
// The tight world-space AABB of a shape placed by t (chain ghosts are not part of the shape).
bmf_aabb bmf_phys_circle_aabb(const bmf_phys_circle* circle, bmf_phys_transform t);
bmf_aabb bmf_phys_capsule_aabb(const bmf_phys_capsule* capsule, bmf_phys_transform t);
bmf_aabb bmf_phys_polygon_aabb(const bmf_phys_polygon* polygon, bmf_phys_transform t);
bmf_aabb bmf_phys_segment_aabb(const bmf_phys_segment* segment, bmf_phys_transform t);
bmf_aabb bmf_phys_geometry_aabb(const bmf_phys_geometry* geometry, bmf_phys_transform t);

// ---------------------------------------------------------------- world storage (1B-03, phys_world.c)
// The arrays bmf_phys_init carves from a BMF_PHYS_DECL's storage, in this order, each 64-byte
// aligned; world->offsets[id] is the array's byte offset from the header. Indexed by pool slot.
typedef enum phys_array_id {
    PHYS_BODY_SLOTS, PHYS_BODY_TRANSFORM, PHYS_BODY_CENTER, PHYS_BODY_LOCAL_CENTER, PHYS_BODY_VELOCITY,
    PHYS_BODY_ANGULAR_VELOCITY, PHYS_BODY_FORCE, PHYS_BODY_TORQUE, PHYS_BODY_MASS, PHYS_BODY_PARAMS,
    PHYS_BODY_FLAGS, PHYS_BODY_USER, PHYS_BODY_FIRST_SHAPE, PHYS_BODY_SHAPE_COUNT,
    PHYS_SHAPE_SLOTS, PHYS_SHAPE_GEOMETRY, PHYS_SHAPE_BODY, PHYS_SHAPE_NEXT, PHYS_SHAPE_MATERIAL,
    PHYS_SHAPE_FILTER, PHYS_SHAPE_FLAGS, PHYS_SHAPE_USER, PHYS_SHAPE_AABB,
    PHYS_JOINT_SLOTS, PHYS_JOINT_DESC, PHYS_JOINT_STATE,
    PHYS_CONTACT_DATA, PHYS_EVENT_DATA,
    PHYS_ARRAY_COUNT
} phys_array_id;

// Bytes of a BMF_PHYS_DECL with these capacities (what sizeof gives: header + storage, rounded
// up to 64). bmf_phys_init asserts the game's sizeof against it. O(1).
i64 phys_decl_size(i32 max_bodies, i32 max_shapes, i32 max_joints, i32 max_contacts);

// ---------------------------------------------------------------- broadphase (1B-04, phys_broad.c)
// Contact margin (m): shapes closer than this get a contact (speculative contacts, 1B-05/1B-06).
#define BMF_PHYS_SPECULATIVE_DISTANCE (4.0f * BMF_PHYS_LINEAR_SLOP)
// A shape whose fattened AABB covers more grid cells than this is tested against every shape
// instead of being put in each of its cells (long ground segments, big static boxes).
enum { PHYS_BROAD_MAX_CELLS_PER_SHAPE = 64 };

typedef struct phys_broad_result {
    u64* pairs;        // (min shape slot << 32) | max shape slot, ascending, unique
    i32 pair_count;
    f32 cell_size;     // the grid cell used (0 when active_count is 0: no grid built)
    i32 large_count;   // shapes tested against all instead of gridded
    i32 active_count;  // shapes on active bodies (1B-10); 0: no pairs, every contact is between inactive bodies
} phys_broad_result;

// Every pair of live shapes whose AABBs, grown by BMF_PHYS_SPECULATIVE_DISTANCE and swept by
// their body's displacement over dt (velocity x dt: speculative contacts for moving bodies), overlap
// and that may collide: different bodies, at least one dynamic body, and the filter rule of
// bmf_phys_filter. Sensors are included (their events need the pairs). Uniform grid of cell
// size world->cell_size (0: twice the median shape size): u64 keys (cell y, cell x, shape slot)
// radix-sorted, pairs from runs of equal cells, then the pair keys sorted and deduplicated.
// Arrays are pushed on `arena` (derived data, rebuilt every step; the caller pops them).
// Deterministic: depends only on the state. O(n log n + candidate pairs); a pair needs a shape on
// an active body (1B-10), so with none it returns after one O(n) pass, and inactive shapes outside
// the box around the active ones' fat boxes are not gridded.
phys_broad_result phys_broadphase(const bmf_phys_world* w, f32 dt, bmf_arena* arena);
// The pair rule alone (filters, body types, same body), for shape slots a and b.
b32 phys_shapes_may_collide(const bmf_phys_world* w, i32 a, i32 b);

// ---------------------------------------------------------------- contacts (1B-05, phys_contact.c)
// The first part of a step: events reset, broadphase (swept over dt) on `arena`, then the sorted
// contact table merged with the sorted pairs: new pairs become contacts, gone pairs end, kept
// pairs keep their warm-start impulses (matched by feature id); BEGIN/END/HIT/SENSOR events in key
// order. Each manifold reaches BMF_PHYS_SPECULATIVE_DISTANCE + dt x the bodies' relative speed,
// so fast bodies get their contact points before they arrive; touching (events, counts) still
// means a point within BMF_PHYS_SPECULATIVE_DISTANCE (sensors: overlap). Pairs of bodies joined
// by a joint without collide_connected, and sensor-sensor pairs, are skipped.
// O(pairs + contacts + joints x new pairs).
void phys_update_contacts(bmf_phys_world* w, f32 dt, bmf_arena* arena);
// Removes every contact of shape slot `shape`, emitting END (or SENSOR_END) for touching ones.
// O(contacts).
void phys_remove_shape_contacts(bmf_phys_world* w, i32 shape);

// ---------------------------------------------------------------- solver (1B-06, phys_solver.c)
// The rest of a step after phys_update_contacts: substeps of velocities, warm start, contact solve
// with soft bias (restitution points still apart bounce inside the substep that closes their gap),
// positions and relax; step-end restitution; impulses back into the contacts; transforms, AABBs;
// forces cleared. Constraint data on `arena`. Only moving bodies (awake dynamic, kinematic) are
// integrated, swept and given new boxes, and constraints need an awake body: sleeping and static
// bodies cost one pass over the bodies; with no active body the islands are not built.
// O(bodies + moving bodies x substeps + contacts x substeps).
void phys_solve(bmf_phys_world* w, f32 dt, bmf_arena* arena);

// ---------------------------------------------------------------- joints (1B-07, phys_joint.c)
// Called by phys_solve only. Prepare pushes one constraint per joint that can move something on
// `arena` (dense joint order) and sets *count; warm start applies the joints' accumulated impulses;
// solve runs every joint once (use_bias 1: with position correction; 0: relax). Impulses
// accumulate in the joint state. O(joints) each.
typedef struct phys_joint_constraint phys_joint_constraint;
phys_joint_constraint* phys_joints_prepare(bmf_phys_world* w, f32 h, bmf_arena* arena, i32* count);
void phys_joints_warm_start(bmf_phys_world* w, phys_joint_constraint* joints, i32 count);
void phys_joints_solve(bmf_phys_world* w, phys_joint_constraint* joints, i32 count, f32 h, f32 inv_h, b32 use_bias);

// ---------------------------------------------------------------- islands and sleeping (1B-10, phys_island.c)
// Called by phys_solve. build: union-find of the dynamic bodies over touching non-sensor contacts
// (table order) and joints (dense order), on `arena`; parent[slot] (-1 for static and kinematic
// bodies), roots the smallest slot. wake: wakes every sleeping body whose island has an awake body
// or touches a moving kinematic body. sleep (after the wake: every island all awake or all asleep):
// updates the sleep timers of the awake bodies, the dynamic ones of `moving` (the moving bodies'
// slots in dense order), and puts islands whose every timer reached time_to_sleep to sleep.
// build and wake: O(bodies + contacts + joints); sleep: O(moving).
i32* phys_islands_build(const bmf_phys_world* w, bmf_arena* arena);
void phys_islands_wake(bmf_phys_world* w, i32* parent, bmf_arena* arena);
void phys_islands_sleep(bmf_phys_world* w, i32* parent, const i32* moving, i32 moving_count, f32 dt, bmf_arena* arena);

// ---------------------------------------------------------------- continuous collision (1B-08, phys_toi.c)
// Called by phys_solve after the substeps, before transforms and AABBs are written: every dynamic
// body of `moving` (the moving bodies' slots in dense order; only awake dynamic ones are swept)
// whose shape moved (translation plus turn) more than half its smallest extent since the
// step-start pose (`start_centers`, `start_rotations`, indexed by body slot, set for the moving
// bodies) is swept against the
// static shapes of its contacts by conservative advancement, then bullets against non-bullet
// moving bodies; a hit puts the body (center and rotation) at the earliest pose
// BMF_PHYS_LINEAR_SLOP short of the surface (velocity kept). Scratch on `arena`. O(moving), plus
// O(shapes) once a body is fast, O(contacts) with an awake bullet, and up to 32 GJK distances
// per fast pair.
void phys_continuous(bmf_phys_world* w, const i32* moving, i32 moving_count, const bmf_v2* start_centers, const bmf_rot* start_rotations, f32 dt,
                     bmf_arena* arena);

// Reflection of a world for the protocol (a BMF_FIELD_PHYS field, src/debug/reflect.c). `rest` is the
// path after the field name: "" (summary object with every body and joint), ".body_count",
// ".shape_count", ".joint_count", ".contact_count", ".event_count", ".events",
// ".contacts_dropped", ".events_dropped", ".gravity", ".step_count", ".awake_count", ".body" / ".shape" /
// ".joint" (all live, in dense order), ".body[i]" / ".body[*]" (i-th live body: an object of all
// properties), ".body[i].<property>", the same for shapes and joints (".joint[i]": world anchors,
// their gap, the angle). Writes one JSON value, or returns an error status with a detail. Read-only.
bmf_reflect_status phys_reflect_get(const bmf_phys_world* w, bmf_str rest, bmf_json_writer* json, char* detail, i32 detail_capacity);
// First NaN or Inf in a live body's position, angle, velocity or angular velocity: writes
// "<name>.body[i].<property>" and returns 1. O(bodies).
b32 phys_reflect_find_nonfinite(const bmf_phys_world* w, const char* name, char* path, i32 path_capacity);

// ---------------------------------------------------------------- distance (1B-02, phys_distance.c)
// Closest points of segments p1..q1 and p2..q2 (either may have zero length: a point).
typedef struct bmf_phys_segment_distance_result {
    bmf_v2 closest1, closest2;   // on the first and the second segment
    f32 fraction1, fraction2;    // closest = p + fraction * (q - p), each in [0, 1]
    f32 distance_squared;
} bmf_phys_segment_distance_result;

// Exact closest points of two segments (for parallel segments: one closest pair, the one nearest
// p1). Deterministic. O(1).
bmf_phys_segment_distance_result bmf_phys_segment_distance(bmf_v2 p1, bmf_v2 q1, bmf_v2 p2, bmf_v2 q2);

// A convex point set plus radius: the input of GJK distance and shape casts. Circle: its center
// (1 point); capsule, segment, chain segment: the 2 endpoints (ghosts excluded); polygon: its
// vertices. Body-local coordinates.
typedef struct bmf_phys_proxy {
    bmf_v2 points[BMF_PHYS_MAX_POLYGON_VERTICES];
    i32 count;    // 1..8
    f32 radius;
} bmf_phys_proxy;

bmf_phys_proxy bmf_phys_proxy_make(const bmf_phys_geometry* geometry);

typedef struct bmf_phys_distance_result {
    bmf_v2 point_a, point_b;   // world witness points (on the surfaces when radii are used)
    bmf_v2 normal;             // world unit vector from A to B; (0, 0) when the cores overlap
    f32 distance;              // >= 0; 0 when the shapes overlap
    i32 iterations;            // GJK iterations used (at most 20)
} bmf_phys_distance_result;

// Distance between two proxies placed by xa and xb (GJK on the point sets, Voronoi-region simplex
// solver, computed in A's frame). use_radii: distance between the rounded surfaces (overlapping
// rounded shapes give distance 0 and both points at the middle); else between the cores. Support
// ties pick the lowest index, so results are deterministic. O(iterations * (na + nb)).
bmf_phys_distance_result bmf_phys_distance(const bmf_phys_proxy* a, bmf_phys_transform xa, const bmf_phys_proxy* b, bmf_phys_transform xb, b32 use_radii);

typedef struct bmf_phys_shape_cast_result {
    bmf_v2 point;      // world contact point at the hit (on A's surface)
    bmf_v2 normal;     // world unit normal from A to B at the hit
    f32 fraction;      // of translation_b, in [0, max_fraction]
    i32 iterations;
    b32 hit;
} bmf_phys_shape_cast_result;

// Sweeps B by translation_b (world, no rotation) against a fixed A: the first fraction at which the
// rounded surfaces come within target_separation (>= 0) of each other, found by conservative
// advancement on GJK distances (never steps past the contact, as the gap is convex in the
// fraction). Converged when the gap is within target_separation + BMF_PHYS_LINEAR_SLOP / 4. Already
// that close at fraction 0: hit at 0. Moving apart or past max_fraction: no hit. At the iteration
// cap (32) it reports a hit only if the gap is under target_separation + BMF_PHYS_LINEAR_SLOP.
bmf_phys_shape_cast_result bmf_phys_shape_cast(const bmf_phys_proxy* a, bmf_phys_transform xa, const bmf_phys_proxy* b, bmf_phys_transform xb,
                                               bmf_v2 translation_b, f32 max_fraction, f32 target_separation);

// ---------------------------------------------------------------- contact manifolds (1B-02, phys_manifold.c)
// Contact points are generated while the surfaces are closer than the speculative distance
// (meters, >= 0), so the solver can stop approaching bodies before they overlap.
#define BMF_PHYS_SPECULATIVE_DISTANCE (4.0f * BMF_PHYS_LINEAR_SLOP)
#define BMF_PHYS_MAX_MANIFOLD_POINTS 2

typedef struct bmf_phys_manifold_point {
    bmf_v2 point;          // world, midway between the two surfaces
    bmf_v2 anchor_a;       // point - A's transform position (world orientation)
    bmf_v2 anchor_b;       // point - B's transform position
    f32 separation;        // gap between the surfaces along the normal; negative = overlap
    f32 normal_impulse;    // warm-start impulses: 0 from the narrowphase, carried by the contact table (1B-05)
    f32 tangent_impulse;
    u32 id;                // feature id, stable while the same features touch (see below)
} bmf_phys_manifold_point;

typedef struct bmf_phys_manifold {
    bmf_v2 normal;   // world unit normal pointing from A to B
    bmf_phys_manifold_point points[BMF_PHYS_MAX_MANIFOLD_POINTS];
    i32 point_count; // 0..2
} bmf_phys_manifold;

// The contact manifold of two shapes placed by xa and xb (body transforms), for every pair of
// shape types except segment/chain against segment/chain (static against static: empty).
// - Circles, capsules and segments against each other: closest points of the core segments; two
//   points when two segments are within about 3 degrees of parallel and overlap.
// - Anything against a polygon: separating axes over the edge normals of both, the reference
//   face is the one with the larger separation (the first polygon's unless the other's is larger
//   by more than BMF_PHYS_LINEAR_SLOP / 2), the incident edge is clipped to the reference face (up
//   to 2 points); when the cores are apart and the closest features are two vertices (not two
//   parallel edges), one point along their connecting line.
// - Chain segments are one-sided: shapes whose center lies behind the segment (right of
//   point1 -> point2) do not collide, and a normal outside the region the ghost vertices allow
//   (a concave or flat joint) is replaced by the face normal, so bodies slide over joints without
//   catching; at a convex joint, normals that belong to the neighbor's face are left to it.
//   Normals within about 3 degrees of the face normal become face contacts (stable resting ids).
// Feature ids (for warm starting; compare them only between manifolds of the same shape pair in
// the same order): rounded pairs 0 (one point) or 0x100 | k (two points, k = end of the second
// segment); clipped points (reference edge << 8) | incident vertex, + 0x10000 when the reference
// edge is not the polygon's (the polygon is taken first when only one shape is a polygon);
// vertex-vertex 0x20000 | (vertex << 8) | vertex; chain face contacts + 0x40000.
// Deterministic. O(na * nb).
bmf_phys_manifold bmf_phys_collide(const bmf_phys_geometry* a, bmf_phys_transform xa, const bmf_phys_geometry* b, bmf_phys_transform xb,
                                   f32 speculative_distance);

#endif // BMF_PHYSICS2D_H
