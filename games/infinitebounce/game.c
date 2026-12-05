// games/infinitebounce: the port of InfiniteBounce, an endless bouncing-ball runner
// (c:/dev/github/bazimazi/InfiniteBounce at 9262bbe; parity checklist in docs/port/infinitebounce.md).
// Task 1B-51 stages A (simulation, generator, input), B (pointer and touch input, the camera,
// practice and daily runs) and D (screens, meta progression, the save).
//
// Files (all included here; the build compiles game.c only):
//   ib_world.c  tuning, content tables, the state block, Mulberry32, FNV-1a, geometry, the loadout
//   ib_gen.c    the chunk generator (hand-authored modules on a validated safe route, the practice yard)
//   ib_step.c   the fixed step, run creation, upgrade and fork choices, the autopilot
//   ib_meta.c   meta progression (rank, challenges, contracts, mastery, workshop, commitRun), the save
//   ib_ui.c     the screens as row lists (title, pause, results, workshop, progress, paths, settings)
//   ib_audio.c  baked sounds and the music sequencer (audio.ts)
//   ib_fx.c     presentation effects advanced in present (fx/view.ts): particles, trail, flash
//   ib_look.c   each biome's look (draw.ts LOOKS)
//   ib_draw.c   the view (render/draw.ts and the drawn HUD of ui/shell.ts)
//   game.c      this file: the run flow (Game.ts), input (input.ts, shell.ts touch buttons), the
//               camera (Game.ts follow), fields, actions, init/tick/draw
//
// The simulation keeps the original's units: pixels (48 per meter), y DOWN. One tick is one
// fixed step of 1/120 s (tick_rate 120). The original's frame accumulator (at most 8 steps per
// frame, leftover time dropped) and hitstop are presentation and are not in the simulation.
//
// Run flow (Game.ts): the title (an attract run plays behind it) -> Play / Today's course /
// Practice -> play -> choice (an upgrade every 680 m from 560 m, or a biome fork; card1..card3 or
// a tap) -> ... -> dead -> results 0.72 s later (commitRun pays echoes and XP; Play again,
// Workshop, Title). pause (Esc/P) opens the pause menu (Resume, Restart, Settings, End run). The
// autopilot (F8, or `set autopilot 1`) drives like the attract mode and picks the first card.
// Seeds: the first Play uses --seed (low 32 bits), later runs get seeds dealt from it; practice is
// seed 7; Today's course uses fnv1a("infinite-bounce:YYYY-MM-DD") of `today`, which init takes
// from bmf_utc_day (0 in headless runs without --utc-day: the course and the contracts are closed
// then; golden scripts use `flags --utc-day YYYYMMDD`, or `set today` to move to another day). The meta record (ib_meta.c) is
// read from the save in init and written at run end and on every purchase, equip or setting.
//
// Pointer and touch (input.ts, shell.ts): positions are read in the "touch field", a fixed
// 640 x 360 space fitted into the window and anchored to its bottom edge (centered across), so the
// simulation never reads the window size and a replay at another size reads the same positions.
// A pointer that goes down outside the touch buttons steers: "drag" mode leans by
// (x - origin) / 44 field units, clamped to +-1 (the original's 88 CSS px at a 1280 x 720 window;
// field units are 2 px there), "zones" mode steers left when it went down in the left 42% of the
// field and right in the right 42%. F5 switches drag / zones. The hold-Brake and tap-Dash buttons
// (88 units across, bottom corners as in shell.ts) work and show in play when touch is on, or on
// auto once a touch pointer (id >= 2) was seen; F6 cycles auto / on / off (both are settings). A
// pointer that went down on a button belongs to it until it is released (the original's pointer
// capture), so it never steers. Menus and choice cards take taps in the same field.
//
// Camera (Game.ts follow, render/draw.ts transform): look-ahead anchor (34% of the width, 62% when
// rolling left), zoom 1.12..1.48 by speed minus height, punch-in, trauma^2 shake (the shake
// setting) and tilt; reduced motion holds the zoom at 1.35 without punch or shake. It is
// presentation: it lives in the presentation block (ib_present, task 2-01), advanced by the
// present callback after every tick from the simulation's event bits (never read back by the
// simulation), so it is the same in every replay and golden shot; draw interpolates it. One
// world pixel is `zoom` logical pixels, the camera point sits at 58% of the height, as in the
// original at every window shape (16:9 and portrait phones alike).
// bmf-lint: sim

#include "bmf.h"
#include "ib_world.c"
#include "ib_gen.c"
#include "ib_step.c"
#include "ib_meta.c"
#include "ib_audio.c"
#include "ib_fx.c"
#include "ib_look.c"

enum { IB_MODE_PLAY, IB_MODE_CHOICE, IB_MODE_MENU, IB_MODE_DEAD };
enum { IB_RUN_NORMAL, IB_RUN_DAILY, IB_RUN_PRACTICE, IB_RUN_ATTRACT };
enum { IB_POINTER_DRAG, IB_POINTER_ZONES };
enum { IB_TOUCH_AUTO, IB_TOUCH_ON, IB_TOUCH_OFF };
enum { IB_UI_SOUND_BLIP = 1u << 0, IB_UI_SOUND_CHORD = 1u << 1 };
enum { IB_OWNER_NONE, IB_OWNER_STEER, IB_OWNER_BRAKE, IB_OWNER_DASH, IB_OWNER_UI };
static const f32 IB_RESULTS_DELAY = 0.72f;   // s from death until dash restarts (Game.ts:161)
static const u32 IB_PRACTICE_SEED = 7u;

// The touch field (see the top): its size, the drag distance for a full lean, the buttons.
static const f32 IB_FIELD_W = 640.0f, IB_FIELD_H = 360.0f;
static const f32 IB_DRAG_FULL = 44.0f;
static const f32 IB_BUTTON_RADIUS = 44.0f;
static const f32 IB_BRAKE_X = 62.0f, IB_DASH_X = 578.0f, IB_BUTTON_Y = 252.0f;   // 18 + 44 from the sides, 64 + 44 from the bottom
// Choice cards in the touch field: rows of IB_CARD_H from IB_CARD_TOP, IB_CARD_STEP apart.
static const f32 IB_CARD_LEFT = 70.0f, IB_CARD_RIGHT = 570.0f, IB_CARD_TOP = 104.0f, IB_CARD_STEP = 60.0f, IB_CARD_H = 50.0f;

// The camera (Game.ts cam): world point x, y at (anchor * width, 0.58 * height) of the view.
typedef struct ib_view {
    f32 x, y;
    f32 zoom;               // logical pixels per world pixel, punch included
    f32 anchor;             // fraction of the view width
    f32 punch, last_punch;
    f32 trauma;             // 0..1; shake grows with its square
    f32 shake_x, shake_y;   // logical pixels
    f32 tilt;               // radians
    f32 time;               // s, drives the shake waves
} ib_view;

typedef struct ib_state {
    i32 mode;               // IB_MODE_*
    b32 autopilot;
    b32 alive;              // !sim.dead, for agents
    b32 labels;             // F3: chunk labels in the view
    i32 run_kind;           // IB_RUN_*
    u32 daily_day;          // YYYYMMDD of a daily run, else 0
    u32 today;              // YYYYMMDD from bmf_utc_day in init (0 = unknown); `set` in scripts
    u32 init_seed;          // the first Play's seed
    b32 first_play_done;
    u32 seed_stream;        // Mulberry32 state that deals the seeds of later normal runs
    u32 attract_stream;     // ... and of the attract runs
    f32 dead_time;          // s since death
    b32 committed;          // the run was paid (or never pays: practice, attract)
    // Screens (ib_ui.c).
    i32 screen;             // IB_SCREEN_* while mode is IB_MODE_MENU
    i32 menu_return;        // where Back goes: IB_SCREEN_TITLE, _PAUSE or _RESULTS
    i32 menu_focus, menu_scroll;   // row indices
    i32 results_serial;     // + 1 each time the results open (present restarts the count-up)
    // The save.
    b32 save_loaded, save_dirty;
    i32 saves_written;      // bmf_save_write requests (never their outcome: replays do not write)
    ib_meta meta;
    ib_summary summary;
    // Sound (ib_audio.c; presentation, never read by the simulation).
    ib_audio audio;
    u32 ui_sounds;          // IB_UI_SOUND_* asked for by the menus this tick
    // Pointer and touch input (the modes are meta.settings.pointer / .touch).
    b32 touch_seen;         // a touch pointer went down this session
    b32 touch_buttons;      // the buttons are shown and work this tick
    u32 pointer_id[BMF_INPUT_MAX_POINTERS];
    i32 pointer_owner[BMF_INPUT_MAX_POINTERS];   // IB_OWNER_*
    i32 steer_slot;         // pointer slot that steers, -1 = none
    f32 steer_origin_x, steer_origin_y;          // touch field units
    f32 steer_value;        // -1..1
    b32 touch_brake;        // the Brake button is held
    b32 touch_dash;         // a pointer that went down on Dash is still down (drawn)
    i32 run_serial;         // + 1 for each run started (present snaps the camera, resets the effects)
    ib_sim sim;
} ib_state;

// The presentation block (bmf_game_desc.present_size): what only drawing needs, advanced by
// ib_present after every tick from the new state; not hashed or recorded. Draw reads cx->present.
typedef struct ib_present {
    i32 run_serial;         // the state's run_serial this block follows
    i32 results_serial;     // the state's results_serial this block follows
    b32 was_results;        // the results screen was open after the previous tick
    f32 results_time;       // s on the results screen (the count-up)
    i32 last_steps;         // sim.steps after the previous tick (a step ran when it changes)
    f32 ball_x, ball_y;     // the ball after the previous tick
    f32 draw_prev_x, draw_prev_y;   // the ball at the start of this tick (draw interpolates)
    ib_view view, view_prev;
    ib_fx fx;               // particles, trail, flash, the background's crossfade (ib_fx.c)
} ib_present;

// x, y and vx, vy are read as v2 fields.
BMF_STATIC_ASSERT(offsetof(ib_ball, y) == offsetof(ib_ball, x) + 4 && offsetof(ib_ball, vy) == offsetof(ib_ball, vx) + 4, "ball v2 layout");
BMF_STATIC_ASSERT(offsetof(ib_state, steer_origin_y) == offsetof(ib_state, steer_origin_x) + 4, "steer origin v2 layout");

