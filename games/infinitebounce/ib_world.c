// games/infinitebounce/ib_world.c: tuning, content tables, the state block, the RNG, geometry and
// the loadout of the InfiniteBounce port (task 1B-51 stage A). Included by game.c, before ib_gen.c
// and ib_step.c.
//
// Port of the TypeScript original (c:/dev/github/bazimazi/InfiniteBounce, commit 9262bbe):
// content/tune.ts, content/catalog.ts (the tables the simulation reads), content/world.ts,
// sim/types.ts, core/rng.ts, sim/geom.ts and sim/loadout.ts. File and line references in comments
// are into the original.
//
// Units are the original's: pixels (PX_PER_METER = 48), seconds, y DOWN (gravity is +y). The
// numbers are f32 with the framework's deterministic math; parity means the same behavior, not
// the same bits as the original's doubles. Integer hashing (Mulberry32) is bit-exact, and so are
// integer picks from it (floor(next * n) is computed exactly in integers), so a seed picks the same
// modules as in the original.
//
// Data layout (D-21): no pointers in the state. Chunks hold index ranges into dense
// struct-of-arrays pools (platforms, hazards, enemies, pickups, zones, signs). Chunks are appended
// at the end and culled from the front, so every pool stays ordered by chunk and iterating a pool
// in index order is the original's `for chunk of chunks: for p of chunk.platforms`.
// bmf-lint: sim

#include "bmf.h"

// ---------------------------------------------------------------- tuning (content/tune.ts)
static const f32 IB_FIXED_DT = 1.0f / 120.0f;   // the original's step; the game runs at 120 Hz
static const f32 IB_RADIUS = 16.0f;
static const f32 IB_GRAVITY = 1680.0f;
static const f32 IB_MAX_FALL = 1720.0f;
static const f32 IB_MIN_BOUNCE = 760.0f;
static const f32 IB_MAX_BOUNCE = 1240.0f;
static const f32 IB_RESTITUTION = 0.8f;
static const f32 IB_GROUND_ACCEL = 2500.0f;
static const f32 IB_AIR_ACCEL = 1180.0f;
static const f32 IB_BRAKE = 1550.0f;
static const f32 IB_BRAKE_V = 1.4f;
static const f32 IB_AIR_BRAKE = 0.58f;
static const f32 IB_DRAG = 0.18f;
static const f32 IB_AIR_DRAG = 0.035f;
static const f32 IB_MAX_VX = 1040.0f;
static const f32 IB_BOUNCE_KICK = 270.0f;
static const f32 IB_WALL_RESTITUTION = 0.9f;
static const f32 IB_WALL_POP = 150.0f;
static const f32 IB_WALL_SKILL = 90.0f;
static const f32 IB_DASH_IMPULSE = 680.0f;
static const f32 IB_DASH_UP = 160.0f;
static const f32 IB_DASH_CD = 0.92f;
static const f32 IB_DASH_TIME = 0.13f;
static const f32 IB_GRACE = 0.45f;
static const f32 IB_KILL_DROP = 580.0f;
static const f32 IB_PICKUP_RADIUS = 26.0f;
static const f32 IB_NEAR_DIST = 32.0f;
static const f32 IB_CHAIN_GRACE = 2.15f;
static const f32 IB_SEGMENT = 820.0f;
static const f32 IB_PX_PER_METER = 48.0f;

// Paces (Difficulty) and their multipliers (tune.ts:49-55).
enum { IB_PACE_RELAXED, IB_PACE_NORMAL, IB_PACE_HARD, IB_PACE_EXTREME, IB_PACE_MASTER, IB_PACE_COUNT };
typedef struct ib_pace { f32 gravity, min_bounce, air, max_vx, brake, promise, diff; } ib_pace;
static const ib_pace IB_PACES[IB_PACE_COUNT] = {
    { 0.9f, 1.1f, 1.22f, 0.86f, 1.2f, 0.82f, 0.62f },
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
    { 1.04f, 0.98f, 0.9f, 1.06f, 0.94f, 1.05f, 1.12f },
    { 1.08f, 0.96f, 0.82f, 1.12f, 0.88f, 1.08f, 1.22f },
    { 1.1f, 0.94f, 0.76f, 1.18f, 0.84f, 1.1f, 1.32f },
};
static const char* const IB_PACE_NAMES[IB_PACE_COUNT] = { "Relaxed", "Normal", "Hard", "Extreme", "Master" };

// ---------------------------------------------------------------- enumerations (sim/types.ts)
enum {
    IB_PLAT_NORMAL, IB_PLAT_SUPER, IB_PLAT_WEAK, IB_PLAT_STICKY, IB_PLAT_ICE, IB_PLAT_BUMPER, IB_PLAT_MOVING,
    IB_PLAT_COLLAPSING, IB_PLAT_LAUNCH, IB_PLAT_MAGNETIC, IB_PLAT_CONVEYOR, IB_PLAT_CLOUD, IB_PLAT_ONEWAY, IB_PLAT_WALL,
    IB_PLAT_KIND_COUNT
};
enum { IB_ROUTE_SAFE, IB_ROUTE_NORMAL, IB_ROUTE_EXPERT };
enum { IB_AXIS_X, IB_AXIS_Y };
enum { IB_HAZ_SPIKES, IB_HAZ_LASER, IB_HAZ_CRUSHER, IB_HAZ_LAVA, IB_HAZ_SWEEP };
enum { IB_ENEMY_HOPPER, IB_ENEMY_WISP, IB_ENEMY_SHARD };
enum { IB_PICK_GEM, IB_PICK_ECHO, IB_PICK_SHIELD, IB_PICK_DASH, IB_PICK_FRAGMENT, IB_PICK_LOOP };
enum { IB_ZONE_WIND, IB_ZONE_UPDRAFT, IB_ZONE_LOWGRAV, IB_ZONE_FLIPGRAV, IB_ZONE_GLIDE };
enum {
    IB_DEATH_NONE, IB_DEATH_FALLEN, IB_DEATH_LOST, IB_DEATH_OVERSPEED, IB_DEATH_SPIKES, IB_DEATH_COLLISION,
    IB_DEATH_CRUSHED, IB_DEATH_LASER, IB_DEATH_SWEEP, IB_DEATH_LAVA, IB_DEATH_COUNT
};
enum { IB_STATE_STABLE, IB_STATE_ACCEL, IB_STATE_HIGH, IB_STATE_CRITICAL, IB_STATE_BRAKE, IB_STATE_AIR, IB_STATE_WALL, IB_STATE_DASH };

enum {
    IB_BIOME_MEADOW, IB_BIOME_INDUSTRIAL, IB_BIOME_SKY, IB_BIOME_NEON, IB_BIOME_CAVERN, IB_BIOME_INFERNO,
    IB_BIOME_VOID, IB_BIOME_MACHINE, IB_BIOME_COSMIC, IB_BIOME_INFINITE, IB_BIOME_COUNT
};