static const bmf_field ib_fields[] = {
    { "mode", BMF_FIELD_I32, offsetof(ib_state, mode), 1, 0 },
    { "autopilot", BMF_FIELD_B32, offsetof(ib_state, autopilot), 1, 0 },
    { "alive", BMF_FIELD_B32, offsetof(ib_state, alive), 1, 0 },
    { "labels", BMF_FIELD_B32, offsetof(ib_state, labels), 1, 0 },
    { "seed_stream", BMF_FIELD_U32, offsetof(ib_state, seed_stream), 1, 0 },
    { "dead_time", BMF_FIELD_F32, offsetof(ib_state, dead_time), 1, 0 },
    { "seed", BMF_FIELD_U32, offsetof(ib_state, sim.config.seed), 1, 0 },
    { "pace", BMF_FIELD_I32, offsetof(ib_state, sim.config.pace), 1, 0 },
    { "tutorial", BMF_FIELD_B32, offsetof(ib_state, sim.config.tutorial), 1, 0 },
    { "steps", BMF_FIELD_I32, offsetof(ib_state, sim.steps), 1, 0 },
    { "time", BMF_FIELD_F32, offsetof(ib_state, sim.time), 1, 0 },
    { "distance", BMF_FIELD_F32, offsetof(ib_state, sim.distance), 1, 0 },
    { "score", BMF_FIELD_F32, offsetof(ib_state, sim.score), 1, 0 },
    { "chain", BMF_FIELD_F32, offsetof(ib_state, sim.chain), 1, 0 },
    { "flow", BMF_FIELD_F32, offsetof(ib_state, sim.flow), 1, 0 },
    { "echoes", BMF_FIELD_I32, offsetof(ib_state, sim.echoes), 1, 0 },
    { "shield", BMF_FIELD_I32, offsetof(ib_state, sim.shield), 1, 0 },
    { "grace", BMF_FIELD_F32, offsetof(ib_state, sim.grace), 1, 0 },
    { "invuln", BMF_FIELD_F32, offsetof(ib_state, sim.invuln), 1, 0 },
    { "dash_charges", BMF_FIELD_I32, offsetof(ib_state, sim.dash_charges), 1, 0 },
    { "dash_cd", BMF_FIELD_F32, offsetof(ib_state, sim.dash_cd), 1, 0 },
    { "dash_timer", BMF_FIELD_F32, offsetof(ib_state, sim.dash_timer), 1, 0 },
    { "grav_timer", BMF_FIELD_F32, offsetof(ib_state, sim.grav_timer), 1, 0 },
    { "dead", BMF_FIELD_B32, offsetof(ib_state, sim.dead), 1, 0 },
    { "death", BMF_FIELD_I32, offsetof(ib_state, sim.death), 1, 0 },
    { "ball.position", BMF_FIELD_V2, offsetof(ib_state, sim.ball.x), 1, 0 },
    { "ball.velocity", BMF_FIELD_V2, offsetof(ib_state, sim.ball.vx), 1, 0 },
    { "ball.state", BMF_FIELD_I32, offsetof(ib_state, sim.ball.state), 1, 0 },
    { "ball.surface", BMF_FIELD_I32, offsetof(ib_state, sim.ball.surface), 1, 0 },
    { "ball.last_bounce", BMF_FIELD_F32, offsetof(ib_state, sim.ball.last_bounce), 1, 0 },
    { "world_rng", BMF_FIELD_U32, offsetof(ib_state, sim.world_rng), 1, 0 },
    { "run_rng", BMF_FIELD_U32, offsetof(ib_state, sim.run_rng), 1, 0 },
    { "next_id", BMF_FIELD_I32, offsetof(ib_state, sim.next_id), 1, 0 },
    { "biome", BMF_FIELD_I32, offsetof(ib_state, sim.biome), 1, 0 },
    { "visited", BMF_FIELD_U32, offsetof(ib_state, sim.visited), 1, 0 },
    { "seen", BMF_FIELD_U32, offsetof(ib_state, sim.seen), 1, 0 },
    { "segment", BMF_FIELD_I32, offsetof(ib_state, sim.segment), 1, 0 },
    { "next_upgrade_at", BMF_FIELD_F32, offsetof(ib_state, sim.next_upgrade_at), 1, 0 },
    { "relief", BMF_FIELD_I32, offsetof(ib_state, sim.relief), 1, 0 },
    { "choice_kind", BMF_FIELD_I32, offsetof(ib_state, sim.choice_kind), 1, 0 },
    { "choice_count", BMF_FIELD_I32, offsetof(ib_state, sim.choice_count), 1, 0 },
    { "choice_cards", BMF_FIELD_I32, offsetof(ib_state, sim.choice_cards), 3, "choice_count" },
    { "pending_fork_count", BMF_FIELD_I32, offsetof(ib_state, sim.pending_fork_count), 1, 0 },
    { "pending_fork", BMF_FIELD_I32, offsetof(ib_state, sim.pending_fork), 3, "pending_fork_count" },
    { "fork_x", BMF_FIELD_F32, offsetof(ib_state, sim.fork_x), 1, 0 },
    { "upgrades", BMF_FIELD_U32, offsetof(ib_state, sim.run_upgrades), 1, 0 },
    { "fragments_found", BMF_FIELD_I32, offsetof(ib_state, sim.fragments_found), 1, 0 },
    { "serial", BMF_FIELD_I32, offsetof(ib_state, sim.serial), 1, 0 },
    { "fallbacks", BMF_FIELD_I32, offsetof(ib_state, sim.fallbacks), 1, 0 },
    { "chunk_overflows", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_overflows), 1, 0 },
    { "banner_kind", BMF_FIELD_I32, offsetof(ib_state, sim.banner_kind), 1, 0 },
    { "banner_arg", BMF_FIELD_I32, offsetof(ib_state, sim.banner_arg), 1, 0 },
    { "mods.gravity", BMF_FIELD_F32, offsetof(ib_state, sim.mods.gravity), 1, 0 },
    { "mods.max_vx", BMF_FIELD_F32, offsetof(ib_state, sim.mods.max_vx), 1, 0 },
    { "mods.air", BMF_FIELD_F32, offsetof(ib_state, sim.mods.air), 1, 0 },
    { "mods.dash_charges", BMF_FIELD_I32, offsetof(ib_state, sim.mods.dash_charges), 1, 0 },
    { "stats.bounces", BMF_FIELD_I32, offsetof(ib_state, sim.stats.bounces), 1, 0 },
    { "stats.perfects", BMF_FIELD_I32, offsetof(ib_state, sim.stats.perfects), 1, 0 },
    { "stats.walls", BMF_FIELD_I32, offsetof(ib_state, sim.stats.walls), 1, 0 },
    { "stats.enemies", BMF_FIELD_I32, offsetof(ib_state, sim.stats.enemies), 1, 0 },
    { "stats.dashes", BMF_FIELD_I32, offsetof(ib_state, sim.stats.dashes), 1, 0 },
    { "stats.nears", BMF_FIELD_I32, offsetof(ib_state, sim.stats.nears), 1, 0 },
    { "stats.pickups", BMF_FIELD_I32, offsetof(ib_state, sim.stats.pickups), 1, 0 },
    { "stats.max_speed", BMF_FIELD_F32, offsetof(ib_state, sim.stats.max_speed), 1, 0 },
    { "stats.max_chain", BMF_FIELD_F32, offsetof(ib_state, sim.stats.max_chain), 1, 0 },
    { "stats.steered", BMF_FIELD_B32, offsetof(ib_state, sim.stats.steered), 1, 0 },
    { "stats.braked", BMF_FIELD_B32, offsetof(ib_state, sim.stats.braked), 1, 0 },
    { "chunk_count", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_count), 1, 0 },
    { "chunk_index", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_index), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_x", BMF_FIELD_F32, offsetof(ib_state, sim.chunk_x), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_w", BMF_FIELD_F32, offsetof(ib_state, sim.chunk_w), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_floor_y", BMF_FIELD_F32, offsetof(ib_state, sim.chunk_floor_y), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_module", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_module), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_biome", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_biome), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_difficulty", BMF_FIELD_F32, offsetof(ib_state, sim.chunk_difficulty), IB_MAX_CHUNKS, "chunk_count" },
    { "chunk_platform_count", BMF_FIELD_I32, offsetof(ib_state, sim.chunk_platform_count), IB_MAX_CHUNKS, "chunk_count" },
    { "platform_count", BMF_FIELD_I32, offsetof(ib_state, sim.platform_count), 1, 0 },
    { "platform_id", BMF_FIELD_I32, offsetof(ib_state, sim.platform_id), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_x", BMF_FIELD_F32, offsetof(ib_state, sim.platform_x), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_y", BMF_FIELD_F32, offsetof(ib_state, sim.platform_y), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_w", BMF_FIELD_F32, offsetof(ib_state, sim.platform_w), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_kind", BMF_FIELD_I32, offsetof(ib_state, sim.platform_kind), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_route", BMF_FIELD_I32, offsetof(ib_state, sim.platform_route), IB_MAX_PLATFORMS, "platform_count" },
    { "platform_collapsed", BMF_FIELD_B32, offsetof(ib_state, sim.platform_collapsed), IB_MAX_PLATFORMS, "platform_count" },
    { "hazard_count", BMF_FIELD_I32, offsetof(ib_state, sim.hazard_count), 1, 0 },
    { "hazard_kind", BMF_FIELD_I32, offsetof(ib_state, sim.hazard_kind), IB_MAX_HAZARDS, "hazard_count" },
    { "hazard_x", BMF_FIELD_F32, offsetof(ib_state, sim.hazard_x), IB_MAX_HAZARDS, "hazard_count" },
    { "hazard_y", BMF_FIELD_F32, offsetof(ib_state, sim.hazard_y), IB_MAX_HAZARDS, "hazard_count" },
    { "hazard_phase", BMF_FIELD_F32, offsetof(ib_state, sim.hazard_phase), IB_MAX_HAZARDS, "hazard_count" },
    { "enemy_count", BMF_FIELD_I32, offsetof(ib_state, sim.enemy_count), 1, 0 },
    { "enemy_kind", BMF_FIELD_I32, offsetof(ib_state, sim.enemy_kind), IB_MAX_ENEMIES, "enemy_count" },
    { "enemy_x", BMF_FIELD_F32, offsetof(ib_state, sim.enemy_x), IB_MAX_ENEMIES, "enemy_count" },
    { "enemy_y", BMF_FIELD_F32, offsetof(ib_state, sim.enemy_y), IB_MAX_ENEMIES, "enemy_count" },
    { "pickup_count", BMF_FIELD_I32, offsetof(ib_state, sim.pickup_count), 1, 0 },
    { "pickup_kind", BMF_FIELD_I32, offsetof(ib_state, sim.pickup_kind), IB_MAX_PICKUPS, "pickup_count" },
    { "pickup_x", BMF_FIELD_F32, offsetof(ib_state, sim.pickup_x), IB_MAX_PICKUPS, "pickup_count" },
    { "pickup_y", BMF_FIELD_F32, offsetof(ib_state, sim.pickup_y), IB_MAX_PICKUPS, "pickup_count" },
    { "pickup_taken", BMF_FIELD_B32, offsetof(ib_state, sim.pickup_taken), IB_MAX_PICKUPS, "pickup_count" },
    { "zone_count", BMF_FIELD_I32, offsetof(ib_state, sim.zone_count), 1, 0 },
    { "zone_kind", BMF_FIELD_I32, offsetof(ib_state, sim.zone_kind), IB_MAX_ZONES, "zone_count" },
    { "zone_x", BMF_FIELD_F32, offsetof(ib_state, sim.zone_x), IB_MAX_ZONES, "zone_count" },
    { "zone_y", BMF_FIELD_F32, offsetof(ib_state, sim.zone_y), IB_MAX_ZONES, "zone_count" },
    { "run_kind", BMF_FIELD_I32, offsetof(ib_state, run_kind), 1, 0 },
    { "daily_day", BMF_FIELD_U32, offsetof(ib_state, daily_day), 1, 0 },
    { "practice", BMF_FIELD_B32, offsetof(ib_state, sim.config.practice), 1, 0 },
    { "respawns", BMF_FIELD_I32, offsetof(ib_state, sim.respawns), 1, 0 },
    { "events", BMF_FIELD_U32, offsetof(ib_state, sim.events), 1, 0 },
    { "pointer_mode", BMF_FIELD_I32, offsetof(ib_state, meta.settings.pointer), 1, 0 },
    { "touch_mode", BMF_FIELD_I32, offsetof(ib_state, meta.settings.touch), 1, 0 },
    { "today", BMF_FIELD_U32, offsetof(ib_state, today), 1, 0 },
    { "audio.plays", BMF_FIELD_I32, offsetof(ib_state, audio.plays), 1, 0 },
    { "audio.counts", BMF_FIELD_I32, offsetof(ib_state, audio.counts), IB_AUDIO_KINDS, 0 },
    { "audio.music_step", BMF_FIELD_I32, offsetof(ib_state, audio.music_step), 1, 0 },
    { "audio.intensity", BMF_FIELD_F32, offsetof(ib_state, audio.intensity), 1, 0 },
    { "audio.pending", BMF_FIELD_I32, offsetof(ib_state, audio.pending_count), 1, 0 },
    { "screen", BMF_FIELD_I32, offsetof(ib_state, screen), 1, 0 },
    { "menu_return", BMF_FIELD_I32, offsetof(ib_state, menu_return), 1, 0 },
    { "menu_focus", BMF_FIELD_I32, offsetof(ib_state, menu_focus), 1, 0 },
    { "menu_scroll", BMF_FIELD_I32, offsetof(ib_state, menu_scroll), 1, 0 },
    { "save_loaded", BMF_FIELD_B32, offsetof(ib_state, save_loaded), 1, 0 },
    { "saves_written", BMF_FIELD_I32, offsetof(ib_state, saves_written), 1, 0 },
    { "meta.echoes", BMF_FIELD_I32, offsetof(ib_state, meta.echoes), 1, 0 },
    { "meta.xp", BMF_FIELD_I32, offsetof(ib_state, meta.xp), 1, 0 },
    { "meta.rank_claimed", BMF_FIELD_I32, offsetof(ib_state, meta.rank_claimed), 1, 0 },
    { "meta.runs", BMF_FIELD_I32, offsetof(ib_state, meta.runs), 1, 0 },
    { "meta.best_distance", BMF_FIELD_F32, offsetof(ib_state, meta.best_distance), 1, 0 },
    { "meta.best_score", BMF_FIELD_F32, offsetof(ib_state, meta.best_score), 1, 0 },
    { "meta.best_chain", BMF_FIELD_F32, offsetof(ib_state, meta.best_chain), 1, 0 },
    { "meta.life_distance", BMF_FIELD_F32, offsetof(ib_state, meta.life_distance), 1, 0 },
    { "meta.life_perfects", BMF_FIELD_I32, offsetof(ib_state, meta.life_perfects), 1, 0 },
    { "meta.visited", BMF_FIELD_U32, offsetof(ib_state, meta.visited), 1, 0 },
    { "meta.cores", BMF_FIELD_U32, offsetof(ib_state, meta.cores), 1, 0 },
    { "meta.modules", BMF_FIELD_U32, offsetof(ib_state, meta.modules), 1, 0 },
    { "meta.module_levels", BMF_FIELD_I32, offsetof(ib_state, meta.module_levels), IB_MODULE_COUNT, 0 },
    { "meta.core_meters", BMF_FIELD_I32, offsetof(ib_state, meta.core_meters), IB_CORE_COUNT, 0 },
    { "meta.slots", BMF_FIELD_I32, offsetof(ib_state, meta.slots), 1, 0 },
    { "meta.equipped_core", BMF_FIELD_I32, offsetof(ib_state, meta.equipped_core), 1, 0 },
    { "meta.equipped_count", BMF_FIELD_I32, offsetof(ib_state, meta.equipped_count), 1, 0 },
    { "meta.equipped_modules", BMF_FIELD_I32, offsetof(ib_state, meta.equipped_modules), IB_MAX_SLOTS, "meta.equipped_count" },
    { "meta.equipped_trail", BMF_FIELD_I32, offsetof(ib_state, meta.equipped_trail), 1, 0 },
    { "meta.trails", BMF_FIELD_U32, offsetof(ib_state, meta.trails), 1, 0 },
    { "meta.gravity", BMF_FIELD_B32, offsetof(ib_state, meta.gravity), 1, 0 },
    { "meta.challenge_tier", BMF_FIELD_I32, offsetof(ib_state, meta.challenge_tier), IB_CHALLENGE_COUNT, 0 },
    { "meta.challenge_progress", BMF_FIELD_F32, offsetof(ib_state, meta.challenge_progress), IB_CHALLENGE_COUNT, 0 },
    { "meta.contract_day", BMF_FIELD_U32, offsetof(ib_state, meta.contract_day), 1, 0 },
    { "meta.contract_count", BMF_FIELD_I32, offsetof(ib_state, meta.contract_count), 1, 0 },
    { "meta.contract_id", BMF_FIELD_I32, offsetof(ib_state, meta.contract_id), IB_CONTRACTS_PER_DAY, "meta.contract_count" },
    { "meta.contract_goal", BMF_FIELD_F32, offsetof(ib_state, meta.contract_goal), IB_CONTRACTS_PER_DAY, "meta.contract_count" },
    { "meta.contract_done", BMF_FIELD_B32, offsetof(ib_state, meta.contract_done), IB_CONTRACTS_PER_DAY, "meta.contract_count" },
    { "meta.streak", BMF_FIELD_I32, offsetof(ib_state, meta.streak), 1, 0 },
    { "meta.last_sweep", BMF_FIELD_U32, offsetof(ib_state, meta.last_sweep), 1, 0 },
    { "meta.fragments", BMF_FIELD_U32, offsetof(ib_state, meta.fragments), 1, 0 },
    { "meta.tutorial_done", BMF_FIELD_B32, offsetof(ib_state, meta.tutorial_done), 1, 0 },
    { "meta.gifted", BMF_FIELD_B32, offsetof(ib_state, meta.gifted), 1, 0 },
    { "meta.daily_day", BMF_FIELD_U32, offsetof(ib_state, meta.daily_day), 1, 0 },
    { "meta.daily_distance", BMF_FIELD_F32, offsetof(ib_state, meta.daily_distance), 1, 0 },
    { "meta.record_count", BMF_FIELD_I32, offsetof(ib_state, meta.record_count), 1, 0 },
    { "meta.last_pace", BMF_FIELD_I32, offsetof(ib_state, meta.last_pace), 1, 0 },
    { "meta.last_mutator", BMF_FIELD_I32, offsetof(ib_state, meta.last_mutator), 1, 0 },
    { "meta.ghost_seed", BMF_FIELD_U32, offsetof(ib_state, meta.ghost_seed), 1, 0 },
    { "meta.ghost_count", BMF_FIELD_I32, offsetof(ib_state, meta.ghost_count), 1, 0 },
    { "ghost_count", BMF_FIELD_I32, offsetof(ib_state, sim.ghost_count), 1, 0 },
    { "settings.music", BMF_FIELD_F32, offsetof(ib_state, meta.settings.music), 1, 0 },
    { "settings.sfx", BMF_FIELD_F32, offsetof(ib_state, meta.settings.sfx), 1, 0 },
    { "settings.shake", BMF_FIELD_F32, offsetof(ib_state, meta.settings.shake), 1, 0 },
    { "settings.flash", BMF_FIELD_F32, offsetof(ib_state, meta.settings.flash), 1, 0 },
    { "settings.ui_scale", BMF_FIELD_F32, offsetof(ib_state, meta.settings.ui_scale), 1, 0 },
    { "settings.reduced_motion", BMF_FIELD_B32, offsetof(ib_state, meta.settings.reduced_motion), 1, 0 },
    { "settings.colorblind", BMF_FIELD_B32, offsetof(ib_state, meta.settings.colorblind), 1, 0 },
    { "settings.haptics", BMF_FIELD_B32, offsetof(ib_state, meta.settings.haptics), 1, 0 },
    { "settings.ghost", BMF_FIELD_B32, offsetof(ib_state, meta.settings.ghost), 1, 0 },
    { "summary.echoes", BMF_FIELD_I32, offsetof(ib_state, summary.echoes), 1, 0 },
    { "summary.echo_parts", BMF_FIELD_I32, offsetof(ib_state, summary.echo_parts), IB_ECHO_PARTS, 0 },
    { "summary.xp", BMF_FIELD_I32, offsetof(ib_state, summary.xp), 1, 0 },
    { "summary.xp_parts", BMF_FIELD_I32, offsetof(ib_state, summary.xp_parts), IB_XP_PARTS, 0 },
    { "summary.rank_before", BMF_FIELD_I32, offsetof(ib_state, summary.rank_before), 1, 0 },
    { "summary.rank_after", BMF_FIELD_I32, offsetof(ib_state, summary.rank_after), 1, 0 },
    { "summary.rank_count", BMF_FIELD_I32, offsetof(ib_state, summary.rank_count), 1, 0 },
    { "summary.record", BMF_FIELD_B32, offsetof(ib_state, summary.record), 1, 0 },
    { "summary.gift", BMF_FIELD_B32, offsetof(ib_state, summary.gift), 1, 0 },
    { "summary.mastery_level", BMF_FIELD_I32, offsetof(ib_state, summary.mastery_level), 1, 0 },
    { "summary.challenge_count", BMF_FIELD_I32, offsetof(ib_state, summary.challenges.count), 1, 0 },
    { "summary.contract_count", BMF_FIELD_I32, offsetof(ib_state, summary.contracts.count), 1, 0 },
    { "summary.death", BMF_FIELD_I32, offsetof(ib_state, summary.death), 1, 0 },
    { "touch_seen", BMF_FIELD_B32, offsetof(ib_state, touch_seen), 1, 0 },
    { "touch_buttons", BMF_FIELD_B32, offsetof(ib_state, touch_buttons), 1, 0 },
    { "touch_brake", BMF_FIELD_B32, offsetof(ib_state, touch_brake), 1, 0 },
    { "pointer_owner", BMF_FIELD_I32, offsetof(ib_state, pointer_owner), BMF_INPUT_MAX_POINTERS, 0 },
    { "steer_slot", BMF_FIELD_I32, offsetof(ib_state, steer_slot), 1, 0 },
    { "steer_origin", BMF_FIELD_V2, offsetof(ib_state, steer_origin_x), 1, 0 },
    { "steer_value", BMF_FIELD_F32, offsetof(ib_state, steer_value), 1, 0 },
};

// The presentation block's fields (`get view.zoom` etc. resolve here).
static const bmf_field ib_present_fields[] = {
    { "view.position", BMF_FIELD_V2, offsetof(ib_present, view.x), 1, 0 },
    { "view.zoom", BMF_FIELD_F32, offsetof(ib_present, view.zoom), 1, 0 },
    { "view.anchor", BMF_FIELD_F32, offsetof(ib_present, view.anchor), 1, 0 },
    { "view.trauma", BMF_FIELD_F32, offsetof(ib_present, view.trauma), 1, 0 },
    { "view.punch", BMF_FIELD_F32, offsetof(ib_present, view.punch), 1, 0 },
    { "view.tilt", BMF_FIELD_F32, offsetof(ib_present, view.tilt), 1, 0 },
    { "results_time", BMF_FIELD_F32, offsetof(ib_present, results_time), 1, 0 },
};


// ---------------------------------------------------------------- input (input/input.ts)
// Button bits: BUTTON actions in table order. Axes: steer = axis[0], lift = axis[1].
enum {
    IB_BUTTON_BRAKE, IB_BUTTON_DASH, IB_BUTTON_GRAVITY, IB_BUTTON_PAUSE, IB_BUTTON_CARD1, IB_BUTTON_CARD2, IB_BUTTON_CARD3,
    IB_BUTTON_AUTOPILOT, IB_BUTTON_LABELS, IB_BUTTON_POINTER_MODE, IB_BUTTON_TOUCH_MODE, IB_BUTTON_PRACTICE,
    IB_BUTTON_UI_UP, IB_BUTTON_UI_DOWN, IB_BUTTON_UI_LEFT, IB_BUTTON_UI_RIGHT, IB_BUTTON_CONFIRM, IB_BUTTON_BACK,
};
enum { IB_AXIS_STEER, IB_AXIS_LIFT };