// Chunk modules (generator.ts author()). IB_MOD_PRACTICE is the practice yard (later stage).
enum {
    IB_MOD_TUTORIAL0, IB_MOD_TUTORIAL1, IB_MOD_TUTORIAL2, IB_MOD_BRIDGE, IB_MOD_STRAIGHT, IB_MOD_GAPS, IB_MOD_STAIRS,
    IB_MOD_SPLIT, IB_MOD_PADS, IB_MOD_ICE, IB_MOD_SUPER, IB_MOD_HOP, IB_MOD_WISP, IB_MOD_CHASM, IB_MOD_SHRINE,
    IB_MOD_BELT, IB_MOD_CRUSHER, IB_MOD_PIPES, IB_MOD_PISTONS, IB_MOD_PURSUIT, IB_MOD_CLOUDS, IB_MOD_UPDRAFT,
    IB_MOD_WIND, IB_MOD_ISLANDS, IB_MOD_LASERS, IB_MOD_TRAFFIC, IB_MOD_RAILS, IB_MOD_SHARD, IB_MOD_WALLS,
    IB_MOD_ZIGZAG, IB_MOD_COLLAPSE, IB_MOD_LAVA, IB_MOD_LAUNCH, IB_MOD_GRAV, IB_MOD_FLIP, IB_MOD_LOWGRAV,
    IB_MOD_BUMPER, IB_MOD_PRACTICE, IB_MOD_COUNT
};
static const char* const IB_MODULE_NAMES[IB_MOD_COUNT] = {
    "tutorial0", "tutorial1", "tutorial2", "bridge", "straight", "gaps", "stairs", "split", "pads", "ice", "super",
    "hop", "wisp", "chasm", "shrine", "belt", "crusher", "pipes", "pistons", "pursuit", "clouds", "updraft", "wind",
    "islands", "lasers", "traffic", "rails", "shard", "walls", "zigzag", "collapse", "lava", "launch", "grav", "flip",
    "lowgrav", "bumper", "practice",
};

// Per-biome module pools (generator.ts:7-18), in the original's order (picks index into them).
enum { IB_POOL_MAX = 12 };
static const i32 IB_POOL_SIZE[IB_BIOME_COUNT] = { 11, 9, 7, 7, 6, 6, 5, 7, 6, 8 };
static const u8 IB_POOLS[IB_BIOME_COUNT][IB_POOL_MAX] = {
    { IB_MOD_STRAIGHT, IB_MOD_GAPS, IB_MOD_STAIRS, IB_MOD_SPLIT, IB_MOD_PADS, IB_MOD_ICE, IB_MOD_SUPER, IB_MOD_HOP, IB_MOD_WISP, IB_MOD_CHASM, IB_MOD_SHRINE },
    { IB_MOD_STRAIGHT, IB_MOD_GAPS, IB_MOD_BELT, IB_MOD_CRUSHER, IB_MOD_PIPES, IB_MOD_PISTONS, IB_MOD_SPLIT, IB_MOD_HOP, IB_MOD_PURSUIT },
    { IB_MOD_STRAIGHT, IB_MOD_CLOUDS, IB_MOD_UPDRAFT, IB_MOD_WIND, IB_MOD_ISLANDS, IB_MOD_CHASM, IB_MOD_WISP },
    { IB_MOD_STRAIGHT, IB_MOD_LASERS, IB_MOD_TRAFFIC, IB_MOD_RAILS, IB_MOD_SPLIT, IB_MOD_PADS, IB_MOD_SHARD },
    { IB_MOD_STRAIGHT, IB_MOD_WALLS, IB_MOD_ZIGZAG, IB_MOD_PADS, IB_MOD_HOP, IB_MOD_WISP },
    { IB_MOD_STRAIGHT, IB_MOD_COLLAPSE, IB_MOD_LAVA, IB_MOD_LAUNCH, IB_MOD_GAPS, IB_MOD_SHARD },
    { IB_MOD_STRAIGHT, IB_MOD_GRAV, IB_MOD_FLIP, IB_MOD_PADS, IB_MOD_ISLANDS },
    { IB_MOD_CRUSHER, IB_MOD_LASERS, IB_MOD_WALLS, IB_MOD_PISTONS, IB_MOD_SPLIT, IB_MOD_PURSUIT, IB_MOD_SHARD },
    { IB_MOD_LOWGRAV, IB_MOD_BUMPER, IB_MOD_ISLANDS, IB_MOD_CHASM, IB_MOD_WISP, IB_MOD_SUPER },
    { IB_MOD_PADS, IB_MOD_WALLS, IB_MOD_LASERS, IB_MOD_WIND, IB_MOD_COLLAPSE, IB_MOD_SPLIT, IB_MOD_SHARD, IB_MOD_ZIGZAG },
};

// Chunk tags (lessons, world.ts LESSONS). Kept as a bit set in the state; chunks also keep their
// tags in insertion order (lessons() announces them in that order).
enum {
    IB_TAG_STEER, IB_TAG_LAND, IB_TAG_BRAKE, IB_TAG_DASH, IB_TAG_SPLIT, IB_TAG_WALL, IB_TAG_ENEMY, IB_TAG_ICE,
    IB_TAG_CRUSHER, IB_TAG_LASER, IB_TAG_WIND, IB_TAG_GRAVITY, IB_TAG_COLLAPSE, IB_TAG_PURSUIT, IB_TAG_LAUNCH,
    IB_TAG_CONVEYOR, IB_TAG_RECOVERED, IB_TAG_COUNT
};
static const char* const IB_LESSONS[IB_TAG_COUNT] = {
    "A and D steer. The ball does not walk - it commits.",
    "Land near the middle of a platform for a perfect.",
    "Hold S to brake. The faster you are, the longer it takes.",
    "Space dashes along your steer. Save it for a real gap.",
    "The low road is safe. Gold trim is a wager.",
    "Steer into a wall and the rebound sharpens.",
    "Bounce on creatures. Shards are not steps.",
    "Ice keeps speed. Brake before you need the next landing.",
    "Crushers show their timing. Wait in the open, then cross.",
    "Lasers glow before they burn. The gap is crossable in the quiet.",
    "Wind is a force. Aim through it, not against the picture.",
    "In the violet band, down flips. The floor is overhead.",
    "That floor is leaving. Bounce onward.",
    "A sweep is coming. Standing still is the only way it wins.",
    "Launch pads spend your arc. The landing is wide - commit.",
    "Belts donate speed. Spend it, or brake it, on purpose.",
    0,   // recovered: no lesson
};