// steer only has left/right sources, so A + W never shortens x to 1/sqrt(2) (the original's x is
// -1, 0 or 1 from keys). lift is the original's y: W/Up up (the dash pops upward), S/Down down.
static const bmf_action ib_actions[] = {
    { "steer", BMF_ACTION_AXIS2, { BMF_KEY_A | BMF_AXIS_LEFT, BMF_KEY_D | BMF_AXIS_RIGHT, BMF_KEY_LEFT | BMF_AXIS_LEFT,
                                   BMF_KEY_RIGHT | BMF_AXIS_RIGHT, BMF_PAD_LEFT_STICK, BMF_PAD_DPAD_LEFT | BMF_AXIS_LEFT, BMF_PAD_DPAD_RIGHT | BMF_AXIS_RIGHT } },
    { "lift", BMF_ACTION_AXIS2, { BMF_KEY_W | BMF_AXIS_UP, BMF_KEY_UP | BMF_AXIS_UP, BMF_KEY_S | BMF_AXIS_DOWN, BMF_KEY_DOWN | BMF_AXIS_DOWN } },
    { "brake", BMF_ACTION_BUTTON, { BMF_KEY_S, BMF_KEY_DOWN, BMF_KEY_L, BMF_PAD_B, BMF_PAD_LEFT_TRIGGER } },
    { "dash", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_KEY_K, BMF_PAD_A, BMF_PAD_RIGHT_TRIGGER } },
    { "gravity", BMF_ACTION_BUTTON, { BMF_KEY_F, BMF_KEY_LEFT_SHIFT, BMF_KEY_RIGHT_SHIFT, BMF_PAD_X } },
    { "pause", BMF_ACTION_BUTTON, { BMF_KEY_ESCAPE, BMF_KEY_P, BMF_PAD_START } },
    { "card1", BMF_ACTION_BUTTON, { BMF_KEY_1, BMF_KEY_KP_1 } },
    { "card2", BMF_ACTION_BUTTON, { BMF_KEY_2, BMF_KEY_KP_2 } },
    { "card3", BMF_ACTION_BUTTON, { BMF_KEY_3, BMF_KEY_KP_3 } },
    { "autopilot", BMF_ACTION_BUTTON, { BMF_KEY_F8 } },
    { "labels", BMF_ACTION_BUTTON, { BMF_KEY_F3 } },
    { "pointer_mode", BMF_ACTION_BUTTON, { BMF_KEY_F5 } },
    { "touch_mode", BMF_ACTION_BUTTON, { BMF_KEY_F6 } },
    { "practice", BMF_ACTION_BUTTON, { BMF_KEY_F7 } },
    // Menus (ib_ui.c): focus, change, activate, go back.
    { "ui_up", BMF_ACTION_BUTTON, { BMF_KEY_UP, BMF_KEY_W, BMF_PAD_DPAD_UP } },
    { "ui_down", BMF_ACTION_BUTTON, { BMF_KEY_DOWN, BMF_KEY_S, BMF_PAD_DPAD_DOWN } },
    { "ui_left", BMF_ACTION_BUTTON, { BMF_KEY_LEFT, BMF_KEY_A, BMF_PAD_DPAD_LEFT } },
    { "ui_right", BMF_ACTION_BUTTON, { BMF_KEY_RIGHT, BMF_KEY_D, BMF_PAD_DPAD_RIGHT } },
    { "confirm", BMF_ACTION_BUTTON, { BMF_KEY_ENTER, BMF_KEY_KP_ENTER, BMF_PAD_A } },
    { "back", BMF_ACTION_BUTTON, { BMF_KEY_ESCAPE, BMF_KEY_BACKSPACE, BMF_PAD_B } },
    { "touch", BMF_ACTION_POINTER, { 0 } },   // bmf_input.pointer[]: drag/zones steering, touch buttons, card taps
};

// The pointers of this tick (input.ts pointer handlers, shell.ts bindTouch). Every pointer that
// goes down gets an owner until it is released: a touch button (when shown), the UI (outside
// play: card and restart taps) or steering (the newest steering pointer wins, as the original's
// pointerdown resets the origin). Returns whether a pointer went down outside play and where.
static b32 ib_track_pointers(ib_state* g, const bmf_input* in, b32* dash_tap, bmf_v2* tap_at) {
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++)
        if (in->pointer[i].pressed && in->pointer[i].id >= 2) g->touch_seen = 1;   // ids >= 2 are touch and pen contacts
    b32 play = g->mode == IB_MODE_PLAY;
    i32 touch_mode = g->meta.settings.touch;
    g->touch_buttons = play && (touch_mode == IB_TOUCH_ON || (touch_mode == IB_TOUCH_AUTO && g->touch_seen));
    bmf_v2 brake_at = bmf_v2_make(IB_BRAKE_X, IB_BUTTON_Y), dash_at = bmf_v2_make(IB_DASH_X, IB_BUTTON_Y);
    *dash_tap = g->touch_buttons && bmf_touch_button(in, dash_at, IB_BUTTON_RADIUS).pressed;
    b32 tapped = 0;
    g->touch_brake = 0;
    g->touch_dash = 0;
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++) {
        const bmf_pointer* p = &in->pointer[i];
        if (p->id != g->pointer_id[i]) {   // the slot changed hands
            if (g->steer_slot == i) {
                g->steer_slot = -1;
                g->steer_value = 0.0f;
            }
            g->pointer_owner[i] = IB_OWNER_NONE;
            g->pointer_id[i] = p->id;
        }
        if (p->id == 0) continue;
        if (p->pressed) {
            if (!play) {
                g->pointer_owner[i] = IB_OWNER_UI;
                if (!tapped) *tap_at = p->world;
                tapped = 1;
            } else if (g->touch_buttons && bmf_v2_distance(p->world, brake_at) <= IB_BUTTON_RADIUS) {
                g->pointer_owner[i] = IB_OWNER_BRAKE;
            } else if (g->touch_buttons && bmf_v2_distance(p->world, dash_at) <= IB_BUTTON_RADIUS) {
                g->pointer_owner[i] = IB_OWNER_DASH;
            } else {
                if (g->steer_slot >= 0 && g->steer_slot != i) g->pointer_owner[g->steer_slot] = IB_OWNER_NONE;
                g->pointer_owner[i] = IB_OWNER_STEER;
                g->steer_slot = i;
                g->steer_origin_x = p->world.x;
                g->steer_origin_y = p->world.y;
                g->steer_value = 0.0f;
                if (g->meta.settings.pointer == IB_POINTER_ZONES) {
                    f32 ratio = p->world.x / IB_FIELD_W;
                    g->steer_value = ratio < 0.42f ? -1.0f : ratio > 0.58f ? 1.0f : 0.0f;
                }
            }
        }
        if (!p->down) {
            if (g->steer_slot == i) {
                g->steer_slot = -1;
                g->steer_value = 0.0f;
            }
            g->pointer_owner[i] = IB_OWNER_NONE;
            continue;
        }
        if (g->pointer_owner[i] == IB_OWNER_STEER && g->steer_slot == i && g->meta.settings.pointer == IB_POINTER_DRAG)
            g->steer_value = bmf_clampf((p->world.x - g->steer_origin_x) / IB_DRAG_FULL, -1.0f, 1.0f);
        if (g->pointer_owner[i] == IB_OWNER_BRAKE) g->touch_brake = 1;
        if (g->pointer_owner[i] == IB_OWNER_DASH) g->touch_dash = 1;
    }
    if (!g->touch_buttons) g->touch_brake = 0;
    return tapped;
}

// The InputFrame of this tick (input.ts snapshot): keys and the stick, then the pointer (zones
// replace x, drag replaces it when it leans further), the touch buttons. The gamepad stick keeps
// the original's 0.18 deadzone.
static ib_input ib_read_input(const ib_state* g, const bmf_input* in, b32 dash_tap) {
    ib_input out = { 0 };
    f32 x = bmf_clampf(in->axis[IB_AXIS_STEER].x, -1.0f, 1.0f);
    out.x = bmf_fabsf(x) > 0.18f ? x : 0.0f;
    if (g->steer_slot >= 0) {
        if (g->meta.settings.pointer == IB_POINTER_ZONES && g->steer_value != 0.0f) out.x = g->steer_value;
        if (g->meta.settings.pointer == IB_POINTER_DRAG && bmf_fabsf(g->steer_value) > bmf_fabsf(out.x)) out.x = g->steer_value;
    }
    out.y = -in->axis[IB_AXIS_LIFT].y;
    out.brake = bmf_input_down(in, IB_BUTTON_BRAKE) || g->touch_brake;
    out.dash = bmf_input_pressed(in, IB_BUTTON_DASH) || dash_tap;
    out.grav = bmf_input_pressed(in, IB_BUTTON_GRAVITY);
    return out;
}

// ---------------------------------------------------------------- the camera (Game.ts:379-425)
static f32 ib_damp(f32 current, f32 target, f32 lambda, f32 dt) { return ib_lerp(current, target, 1.0f - bmf_expf(-lambda * dt)); }