// Sign texts (presentation; the generator places them with an id).
enum {
    IB_SIGN_STEER, IB_SIGN_LAND_CENTER, IB_SIGN_BRAKE_DASH, IB_SIGN_ROAD_CHANGES, IB_SIGN_ECHO_LEFT, IB_SIGN_WAIT_CROSS,
    IB_SIGN_KEEP_MOVING, IB_SIGN_HEADWIND, IB_SIGN_CROSS_QUIET, IB_SIGN_LIGHT_GRAVITY, IB_SIGN_VIOLET_BAND,
    IB_SIGN_PRACTICE, IB_SIGN_ICE, IB_SIGN_HOPPER, IB_SIGN_LOOP, IB_SIGN_COUNT
};
static const char* const IB_SIGN_TEXTS[IB_SIGN_COUNT] = {
    "Steer", "Land center", "Brake with S - Dash with Space", "The road changes", "An echo was left here",
    "Wait, then cross", "Keep moving", "Headwind", "Cross on the quiet", "Light gravity", "Violet band flips down",
    "Practice yard - fall and you return", "Ice", "Bounce the hopper", "Touch to loop",
};

// Biome names and lines (catalog.ts BIOME_COPY), for choice cards and banners.
static const char* const IB_BIOME_NAMES[IB_BIOME_COUNT] = {
    "Meadow", "Industrial", "Sky", "Neon City", "Caverns", "Inferno", "Void", "Machine Core", "Cosmic", "Infinite",
};
static const char* const IB_BIOME_LINES[IB_BIOME_COUNT] = {
    "Soft ground. Learn the arc.", "Belts, pistons, crushers.", "Wind, clouds, long air.", "Lasers and moving lanes.",
    "Walls close in.", "Collapse and launch.", "Gravity becomes a choice.", "Several systems at once.",
    "Strange, generous physics.", "The late road.",
};

// Cores (catalog.ts CORES): only the numbers the loadout reads.
enum { IB_CORE_BALANCED, IB_CORE_AGILE, IB_CORE_HEAVY, IB_CORE_ELASTIC, IB_CORE_MAGNETIC, IB_CORE_VOLATILE, IB_CORE_COUNT };
typedef struct ib_core_def { f32 gravity, bounce, accel, air, brake, max_vx, dash, magnet; b32 is_volatile; } ib_core_def;
static const ib_core_def IB_CORES[IB_CORE_COUNT] = {
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0 },
    { 1.02f, 0.94f, 1.16f, 1.42f, 1.12f, 0.9f, 1.05f, 0.0f, 0 },
    { 1.08f, 0.9f, 0.8f, 0.62f, 0.7f, 1.18f, 0.92f, 0.0f, 0 },
    { 0.94f, 1.2f, 0.86f, 1.12f, 1.0f, 0.94f, 1.0f, 0.0f, 0 },
    { 1.0f, 0.98f, 1.0f, 1.05f, 1.0f, 1.0f, 1.0f, 1.0f, 0 },
    { 1.04f, 1.06f, 1.04f, 0.92f, 0.86f, 1.06f, 1.18f, 0.0f, 1 },
};

// Workshop modules (ModuleId) and mutators.
enum { IB_MODULE_MOMENTUM, IB_MODULE_BOUNCE, IB_MODULE_SPEED, IB_MODULE_BRAKE, IB_MODULE_COMBO, IB_MODULE_RISK, IB_MODULE_WALL, IB_MODULE_MAGNET, IB_MODULE_COUNT };
enum { IB_MUTATOR_NONE, IB_MUTATOR_TAILWIND, IB_MUTATOR_HEAVY, IB_MUTATOR_NODASH, IB_MUTATOR_GLASS, IB_MUTATOR_COUNT };

// Run upgrades (catalog.ts UPGRADES), in the original's order: choice cards draw from this list.
enum {
    IB_UP_MOMENTUM, IB_UP_SPRING, IB_UP_AIR, IB_UP_DASH2, IB_UP_DASHFAST, IB_UP_WALL, IB_UP_MAGNET, IB_UP_BARRIER,
    IB_UP_PHASE, IB_UP_ENEMY, IB_UP_RISK, IB_UP_GLIDE, IB_UP_BRAKE, IB_UP_KEEPER, IB_UP_HEAVY, IB_UP_ECHO, IB_UP_BREATH,
    IB_UP_COUNT
};
static const char* const IB_UPGRADE_TITLES[IB_UP_COUNT] = {
    "Keep the Line", "Spring Soul", "Air Carve", "Second Dash", "Short Fuse", "Wall Singer", "Gather", "Barrier",
    "Phase Step", "Enemy Step", "Bright Edge", "Low Orbit", "Hard Stop", "Long Phrase", "Heavy Landing", "Echo Cache", "Breath",
};
static const char* const IB_UPGRADE_BODIES[IB_UP_COUNT] = {
    "Landings preserve more horizontal speed. Brakes soften.",
    "Higher bounces. You commit to the arc sooner.",
    "Much stronger steering while airborne.",
    "Two dash charges. The cooldown still matters.",
    "Dash recharges faster.",
    "Skilled wall hits return more speed and a small pop.",
    "Pickups drift toward you.",
    "Survive the next solid hit. One charge.",
    "A dashing ball slips through hazards for a blink.",
    "Enemy bounces launch harder and refund a little dash.",
    "Near misses and perfects score more. Flow decays faster.",
    "Gentler gravity. Hang time grows, and so do your mistakes.",
    "Stronger brakes, lower top speed.",
    "Flow stays up longer. Raw distance pays slightly less.",
    "Fast, centered landings detonate extra score.",
    "A small purse of echoes. The bounce is unchanged.",
    "The next stretches of road widen and slow down.",
};

static const char* const IB_DEATH_TITLES[IB_DEATH_COUNT] = {
    "", "Fallen", "Lost momentum", "Overspeed", "Spikes", "Collision", "Crushed", "Laser", "Sweep", "Lava",
};
static const char* const IB_DEATH_LINES[IB_DEATH_COUNT] = {
    "", "The landing was somewhere else.", "The arc ran out before the road did.",
    "The correction needed more road than you had.", "Too close to the teeth.",
    "That one could not be used as a step.", "The machine kept its rhythm.", "The light was not a path.",
    "The wave caught the pause.", "The floor gave up.",
};
enum { IB_FRAGMENT_COUNT = 6 };   // catalog.ts FRAGMENTS

// ---------------------------------------------------------------- capacities
// Chunks are built 2400 px ahead of the ball and culled 900 px behind it (generator.ts:817-830).
// The shortest chunk the generator makes is about 690 px wide, so at most about 7 chunks are live;
// 16 leaves room. A full chunk table stops appending (deterministic) and counts it in
// `chunk_overflows`; it never happens in the goldens.
// Per chunk, the builder's limits are provable from author(): at most 12 safe pads authored (the
// practice yard), 17 more from close(), 2 above-route pads and 2 walls (< 32 platforms); pits() adds
// at most one hazard per safe gap plus one authored (< 32). The pools hold MAX_CHUNKS full chunks,
// so they never overflow.
enum {
    IB_MAX_CHUNKS = 16,
    IB_CHUNK_PLATFORMS = 32, IB_CHUNK_HAZARDS = 32, IB_CHUNK_ENEMIES = 4, IB_CHUNK_PICKUPS = 4, IB_CHUNK_ZONES = 2,
    IB_CHUNK_SIGNS = 6, IB_CHUNK_TAGS = 6,
    IB_MAX_PLATFORMS = IB_MAX_CHUNKS * IB_CHUNK_PLATFORMS,
    IB_MAX_HAZARDS = IB_MAX_CHUNKS * IB_CHUNK_HAZARDS,
    IB_MAX_ENEMIES = IB_MAX_CHUNKS * IB_CHUNK_ENEMIES,
    IB_MAX_PICKUPS = IB_MAX_CHUNKS * IB_CHUNK_PICKUPS,
    IB_MAX_ZONES = IB_MAX_CHUNKS * IB_CHUNK_ZONES,
    IB_MAX_SIGNS = IB_MAX_CHUNKS * IB_CHUNK_SIGNS,
    IB_RECENT_MODULES = 4,
    IB_GHOST_SAMPLES = 2400,   // step.ts: samples kept during a run
};

// ---------------------------------------------------------------- the state block
typedef struct ib_mods {   // types.ts Mods
    f32 gravity, bounce, min_bounce, max_bounce, accel, air, brake, max_vx, dash_impulse;
    i32 dash_charges;
    f32 dash_cd, wall, wall_pop, magnet, flow_decay, score, near, friction_keep;
    b32 phase;
    f32 enemy_bounce;
    b32 enemy_dash, heavy_landing;
    f32 control, promise;
} ib_mods;

typedef struct ib_ball {   // types.ts Ball. x, y and vx, vy stay adjacent (reflected as v2).
    f32 x, y;
    f32 vx, vy;
    f32 px, py;            // position at the start of the step
    f32 r, spin, last_bounce, squash;
    i32 state;             // IB_STATE_*
    i32 surface;           // IB_PLAT_*: the kind last bounced on
} ib_ball;

typedef struct ib_stats {   // types.ts RunStats
    i32 bounces, perfects, walls, enemies, dashes, nears, pickups;
    f32 max_speed;          // m/s
    f32 max_chain;
    b32 steered, braked, saw_split;
    f32 distance, time;
} ib_stats;

// RunConfig: what meta progression decides before a run. Stage A uses the defaults (Normal pace,
// balanced core, no mutator, no modules, no meta records); the fields are here so meta can plug in.
typedef struct ib_config {
    u32 seed;
    i32 pace;               // IB_PACE_*
    i32 core;               // IB_CORE_*
    i32 mutator;            // IB_MUTATOR_*
    b32 practice, tutorial, gravity_ability;
    u32 modules;            // bit per IB_MODULE_*
    i32 module_levels[IB_MODULE_COUNT];   // tuning Mk per module (1 when 0)
    u32 seen;               // bit per IB_TAG_* already taught
    u32 visited;            // bit per IB_BIOME_*
    i32 lifetime_perfects, lifetime_walls, fragments;
    f32 best_chain, best_distance, personal_best;
} ib_config;

enum { IB_CHOICE_NONE, IB_CHOICE_UPGRADE, IB_CHOICE_BIOME };

// Event bits of the last step (the original's SimEvent list, reduced to what presentation reads:
// camera trauma and punch-in). The simulation writes them and never reads them.
enum {
    IB_EVENT_BOUNCE = 1u << 0, IB_EVENT_PERFECT = 1u << 1, IB_EVENT_FAST = 1u << 2, IB_EVENT_SPRING = 1u << 3,
    IB_EVENT_WALL = 1u << 4, IB_EVENT_WALL_SKILL = 1u << 5, IB_EVENT_ENEMY = 1u << 6, IB_EVENT_DASH = 1u << 7,
    IB_EVENT_NEAR = 1u << 8, IB_EVENT_SHIELD = 1u << 9, IB_EVENT_DEATH = 1u << 10, IB_EVENT_FLOW = 1u << 11,
    IB_EVENT_RESPAWN = 1u << 12, IB_EVENT_PICKUP = 1u << 13, IB_EVENT_BIOME = 1u << 14, IB_EVENT_RECORD = 1u << 15,
};

// Banners the presentation shows (the original's 'banner' events, kept as the last one).
enum { IB_BANNER_NONE, IB_BANNER_LESSON, IB_BANNER_FLOW, IB_BANNER_BIOME, IB_BANNER_GRAVITY, IB_BANNER_FRAGMENT, IB_BANNER_RECORD, IB_BANNER_SHIELD };