// The highest platform top under (x, y), not walls or collapsed ones (render/draw.ts groundBelow).
static b32 ib_ground_below(const ib_sim* s, f32 x, f32 y, f32* ground) {
    b32 found = 0;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, x, 400.0f, 400.0f)) continue;
        i32 end = s->chunk_platform_first[c] + s->chunk_platform_count[c];
        for (i32 p = s->chunk_platform_first[c]; p < end; p++) {
            if (s->platform_collapsed[p] || s->platform_kind[p] == IB_PLAT_WALL) continue;
            ib_rect r = ib_platform_rect(s, p, s->time);
            if (x < r.x - 4.0f || x > r.x + r.w + 4.0f || r.y < y - 4.0f) continue;
            if (!found || r.y < *ground) *ground = r.y;
            found = 1;
        }
    }
    return found;
}

static void ib_view_snap(ib_view* v, f32 ball_x, f32 ball_y) {
    v->x = ball_x;
    v->y = ball_y - 30.0f;
    v->zoom = 1.4f;
    v->anchor = 0.34f;
    v->shake_x = 0.0f;
    v->shake_y = 0.0f;
    v->tilt = 0.0f;
    v->trauma = 0.0f;
    v->punch = 0.0f;
    v->last_punch = 0.0f;
}

static void ib_add_trauma(ib_view* v, f32 amount) { v->trauma = bmf_fminf(1.0f, v->trauma + amount); }

// One tick of the camera: the shake and punch of this step's events (Game.ts feel), then follow.
static void ib_view_update(ib_present* p, const ib_state* g, f32 dt) {
    const ib_sim* s = &g->sim;
    const ib_ball* b = &s->ball;
    ib_view* v = &p->view;
    u32 e = s->events;
    if (e & IB_EVENT_BOUNCE) {
        if (e & IB_EVENT_SPRING) ib_add_trauma(v, 0.18f);
        if (e & IB_EVENT_PERFECT) {
            ib_add_trauma(v, 0.16f);
            v->punch = bmf_fmaxf(v->punch, 0.035f);
        } else if (e & IB_EVENT_FAST) {
            ib_add_trauma(v, 0.08f);
        }
    }
    if (e & IB_EVENT_WALL) ib_add_trauma(v, (e & IB_EVENT_WALL_SKILL) ? 0.24f : 0.14f);
    if (e & IB_EVENT_ENEMY) ib_add_trauma(v, 0.18f);
    if (e & IB_EVENT_DASH) {
        ib_add_trauma(v, 0.14f);
        v->punch = bmf_fminf(v->punch, -0.03f);
    }
    if (e & IB_EVENT_NEAR) {
        ib_add_trauma(v, 0.3f);
        v->punch = bmf_fmaxf(v->punch, 0.04f);
    }
    if (e & IB_EVENT_SHIELD) ib_add_trauma(v, 0.4f);
    if (e & IB_EVENT_DEATH) {
        ib_add_trauma(v, 0.75f);
        v->punch = bmf_fmaxf(v->punch, 0.14f);
    }
    if (e & IB_EVENT_FLOW) v->punch = bmf_fmaxf(v->punch, 0.05f);

    f32 max_v = IB_MAX_VX * s->mods.max_vx;
    f32 pace = ib_clamp(b->vx / max_v, -1.0f, 1.0f);
    // Look ahead: the faster you go, the more road you see in front of you.
    f32 look = b->vx < -40.0f ? 0.62f + bmf_fmaxf(0.0f, -pace) * 0.08f : 0.34f - bmf_fmaxf(0.0f, pace) * 0.1f;
    // Frame the arc instead of chasing every bounce: sit between the ball and its landing.
    f32 ground = 0.0f;
    b32 has_ground = !s->dead && ib_ground_below(s, b->x, b->y, &ground);
    f32 height = has_ground ? bmf_fmaxf(0.0f, ground - b->y) : 0.0f;
    f32 framed = has_ground ? b->y * 0.55f + (ground - 70.0f) * 0.45f : b->y;
    f32 falling = b->vy > 260.0f && !has_ground ? 110.0f : 0.0f;
    f32 speed = bmf_fabsf(b->vx);
    b32 reduced = g->meta.settings.reduced_motion;
    f32 target_zoom = reduced ? 1.35f : ib_clamp(1.42f - speed / 2600.0f, 1.12f, 1.48f) - bmf_fminf(0.16f, height / 2600.0f);
    v->x = ib_damp(v->x, b->x, 8.0f, dt);
    v->y = ib_damp(v->y, framed - 10.0f + falling, 4.2f, dt);
    v->punch = ib_damp(v->punch, 0.0f, 7.0f, dt);
    f32 base_zoom = ib_damp(v->zoom / (1.0f + v->last_punch), target_zoom, 2.2f, dt);
    f32 punch = reduced ? 0.0f : v->punch;
    v->zoom = base_zoom * (1.0f + punch);
    v->last_punch = punch;
    v->anchor = ib_damp(v->anchor, look, 3.0f, dt);
    v->trauma = bmf_fmaxf(0.0f, v->trauma - dt * 1.7f);
    v->time += dt;
    f32 t = v->time;
    f32 shake = reduced ? 0.0f : g->meta.settings.shake;
    f32 k = v->trauma * v->trauma * shake;
    // Smooth layered sines rather than per-frame random jitter.
    v->shake_x = 18.0f * k * (bmf_sinf(t * 41.3f) * 0.6f + bmf_sinf(t * 73.1f + 1.7f) * 0.4f);
    v->shake_y = 14.0f * k * (bmf_sinf(t * 37.7f + 0.5f) * 0.6f + bmf_sinf(t * 67.9f + 2.9f) * 0.4f);
    f32 lean = reduced || shake <= 0.0f ? 0.0f : ib_clamp(b->vx / 20000.0f, -0.022f, 0.022f);
    v->tilt = lean + 0.05f * k * bmf_sinf(t * 29.3f + 4.1f);
}

// ---------------------------------------------------------------- the run flow (game/Game.ts)
static void ib_text(i32 layer, f32 x, f32 y, f32 size, bmf_color color, bmf_text_align align, const char* text) {
    bmf_draw_text(layer, bmf_v2_make(x, y), size, 0.0f, color, align, bmf_str_from_cstr(text));
}

#include "ib_ui.c"
#include "ib_draw.c"

// The defaults of a run without meta (create.ts defaultConfig, Normal pace); makeRun fills the rest.
static ib_config ib_default_config(u32 seed, b32 practice) {
    ib_config c;
    __builtin_memset(&c, 0, sizeof c);
    c.seed = seed;
    c.pace = IB_PACE_NORMAL;
    c.core = IB_CORE_BALANCED;
    c.mutator = IB_MUTATOR_NONE;
    c.practice = practice;
    return c;
}

static void ib_save(ib_state* g) { g->save_dirty = 1; }

// Game.ts makeRun + startRun / startPractice and the attract run behind the title.
static void ib_start_run(ib_state* g, i32 kind, u32 seed) {
    ib_meta* m = &g->meta;
    ib_config config = ib_default_config(seed, kind == IB_RUN_PRACTICE);
    if (kind == IB_RUN_ATTRACT) {
        // The attract run: Normal, Balanced, no modules, only the meta records the unlocks read.
        config.lifetime_perfects = m->life_perfects;
        config.lifetime_walls = m->life_walls;
        config.fragments = ib_bit_count(m->fragments);
        config.best_chain = m->best_chain;
        config.best_distance = m->best_distance;
    } else {
        if (!ib_pace_unlocked(m, m->last_pace)) m->last_pace = IB_PACE_NORMAL;
        if (m->last_mutator != IB_MUTATOR_NONE && !ib_mutators_unlocked(m)) m->last_mutator = IB_MUTATOR_NONE;
        if (kind != IB_RUN_PRACTICE) ib_ensure_contracts(m, g->today);
        b32 tutorial = kind == IB_RUN_NORMAL && !m->tutorial_done && m->runs == 0;
        ib_meta_config(m, &config, tutorial);
        if (kind == IB_RUN_PRACTICE) {
            config.pace = IB_PACE_NORMAL;
            config.mutator = IB_MUTATOR_NONE;
            config.seen = 0;
            config.visited = 0;
        }
    }
    ib_create_run(&g->sim, &config);
    g->run_kind = kind;
    g->daily_day = kind == IB_RUN_DAILY ? g->today : 0u;
    g->mode = kind == IB_RUN_ATTRACT ? IB_MODE_MENU : IB_MODE_PLAY;
    g->committed = kind == IB_RUN_PRACTICE || kind == IB_RUN_ATTRACT;
    g->dead_time = 0.0f;
    g->alive = 1;
    g->run_serial++;   // present snaps the camera and resets the effects
}

// The next normal run's seed: the first Play uses the run's --seed, later ones are dealt from it
// (the original draws a random one).
static u32 ib_play_seed(ib_state* g) {
    if (!g->first_play_done) {
        g->first_play_done = 1;
        return g->init_seed;
    }
    u32 seed = ib_rng_next_u32(&g->seed_stream);
    return seed ? seed : 1u;
}

static void ib_start_attract(ib_state* g) {
    u32 seed = ib_rng_next_u32(&g->attract_stream);
    ib_start_run(g, IB_RUN_ATTRACT, seed ? seed : 1u);
}

static void ib_open_screen(ib_state* g, i32 screen) {
    g->mode = IB_MODE_MENU;
    g->screen = screen;
    ib_rows rows;
    ib_build_rows(g, 0.0f, &rows);
    g->menu_focus = rows.first_focus;
    g->menu_scroll = bmf_max_i32(0, g->menu_focus - (IB_LIST_ROWS - 2));
}

static void ib_go_title(ib_state* g) {
    g->menu_return = IB_SCREEN_TITLE;
    ib_ensure_contracts(&g->meta, g->today);
    if (g->run_kind != IB_RUN_ATTRACT) ib_start_attract(g);
    ib_open_screen(g, IB_SCREEN_TITLE);
}

// Game.ts finish: commit the run (not practice, once) and show the results.
static void ib_finish(ib_state* g) {
    if (g->committed) {
        ib_go_title(g);
        return;
    }
    g->committed = 1;
    ib_commit_run(&g->meta, &g->sim, g->run_kind == IB_RUN_DAILY, g->run_kind == IB_RUN_DAILY ? g->daily_day : g->today, 1, &g->summary);
    if (g->summary.rank_after > g->summary.rank_before) g->ui_sounds |= IB_UI_SOUND_CHORD;
    ib_save(g);
    g->results_serial++;   // present restarts the count-up
    g->menu_return = IB_SCREEN_RESULTS;
    ib_open_screen(g, IB_SCREEN_RESULTS);
}

static void ib_start_play(ib_state* g, i32 kind) {
    if (kind == IB_RUN_DAILY) ib_start_run(g, IB_RUN_DAILY, ib_daily_seed(g->today));
    else if (kind == IB_RUN_PRACTICE) ib_start_run(g, IB_RUN_PRACTICE, IB_PRACTICE_SEED);
    else ib_start_run(g, IB_RUN_NORMAL, ib_play_seed(g));
    g->menu_return = IB_SCREEN_PAUSE;
}

static void ib_back(ib_state* g) {
    if (g->menu_return == IB_SCREEN_PAUSE && g->run_kind != IB_RUN_ATTRACT && !g->sim.dead) ib_open_screen(g, IB_SCREEN_PAUSE);
    else if (g->menu_return == IB_SCREEN_RESULTS) ib_open_screen(g, IB_SCREEN_RESULTS);
    else ib_go_title(g);
}

static void ib_open_menu(ib_state* g, i32 screen) {
    if (g->screen == IB_SCREEN_RESULTS || g->screen == IB_SCREEN_PAUSE || g->screen == IB_SCREEN_TITLE) g->menu_return = g->screen;
    ib_open_screen(g, screen);
}

static void ib_change_setting(ib_state* g, i32 id, i32 dir) {
    ib_settings* s = &g->meta.settings;
    f32 step = 0.1f * (f32)(dir == 0 ? 1 : dir);
    switch (id) {
    case IB_SET_MUSIC: s->music = ib_clamp(bmf_roundf((s->music + step) * 20.0f) / 20.0f, 0.0f, 1.0f); break;
    case IB_SET_SFX: s->sfx = ib_clamp(bmf_roundf((s->sfx + step) * 20.0f) / 20.0f, 0.0f, 1.0f); break;
    case IB_SET_SHAKE: s->shake = ib_clamp(bmf_roundf((s->shake + step) * 20.0f) / 20.0f, 0.0f, 1.0f); break;
    case IB_SET_FLASH: s->flash = ib_clamp(bmf_roundf((s->flash + step) * 20.0f) / 20.0f, 0.0f, 1.0f); break;
    case IB_SET_UI_SCALE: s->ui_scale = ib_clamp(bmf_roundf((s->ui_scale + step * 0.5f) * 20.0f) / 20.0f, 0.85f, 1.35f); break;
    case IB_SET_REDUCED_MOTION: s->reduced_motion = !s->reduced_motion; break;
    case IB_SET_COLORBLIND: s->colorblind = !s->colorblind; break;
    case IB_SET_HAPTICS: s->haptics = !s->haptics; break;
    case IB_SET_GHOST: s->ghost = !s->ghost; break;
    case IB_SET_TOUCH: s->touch = (s->touch + (dir < 0 ? 2 : 1)) % 3; break;
    case IB_SET_POINTER: s->pointer = 1 - s->pointer; break;
    default: break;
    }
    ib_save(g);
}

// A slider set from a tap at x (the bar spans 400..540 units).
static void ib_set_slider(ib_state* g, i32 id, f32 x) {
    ib_settings* s = &g->meta.settings;
    f32 v = bmf_roundf(ib_clamp((x - 400.0f) / 140.0f, 0.0f, 1.0f) * 20.0f) / 20.0f;
    if (id == IB_SET_MUSIC) s->music = v;
    else if (id == IB_SET_SFX) s->sfx = v;
    else if (id == IB_SET_SHAKE) s->shake = v;
    else if (id == IB_SET_FLASH) s->flash = v;
    else if (id == IB_SET_UI_SCALE) s->ui_scale = 0.85f + bmf_roundf(v * 10.0f) * 0.05f;
    ib_save(g);
}

// Runs the action of `row`: dir 0 confirms, -1/+1 are left/right (Game.ts onAction).
static void ib_activate(ib_state* g, const ib_row* row, i32 dir) {
    ib_meta* m = &g->meta;
    if (dir != 0 && row->kind != IB_ROW_SLIDER && row->kind != IB_ROW_CYCLE && row->kind != IB_ROW_TOGGLE) return;
    switch (row->action) {
    case IB_ACT_PLAY: ib_start_play(g, IB_RUN_NORMAL); break;
    case IB_ACT_DAILY: if (g->today != 0u) ib_start_play(g, IB_RUN_DAILY); break;
    case IB_ACT_PRACTICE: ib_start_play(g, IB_RUN_PRACTICE); break;
    case IB_ACT_WORKSHOP: ib_open_menu(g, IB_SCREEN_WORKSHOP); break;
    case IB_ACT_PROGRESS: ib_open_menu(g, IB_SCREEN_PROGRESS); break;
    case IB_ACT_PATHS: ib_open_menu(g, IB_SCREEN_PATHS); break;
    case IB_ACT_SETTINGS: ib_open_menu(g, IB_SCREEN_SETTINGS); break;
    case IB_ACT_BACK: ib_back(g); break;
    case IB_ACT_RESUME: g->mode = IB_MODE_PLAY; break;
    case IB_ACT_RESTART: ib_start_play(g, g->run_kind); break;
    case IB_ACT_END_RUN:
        if (g->run_kind == IB_RUN_PRACTICE) ib_go_title(g);
        else ib_finish(g);
        break;
    case IB_ACT_AGAIN: ib_start_play(g, g->run_kind == IB_RUN_DAILY && g->today != 0u ? IB_RUN_DAILY : IB_RUN_NORMAL); break;
    case IB_ACT_TITLE: ib_go_title(g); break;
    case IB_ACT_PACE: {
        i32 step = dir < 0 ? IB_PACE_COUNT - 1 : 1;
        for (i32 i = 1; i <= IB_PACE_COUNT; i++) {
            i32 next = (m->last_pace + step * i) % IB_PACE_COUNT;
            if (ib_pace_unlocked(m, next)) { m->last_pace = next; break; }
        }
        ib_save(g);
        break;
    }
    case IB_ACT_MUTATOR:
        m->last_mutator = (m->last_mutator + (dir < 0 ? IB_MUTATOR_COUNT - 1 : 1)) % IB_MUTATOR_COUNT;
        ib_save(g);
        break;
    case IB_ACT_CORE:
        if ((m->cores >> row->arg) & 1u) m->equipped_core = row->arg;
        else if (ib_buy(m, IB_BUY_CORE, row->arg)) g->ui_sounds |= IB_UI_SOUND_BLIP;
        ib_save(g);
        break;
    case IB_ACT_MODULE:
        if ((m->modules >> row->arg) & 1u) ib_toggle_module(m, row->arg);
        else if (ib_buy(m, IB_BUY_MODULE, row->arg)) g->ui_sounds |= IB_UI_SOUND_BLIP;
        ib_save(g);
        break;
    case IB_ACT_TUNE:
        if (ib_tune_module(m, row->arg)) {
            ib_save(g);
            g->ui_sounds |= IB_UI_SOUND_CHORD;
        }
        break;
    case IB_ACT_SLOT:
        if (ib_buy(m, IB_BUY_SLOT, 0)) {
            ib_save(g);
            g->ui_sounds |= IB_UI_SOUND_BLIP;
        }
        break;
    case IB_ACT_GRAVITY:
        if (ib_buy(m, IB_BUY_GRAVITY, 0)) {
            ib_save(g);
            g->ui_sounds |= IB_UI_SOUND_BLIP;
        }
        break;
    case IB_ACT_TRAIL:
        if ((m->trails >> row->arg) & 1u) m->equipped_trail = row->arg;
        else if (ib_buy(m, IB_BUY_TRAIL, row->arg)) g->ui_sounds |= IB_UI_SOUND_BLIP;
        ib_save(g);
        break;
    case IB_ACT_SETTING: ib_change_setting(g, row->arg, dir); break;
    default: break;
    }
}

// Menu input: keys and pad move the focus and activate rows, a tap picks a row (or pages the
// list at the right edge). Returns after at most one action.
static void ib_menu_input(ib_state* g, const bmf_input* in, b32 tapped, bmf_v2 tap_at) {
    b32 up = bmf_input_pressed(in, IB_BUTTON_UI_UP), down = bmf_input_pressed(in, IB_BUTTON_UI_DOWN);
    b32 left = bmf_input_pressed(in, IB_BUTTON_UI_LEFT), right = bmf_input_pressed(in, IB_BUTTON_UI_RIGHT);
    b32 confirm = bmf_input_pressed(in, IB_BUTTON_CONFIRM) || bmf_input_pressed(in, IB_BUTTON_DASH);
    b32 back = bmf_input_pressed(in, IB_BUTTON_BACK) || bmf_input_pressed(in, IB_BUTTON_PAUSE);
    if (!(up || down || left || right || confirm || back || tapped)) return;
    ib_rows rows;
    ib_build_rows(g, 0.0f, &rows);
    if (back) {
        // Game.ts onPauseEdge: pause resumes, results go to the title, menus go back.
        if (g->screen == IB_SCREEN_PAUSE) g->mode = IB_MODE_PLAY;
        else if (g->screen == IB_SCREEN_RESULTS) ib_go_title(g);
        else if (g->screen != IB_SCREEN_TITLE) ib_back(g);
        return;
    }
    if (tapped) {
        if (tap_at.x >= IB_SCROLL_X) {   // the scroll edge: a page up or down
            i32 page = tap_at.y < IB_LIST_TOP + IB_ROW_H * (f32)IB_LIST_ROWS * 0.5f ? -(IB_LIST_ROWS - 2) : IB_LIST_ROWS - 2;
            g->menu_scroll = bmf_clamp_i32(g->menu_scroll + page, 0, bmf_max_i32(0, rows.count - IB_LIST_ROWS));
            for (i32 i = g->menu_scroll; i < g->menu_scroll + IB_LIST_ROWS && i < rows.count; i++)
                if (ib_row_selectable(&rows, i)) { g->menu_focus = i; break; }
            return;
        }
        if (tap_at.y < IB_LIST_TOP || tap_at.x < IB_LIST_LEFT - 8.0f || tap_at.x > IB_LIST_RIGHT + 8.0f) return;
        i32 i = g->menu_scroll + bmf_f32_to_i32(bmf_floorf((tap_at.y - IB_LIST_TOP) / IB_ROW_H));
        if (i < 0 || i >= rows.count || i >= g->menu_scroll + IB_LIST_ROWS || !ib_row_selectable(&rows, i)) return;
        g->menu_focus = i;
        const ib_row* row = &rows.row[i];
        if (row->kind == IB_ROW_SLIDER) ib_set_slider(g, row->arg, tap_at.x);
        else if (row->kind != IB_ROW_TEXT) ib_activate(g, row, 0);
        return;
    }
    i32 focus = bmf_clamp_i32(g->menu_focus, 0, bmf_max_i32(0, rows.count - 1));
    if (up || down) {
        i32 step = up ? -1 : 1;
        for (i32 i = focus + step; i >= 0 && i < rows.count; i += step) {
            if (ib_row_selectable(&rows, i)) { focus = i; break; }
        }
        g->menu_focus = focus;
        if (focus < g->menu_scroll) g->menu_scroll = focus;
        if (focus >= g->menu_scroll + IB_LIST_ROWS) g->menu_scroll = focus - IB_LIST_ROWS + 1;
        if (up && focus <= 2) g->menu_scroll = 0;   // show the heads above the first rows
        return;
    }
    if (focus >= rows.count || !ib_row_selectable(&rows, focus)) return;
    const ib_row* row = &rows.row[focus];
    if (row->kind == IB_ROW_TEXT) return;
    if (left || right) ib_activate(g, row, left ? -1 : 1);
    else ib_activate(g, row, 0);
}