typedef struct ib_sim {
    ib_config config;
    i32 steps;              // fixed steps taken; time = steps * IB_FIXED_DT (no accumulated drift)
    f32 time;
    f32 distance;           // m
    f32 score;
    f32 chain;              // fractional: it decays continuously
    f32 flow, flow_idle;
    i32 echoes, shield;
    f32 invuln, grace;
    f32 dash_cd;
    i32 dash_charges;
    f32 dash_timer;
    b32 dash_held;
    f32 grav_cd, grav_timer;
    b32 grav_held;
    ib_mods mods;
    ib_ball ball;
    u32 run_rng, world_rng; // Mulberry32 states
    i32 next_id;
    b32 dead;
    i32 death;              // IB_DEATH_*
    i32 biome;
    u32 visited;            // bit per biome
    u32 seen;               // bit per tag
    i32 recent_count;
    i32 recent_modules[IB_RECENT_MODULES];
    i32 segment;
    f32 next_upgrade_at;    // m
    i32 relief;
    i32 choice_kind;        // IB_CHOICE_*
    i32 choice_count;
    i32 choice_cards[3];    // IB_UP_* or IB_BIOME_*
    i32 pending_fork_count; // 0 = no fork pending
    i32 pending_fork[3];
    f32 fork_x;
    u32 run_upgrades;       // bit per IB_UP_*
    ib_stats stats;
    f32 start_x, personal_best;
    b32 announced_record;
    i32 fragments_found;
    f32 stuck;
    i32 inside_chunk, serial, milestone_chain;
    f32 low_speed_time;
    i32 fallbacks;          // chunks rebuilt as 'straight' because validateChunk refused them
    i32 chunk_overflows;    // appends refused because the chunk table was full (expected 0)
    i32 respawns;           // practice returns to the yard start
    u32 events;             // IB_EVENT_* of this tick (cleared by the game before each tick)
    i32 last_pickup_kind;   // the pickup of the last IB_EVENT_PICKUP (presentation reads it)
    f32 last_pickup_value;
    // The ghost of this run (step.ts ghost): a sample every 0.1 s, for the personal-best ghost.
    f32 ghost_acc;
    i32 ghost_count;
    f32 ghost_t[IB_GHOST_SAMPLES], ghost_x[IB_GHOST_SAMPLES], ghost_y[IB_GHOST_SAMPLES];
    // The last banner (presentation reads it; the original pushes a 'banner' event).
    i32 banner_kind, banner_arg;
    f32 banner_time;

    // Chunks (dense, ordered by x).
    i32 chunk_count;
    i32 chunk_index[IB_MAX_CHUNKS];         // serial
    f32 chunk_x[IB_MAX_CHUNKS], chunk_w[IB_MAX_CHUNKS], chunk_floor_y[IB_MAX_CHUNKS], chunk_exit_y[IB_MAX_CHUNKS];
    i32 chunk_biome[IB_MAX_CHUNKS], chunk_module[IB_MAX_CHUNKS];
    f32 chunk_difficulty[IB_MAX_CHUNKS];
    i32 chunk_tag_count[IB_MAX_CHUNKS];
    u8 chunk_tags[IB_MAX_CHUNKS * IB_CHUNK_TAGS];
    i32 chunk_platform_first[IB_MAX_CHUNKS], chunk_platform_count[IB_MAX_CHUNKS];
    i32 chunk_hazard_first[IB_MAX_CHUNKS], chunk_hazard_count[IB_MAX_CHUNKS];
    i32 chunk_enemy_first[IB_MAX_CHUNKS], chunk_enemy_count[IB_MAX_CHUNKS];
    i32 chunk_pickup_first[IB_MAX_CHUNKS], chunk_pickup_count[IB_MAX_CHUNKS];
    i32 chunk_zone_first[IB_MAX_CHUNKS], chunk_zone_count[IB_MAX_CHUNKS];
    i32 chunk_sign_first[IB_MAX_CHUNKS], chunk_sign_count[IB_MAX_CHUNKS];

    // Platforms (types.ts Platform).
    i32 platform_count;
    i32 platform_id[IB_MAX_PLATFORMS];
    f32 platform_x[IB_MAX_PLATFORMS], platform_y[IB_MAX_PLATFORMS], platform_w[IB_MAX_PLATFORMS], platform_h[IB_MAX_PLATFORMS];
    i32 platform_kind[IB_MAX_PLATFORMS], platform_route[IB_MAX_PLATFORMS], platform_axis[IB_MAX_PLATFORMS];
    f32 platform_phase[IB_MAX_PLATFORMS], platform_amp[IB_MAX_PLATFORMS], platform_freq[IB_MAX_PLATFORMS];
    f32 platform_conveyor[IB_MAX_PLATFORMS], platform_collapse_delay[IB_MAX_PLATFORMS];
    b32 platform_collapsed[IB_MAX_PLATFORMS];
    f32 platform_fall_y[IB_MAX_PLATFORMS], platform_fall_v[IB_MAX_PLATFORMS], platform_touched_at[IB_MAX_PLATFORMS];
    f32 platform_bumper_angle[IB_MAX_PLATFORMS], platform_flash[IB_MAX_PLATFORMS];

    // Hazards. close_call / resolved replace the original's closeCalls / resolvedMiss id lists
    // (ids are unique, so a flag on the hazard is the same set).
    i32 hazard_count;
    i32 hazard_id[IB_MAX_HAZARDS], hazard_kind[IB_MAX_HAZARDS];
    f32 hazard_x[IB_MAX_HAZARDS], hazard_y[IB_MAX_HAZARDS], hazard_w[IB_MAX_HAZARDS], hazard_h[IB_MAX_HAZARDS];
    f32 hazard_phase[IB_MAX_HAZARDS], hazard_freq[IB_MAX_HAZARDS], hazard_amp[IB_MAX_HAZARDS], hazard_speed[IB_MAX_HAZARDS];
    b32 hazard_close_call[IB_MAX_HAZARDS], hazard_resolved[IB_MAX_HAZARDS];

    // Enemies.
    i32 enemy_count;
    i32 enemy_id[IB_MAX_ENEMIES], enemy_kind[IB_MAX_ENEMIES];
    f32 enemy_x[IB_MAX_ENEMIES], enemy_y[IB_MAX_ENEMIES], enemy_r[IB_MAX_ENEMIES];
    f32 enemy_origin_x[IB_MAX_ENEMIES], enemy_origin_y[IB_MAX_ENEMIES];
    f32 enemy_amp[IB_MAX_ENEMIES], enemy_freq[IB_MAX_ENEMIES], enemy_phase[IB_MAX_ENEMIES];
    f32 enemy_flash[IB_MAX_ENEMIES], enemy_cooldown[IB_MAX_ENEMIES];

    // Pickups.
    i32 pickup_count;
    i32 pickup_id[IB_MAX_PICKUPS], pickup_kind[IB_MAX_PICKUPS];
    f32 pickup_x[IB_MAX_PICKUPS], pickup_y[IB_MAX_PICKUPS];
    b32 pickup_taken[IB_MAX_PICKUPS];
    f32 pickup_value[IB_MAX_PICKUPS], pickup_bob[IB_MAX_PICKUPS];

    // Zones.
    i32 zone_count;
    i32 zone_id[IB_MAX_ZONES], zone_kind[IB_MAX_ZONES];
    f32 zone_x[IB_MAX_ZONES], zone_y[IB_MAX_ZONES], zone_w[IB_MAX_ZONES], zone_h[IB_MAX_ZONES];
    f32 zone_vx[IB_MAX_ZONES], zone_vy[IB_MAX_ZONES], zone_grav_mul[IB_MAX_ZONES];

    // Signs (presentation text placed by the generator).
    i32 sign_count;
    f32 sign_x[IB_MAX_SIGNS], sign_y[IB_MAX_SIGNS];
    i32 sign_text[IB_MAX_SIGNS];
} ib_sim;

// The per-step input (types.ts InputFrame): x in -1..1, y -1 = up (dash pops upward). dash and
// grav are edges (the original queues them on key down).
typedef struct ib_input {
    f32 x, y;
    b32 brake, dash, grav;
} ib_input;