static void ib_init(bmf_ctx* cx, void* state, u64 seed) {
    ib_state* g = (ib_state*)state;
    g->init_seed = (u32)(seed & 0xffffffffu);   // the original's seeds are u32
    g->seed_stream = g->init_seed;
    g->attract_stream = g->init_seed ^ 0xa77ac7u;
    g->steer_slot = -1;
    // The save and the day enter the state here (replays carry them).
    ib_meta loaded;
    i32 size = bmf_save_read(cx, &loaded, (i32)sizeof loaded);
    if (size > 0) ib_meta_load(&g->meta, &loaded, size);
    else ib_meta_defaults(&g->meta);
    g->save_loaded = size > 0;
    i32 day = bmf_utc_day(cx);
    g->today = day > 0 && ib_day_valid((u32)day) ? (u32)day : 0u;
    ib_audio_bind(cx);
    ib_make_textures(cx);
    ib_audio_buses(&g->meta.settings);   // the bus volumes from the loaded settings
    ib_start_attract(g);
    ib_go_title(g);
}

static i32 ib_card_at(const ib_sim* s, bmf_v2 at) {
    if (at.x < IB_CARD_LEFT || at.x > IB_CARD_RIGHT) return -1;
    for (i32 i = 0; i < s->choice_count; i++) {
        f32 top = IB_CARD_TOP + (f32)i * IB_CARD_STEP;
        if (at.y >= top && at.y <= top + IB_CARD_H) return i;
    }
    return -1;
}

// One step of the run with the player's (or the autopilot's) input; choices and death.
static void ib_play_step(ib_state* g, const ib_input* frame) {
    ib_sim* s = &g->sim;
    ib_fixed_step(s, frame);
    if (s->choice_kind != IB_CHOICE_NONE && s->choice_count == 0) s->choice_kind = IB_CHOICE_NONE;   // presentChoice
    b32 auto_pick = g->autopilot || g->run_kind == IB_RUN_ATTRACT;   // the attract mode picks the first card at once
    if (s->choice_kind != IB_CHOICE_NONE && auto_pick) ib_resolve_choice(s, 0);
}

// The sounds of this tick (Game.ts feel and the menu actions), then the music (audio.ts update)
// with the intensity Game.ts feeds it: flow and speed.
static void ib_tick_sounds(bmf_ctx* cx, ib_state* g) {
    const ib_sim* s = &g->sim;
    const ib_settings* st = &g->meta.settings;
    ib_audio* a = &g->audio;
    u32 e = s->events;
    if (e & IB_EVENT_BOUNCE) ib_sound_bounce(cx, a, st, bmf_fabsf(s->ball.vy), (e & IB_EVENT_PERFECT) != 0, s->chain, s->biome);
    if (e & IB_EVENT_WALL) ib_sound_wall(cx, a, st, (e & IB_EVENT_WALL_SKILL) != 0);
    if (e & IB_EVENT_ENEMY) ib_sound_bounce(cx, a, st, 420.0f, 1, s->chain, s->biome);
    if (e & IB_EVENT_DASH) ib_sound_simple(cx, a, st, IB_AUDIO_DASH);
    if (e & IB_EVENT_NEAR) ib_sound_simple(cx, a, st, IB_AUDIO_NEAR);
    if (e & IB_EVENT_PICKUP) ib_sound_simple(cx, a, st, IB_AUDIO_PICKUP);
    if (e & (IB_EVENT_SHIELD | IB_EVENT_BIOME)) ib_sound_simple(cx, a, st, IB_AUDIO_BLIP);
    if (e & IB_EVENT_DEATH) ib_sound_simple(cx, a, st, IB_AUDIO_DEATH);
    if (e & (IB_EVENT_FLOW | IB_EVENT_RECORD)) ib_sound_chord(cx, a, st, s->biome);
    if (g->ui_sounds & IB_UI_SOUND_BLIP) ib_sound_simple(cx, a, st, IB_AUDIO_BLIP);
    if (g->ui_sounds & IB_UI_SOUND_CHORD) ib_sound_chord(cx, a, st, s->biome);
    f32 speed = bmf_fminf(1.0f, bmf_fabsf(s->ball.vx) / (IB_MAX_VX * s->mods.max_vx));
    f32 intensity = st->reduced_motion ? 0.2f : bmf_fminf(1.0f, s->flow / 90.0f * 0.65f + speed * 0.45f);
    ib_audio_tick(cx, a, st, s->biome, intensity);
}

// The effects of this tick (Game.ts feel and advance, view.ts update, draw.ts render state):
// particles, texts and rings from the simulation's events, the trail and afterimages, the flash,
// the death fade and the background's crossfade and lift. Presentation only (ib_fx.c), from present.
static void ib_present_fx(bmf_ctx* cx, const ib_state* g, ib_present* p, b32 stepped) {
    ib_fx* f = &p->fx;
    const ib_sim* s = &g->sim;
    const ib_settings* st = &g->meta.settings;
    const ib_ball* b = &s->ball;
    b32 reduced = st->reduced_motion;
    f32 flash_mul = st->flash;
    f32 dt = cx->dt;
    const ib_look* look = &IB_LOOKS[s->biome];
    i32 n = reduced ? 4 : 12;
    i32 trail = g->run_kind == IB_RUN_ATTRACT ? IB_TRAIL_DUSK : g->meta.equipped_trail;
    u32 trail_color = IB_TRAIL_COLORS[trail];
    f32 x = b->x, y = b->y;
    u32 e = s->events;
    if (e & IB_EVENT_BOUNCE) {
        f32 vy = bmf_fabsf(b->vy);
        f32 ground = y + b->r;
        ib_fx_impact(f, BMF_PI * 0.5f, 0.1f + bmf_fminf(0.2f, vy / 5200.0f));
        ib_fx_dust(f, x, ground, look->dust, reduced ? 2 : 6, bmf_fminf(1.4f, vy / 900.0f));
        if (e & IB_EVENT_SPRING) ib_fx_sparks(f, x, ground, b->surface == IB_PLAT_LAUNCH ? 0xFFB15AFFu : 0x8CFF9EFFu, reduced ? 3 : 10, 420.0f, 0.9f, -BMF_PI * 0.5f);
        if (e & IB_EVENT_PERFECT) {
            i32 chain = bmf_f32_to_i32(bmf_floorf(s->chain));
            ib_fx_stars(f, x, ground - 4.0f, 0xFFE08AFFu, reduced ? 4 : 9, 260.0f);
            ib_fx_text(f, x, ground - 34.0f, IB_FLOAT_PERFECT, chain, 0xFFE08AFFu, 16.0f + bmf_fminf(8.0f, (f32)chain * 0.4f));
            ib_fx_ring(f, x, ground, 0xFFE08AFFu, 1.1f, 0.34f, 3.0f);
            f->flash = bmf_fmaxf(f->flash, 0.14f * flash_mul);
        } else if (e & IB_EVENT_FAST) {
            ib_fx_sparks(f, x, ground, 0xFFF4DCFFu, reduced ? 2 : 6, 320.0f, 1.4f, -BMF_PI * 0.5f);
            ib_fx_ring(f, x, ground, 0xFFFFFFFFu, 0.8f, 0.3f, 2.0f);
        } else {
            ib_fx_ring(f, x, ground, look->lip, 0.55f, 0.28f, 1.5f);
        }
    }
    if (e & IB_EVENT_WALL) {
        b32 skill = (e & IB_EVENT_WALL_SKILL) != 0;
        ib_fx_impact(f, 0.0f, 0.2f);
        ib_fx_sparks(f, x, y, 0xD7FFF0FFu, n, 260.0f, 1.6f, b->vx > 0.0f ? 0.0f : BMF_PI);
        ib_fx_ring(f, x, y, skill ? 0x9EE7C4FFu : 0xFFFFFFFFu, skill ? 1.0f : 0.5f, 1.0f, 2.5f);
        if (skill) ib_fx_text(f, x, y - 26.0f, IB_FLOAT_WALL, 0, 0x9EE7C4FFu, 15.0f);
    }
    if (e & IB_EVENT_ENEMY) {
        ib_fx_impact(f, BMF_PI * 0.5f, 0.24f);
        ib_fx_burst(f, x, y, 0xFFD0E4FFu, n, 150.0f, 3.0f);
        ib_fx_stars(f, x, y + 8.0f, 0xFFD0E4FFu, reduced ? 3 : 6, 180.0f);
        ib_fx_text(f, x, y - 26.0f, IB_FLOAT_STEP, 0, 0xFFD0E4FFu, 15.0f);
    }
    if (e & IB_EVENT_DASH) {
        ib_fx_sparks(f, x, y, 0xFFFFFFFFu, reduced ? 4 : 12, 360.0f, 1.1f, bmf_atan2f(-b->vy, -b->vx));
        ib_fx_ring(f, x, y, trail_color, 0.9f, 1.0f, 3.0f);
        ib_fx_impact(f, bmf_atan2f(b->vy, b->vx), -0.2f);
    }
    if (e & IB_EVENT_NEAR) {
        ib_fx_text(f, x, y - 38.0f, s->dash_timer > 0.0f ? IB_FLOAT_THREADED : IB_FLOAT_NEAR, 0, 0xFFFFFFFFu, 16.0f);
        ib_fx_ring(f, x, y, 0xFFFFFFFFu, 1.3f, 1.0f, 2.5f);
        ib_fx_sparks(f, x, y, 0xFFFFFFFFu, reduced ? 3 : 8, 300.0f, BMF_TAU, -BMF_PI * 0.5f);
        f->flash = bmf_fmaxf(f->flash, 0.24f * flash_mul);
    }
    if (e & IB_EVENT_PICKUP) {
        i32 kind = s->last_pickup_kind;
        u32 c = kind == IB_PICK_SHIELD ? 0x9EE7FFFFu : kind == IB_PICK_ECHO ? look->accent : kind == IB_PICK_FRAGMENT ? 0xFFF4C2FFu : 0xFFE08AFFu;
        ib_fx_stars(f, x, y, c, reduced ? 3 : kind == IB_PICK_FRAGMENT ? 14 : 6, kind == IB_PICK_FRAGMENT ? 260.0f : 150.0f);
        ib_fx_ring(f, x, y, c, 0.7f, 1.0f, 2.0f);
        i32 value = bmf_f32_to_i32(s->last_pickup_value);
        if (kind == IB_PICK_GEM && value > 0) ib_fx_text(f, x, y - 20.0f, IB_FLOAT_GEM, value, 0xFFE08AFFu, 13.0f);
        if (kind == IB_PICK_ECHO) ib_fx_text(f, x, y - 20.0f, IB_FLOAT_ECHO, value, c, 13.0f);
    }
    if (e & IB_EVENT_SHIELD) {
        static const u32 colors[2] = { 0x9EE7FFFFu, 0xE8FBFFFFu };
        ib_fx_ring(f, x, y, 0x9EE7FFFFu, 1.6f, 1.0f, 3.0f);
        ib_fx_shatter(f, x, y, colors, 2, reduced ? 6 : 16, 260.0f);
    }
    if (e & IB_EVENT_DEATH) {
        u32 colors[3] = { 0xF7F2FFFFu, trail_color, 0xFF8A7AFFu };
        ib_fx_shatter(f, x, y, colors, 3, reduced ? 8 : 26, 380.0f);
        ib_fx_burst(f, x, y, 0xFF8A7AFFu, reduced ? 6 : 18, 240.0f, 3.0f);
        ib_fx_ring(f, x, y, 0xFF8A7AFFu, 2.0f, 1.0f, 4.0f);
        f->flash = bmf_fmaxf(f->flash, 0.4f * flash_mul);
    }
    if (e & IB_EVENT_FLOW) {
        ib_fx_ring(f, x, y, 0xFFE08AFFu, 2.4f, 1.0f, 4.0f);
        ib_fx_stars(f, x, y, 0xFFE08AFFu, reduced ? 4 : 12, 320.0f);
        f->flash = bmf_fmaxf(f->flash, 0.12f * flash_mul);
    }
    if (e & IB_EVENT_RECORD) {
        ib_fx_stars(f, x, y, 0xFFE08AFFu, reduced ? 4 : 16, 340.0f);
        ib_fx_text(f, x, y - 44.0f, IB_FLOAT_BEST, 0, 0xFFE08AFFu, 20.0f);
    }
    if (e & IB_EVENT_RESPAWN) f->trail_count = 0;

    // Game.ts advance, once per 60 Hz frame of the original: the trail and the dash afterimages.
    if (stepped) {
        f->frame_parity ^= 1;
        if (f->frame_parity) {
            f32 speed = ib_hypot(b->vx, b->vy);
            if (s->dead) f->trail_count = 0;
            else if (speed > 240.0f || s->dash_timer > 0.0f) ib_fx_push_trail(f, x, y, speed);
            else {
                ib_fx_shift_trail(f);
                ib_fx_shift_trail(f);
            }
            if (s->dash_timer > 0.0f && !s->dead && !reduced) ib_fx_afterimage(f, x, y);
            if (trail == IB_TRAIL_EMBER && speed > 520.0f && !s->dead && ib_fx_rand(f) < 0.35f) ib_fx_sparks(f, x, y, 0xFF8A3CFFu, 1, 80.0f, BMF_TAU, -BMF_PI * 0.5f);
        }
    }
    ib_fx_update(f, dt);
    f->flash = bmf_fmaxf(0.0f, f->flash - dt * 2.4f);
    b32 attract = g->run_kind == IB_RUN_ATTRACT;
    f->dead_fade = s->dead && !attract ? bmf_fminf(1.0f, f->dead_fade + dt * 2.2f) : bmf_fmaxf(0.0f, f->dead_fade - dt * 4.0f);

    // The background: the biome under the ball (a fresh run cuts straight to it; a border fades
    // over 1.6 s) and its vertical parallax (draw.ts render state).
    i32 under = ib_chunk_under(s, b->x);
    i32 biome = under >= 0 ? s->chunk_biome[under] : s->biome;
    if (biome != f->bg_biome) {
        f->bg_prev = f->bg_biome;
        f->bg_biome = biome;
        f->bg_mix = f->bg_ref_set ? 0.0f : 1.0f;
    }
    f->bg_mix = bmf_fminf(1.0f, f->bg_mix + dt / 1.6f);
    f32 floor = under >= 0 ? s->chunk_floor_y[under] : p->view.y;
    f->bg_ref = f->bg_ref_set ? ib_damp_to(f->bg_ref, floor, 1.5f, dt) : floor;
    f->bg_ref_set = 1;
    f32 lift = ib_clamp((f->bg_ref - p->view.y - 40.0f) * 0.45f, -90.0f, 160.0f);
    f->bg_lift = ib_damp_to(f->bg_lift, lift, 3.0f, dt);
}