// ---------------------------------------------------------------- RNG (core/rng.ts): Mulberry32
// Bit-exact with the original: u32 wrapping adds and multiplies are Math.imul's int32 bits.
static inline u32 ib_rng_next_u32(u32* state) {
    *state = *state + 0x6d2b79f5u;
    u32 s = *state;
    u32 t = (s ^ (s >> 15)) * (s | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return t ^ (t >> 14);
}

// next() as an f32 in [0, 1): the top 24 bits (the original's u32 / 2^32 rounded to f32 could
// reach 1.0).
static inline f32 ib_rng_next(u32* state) {
    u32 u = ib_rng_next_u32(state);
    return (f32)(u >> 8) * (1.0f / 16777216.0f);
}

// floor(next() * n) exactly as the original's doubles give it: u / 2^32 * n is exact in a double.
static inline i32 ib_rng_index(u32* state, i32 n) {
    u32 u = ib_rng_next_u32(state);
    return (i32)(((u64)u * (u64)n) >> 32);
}

// ---------------------------------------------------------------- small math (core/math.ts)
static inline f32 ib_clamp(f32 v, f32 a, f32 b) { return bmf_fmaxf(a, bmf_fminf(b, v)); }
static inline f32 ib_lerp(f32 a, f32 b, f32 t) { return a + (b - a) * t; }
static inline f32 ib_sign(f32 n) { return n < 0.0f ? -1.0f : n > 0.0f ? 1.0f : 0.0f; }
static inline f32 ib_hypot(f32 x, f32 y) { return bmf_sqrtf(x * x + y * y); }
static inline b32 ib_finite(f32 x) { return x == x && bmf_fabsf(x) <= BMF_F32_MAX; }

// FNV-1a over bytes (core/math.ts fnv1a; the daily seed hashes ASCII text, so bytes = UTF-16 units).
static u32 ib_fnv1a(const char* text, i32 length) {
    u32 h = 2166136261u;
    for (i32 i = 0; i < length; i++) {
        h ^= (u8)text[i];
        h *= 16777619u;
    }
    return h;
}

// ---------------------------------------------------------------- tune.ts helpers
static f32 ib_hang_time(f32 vy, f32 g) { return (2.0f * vy) / g; }

// Largest gap the safe route may ask for, clearable while rolling, not sprinting.
static f32 ib_safe_gap_limit(i32 pace) {
    const ib_pace* m = &IB_PACES[pace];
    f32 hang = ib_hang_time(IB_MIN_BOUNCE * m->min_bounce, IB_GRAVITY * m->gravity);
    f32 vx = 265.0f * m->promise;
    return hang * vx * 0.8f;
}

// How high the next safe platform may sit above the previous one.
static f32 ib_safe_rise_limit(i32 kind, i32 pace) {
    f32 bounce_mul = kind == IB_PLAT_SUPER ? 1.22f
                   : kind == IB_PLAT_LAUNCH ? 1.34f
                   : kind == IB_PLAT_WEAK || kind == IB_PLAT_STICKY ? 0.58f
                   : kind == IB_PLAT_CLOUD ? 0.88f : 1.0f;
    const ib_pace* m = &IB_PACES[pace];
    f32 vy = IB_MIN_BOUNCE * m->min_bounce * bounce_mul;
    f32 g = IB_GRAVITY * m->gravity;
    return (vy * vy) / (2.0f * g) * 0.6f;
}

static f32 ib_expert_gap_limit(i32 pace) {
    const ib_pace* m = &IB_PACES[pace];
    f32 hang = ib_hang_time(IB_MIN_BOUNCE * 1.05f * m->min_bounce, IB_GRAVITY * m->gravity);
    return IB_MAX_VX * m->max_vx * 0.62f * hang * 0.78f;
}

// ---------------------------------------------------------------- geometry (sim/geom.ts)
typedef struct ib_rect { f32 x, y, w, h; } ib_rect;

static ib_rect ib_platform_rect(const ib_sim* s, i32 p, f32 time) {
    ib_rect r = { s->platform_x[p], s->platform_collapsed[p] ? s->platform_fall_y[p] : s->platform_y[p], s->platform_w[p], s->platform_h[p] };
    if (s->platform_kind[p] == IB_PLAT_MOVING && !s->platform_collapsed[p]) {
        f32 o = bmf_sinf(time * s->platform_freq[p] + s->platform_phase[p]) * s->platform_amp[p];
        if (s->platform_axis[p] == IB_AXIS_X) r.x += o;
        else r.y += o;
    }
    return r;
}

static bmf_v2 ib_platform_velocity(const ib_sim* s, i32 p, f32 time, f32 dt) {
    if (s->platform_kind[p] != IB_PLAT_MOVING || dt <= 0.0f) return bmf_v2_make(0.0f, 0.0f);
    ib_rect a = ib_platform_rect(s, p, time);
    ib_rect b = ib_platform_rect(s, p, time - dt);
    return bmf_v2_make((a.x - b.x) / dt, (a.y - b.y) / dt);
}

// 0 = fully open, 1 = slammed.
static f32 ib_crusher_amount(const ib_sim* s, i32 h, f32 time) {
    f32 t = bmf_fmodf(bmf_fmodf(time * s->hazard_freq[h] + s->hazard_phase[h], 1.0f) + 1.0f, 1.0f);
    if (t < 0.58f) return 0.0f;
    if (t < 0.7f) return (t - 0.58f) / 0.12f;
    if (t < 0.84f) return 1.0f;
    if (t < 0.96f) return 1.0f - (t - 0.84f) / 0.12f;
    return 0.0f;
}

static b32 ib_laser_hot(const ib_sim* s, i32 h, f32 time) { return bmf_sinf(time * s->hazard_freq[h] + s->hazard_phase[h]) > 0.2f; }

static b32 ib_laser_warm(const ib_sim* s, i32 h, f32 time) {
    f32 v = bmf_sinf(time * s->hazard_freq[h] + s->hazard_phase[h]);
    return v > -0.15f && v <= 0.2f;
}

static f32 ib_sweep_x(const ib_sim* s, i32 h, f32 time) {
    f32 elapsed = bmf_fmaxf(0.0f, time - s->hazard_phase[h]);
    return s->hazard_x[h] + elapsed * s->hazard_speed[h];
}

static f32 ib_dist_point_rect(f32 px, f32 py, ib_rect r) {
    f32 cx = bmf_fmaxf(r.x, bmf_fminf(px, r.x + r.w));
    f32 cy = bmf_fmaxf(r.y, bmf_fminf(py, r.y + r.h));
    return ib_hypot(px - cx, py - cy);
}

// A hazard's current box and whether it kills (step.ts hazardRect).
static ib_rect ib_hazard_rect(const ib_sim* s, i32 h, f32 time, b32* hot) {
    ib_rect r = { s->hazard_x[h], s->hazard_y[h], s->hazard_w[h], s->hazard_h[h] };
    i32 kind = s->hazard_kind[h];
    if (kind == IB_HAZ_CRUSHER) {
        f32 u = ib_crusher_amount(s, h, time);
        r.y = s->hazard_y[h] + u * s->hazard_amp[h];
        *hot = u > 0.62f;
    } else if (kind == IB_HAZ_LASER) {
        *hot = ib_laser_hot(s, h, time);
    } else if (kind == IB_HAZ_SWEEP) {
        r.x = ib_sweep_x(s, h, time);
        *hot = s->hazard_phase[h] > 0.0f && time >= s->hazard_phase[h];
    } else {
        *hot = 1;
    }
    return r;
}

enum { IB_FACE_FLOOR, IB_FACE_WALL, IB_FACE_CEIL };
typedef struct ib_contact {
    i32 platform;
    ib_rect rect;
    i32 face;
    f32 nx, ny, pen;
} ib_contact;

// Circle vs AABB with a swept floor test so fast balls cannot fall through. Floor wins when the
// ball was clearly approaching that face (geom.ts:73-176). Returns 0 when there is no contact.
static b32 ib_detect_contact(const ib_sim* s, f32 cx, f32 cy, f32 px, f32 py, f32 radius, f32 vy, i32 p, ib_rect rect, f32 g_sign, ib_contact* out) {
    i32 kind = s->platform_kind[p];
    if (s->platform_collapsed[p] && s->platform_fall_v[p] > 900.0f) return 0;

    b32 floor_is_top = g_sign >= 0.0f;
    f32 prev_leading = floor_is_top ? py + radius : py - radius;
    f32 surface = floor_is_top ? rect.y : rect.y + rect.h;
    b32 falling = floor_is_top ? vy >= 0.0f : vy <= 0.0f;
    f32 ledge = 12.0f;
    b32 was_clear = floor_is_top ? prev_leading <= surface + 14.0f : prev_leading >= surface - 14.0f;
    b32 now_past = floor_is_top ? cy + radius >= surface - 2.0f : cy - radius <= surface + 2.0f;
    b32 within_x = cx + radius + ledge > rect.x - 2.0f && cx - radius - ledge < rect.x + rect.w + 2.0f;
    b32 pass_through = kind == IB_PLAT_ONEWAY || kind == IB_PLAT_CLOUD;

    if (pass_through && !(was_clear && now_past && falling && within_x)) return 0;

    f32 slack = radius + bmf_fminf(80.0f, bmf_fabsf(vy) * 0.025f + 28.0f);
    if (was_clear && now_past && falling && within_x && bmf_fabsf(cy - (floor_is_top ? surface - radius : surface + radius)) < slack) {
        if (kind != IB_PLAT_WALL || bmf_fabsf(surface - (floor_is_top ? py + radius : py - radius)) < 28.0f) {
            b32 on_top_approach = kind != IB_PLAT_WALL || (floor_is_top ? py + radius <= rect.y + 10.0f : py - radius >= rect.y + rect.h - 10.0f);
            if (on_top_approach) {
                out->platform = p;
                out->rect = rect;
                out->face = IB_FACE_FLOOR;
                out->nx = 0.0f;
                out->ny = floor_is_top ? -1.0f : 1.0f;
                out->pen = floor_is_top ? cy + radius - surface : surface - (cy - radius);
                return 1;
            }
        }
    }

    f32 left = rect.x - radius, right = rect.x + rect.w + radius;
    f32 top = rect.y - radius, bottom = rect.y + rect.h + radius;
    if (cx < left || cx > right || cy < top || cy > bottom) return 0;

    f32 pen_l = cx - left, pen_r = right - cx, pen_t = cy - top, pen_b = bottom - cy;
    if (pass_through) return 0;

    i32 face;
    f32 nx = 0.0f, ny = 0.0f, pen;
    f32 min = bmf_fminf(bmf_fminf(pen_l, pen_r), bmf_fminf(pen_t, pen_b));
    if (min == pen_t) {
        face = floor_is_top ? IB_FACE_FLOOR : IB_FACE_CEIL;
        ny = -1.0f;
        pen = pen_t;
    } else if (min == pen_b) {
        face = floor_is_top ? IB_FACE_CEIL : IB_FACE_FLOOR;
        ny = 1.0f;
        pen = pen_b;
    } else if (min == pen_l) {
        face = IB_FACE_WALL;
        nx = -1.0f;
        pen = pen_l;
    } else {
        face = IB_FACE_WALL;
        nx = 1.0f;
        pen = pen_r;
    }

    if (kind == IB_PLAT_WALL && face == IB_FACE_FLOOR) {
        b32 coming_from_side = floor_is_top ? px + radius > rect.x && px - radius < rect.x + rect.w : 1;
        if (!coming_from_side) {
            face = IB_FACE_WALL;
            ny = 0.0f;
            nx = cx < rect.x + rect.w / 2.0f ? -1.0f : 1.0f;
        }
    }

    // Previous position outside horizontally: a wall even if the corner says floor.
    b32 prev_outside = px + radius <= rect.x + 1.0f || px - radius >= rect.x + rect.w - 1.0f;
    if (prev_outside && face == IB_FACE_FLOOR && kind == IB_PLAT_WALL) {
        face = IB_FACE_WALL;
        ny = 0.0f;
        nx = px < rect.x ? -1.0f : 1.0f;
    }

    out->platform = p;
    out->rect = rect;
    out->face = face;
    out->nx = nx;
    out->ny = ny;
    out->pen = pen;
    return 1;
}

// ---------------------------------------------------------------- loadout (sim/loadout.ts)
// Share of a module's upside it delivers at a given Mk (progression.ts moduleBoost).
static f32 ib_module_boost(i32 level) {
    i32 clamped = bmf_clamp_i32(level, 1, 3);
    return 1.0f + 0.35f * (f32)(clamped - 1);
}

// Stats from the core, equipped modules, run upgrades, pace and mutator, clamped (loadout.ts:165-266).
static ib_mods ib_compute_mods(const ib_config* config, u32 upgrades) {
    const ib_core_def* core_def = &IB_CORES[config->core];
    const ib_pace* mode = &IB_PACES[config->pace];
    u32 modules = config->modules;
    ib_mods m = {
        .gravity = 1.0f, .bounce = 1.0f, .min_bounce = 1.0f, .max_bounce = 1.0f, .accel = 1.0f, .air = 1.0f,
        .brake = 1.0f, .max_vx = 1.0f, .dash_impulse = 1.0f, .dash_charges = 1, .dash_cd = 1.0f, .wall = 1.0f,
        .wall_pop = 0.0f, .magnet = 0.0f, .flow_decay = 1.0f, .score = 1.0f, .near = 1.0f, .friction_keep = 1.0f,
        .phase = 0, .enemy_bounce = 1.0f, .enemy_dash = 0, .heavy_landing = 0, .control = 1.0f, .promise = 1.0f,
    };
    m.gravity = core_def->gravity * mode->gravity;
    m.bounce = core_def->bounce;
    m.min_bounce = mode->min_bounce;
    m.max_bounce = 1.0f;
    m.accel = core_def->accel;
    m.air = core_def->air * mode->air;
    m.brake = core_def->brake * mode->brake;
    m.max_vx = core_def->max_vx * mode->max_vx;
    m.dash_impulse = core_def->dash;
    m.dash_charges = 1;
    m.dash_cd = 1.0f;
    m.magnet = core_def->magnet;
    m.promise = mode->promise;
    m.control = 1.0f;

    // has(id): an equipped module or a run upgrade of that name. up(id): a tuned module scales its
    // upside only (1 when the module is not equipped).
    b32 module_on[IB_MODULE_COUNT];
    f32 up[IB_MODULE_COUNT];
    for (i32 i = 0; i < IB_MODULE_COUNT; i++) {
        module_on[i] = (modules >> i) & 1u;
        up[i] = module_on[i] ? ib_module_boost(config->module_levels[i]) : 1.0f;
    }
    b32 upgrade_on[IB_UP_COUNT];
    for (i32 i = 0; i < IB_UP_COUNT; i++) upgrade_on[i] = (upgrades >> i) & 1u;

    if (module_on[IB_MODULE_MOMENTUM] || upgrade_on[IB_UP_MOMENTUM]) {
        m.friction_keep *= 1.0f + 0.012f * up[IB_MODULE_MOMENTUM];
        m.brake *= 0.9f;
        m.max_vx *= 1.0f + 0.04f * up[IB_MODULE_MOMENTUM];
    }
    if (module_on[IB_MODULE_BOUNCE] || upgrade_on[IB_UP_SPRING]) {
        m.bounce *= 1.0f + 0.1f * up[IB_MODULE_BOUNCE];
        m.min_bounce *= 1.0f + 0.05f * up[IB_MODULE_BOUNCE];
        m.air *= 0.92f;
    }
    if (module_on[IB_MODULE_SPEED]) {
        m.max_vx *= 1.0f + 0.12f * up[IB_MODULE_SPEED];
        m.control *= 0.82f;
    }
    if (module_on[IB_MODULE_BRAKE] || upgrade_on[IB_UP_BRAKE]) {
        m.brake *= 1.0f + 0.42f * up[IB_MODULE_BRAKE];
        m.max_vx *= 0.94f;
    }
    if (module_on[IB_MODULE_COMBO] || upgrade_on[IB_UP_KEEPER]) {
        m.flow_decay *= 1.0f - 0.38f * up[IB_MODULE_COMBO];
        m.score *= 0.94f;
    }
    if (module_on[IB_MODULE_RISK] || upgrade_on[IB_UP_RISK]) {
        m.near *= 1.0f + 0.65f * up[IB_MODULE_RISK];
        m.score *= 1.0f + 0.08f * up[IB_MODULE_RISK];
        m.flow_decay *= 1.38f;
    }
    if (module_on[IB_MODULE_WALL] || upgrade_on[IB_UP_WALL]) {
        m.wall *= 1.0f + 0.18f * up[IB_MODULE_WALL];
        m.wall_pop += 70.0f * up[IB_MODULE_WALL];
        m.accel *= 0.92f;
    }
    if (module_on[IB_MODULE_MAGNET] || upgrade_on[IB_UP_MAGNET]) m.magnet += up[IB_MODULE_MAGNET];
    if (upgrade_on[IB_UP_AIR]) m.air *= 1.38f;
    if (upgrade_on[IB_UP_DASH2]) m.dash_charges += 1;
    if (upgrade_on[IB_UP_DASHFAST]) m.dash_cd *= 0.7f;
    if (upgrade_on[IB_UP_PHASE]) m.phase = 1;
    if (upgrade_on[IB_UP_ENEMY]) {
        m.enemy_bounce *= 1.18f;
        m.enemy_dash = 1;
    }
    if (upgrade_on[IB_UP_GLIDE]) {
        m.gravity *= 0.88f;
        m.max_bounce *= 1.04f;
    }
    if (upgrade_on[IB_UP_HEAVY]) m.heavy_landing = 1;
    if (core_def->is_volatile) m.dash_impulse *= 1.05f;

    if (config->mutator == IB_MUTATOR_HEAVY) m.gravity *= 1.12f;
    if (config->mutator == IB_MUTATOR_NODASH) m.dash_charges = 0;
    if (config->mutator == IB_MUTATOR_TAILWIND) m.max_vx *= 1.06f;

    m.bounce = ib_clamp(m.bounce, 0.75f, 1.4f);
    m.min_bounce = ib_clamp(m.min_bounce, 0.8f, 1.3f);
    m.max_bounce = ib_clamp(m.max_bounce, 0.8f, 1.25f);
    m.air = ib_clamp(m.air, 0.45f, 1.85f);
    m.accel = ib_clamp(m.accel, 0.55f, 1.45f);
    m.brake = ib_clamp(m.brake, 0.45f, 1.8f);
    m.max_vx = ib_clamp(m.max_vx, 0.68f, 1.4f);
    m.gravity = ib_clamp(m.gravity, 0.7f, 1.4f);
    m.dash_charges = bmf_clamp_i32(m.dash_charges, 0, 3);
    m.dash_cd = ib_clamp(m.dash_cd, 0.45f, 1.4f);
    m.friction_keep = ib_clamp(m.friction_keep, 0.9f, 1.03f);
    m.score = ib_clamp(m.score, 0.8f, 1.35f);
    m.near = ib_clamp(m.near, 1.0f, 2.4f);
    m.flow_decay = ib_clamp(m.flow_decay, 0.3f, 2.0f);
    return m;
}

// ---------------------------------------------------------------- world.ts: biome unlocks
// Achievement gates, each with a distance fallback. Returns a bit set of IB_BIOME_* (the
// original's list is in biome order, so the bit order is its order).
static u32 ib_unlocked_biomes(f32 distance, i32 perfects, i32 walls, i32 run_walls, f32 chain, i32 fragments, u32 visited, b32 gravity) {
    u32 out = 1u << IB_BIOME_MEADOW;
    f32 far = distance;
    if (far >= 650.0f) out |= 1u << IB_BIOME_INDUSTRIAL;
    if (perfects >= 10 || far >= 1600.0f) out |= 1u << IB_BIOME_SKY;
    if (walls >= 12 || far >= 2200.0f) out |= 1u << IB_BIOME_NEON;
    if (run_walls >= 6 || walls >= 28) out |= 1u << IB_BIOME_CAVERN;
    if (((visited >> IB_BIOME_INDUSTRIAL) & 1u || far >= 2000.0f) && far >= 1700.0f) out |= 1u << IB_BIOME_INFERNO;
    if (far >= 2800.0f || gravity) out |= 1u << IB_BIOME_VOID;
    if ((chain >= 18.0f && far >= 2300.0f) || far >= 3200.0f) out |= 1u << IB_BIOME_MACHINE;
    if (fragments >= 2 || far >= 3400.0f) out |= 1u << IB_BIOME_COSMIC;
    if (far >= 4300.0f) out |= 1u << IB_BIOME_INFINITE;
    return out;
}

// generator.ts liveUnlocks: the meta records plus this run's.
static u32 ib_live_unlocks(const ib_sim* s) {
    return ib_unlocked_biomes(bmf_fmaxf(s->config.best_distance, s->distance), s->config.lifetime_perfects + s->stats.perfects,
                              s->config.lifetime_walls + s->stats.walls, s->stats.walls, bmf_fmaxf(s->config.best_chain, s->chain),
                              s->config.fragments + s->fragments_found, s->visited, s->config.gravity_ability);
}

static i32 ib_bit_count(u32 bits) {
    i32 n = 0;
    for (; bits; bits &= bits - 1u) n++;
    return n;
}

// The chunk whose span (plus 40 px) holds x, from the newest; else the newest chunk; -1 if none.
static i32 ib_chunk_under(const ib_sim* s, f32 x) {
    for (i32 i = s->chunk_count - 1; i >= 0; i--)
        if (x >= s->chunk_x[i] - 40.0f && x <= s->chunk_x[i] + s->chunk_w[i] + 40.0f) return i;
    return s->chunk_count - 1;
}

static void ib_banner(ib_sim* s, i32 kind, i32 arg) {
    s->banner_kind = kind;
    s->banner_arg = arg;
    s->banner_time = s->time;
}