static void ib_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    ib_state* g = (ib_state*)state;
    ib_sim* s = &g->sim;
    ib_meta* m = &g->meta;
    s->events = 0;
    g->ui_sounds = 0;
    if (bmf_input_pressed(in, IB_BUTTON_AUTOPILOT)) g->autopilot = !g->autopilot;
    if (bmf_input_pressed(in, IB_BUTTON_LABELS)) g->labels = !g->labels;
    if (bmf_input_pressed(in, IB_BUTTON_POINTER_MODE)) { m->settings.pointer = 1 - m->settings.pointer; ib_save(g); }
    if (bmf_input_pressed(in, IB_BUTTON_TOUCH_MODE)) { m->settings.touch = (m->settings.touch + 1) % 3; ib_save(g); }
    b32 dash_tap = 0;
    bmf_v2 tap_at = bmf_v2_make(0.0f, 0.0f);
    b32 tapped = ib_track_pointers(g, in, &dash_tap, &tap_at);

    if (bmf_input_pressed(in, IB_BUTTON_PRACTICE) && g->mode != IB_MODE_CHOICE) {
        // F7: the title's Practice button from anywhere (back to the title from practice).
        if (g->run_kind == IB_RUN_PRACTICE) ib_go_title(g);
        else ib_start_play(g, IB_RUN_PRACTICE);
    } else if (g->mode == IB_MODE_PLAY) {
        if (bmf_input_pressed(in, IB_BUTTON_PAUSE)) {
            g->menu_return = IB_SCREEN_PAUSE;
            ib_open_screen(g, IB_SCREEN_PAUSE);
        } else {
            ib_input frame = g->autopilot ? ib_autopilot(s) : ib_read_input(g, in, dash_tap);
            ib_play_step(g, &frame);
            if (s->choice_kind != IB_CHOICE_NONE) g->mode = IB_MODE_CHOICE;
            if (s->dead) {
                g->mode = IB_MODE_DEAD;
                g->dead_time = 0.0f;
            }
        }
    } else if (g->mode == IB_MODE_CHOICE) {
        i32 tapped_card = tapped ? ib_card_at(s, tap_at) : -1;
        if (g->autopilot) ib_resolve_choice(s, 0);
        else if (bmf_input_pressed(in, IB_BUTTON_CARD1)) ib_resolve_choice(s, 0);
        else if (bmf_input_pressed(in, IB_BUTTON_CARD2)) ib_resolve_choice(s, 1);
        else if (bmf_input_pressed(in, IB_BUTTON_CARD3)) ib_resolve_choice(s, 2);
        else if (tapped_card >= 0) ib_resolve_choice(s, tapped_card);
        if (s->choice_kind == IB_CHOICE_NONE) {
            g->mode = IB_MODE_PLAY;
            g->ui_sounds |= IB_UI_SOUND_BLIP;   // Game.ts pick
        }
    } else if (g->mode == IB_MODE_DEAD) {
        g->dead_time += cx->dt;
        if (g->dead_time >= IB_RESULTS_DELAY) ib_finish(g);   // results 0.72 s after the death
    } else if (g->mode == IB_MODE_MENU) {
        // The attract run plays behind the title and the menus opened from it.
        b32 behind = g->run_kind == IB_RUN_ATTRACT;
        if (behind) {
            ib_input frame = ib_autopilot(s);
            ib_play_step(g, &frame);
            if (s->dead) ib_start_attract(g);
        }
        ib_menu_input(g, in, tapped, tap_at);
    }
    ib_tick_sounds(cx, g);
    // Haptics (Game.ts buzz), requests like sounds: only with the setting on and without reduced motion.
    if (m->settings.haptics && !m->settings.reduced_motion) {
        u32 e = s->events;
        if (e & IB_EVENT_BOUNCE) bmf_vibrate((e & IB_EVENT_PERFECT) ? 12 : 6);
        if (e & IB_EVENT_DASH) bmf_vibrate(10);
        if (e & IB_EVENT_NEAR) bmf_vibrate(16);
        if (e & IB_EVENT_DEATH) bmf_vibrate(28);
    }
    g->alive = !s->dead;
    if (g->save_dirty) {
        g->save_dirty = 0;
        bmf_save_write(cx, &g->meta, (i32)sizeof g->meta);   // no result: the state must not depend on whether it was written
        g->saves_written++;                                    // write requests (replays and headless runs count them too)
    }
}

// After every tick: the camera, the effects and the results count-up from the new state. A new run
// (run_serial changed) snaps the camera and resets the effects; nothing here feeds back into tick.
static void ib_present_tick(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    (void)in;
    const ib_state* g = (const ib_state*)state;
    const ib_sim* s = &g->sim;
    ib_present* p = (ib_present*)present;
    if (p->run_serial != g->run_serial) {
        // From where the run started (ib_create_run), not where the ball is now: the attract run
        // started in init has already taken its first step when present first sees it.
        p->run_serial = g->run_serial;
        p->draw_prev_x = IB_START_X;
        p->draw_prev_y = IB_START_Y;
        ib_view_snap(&p->view, IB_START_X, IB_START_Y);
        p->view_prev = p->view;
        ib_fx_reset(&p->fx, s->config.seed, IB_BIOME_MEADOW);
    } else {
        p->draw_prev_x = p->ball_x;
        p->draw_prev_y = p->ball_y;
        p->view_prev = p->view;
    }
    b32 stepped = s->steps != p->last_steps;
    p->last_steps = s->steps;
    p->ball_x = s->ball.x;
    p->ball_y = s->ball.y;
    // The count-up: from 0 when the results open, + dt each tick that began on the results screen.
    if (p->results_serial != g->results_serial) {
        p->results_serial = g->results_serial;
        p->results_time = 0.0f;
    } else if (p->was_results) {
        p->results_time += cx->dt;
    }
    p->was_results = g->mode == IB_MODE_MENU && g->screen == IB_SCREEN_RESULTS;
    ib_view_update(p, g, cx->dt);
    ib_present_fx(cx, g, p, stepped);
}

// ---------------------------------------------------------------- the game
static const bmf_game_desc ib_game = {
    .api_version = BMF_API_VERSION,
    .name = "infinitebounce",
    .state_size = (i32)sizeof(ib_state),
    .state_layout_hash = 0x3ef9c136137714fbull,   // bmf_fields_hash(ib_fields); a debug run with a stale value prints the right one
    .tick_rate = 120,
    // Arena budgets (D-39): measured high water level 0.5 MB (baked sounds), permanent 0; draw2d at most 6 447
    // instances in one frame over every golden replay (`profile`'s instances_max; the contracts screen), so a
    // capacity of 12 288 (56 bytes each per frame, up to 64 more while sorting: frame 2 MiB). On the web every
    // reserved byte is real memory, so ask for little (task 2-05: 21.6 MB of wasm memory before, see PLAN).
    .memory = { .permanent = 1ll << 20, .level = 1ll << 20, .frame = 2ll << 20, .scratch = 1ll << 20, .max_draw_instances = 12288 },
    .fields = ib_fields,
    .field_count = (i32)(sizeof ib_fields / sizeof ib_fields[0]),
    .present_size = (i32)sizeof(ib_present),
    .present_fields = ib_present_fields,
    .present_field_count = (i32)(sizeof ib_present_fields / sizeof ib_present_fields[0]),
    .present = ib_present_tick,
    .actions = ib_actions,
    .action_count = (i32)(sizeof ib_actions / sizeof ib_actions[0]),
    .init = ib_init,
    .tick = ib_tick,
    .draw = ib_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &ib_game; }
