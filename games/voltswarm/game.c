// games/voltswarm: a top-down arena shooter (task 2-11, built from the public docs only).
//
// You are a spark drone in a sealed 36 x 22 m reactor arena. Waves of swarm machines pour in:
// drifters chase you, spitters keep their distance and fire bullet rings, brutes soak damage and
// split into drifters, darts wind up and charge. Shoot them (mouse aim, right stick, arrow keys,
// or the touch fire button's auto-aim) and dash through them. Every kill drops energy shards;
// shards fill the charge meter, and a full meter turns your next dash into a NOVA shockwave.
// Dashing through enemy bullets grazes them away (score and charge). Clear waves, chain kills for
// the multiplier, and beat the high score (saved with bmf_save_*).
//
// Layout: one state block (SoA arrays with live counts, swap-remove, no pointers), a presentation
// block (particles, shake, flashes, the dash trail), procedural sounds and a tick-driven music
// loop, generated sprites (texgen) plus one baked texture (assets/img/floor.png).
//
// bmf-lint: sim

#include "bmf.h"
#include "assets.h"

// ---------------------------------------------------------------- constants (per second, D-37 rule 15)
enum {
    VS_MAX_ENEMIES = 768,
    VS_MAX_EBULLETS = 1536,
    VS_MAX_PBULLETS = 384,
    VS_MAX_PICKUPS = 768,
    VS_MAX_FX = 256,
    VS_MAX_PARTICLES = 3072,
    VS_TRAIL = 10,
    VS_GRID_W = 24, // 1.5 m cells over the 36 x 22 m arena
    VS_GRID_H = 15,
    VS_HP_MAX = 5,
    VS_CHARGE_MAX = 40,
};

static const f32 VS_HALF_W = 18.0f; // m: the arena is 36 x 22 m
static const f32 VS_HALF_H = 11.0f;
static const f32 VS_CELL = 1.5f;
static const f32 VS_VIEW_W = 17.0f; // m: the camera shows at least this much
static const f32 VS_VIEW_H = 9.5f;

static const f32 VS_PLAYER_RADIUS = 0.32f;
static const f32 VS_PLAYER_HIT_RADIUS = 0.22f; // bullets: forgiving
static const f32 VS_PLAYER_SPEED = 7.0f;
static const f32 VS_PLAYER_RESPONSE = 14.0f; // 1/s
static const f32 VS_DASH_SPEED = 17.0f;
static const f32 VS_DASH_TIME = 0.18f;
static const f32 VS_DASH_COOLDOWN = 0.85f;
static const f32 VS_INVULN_TIME = 1.4f;
static const f32 VS_FIRE_RATE = 11.0f; // shots per second
static const f32 VS_POWER_FIRE_RATE = 15.0f;
static const f32 VS_POWER_TIME = 8.0f;
static const f32 VS_PBULLET_SPEED = 22.0f;
static const f32 VS_PBULLET_LIFE = 0.75f;
static const f32 VS_PBULLET_RADIUS = 0.12f;
static const f32 VS_EBULLET_RADIUS = 0.14f;
static const f32 VS_EBULLET_SPEED = 3.6f;
static const f32 VS_EBULLET_LIFE = 7.0f;
static const f32 VS_SPAWN_DELAY = 0.75f; // telegraph before an enemy becomes active
static const f32 VS_BANNER_TIME = 2.2f;
static const f32 VS_CHAIN_TIME = 2.5f;
static const f32 VS_PICKUP_LIFE = 9.0f;
static const f32 VS_MAGNET_RADIUS = 3.2f;
static const f32 VS_COLLECT_RADIUS = 0.6f;
static const f32 VS_NOVA_RADIUS = 5.0f;
static const f32 VS_STEP_TIME = 0.125f; // music: 16th notes at 120 BPM

typedef enum vs_enemy_kind { VS_DRIFTER = 0, VS_SPITTER = 1, VS_BRUTE = 2, VS_DART = 3, VS_ENEMY_KINDS = 4 } vs_enemy_kind;
static const f32 VS_ENEMY_RADIUS[VS_ENEMY_KINDS] = { 0.32f, 0.42f, 0.70f, 0.26f };
static const i32 VS_ENEMY_HP[VS_ENEMY_KINDS] = { 2, 5, 16, 1 };
static const f32 VS_ENEMY_SPEED[VS_ENEMY_KINDS] = { 3.0f, 2.1f, 1.5f, 2.2f };
static const i32 VS_ENEMY_SCORE[VS_ENEMY_KINDS] = { 10, 25, 60, 15 };
static const i32 VS_ENEMY_SHARDS[VS_ENEMY_KINDS] = { 1, 2, 5, 1 };
static const bmf_color VS_ENEMY_COLOR[VS_ENEMY_KINDS] = { 0xFF4FD8FFu, 0xFF9A3CFFu, 0x6CFF7AFFu, 0xFFE94AFFu };

typedef enum vs_phase { VS_PHASE_TITLE = 0, VS_PHASE_PLAY = 1, VS_PHASE_OVER = 2 } vs_phase;
typedef enum vs_wave_state { VS_WAVE_BANNER = 0, VS_WAVE_SPAWNING = 1, VS_WAVE_FIGHT = 2 } vs_wave_state;
typedef enum vs_pickup_kind { VS_SHARD = 0, VS_HEART = 1, VS_POWER = 2 } vs_pickup_kind;
typedef enum vs_fx_kind {
    VS_FX_KILL = 0, // aux: enemy kind
    VS_FX_HIT = 1,
    VS_FX_PICKUP = 2, // aux: pickup kind
    VS_FX_HURT = 3,
    VS_FX_NOVA = 4,
    VS_FX_DEATH = 5,
    VS_FX_WAVE = 6, // aux: the cleared wave
    VS_FX_GRAZE = 7,
    VS_FX_MUZZLE = 8,
} vs_fx_kind;

// Sound ids: bound sounds start after the pak's asset ids.
enum {
    VS_SFX_SHOOT = BMF_ASSET_COUNT,
    VS_SFX_HIT,
    VS_SFX_EXPLODE,
    VS_SFX_BIG_EXPLODE,
    VS_SFX_PICKUP,
    VS_SFX_POWER,
    VS_SFX_HURT,
    VS_SFX_DASH,
    VS_SFX_NOVA,
    VS_SFX_ENEMY_SHOT,
    VS_SFX_WAVE,
    VS_SFX_START,
    VS_SFX_BASS,
    VS_SFX_LEAD,
    VS_SFX_HAT,
    VS_SFX_KICK,
};

// Generated sprite ids.
enum {
    VS_TEX_GLOW = BMF_TEX_GEN_ID_BASE,
    VS_TEX_PLAYER,
    VS_TEX_DRIFTER,
    VS_TEX_SPITTER,
    VS_TEX_BRUTE,
    VS_TEX_DART,
    VS_TEX_BULLET,
    VS_TEX_SHARD,
    VS_TEX_HEART,
    VS_TEX_POWER,
};

// Touch controls (numbered for bmf_touch_owners).
enum { VS_CONTROL_MOVE = 1, VS_CONTROL_FIRE = 2, VS_CONTROL_DASH = 3 };

// ---------------------------------------------------------------- state
typedef struct vs_state {
    bmf_rng rng; // gameplay randomness
    bmf_rng sfx_rng; // sound pitch variation only (so audio changes never move gameplay)
    i32 phase; // vs_phase
    f32 phase_time; // s in the current phase
    i32 start_wave; // wave a new run starts at (0 or 1 = the first; tests set it)
    i32 runs;

    i32 score, high_score, best_wave, new_high;
    i32 chain; // kills in the current chain
    f32 chain_time; // s left before the chain breaks
    i32 multiplier;

    i32 wave, wave_state; // vs_wave_state
    f32 wave_timer;
    i32 wave_total, wave_spawned, waves_cleared;
    f32 spawn_timer;

    bmf_v2 player_pos, player_prev, player_vel, aim, dash_dir;
    i32 hp;
    f32 invuln, dash_time, dash_cooldown, fire_cooldown, power_time;
    i32 dash_id, charge, nova_armed, dashes, novas, shots, hurts, firing, grazes;

    bmf_v2 camera_pos, camera_prev;

    i32 touch_mode, mouse_seen, last_pointer_id;
    bmf_v2 mouse_screen;
    bmf_touch_owners owners;
    bmf_v2 touch_move; // stick value in screen space (y down), as the draw helper wants it
    i32 touch_fire_down, touch_dash_down;

    i32 kills, pickups, power_pickups, heart_pickups, game_overs;
    i32 entity_count, peak_entities;

    i32 music_step;
    f32 music_time;

    // Events of this tick for the presentation (reset at the start of every tick).
    i32 fx_count;
    i32 fx_kind[VS_MAX_FX];
    i32 fx_aux[VS_MAX_FX];
    bmf_v2 fx_pos[VS_MAX_FX];

    i32 enemy_count;
    bmf_v2 enemy_pos[VS_MAX_ENEMIES];
    bmf_v2 enemy_vel[VS_MAX_ENEMIES];
    i32 enemy_kind[VS_MAX_ENEMIES];
    i32 enemy_hp[VS_MAX_ENEMIES];
    i32 enemy_mode[VS_MAX_ENEMIES]; // dart: 0 stalking, 1 charging; spitter: strafe sign
    i32 enemy_dash_id[VS_MAX_ENEMIES]; // the dash that last hit it (one hit per dash)
    f32 enemy_timer[VS_MAX_ENEMIES];
    f32 enemy_spawn[VS_MAX_ENEMIES]; // s of telegraph left (inactive while > 0)
    f32 enemy_flash[VS_MAX_ENEMIES];

    i32 ebullet_count;
    bmf_v2 ebullet_pos[VS_MAX_EBULLETS];
    bmf_v2 ebullet_vel[VS_MAX_EBULLETS];
    f32 ebullet_life[VS_MAX_EBULLETS];

    i32 pbullet_count;
    bmf_v2 pbullet_pos[VS_MAX_PBULLETS];
    bmf_v2 pbullet_vel[VS_MAX_PBULLETS];
    f32 pbullet_life[VS_MAX_PBULLETS];

    i32 pickup_count;
    bmf_v2 pickup_pos[VS_MAX_PICKUPS];
    bmf_v2 pickup_vel[VS_MAX_PICKUPS];
    i32 pickup_kind[VS_MAX_PICKUPS];
    f32 pickup_life[VS_MAX_PICKUPS];
} vs_state;

static const bmf_field vs_fields[] = {
    { "rng", BMF_FIELD_RNG, offsetof(vs_state, rng), 1, 0 },
    { "sfx_rng", BMF_FIELD_RNG, offsetof(vs_state, sfx_rng), 1, 0 },
    { "phase", BMF_FIELD_I32, offsetof(vs_state, phase), 1, 0 },
    { "phase_time", BMF_FIELD_F32, offsetof(vs_state, phase_time), 1, 0 },
    { "start_wave", BMF_FIELD_I32, offsetof(vs_state, start_wave), 1, 0 },
    { "runs", BMF_FIELD_I32, offsetof(vs_state, runs), 1, 0 },
    { "score", BMF_FIELD_I32, offsetof(vs_state, score), 1, 0 },
    { "high_score", BMF_FIELD_I32, offsetof(vs_state, high_score), 1, 0 },
    { "best_wave", BMF_FIELD_I32, offsetof(vs_state, best_wave), 1, 0 },
    { "new_high", BMF_FIELD_I32, offsetof(vs_state, new_high), 1, 0 },
    { "chain", BMF_FIELD_I32, offsetof(vs_state, chain), 1, 0 },
    { "chain_time", BMF_FIELD_F32, offsetof(vs_state, chain_time), 1, 0 },
    { "multiplier", BMF_FIELD_I32, offsetof(vs_state, multiplier), 1, 0 },
    { "wave", BMF_FIELD_I32, offsetof(vs_state, wave), 1, 0 },
    { "wave_state", BMF_FIELD_I32, offsetof(vs_state, wave_state), 1, 0 },
    { "wave_timer", BMF_FIELD_F32, offsetof(vs_state, wave_timer), 1, 0 },
    { "wave_total", BMF_FIELD_I32, offsetof(vs_state, wave_total), 1, 0 },
    { "wave_spawned", BMF_FIELD_I32, offsetof(vs_state, wave_spawned), 1, 0 },
    { "waves_cleared", BMF_FIELD_I32, offsetof(vs_state, waves_cleared), 1, 0 },
    { "spawn_timer", BMF_FIELD_F32, offsetof(vs_state, spawn_timer), 1, 0 },
    { "player_pos", BMF_FIELD_V2, offsetof(vs_state, player_pos), 1, 0 },
    { "player_prev", BMF_FIELD_V2, offsetof(vs_state, player_prev), 1, 0 },
    { "player_vel", BMF_FIELD_V2, offsetof(vs_state, player_vel), 1, 0 },
    { "aim", BMF_FIELD_V2, offsetof(vs_state, aim), 1, 0 },
    { "dash_dir", BMF_FIELD_V2, offsetof(vs_state, dash_dir), 1, 0 },
    { "hp", BMF_FIELD_I32, offsetof(vs_state, hp), 1, 0 },
    { "invuln", BMF_FIELD_F32, offsetof(vs_state, invuln), 1, 0 },
    { "dash_time", BMF_FIELD_F32, offsetof(vs_state, dash_time), 1, 0 },
    { "dash_cooldown", BMF_FIELD_F32, offsetof(vs_state, dash_cooldown), 1, 0 },
    { "fire_cooldown", BMF_FIELD_F32, offsetof(vs_state, fire_cooldown), 1, 0 },
    { "power_time", BMF_FIELD_F32, offsetof(vs_state, power_time), 1, 0 },
    { "dash_id", BMF_FIELD_I32, offsetof(vs_state, dash_id), 1, 0 },
    { "charge", BMF_FIELD_I32, offsetof(vs_state, charge), 1, 0 },
    { "nova_armed", BMF_FIELD_I32, offsetof(vs_state, nova_armed), 1, 0 },
    { "dashes", BMF_FIELD_I32, offsetof(vs_state, dashes), 1, 0 },
    { "novas", BMF_FIELD_I32, offsetof(vs_state, novas), 1, 0 },
    { "shots", BMF_FIELD_I32, offsetof(vs_state, shots), 1, 0 },
    { "hurts", BMF_FIELD_I32, offsetof(vs_state, hurts), 1, 0 },
    { "firing", BMF_FIELD_I32, offsetof(vs_state, firing), 1, 0 },
    { "grazes", BMF_FIELD_I32, offsetof(vs_state, grazes), 1, 0 },
    { "camera_pos", BMF_FIELD_V2, offsetof(vs_state, camera_pos), 1, 0 },
    { "camera_prev", BMF_FIELD_V2, offsetof(vs_state, camera_prev), 1, 0 },
    { "touch_mode", BMF_FIELD_I32, offsetof(vs_state, touch_mode), 1, 0 },
    { "mouse_seen", BMF_FIELD_I32, offsetof(vs_state, mouse_seen), 1, 0 },
    { "last_pointer_id", BMF_FIELD_I32, offsetof(vs_state, last_pointer_id), 1, 0 },
    { "mouse_screen", BMF_FIELD_V2, offsetof(vs_state, mouse_screen), 1, 0 },
    { "owners.control", BMF_FIELD_I32, offsetof(vs_state, owners.control), BMF_INPUT_MAX_POINTERS, 0 },
    { "owners.pointer_id", BMF_FIELD_U32, offsetof(vs_state, owners.pointer_id), BMF_INPUT_MAX_POINTERS, 0 },
    { "touch_move", BMF_FIELD_V2, offsetof(vs_state, touch_move), 1, 0 },
    { "touch_fire_down", BMF_FIELD_I32, offsetof(vs_state, touch_fire_down), 1, 0 },
    { "touch_dash_down", BMF_FIELD_I32, offsetof(vs_state, touch_dash_down), 1, 0 },
    { "kills", BMF_FIELD_I32, offsetof(vs_state, kills), 1, 0 },
    { "pickups", BMF_FIELD_I32, offsetof(vs_state, pickups), 1, 0 },
    { "power_pickups", BMF_FIELD_I32, offsetof(vs_state, power_pickups), 1, 0 },
    { "heart_pickups", BMF_FIELD_I32, offsetof(vs_state, heart_pickups), 1, 0 },
    { "game_overs", BMF_FIELD_I32, offsetof(vs_state, game_overs), 1, 0 },
    { "entity_count", BMF_FIELD_I32, offsetof(vs_state, entity_count), 1, 0 },
    { "peak_entities", BMF_FIELD_I32, offsetof(vs_state, peak_entities), 1, 0 },
    { "music_step", BMF_FIELD_I32, offsetof(vs_state, music_step), 1, 0 },
    { "music_time", BMF_FIELD_F32, offsetof(vs_state, music_time), 1, 0 },
    { "fx_count", BMF_FIELD_I32, offsetof(vs_state, fx_count), 1, 0 },
    { "fx_kind", BMF_FIELD_I32, offsetof(vs_state, fx_kind), VS_MAX_FX, "fx_count" },
    { "fx_aux", BMF_FIELD_I32, offsetof(vs_state, fx_aux), VS_MAX_FX, "fx_count" },
    { "fx_pos", BMF_FIELD_V2, offsetof(vs_state, fx_pos), VS_MAX_FX, "fx_count" },
    { "enemy_count", BMF_FIELD_I32, offsetof(vs_state, enemy_count), 1, 0 },
    { "enemy_pos", BMF_FIELD_V2, offsetof(vs_state, enemy_pos), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_vel", BMF_FIELD_V2, offsetof(vs_state, enemy_vel), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_kind", BMF_FIELD_I32, offsetof(vs_state, enemy_kind), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_hp", BMF_FIELD_I32, offsetof(vs_state, enemy_hp), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_mode", BMF_FIELD_I32, offsetof(vs_state, enemy_mode), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_dash_id", BMF_FIELD_I32, offsetof(vs_state, enemy_dash_id), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_timer", BMF_FIELD_F32, offsetof(vs_state, enemy_timer), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_spawn", BMF_FIELD_F32, offsetof(vs_state, enemy_spawn), VS_MAX_ENEMIES, "enemy_count" },
    { "enemy_flash", BMF_FIELD_F32, offsetof(vs_state, enemy_flash), VS_MAX_ENEMIES, "enemy_count" },
    { "ebullet_count", BMF_FIELD_I32, offsetof(vs_state, ebullet_count), 1, 0 },
    { "ebullet_pos", BMF_FIELD_V2, offsetof(vs_state, ebullet_pos), VS_MAX_EBULLETS, "ebullet_count" },
    { "ebullet_vel", BMF_FIELD_V2, offsetof(vs_state, ebullet_vel), VS_MAX_EBULLETS, "ebullet_count" },
    { "ebullet_life", BMF_FIELD_F32, offsetof(vs_state, ebullet_life), VS_MAX_EBULLETS, "ebullet_count" },
    { "pbullet_count", BMF_FIELD_I32, offsetof(vs_state, pbullet_count), 1, 0 },
    { "pbullet_pos", BMF_FIELD_V2, offsetof(vs_state, pbullet_pos), VS_MAX_PBULLETS, "pbullet_count" },
    { "pbullet_vel", BMF_FIELD_V2, offsetof(vs_state, pbullet_vel), VS_MAX_PBULLETS, "pbullet_count" },
    { "pbullet_life", BMF_FIELD_F32, offsetof(vs_state, pbullet_life), VS_MAX_PBULLETS, "pbullet_count" },
    { "pickup_count", BMF_FIELD_I32, offsetof(vs_state, pickup_count), 1, 0 },
    { "pickup_pos", BMF_FIELD_V2, offsetof(vs_state, pickup_pos), VS_MAX_PICKUPS, "pickup_count" },
    { "pickup_vel", BMF_FIELD_V2, offsetof(vs_state, pickup_vel), VS_MAX_PICKUPS, "pickup_count" },
    { "pickup_kind", BMF_FIELD_I32, offsetof(vs_state, pickup_kind), VS_MAX_PICKUPS, "pickup_count" },
    { "pickup_life", BMF_FIELD_F32, offsetof(vs_state, pickup_life), VS_MAX_PICKUPS, "pickup_count" },
};

// ---------------------------------------------------------------- presentation block
typedef struct vs_present {
    bmf_rng rng;
    f32 time; // s of presentation (pulses, blinking)
    i32 particle_count;
    bmf_v2 particle_pos[VS_MAX_PARTICLES];
    bmf_v2 particle_vel[VS_MAX_PARTICLES];
    f32 particle_life[VS_MAX_PARTICLES];
    f32 particle_max_life[VS_MAX_PARTICLES];
    f32 particle_size[VS_MAX_PARTICLES];
    u32 particle_color[VS_MAX_PARTICLES];
    i32 particle_spark[VS_MAX_PARTICLES]; // 1 = a streak along the velocity, 0 = a glow dot
    f32 shake;
    bmf_v2 shake_offset;
    f32 flash;
    u32 flash_color;
    f32 nova_time;
    bmf_v2 nova_pos;
    f32 banner_pulse;
    i32 trail_count;
    bmf_v2 trail_pos[VS_TRAIL];
    f32 trail_age[VS_TRAIL];
} vs_present;

static const bmf_field vs_present_fields[] = {
    { "time", BMF_FIELD_F32, offsetof(vs_present, time), 1, 0 },
    { "particle_count", BMF_FIELD_I32, offsetof(vs_present, particle_count), 1, 0 },
    { "particle_pos", BMF_FIELD_V2, offsetof(vs_present, particle_pos), VS_MAX_PARTICLES, "particle_count" },
    { "shake", BMF_FIELD_F32, offsetof(vs_present, shake), 1, 0 },
    { "shake_offset", BMF_FIELD_V2, offsetof(vs_present, shake_offset), 1, 0 },
    { "flash", BMF_FIELD_F32, offsetof(vs_present, flash), 1, 0 },
    { "nova_time", BMF_FIELD_F32, offsetof(vs_present, nova_time), 1, 0 },
    { "trail_count", BMF_FIELD_I32, offsetof(vs_present, trail_count), 1, 0 },
};

// ---------------------------------------------------------------- input
// Button bits: BUTTON actions in table order.
enum { VS_BUTTON_FIRE = 0, VS_BUTTON_DASH = 1, VS_BUTTON_START = 2 };
enum { VS_AXIS_MOVE = 0, VS_AXIS_AIM = 1 };

static const bmf_action vs_actions[] = {
    { "fire", BMF_ACTION_BUTTON, { BMF_KEY_J, BMF_KEY_K, BMF_PAD_RIGHT_TRIGGER, BMF_PAD_X } },
    { "dash", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_KEY_LEFT_SHIFT, BMF_MOUSE_RIGHT, BMF_PAD_LEFT_TRIGGER, BMF_PAD_LEFT_SHOULDER, BMF_PAD_RIGHT_SHOULDER, BMF_PAD_A } },
    { "start", BMF_ACTION_BUTTON, { BMF_KEY_ENTER, BMF_KEY_KP_ENTER, BMF_PAD_START } },
    { "move", BMF_ACTION_AXIS2, { BMF_KEYS_WASD, BMF_PAD_LEFT_STICK, BMF_PAD_DPAD } },
    { "aim", BMF_ACTION_AXIS2, { BMF_KEYS_ARROWS, BMF_PAD_RIGHT_STICK } },
    { "pointer", BMF_ACTION_POINTER, { 0 } },
};

static const char* const vs_zone_names[] = { "enemies", "bullets", "draw_world", "draw_hud" };
enum { VS_ZONE_ENEMIES = BMF_ZONE_GAME_FIRST + 0, VS_ZONE_BULLETS, VS_ZONE_DRAW_WORLD, VS_ZONE_DRAW_HUD };

// ---------------------------------------------------------------- the save
typedef struct vs_save {
    u32 magic; // 'VSW1'
    i32 high_score;
    i32 best_wave;
    i32 runs;
} vs_save;
static const u32 VS_SAVE_MAGIC = 0x31575356u;

// ---------------------------------------------------------------- shared helpers (tick and draw)
static bmf_v2 vs_view_from_input(const bmf_input* in) {
    if (in->view_width == 0 || in->view_height == 0) return bmf_v2_make(320.0f, 180.0f);
    return bmf_v2_make((f32)in->view_width, (f32)in->view_height);
}

static bmf_camera vs_world_camera(bmf_v2 view, bmf_v2 position) {
    bmf_camera camera = bmf_camera_world_default();
    camera.position = position;
    camera.pixels_per_unit = bmf_fminf(view.x / VS_VIEW_W, view.y / VS_VIEW_H);
    if (!(camera.pixels_per_unit > 0.0f)) camera.pixels_per_unit = BMF_DRAW_WORLD_PIXELS_PER_METER;
    return camera;
}

typedef struct vs_touch_layout {
    bmf_v2 stick, fire, dash;
    f32 stick_radius, fire_radius, dash_radius;
} vs_touch_layout;

// Window-anchored touch controls in screen pixels (y down), from the recorded view size.
static vs_touch_layout vs_touch_layout_for(bmf_v2 view) {
    vs_touch_layout l;
    f32 r = bmf_clampf(bmf_fminf(view.x, view.y) * 0.16f, 22.0f, 90.0f);
    l.stick_radius = r;
    l.stick = bmf_v2_make(r * 1.6f, view.y - r * 1.6f);
    l.fire_radius = r * 0.85f;
    l.fire = bmf_v2_make(view.x - r * 1.6f, view.y - r * 1.6f);
    l.dash_radius = r * 0.55f;
    l.dash = bmf_v2_make(view.x - r * 3.55f, view.y - r * 0.85f);
    return l;
}

static bmf_color vs_with_alpha(bmf_color c, f32 alpha) {
    i32 a = bmf_f32_to_i32(bmf_saturatef(alpha) * 255.0f + 0.5f);
    return (c & 0xFFFFFF00u) | (u32)a;
}

static bmf_color vs_scale_alpha(bmf_color c, f32 alpha) {
    f32 a = (f32)(c & 0xFFu) / 255.0f;
    return vs_with_alpha(c, a * alpha);
}

// ---------------------------------------------------------------- simulation helpers
static void vs_fx(vs_state* s, i32 kind, i32 aux, bmf_v2 at) {
    if (s->fx_count >= VS_MAX_FX) return;
    i32 i = s->fx_count++;
    s->fx_kind[i] = kind;
    s->fx_aux[i] = aux;
    s->fx_pos[i] = at;
}

// Plays a sound panned by its position relative to the camera, with a little pitch variation.
static void vs_sound(bmf_ctx* cx, vs_state* s, u32 sound, f32 volume, bmf_v2 at, f32 pitch_spread) {
    f32 pan = bmf_clampf((at.x - s->camera_pos.x) / 9.0f, -1.0f, 1.0f);
    f32 jitter = bmf_rng_range_f32(&s->sfx_rng, -pitch_spread, pitch_spread);
    bmf_sfx_play_ex(cx, sound, volume, pan, 1.0f + jitter, BMF_SFX_BUS_SFX);
}

static i32 vs_add_enemy(vs_state* s, i32 kind, bmf_v2 at, f32 spawn_delay) {
    if (s->enemy_count >= VS_MAX_ENEMIES) return -1;
    i32 i = s->enemy_count++;
    f32 r = VS_ENEMY_RADIUS[kind];
    s->enemy_pos[i] = bmf_v2_make(bmf_clampf(at.x, -VS_HALF_W + r, VS_HALF_W - r), bmf_clampf(at.y, -VS_HALF_H + r, VS_HALF_H - r));
    s->enemy_vel[i] = bmf_v2_make(0.0f, 0.0f);
    s->enemy_kind[i] = kind;
    s->enemy_hp[i] = VS_ENEMY_HP[kind] + (kind == VS_BRUTE ? s->wave / 3 : 0);
    s->enemy_mode[i] = (bmf_rng_next_u32(&s->rng) & 1u) ? 1 : -1;
    if (kind == VS_DART) s->enemy_mode[i] = 0;
    s->enemy_dash_id[i] = 0;
    s->enemy_timer[i] = bmf_rng_range_f32(&s->rng, 1.0f, 2.6f);
    s->enemy_spawn[i] = spawn_delay;
    s->enemy_flash[i] = 0.0f;
    return i;
}

static void vs_add_ebullet(vs_state* s, bmf_v2 at, bmf_v2 velocity) {
    if (s->ebullet_count >= VS_MAX_EBULLETS) return;
    i32 i = s->ebullet_count++;
    s->ebullet_pos[i] = at;
    s->ebullet_vel[i] = velocity;
    s->ebullet_life[i] = VS_EBULLET_LIFE;
}

static void vs_add_pbullet(vs_state* s, bmf_v2 at, bmf_v2 direction) {
    if (s->pbullet_count >= VS_MAX_PBULLETS) return;
    i32 i = s->pbullet_count++;
    s->pbullet_pos[i] = at;
    s->pbullet_vel[i] = bmf_v2_scale(direction, VS_PBULLET_SPEED);
    s->pbullet_life[i] = VS_PBULLET_LIFE;
}

static void vs_add_pickup(vs_state* s, i32 kind, bmf_v2 at, bmf_v2 velocity) {
    if (s->pickup_count >= VS_MAX_PICKUPS) return;
    i32 i = s->pickup_count++;
    s->pickup_pos[i] = at;
    s->pickup_vel[i] = velocity;
    s->pickup_kind[i] = kind;
    s->pickup_life[i] = kind == VS_SHARD ? VS_PICKUP_LIFE : VS_PICKUP_LIFE * 1.6f;
}

static bmf_v2 vs_random_direction(bmf_rng* rng) {
    f32 angle = bmf_rng_range_f32(rng, 0.0f, BMF_TAU);
    f32 sn, cs;
    bmf_sincosf(angle, &sn, &cs);
    return bmf_v2_make(cs, sn);
}

static i32 vs_cell_x(f32 x) {
    return bmf_clamp_i32(bmf_f32_to_i32(bmf_floorf((x + VS_HALF_W) / VS_CELL)), 0, VS_GRID_W - 1);
}
static i32 vs_cell_y(f32 y) {
    return bmf_clamp_i32(bmf_f32_to_i32(bmf_floorf((y + VS_HALF_H) / VS_CELL)), 0, VS_GRID_H - 1);
}

static void vs_start_wave(vs_state* s) {
    i32 w = s->wave;
    s->wave_state = VS_WAVE_BANNER;
    s->wave_timer = VS_BANNER_TIME;
    s->wave_total = 18 + 12 * (w - 1) + 2 * (w - 1) * (w - 1);
    s->wave_spawned = 0;
    s->spawn_timer = 0.0f;
}

static void vs_start_run(bmf_ctx* cx, vs_state* s) {
    s->phase = VS_PHASE_PLAY;
    s->phase_time = 0.0f;
    s->runs++;
    s->score = 0;
    s->new_high = 0;
    s->chain = 0;
    s->chain_time = 0.0f;
    s->multiplier = 1;
    s->enemy_count = 0;
    s->ebullet_count = 0;
    s->pbullet_count = 0;
    s->pickup_count = 0;
    s->player_pos = bmf_v2_make(0.0f, 0.0f);
    s->player_prev = s->player_pos;
    s->player_vel = bmf_v2_make(0.0f, 0.0f);
    s->aim = bmf_v2_make(1.0f, 0.0f);
    s->dash_dir = s->aim;
    s->hp = VS_HP_MAX;
    s->invuln = 1.0f;
    s->dash_time = 0.0f;
    s->dash_cooldown = 0.0f;
    s->fire_cooldown = 0.0f;
    s->power_time = 0.0f;
    s->charge = 0;
    s->nova_armed = 0;
    s->wave = s->start_wave > 1 ? s->start_wave : 1;
    vs_start_wave(s);
    // A supply drop next to the start: the first power cell is always within reach.
    vs_add_pickup(s, VS_POWER, bmf_v2_make(3.0f, 0.0f), bmf_v2_make(0.0f, 0.0f));
    vs_sound(cx, s, VS_SFX_START, 0.7f, s->player_pos, 0.0f);
}

static void vs_game_over(bmf_ctx* cx, vs_state* s) {
    s->phase = VS_PHASE_OVER;
    s->phase_time = 0.0f;
    s->game_overs++;
    s->dash_time = 0.0f;
    vs_fx(s, VS_FX_DEATH, 0, s->player_pos);
    vs_sound(cx, s, VS_SFX_BIG_EXPLODE, 1.0f, s->player_pos, 0.0f);
    if (s->wave > s->best_wave) s->best_wave = s->wave;
    if (s->score > s->high_score) {
        s->high_score = s->score;
        s->new_high = 1;
    }
    vs_save save = { VS_SAVE_MAGIC, s->high_score, s->best_wave, s->runs };
    bmf_save_write(cx, &save, (i32)sizeof save);
}

static void vs_hurt_player(bmf_ctx* cx, vs_state* s) {
    s->hp--;
    s->hurts++;
    s->invuln = VS_INVULN_TIME;
    s->chain = 0;
    s->chain_time = 0.0f;
    s->multiplier = 1;
    vs_fx(s, VS_FX_HURT, 0, s->player_pos);
    vs_sound(cx, s, VS_SFX_HURT, 0.9f, s->player_pos, 0.05f);
    // Breathing room: push nearby enemies away and clear close bullets.
    for (i32 i = 0; i < s->enemy_count; i++) {
        bmf_v2 d = bmf_v2_sub(s->enemy_pos[i], s->player_pos);
        f32 dist = bmf_v2_length(d);
        if (dist < 3.0f) s->enemy_vel[i] = bmf_v2_add(s->enemy_vel[i], bmf_v2_scale(bmf_v2_normalize_or_zero(d), 9.0f * (1.0f - dist / 3.0f) + 3.0f));
    }
    for (i32 i = s->ebullet_count - 1; i >= 0; i--) {
        if (bmf_v2_distance_sq(s->ebullet_pos[i], s->player_pos) < 2.5f * 2.5f) {
            i32 last = --s->ebullet_count;
            s->ebullet_pos[i] = s->ebullet_pos[last];
            s->ebullet_vel[i] = s->ebullet_vel[last];
            s->ebullet_life[i] = s->ebullet_life[last];
        }
    }
    if (s->hp <= 0) vs_game_over(cx, s);
}

static void vs_damage_enemy(vs_state* s, i32 i, i32 damage, bmf_v2 push) {
    if (s->enemy_hp[i] <= 0) return;
    s->enemy_hp[i] -= damage;
    s->enemy_flash[i] = 0.09f;
    f32 mass = s->enemy_kind[i] == VS_BRUTE ? 0.25f : 1.0f;
    s->enemy_vel[i] = bmf_v2_add_scaled(s->enemy_vel[i], push, mass);
}

static void vs_nova(bmf_ctx* cx, vs_state* s) {
    s->novas++;
    s->charge = 0;
    s->nova_armed = 0;
    vs_fx(s, VS_FX_NOVA, 0, s->player_pos);
    vs_sound(cx, s, VS_SFX_NOVA, 1.0f, s->player_pos, 0.0f);
    for (i32 i = 0; i < s->enemy_count; i++) {
        if (s->enemy_spawn[i] > 0.0f) continue;
        bmf_v2 d = bmf_v2_sub(s->enemy_pos[i], s->player_pos);
        f32 dist = bmf_v2_length(d);
        if (dist < VS_NOVA_RADIUS) vs_damage_enemy(s, i, 12, bmf_v2_scale(bmf_v2_normalize_or_zero(d), 10.0f));
    }
    for (i32 i = s->ebullet_count - 1; i >= 0; i--) {
        if (bmf_v2_distance_sq(s->ebullet_pos[i], s->player_pos) < (VS_NOVA_RADIUS + 1.0f) * (VS_NOVA_RADIUS + 1.0f)) {
            i32 last = --s->ebullet_count;
            s->ebullet_pos[i] = s->ebullet_pos[last];
            s->ebullet_vel[i] = s->ebullet_vel[last];
            s->ebullet_life[i] = s->ebullet_life[last];
        }
    }
}

static i32 vs_pick_kind(vs_state* s) {
    f32 w = (f32)s->wave;
    f32 roll = bmf_rng_f32(&s->rng);
    f32 p_brute = s->wave >= 3 ? bmf_fminf(0.02f + 0.006f * w, 0.08f) : 0.0f;
    f32 p_spit = s->wave >= 2 ? bmf_fminf(0.08f + 0.03f * w, 0.30f) : 0.0f;
    f32 p_dart = s->wave >= 4 ? bmf_fminf(0.10f + 0.02f * w, 0.25f) : 0.0f;
    if (roll < p_brute) return VS_BRUTE;
    if (roll < p_brute + p_spit) return VS_SPITTER;
    if (roll < p_brute + p_spit + p_dart) return VS_DART;
    return VS_DRIFTER;
}

static void vs_spawn_pack(vs_state* s) {
    bmf_v2 center = bmf_v2_make(0.0f, 0.0f);
    for (i32 attempt = 0; attempt < 10; attempt++) {
        f32 x = bmf_rng_range_f32(&s->rng, -VS_HALF_W + 1.5f, VS_HALF_W - 1.5f);
        f32 y = bmf_rng_range_f32(&s->rng, -VS_HALF_H + 1.5f, VS_HALF_H - 1.5f);
        center = bmf_v2_make(x, y);
        if (bmf_v2_distance(center, s->player_pos) >= 8.0f) break;
    }
    i32 n = 3 + s->wave / 2 + bmf_rng_range_i32(&s->rng, 0, 3);
    n = bmf_min_i32(n, s->wave_total - s->wave_spawned);
    for (i32 k = 0; k < n; k++) {
        i32 kind = vs_pick_kind(s);
        bmf_v2 dir = vs_random_direction(&s->rng);
        f32 r = bmf_rng_range_f32(&s->rng, 0.0f, 1.8f);
        vs_add_enemy(s, kind, bmf_v2_add_scaled(center, dir, r), VS_SPAWN_DELAY + 0.05f * (f32)k);
        s->wave_spawned++;
    }
}

static void vs_kill_enemy(bmf_ctx* cx, vs_state* s, i32 i, i32* sounds_left) {
    i32 kind = s->enemy_kind[i];
    bmf_v2 at = s->enemy_pos[i];
    s->kills++;
    s->chain++;
    s->chain_time = VS_CHAIN_TIME;
    s->multiplier = bmf_min_i32(1 + s->chain / 8, 8);
    s->score += VS_ENEMY_SCORE[kind] * s->multiplier;
    vs_fx(s, VS_FX_KILL, kind, at);
    if (*sounds_left > 0) {
        (*sounds_left)--;
        vs_sound(cx, s, kind == VS_BRUTE ? VS_SFX_BIG_EXPLODE : VS_SFX_EXPLODE, kind == VS_BRUTE ? 0.8f : 0.45f, at, 0.15f);
    }
    for (i32 k = 0; k < VS_ENEMY_SHARDS[kind]; k++) {
        bmf_v2 dir = vs_random_direction(&s->rng);
        f32 speed = bmf_rng_range_f32(&s->rng, 1.0f, 4.0f);
        vs_add_pickup(s, VS_SHARD, at, bmf_v2_scale(dir, speed));
    }
    f32 roll = bmf_rng_f32(&s->rng);
    if (roll < 0.015f && s->hp < VS_HP_MAX) vs_add_pickup(s, VS_HEART, at, bmf_v2_make(0.0f, 0.0f));
    else if (roll > 0.975f) vs_add_pickup(s, VS_POWER, at, bmf_v2_make(0.0f, 0.0f));
    if (kind == VS_BRUTE) {
        for (i32 k = 0; k < 4; k++) {
            f32 angle = (f32)k * (BMF_TAU / 4.0f) + 0.4f;
            f32 sn, cs;
            bmf_sincosf(angle, &sn, &cs);
            bmf_v2 dir = bmf_v2_make(cs, sn);
            i32 child = vs_add_enemy(s, VS_DRIFTER, bmf_v2_add_scaled(at, dir, 0.5f), 0.0f);
            if (child >= 0) s->enemy_vel[child] = bmf_v2_scale(dir, 6.0f);
        }
    }
}

// Enemies, bullets and pickups. `alive` = the player takes part (PLAY); otherwise the swarm idles.
static void vs_update_world(bmf_ctx* cx, vs_state* s, f32 dt, b32 alive) {
    bmf_v2 player = s->player_pos;
    f32 speed_scale = bmf_fminf(1.0f + 0.035f * (f32)(s->wave - 1), 1.45f);
    i32 sounds_left = 4;
    i32 shot_sounds_left = 2;

    // Enemy steering and movement.
    bmf_zone_begin(VS_ZONE_ENEMIES);
    for (i32 i = 0; i < s->enemy_count; i++) {
        if (s->enemy_flash[i] > 0.0f) s->enemy_flash[i] -= dt;
        if (s->enemy_spawn[i] > 0.0f) {
            s->enemy_spawn[i] -= dt;
            continue;
        }
        i32 kind = s->enemy_kind[i];
        bmf_v2 pos = s->enemy_pos[i], vel = s->enemy_vel[i];
        bmf_v2 to_player = bmf_v2_sub(player, pos);
        f32 dist = bmf_v2_length(to_player);
        bmf_v2 dir = dist > 0.0001f ? bmf_v2_scale(to_player, 1.0f / dist) : bmf_v2_make(1.0f, 0.0f);
        if (!alive) dir = bmf_v2_perp(dir); // circle the spot where the player fell
        f32 speed = VS_ENEMY_SPEED[kind] * speed_scale;
        bmf_v2 desired = bmf_v2_scale(dir, speed);
        f32 response = 3.0f;
        s->enemy_timer[i] -= dt;
        if (kind == VS_SPITTER) {
            f32 radial = dist > 7.0f ? 1.0f : (dist < 5.0f ? -1.0f : 0.0f);
            f32 strafe = (f32)s->enemy_mode[i] * 0.7f;
            desired = bmf_v2_scale(bmf_v2_add(bmf_v2_scale(dir, radial), bmf_v2_scale(bmf_v2_perp(dir), strafe)), speed);
            if (alive && s->enemy_timer[i] <= 0.0f && dist < 14.0f) {
                i32 n = bmf_min_i32(5 + s->wave / 3, 10);
                f32 phase = bmf_rng_range_f32(&s->rng, 0.0f, BMF_TAU);
                for (i32 k = 0; k < n; k++) {
                    f32 sn, cs;
                    bmf_sincosf(phase + (f32)k * (BMF_TAU / (f32)n), &sn, &cs);
                    vs_add_ebullet(s, pos, bmf_v2_make(cs * VS_EBULLET_SPEED, sn * VS_EBULLET_SPEED));
                }
                if (s->wave >= 6) // later waves: an aimed burst too
                    for (i32 k = -1; k <= 1; k++) {
                        bmf_v2 aimed = bmf_rot_apply(bmf_rot_from_angle(0.18f * (f32)k), dir);
                        vs_add_ebullet(s, pos, bmf_v2_scale(aimed, VS_EBULLET_SPEED * 1.4f));
                    }
                s->enemy_timer[i] = bmf_rng_range_f32(&s->rng, 2.2f, 3.4f);
                if (shot_sounds_left > 0) {
                    shot_sounds_left--;
                    vs_sound(cx, s, VS_SFX_ENEMY_SHOT, 0.3f, pos, 0.1f);
                }
            }
        } else if (kind == VS_DART) {
            if (s->enemy_mode[i] == 0) { // stalking: slow approach, then wind up
                desired = bmf_v2_scale(dir, speed * 0.6f);
                if (s->enemy_timer[i] <= 0.0f && dist < 11.0f && alive) {
                    s->enemy_mode[i] = 1;
                    s->enemy_timer[i] = 0.55f;
                    vel = bmf_v2_scale(dir, 11.0f * speed_scale);
                }
            } else {
                desired = vel;
                response = 0.0f;
                if (s->enemy_timer[i] <= 0.0f) {
                    s->enemy_mode[i] = 0;
                    s->enemy_timer[i] = bmf_rng_range_f32(&s->rng, 1.2f, 2.4f);
                }
            }
        }
        f32 blend = bmf_fminf(1.0f, response * dt);
        vel = bmf_v2_add(vel, bmf_v2_scale(bmf_v2_sub(desired, vel), blend));
        pos = bmf_v2_add_scaled(pos, vel, dt);
        f32 r = VS_ENEMY_RADIUS[kind];
        if (pos.x < -VS_HALF_W + r) { pos.x = -VS_HALF_W + r; vel.x = bmf_fabsf(vel.x); }
        if (pos.x > VS_HALF_W - r) { pos.x = VS_HALF_W - r; vel.x = -bmf_fabsf(vel.x); }
        if (pos.y < -VS_HALF_H + r) { pos.y = -VS_HALF_H + r; vel.y = bmf_fabsf(vel.y); }
        if (pos.y > VS_HALF_H - r) { pos.y = VS_HALF_H - r; vel.y = -bmf_fabsf(vel.y); }
        s->enemy_pos[i] = pos;
        s->enemy_vel[i] = vel;
    }

    // Uniform grid of active enemies (counting sort by cell), rebuilt every tick in scratch memory.
    bmf_scratch scratch = bmf_scratch_begin(0);
    i32 cell_count = VS_GRID_W * VS_GRID_H;
    i32* cell_start = (i32*)bmf_arena_push_zero(scratch.arena, (i64)(cell_count + 1) * (i64)sizeof(i32), 16);
    i32* cell_of = (i32*)bmf_arena_push(scratch.arena, (i64)(s->enemy_count + 1) * (i64)sizeof(i32));
    i32* cell_items = (i32*)bmf_arena_push(scratch.arena, (i64)(s->enemy_count + 1) * (i64)sizeof(i32));
    for (i32 i = 0; i < s->enemy_count; i++) {
        if (s->enemy_spawn[i] > 0.0f) {
            cell_of[i] = -1;
            continue;
        }
        i32 c = vs_cell_y(s->enemy_pos[i].y) * VS_GRID_W + vs_cell_x(s->enemy_pos[i].x);
        cell_of[i] = c;
        cell_start[c + 1]++;
    }
    for (i32 c = 0; c < cell_count; c++) cell_start[c + 1] += cell_start[c];
    {
        i32* fill = (i32*)bmf_arena_push(scratch.arena, (i64)cell_count * (i64)sizeof(i32));
        for (i32 c = 0; c < cell_count; c++) fill[c] = cell_start[c];
        for (i32 i = 0; i < s->enemy_count; i++)
            if (cell_of[i] >= 0) cell_items[fill[cell_of[i]]++] = i;
    }

    // Separation: each overlapping pair (j > i) pushed apart by half the overlap each.
    for (i32 i = 0; i < s->enemy_count; i++) {
        if (cell_of[i] < 0) continue;
        i32 cx0 = vs_cell_x(s->enemy_pos[i].x), cy0 = vs_cell_y(s->enemy_pos[i].y);
        f32 ri = VS_ENEMY_RADIUS[s->enemy_kind[i]];
        for (i32 gy = bmf_max_i32(cy0 - 1, 0); gy <= bmf_min_i32(cy0 + 1, VS_GRID_H - 1); gy++)
            for (i32 gx = bmf_max_i32(cx0 - 1, 0); gx <= bmf_min_i32(cx0 + 1, VS_GRID_W - 1); gx++) {
                i32 c = gy * VS_GRID_W + gx;
                for (i32 k = cell_start[c]; k < cell_start[c + 1]; k++) {
                    i32 j = cell_items[k];
                    if (j <= i) continue;
                    f32 rsum = ri + VS_ENEMY_RADIUS[s->enemy_kind[j]];
                    bmf_v2 d = bmf_v2_sub(s->enemy_pos[j], s->enemy_pos[i]);
                    f32 d2 = bmf_v2_length_sq(d);
                    if (d2 >= rsum * rsum) continue;
                    f32 dist = bmf_sqrtf(d2);
                    bmf_v2 n = dist > 0.0001f ? bmf_v2_scale(d, 1.0f / dist) : bmf_v2_make(1.0f, 0.0f);
                    f32 push = (rsum - dist) * 0.5f;
                    s->enemy_pos[i] = bmf_v2_add_scaled(s->enemy_pos[i], n, -push);
                    s->enemy_pos[j] = bmf_v2_add_scaled(s->enemy_pos[j], n, push);
                }
            }
    }
    bmf_zone_end(VS_ZONE_ENEMIES);

    bmf_zone_begin(VS_ZONE_BULLETS);
    // Player bullets: swept against the enemies in the 3 x 3 cells around the end point.
    i32 hit_sounds_left = 3;
    for (i32 b = s->pbullet_count - 1; b >= 0; b--) {
        bmf_v2 from = s->pbullet_pos[b];
        bmf_v2 to = bmf_v2_add_scaled(from, s->pbullet_vel[b], dt);
        s->pbullet_life[b] -= dt;
        b32 dead = s->pbullet_life[b] <= 0.0f || to.x < -VS_HALF_W || to.x > VS_HALF_W || to.y < -VS_HALF_H || to.y > VS_HALF_H;
        if (!dead) {
            bmf_v2 seg = bmf_v2_sub(to, from);
            f32 seg_len_sq = bmf_v2_length_sq(seg);
            i32 cx0 = vs_cell_x(to.x), cy0 = vs_cell_y(to.y);
            i32 hit = -1;
            for (i32 gy = bmf_max_i32(cy0 - 1, 0); gy <= bmf_min_i32(cy0 + 1, VS_GRID_H - 1) && hit < 0; gy++)
                for (i32 gx = bmf_max_i32(cx0 - 1, 0); gx <= bmf_min_i32(cx0 + 1, VS_GRID_W - 1) && hit < 0; gx++) {
                    i32 c = gy * VS_GRID_W + gx;
                    for (i32 k = cell_start[c]; k < cell_start[c + 1]; k++) {
                        i32 j = cell_items[k];
                        if (s->enemy_hp[j] <= 0) continue;
                        bmf_v2 rel = bmf_v2_sub(s->enemy_pos[j], from);
                        f32 t = seg_len_sq > 0.0f ? bmf_clampf(bmf_v2_dot(rel, seg) / seg_len_sq, 0.0f, 1.0f) : 0.0f;
                        bmf_v2 closest = bmf_v2_add_scaled(from, seg, t);
                        f32 rsum = VS_ENEMY_RADIUS[s->enemy_kind[j]] + VS_PBULLET_RADIUS;
                        if (bmf_v2_distance_sq(closest, s->enemy_pos[j]) < rsum * rsum) {
                            hit = j;
                            to = closest;
                            break;
                        }
                    }
                }
            if (hit >= 0) {
                vs_damage_enemy(s, hit, 1, bmf_v2_scale(bmf_v2_normalize_or_zero(s->pbullet_vel[b]), 1.6f));
                vs_fx(s, VS_FX_HIT, s->enemy_kind[hit], to);
                if (hit_sounds_left > 0) {
                    hit_sounds_left--;
                    vs_sound(cx, s, VS_SFX_HIT, 0.22f, to, 0.2f);
                }
                dead = 1;
            }
        }
        if (dead) {
            i32 last = --s->pbullet_count;
            s->pbullet_pos[b] = s->pbullet_pos[last];
            s->pbullet_vel[b] = s->pbullet_vel[last];
            s->pbullet_life[b] = s->pbullet_life[last];
        } else {
            s->pbullet_pos[b] = to;
        }
    }
    bmf_scratch_end(scratch);

    // Enemies touching the player: a dash rams them, otherwise they hurt.
    b32 dashing = s->dash_time > 0.0f;
    if (alive) {
        for (i32 i = 0; i < s->enemy_count && s->phase == VS_PHASE_PLAY; i++) {
            if (s->enemy_spawn[i] > 0.0f || s->enemy_hp[i] <= 0) continue;
            f32 rsum = VS_ENEMY_RADIUS[s->enemy_kind[i]] + VS_PLAYER_RADIUS;
            if (bmf_v2_distance_sq(s->enemy_pos[i], s->player_pos) >= rsum * rsum) continue;
            if (dashing) {
                if (s->enemy_dash_id[i] != s->dash_id) {
                    s->enemy_dash_id[i] = s->dash_id;
                    vs_damage_enemy(s, i, 3, bmf_v2_scale(s->dash_dir, 5.0f));
                    vs_fx(s, VS_FX_HIT, s->enemy_kind[i], s->enemy_pos[i]);
                }
            } else if (s->invuln <= 0.0f) {
                vs_hurt_player(cx, s);
            }
        }
    }

    // Dead enemies leave (descending, swap-remove; brute splits append children at the end).
    for (i32 i = s->enemy_count - 1; i >= 0; i--) {
        if (s->enemy_hp[i] > 0) continue;
        vs_kill_enemy(cx, s, i, &sounds_left);
        i32 last = --s->enemy_count;
        s->enemy_pos[i] = s->enemy_pos[last];
        s->enemy_vel[i] = s->enemy_vel[last];
        s->enemy_kind[i] = s->enemy_kind[last];
        s->enemy_hp[i] = s->enemy_hp[last];
        s->enemy_mode[i] = s->enemy_mode[last];
        s->enemy_dash_id[i] = s->enemy_dash_id[last];
        s->enemy_timer[i] = s->enemy_timer[last];
        s->enemy_spawn[i] = s->enemy_spawn[last];
        s->enemy_flash[i] = s->enemy_flash[last];
    }

    // Enemy bullets.
    i32 graze_sounds_left = 2;
    for (i32 b = s->ebullet_count - 1; b >= 0; b--) {
        bmf_v2 p = bmf_v2_add_scaled(s->ebullet_pos[b], s->ebullet_vel[b], dt);
        s->ebullet_life[b] -= dt;
        b32 dead = s->ebullet_life[b] <= 0.0f || p.x < -VS_HALF_W || p.x > VS_HALF_W || p.y < -VS_HALF_H || p.y > VS_HALF_H;
        if (!dead && alive && s->phase == VS_PHASE_PLAY) {
            f32 graze_r = VS_EBULLET_RADIUS + VS_PLAYER_RADIUS + 0.25f;
            f32 hit_r = VS_EBULLET_RADIUS + VS_PLAYER_HIT_RADIUS;
            f32 d2 = bmf_v2_distance_sq(p, s->player_pos);
            if (dashing && d2 < graze_r * graze_r) {
                dead = 1;
                s->grazes++;
                s->score += 5 * s->multiplier;
                if (s->charge < VS_CHARGE_MAX) s->charge++;
                vs_fx(s, VS_FX_GRAZE, 0, p);
                if (graze_sounds_left > 0) {
                    graze_sounds_left--;
                    vs_sound(cx, s, VS_SFX_PICKUP, 0.2f, p, 0.3f);
                }
            } else if (d2 < hit_r * hit_r && s->invuln <= 0.0f && !dashing) {
                dead = 1;
                vs_hurt_player(cx, s);
            }
        }
        if (dead) {
            i32 last = --s->ebullet_count;
            s->ebullet_pos[b] = s->ebullet_pos[last];
            s->ebullet_vel[b] = s->ebullet_vel[last];
            s->ebullet_life[b] = s->ebullet_life[last];
        } else {
            s->ebullet_pos[b] = p;
        }
    }

    // Pickups: drift, get pulled in by the magnet, get collected.
    i32 pickup_sounds_left = 2;
    f32 drag = bmf_fmaxf(0.0f, 1.0f - 3.0f * dt);
    for (i32 i = s->pickup_count - 1; i >= 0; i--) {
        bmf_v2 p = s->pickup_pos[i], v = s->pickup_vel[i];
        s->pickup_life[i] -= dt;
        b32 dead = s->pickup_life[i] <= 0.0f;
        b32 collected = 0;
        if (alive && s->phase == VS_PHASE_PLAY) {
            bmf_v2 to_player = bmf_v2_sub(s->player_pos, p);
            f32 dist = bmf_v2_length(to_player);
            if (dist < VS_COLLECT_RADIUS) collected = 1;
            else if (dist < VS_MAGNET_RADIUS && s->pickup_kind[i] == VS_SHARD) {
                v = bmf_v2_add_scaled(v, bmf_v2_scale(to_player, 1.0f / dist), 45.0f * dt);
                f32 sp = bmf_v2_length(v);
                if (sp > 15.0f) v = bmf_v2_scale(v, 15.0f / sp);
            } else {
                v = bmf_v2_scale(v, drag);
            }
        } else {
            v = bmf_v2_scale(v, drag);
        }
        p = bmf_v2_add_scaled(p, v, dt);
        p.x = bmf_clampf(p.x, -VS_HALF_W + 0.3f, VS_HALF_W - 0.3f);
        p.y = bmf_clampf(p.y, -VS_HALF_H + 0.3f, VS_HALF_H - 0.3f);
        if (collected) {
            i32 kind = s->pickup_kind[i];
            s->pickups++;
            if (kind == VS_SHARD) {
                s->score += 10 * s->multiplier;
                if (s->charge < VS_CHARGE_MAX) s->charge++;
            } else if (kind == VS_HEART) {
                s->heart_pickups++;
                if (s->hp < VS_HP_MAX) s->hp++;
            } else {
                s->power_pickups++;
                s->power_time = VS_POWER_TIME;
            }
            vs_fx(s, VS_FX_PICKUP, kind, p);
            if (kind != VS_SHARD) vs_sound(cx, s, VS_SFX_POWER, 0.7f, p, 0.0f);
            else if (pickup_sounds_left > 0) {
                pickup_sounds_left--;
                f32 pan = bmf_clampf((p.x - s->camera_pos.x) / 9.0f, -1.0f, 1.0f);
                // Shards climb a scale as the meter fills.
                f32 pitch = bmf_exp2f((f32)(s->charge % 13) / 12.0f);
                bmf_sfx_play_ex(cx, VS_SFX_PICKUP, 0.25f, pan, pitch, BMF_SFX_BUS_SFX);
            }
            dead = 1;
        }
        if (dead) {
            i32 last = --s->pickup_count;
            s->pickup_pos[i] = s->pickup_pos[last];
            s->pickup_vel[i] = s->pickup_vel[last];
            s->pickup_kind[i] = s->pickup_kind[last];
            s->pickup_life[i] = s->pickup_life[last];
        } else {
            s->pickup_pos[i] = p;
            s->pickup_vel[i] = v;
        }
    }
    bmf_zone_end(VS_ZONE_BULLETS);
}

// The nearest active enemy to the player, or -1.
static i32 vs_nearest_enemy(const vs_state* s, f32 max_dist) {
    i32 best = -1;
    f32 best_d2 = max_dist * max_dist;
    for (i32 i = 0; i < s->enemy_count; i++) {
        if (s->enemy_spawn[i] > 0.0f) continue;
        f32 d2 = bmf_v2_distance_sq(s->enemy_pos[i], s->player_pos);
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

// A 32-step loop (two bars of 16ths) over four chords: bass, hats, kick, and an arpeggio while playing.
static void vs_music_step(bmf_ctx* cx, vs_state* s) {
    static const i32 ROOTS[4] = { 0, -4, 3, -2 }; // A, F, C, G (semitones from A)
    static const i32 THIRD[4] = { 3, 4, 4, 4 }; // minor, then major
    static const i32 BASS_STEPS = 0x4949; // bit per 16th: 0, 3, 6, 8, 11, 14
    static const i32 ARP[8] = { 0, 1, 2, 3, 2, 1, 0, 2 };
    i32 step = s->music_step;
    i32 bar = (step / 16) % 4;
    i32 in_bar = step % 16;
    b32 playing = s->phase == VS_PHASE_PLAY;
    f32 intensity = playing ? 1.0f : 0.6f;
    if ((BASS_STEPS >> in_bar) & 1) {
        i32 semis = ROOTS[bar] + ((in_bar == 6 || in_bar == 14) ? 12 : 0);
        bmf_sfx_play_ex(cx, VS_SFX_BASS, 0.55f * intensity, 0.0f, bmf_exp2f((f32)semis / 12.0f), BMF_SFX_BUS_MUSIC);
    }
    if (in_bar % 2 == 1) bmf_sfx_play_ex(cx, VS_SFX_HAT, in_bar % 4 == 3 ? 0.35f : 0.18f, 0.25f, 1.0f, BMF_SFX_BUS_MUSIC);
    if (playing && in_bar % 4 == 0) bmf_sfx_play_ex(cx, VS_SFX_KICK, 0.7f, 0.0f, 1.0f, BMF_SFX_BUS_MUSIC);
    if (playing && in_bar % 2 == 0 && s->wave_state != VS_WAVE_BANNER) {
        i32 chord[4] = { 0, THIRD[bar], 7, 12 };
        i32 semis = ROOTS[bar] + chord[ARP[(in_bar / 2) % 8]];
        bmf_sfx_play_ex(cx, VS_SFX_LEAD, 0.22f, -0.2f, bmf_exp2f((f32)semis / 12.0f), BMF_SFX_BUS_MUSIC);
    }
    if (!playing && in_bar == 0) {
        i32 semis = ROOTS[bar] + 12;
        bmf_sfx_play_ex(cx, VS_SFX_LEAD, 0.18f, 0.0f, bmf_exp2f((f32)semis / 12.0f), BMF_SFX_BUS_MUSIC);
    }
    s->music_step = (step + 1) % 64;
}

// ---------------------------------------------------------------- init
static bmf_sfx_desc vs_tone(bmf_sfx_wave wave, f32 gain, f32 frequency, f32 sustain, f32 release) {
    bmf_sfx_desc d = { 0 };
    d.wave = wave;
    d.gain = gain;
    d.frequency = frequency;
    d.sustain_level = 1.0f;
    d.sustain = sustain;
    d.release = release;
    return d;
}

static void vs_bind_sounds(bmf_ctx* cx) {
    bmf_sfx_desc d;
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.20f, 1500.0f, 0.015f, 0.06f);
    d.duty = 0.3f; d.slide = -9.0f; d.lowpass = 6000.0f;
    bmf_sfx_bind(cx, VS_SFX_SHOOT, &d);
    d = vs_tone(BMF_SFX_WAVE_NOISE, 0.35f, 2400.0f, 0.01f, 0.07f);
    d.slide = -4.0f; d.highpass = 800.0f; d.seed = 11;
    bmf_sfx_bind(cx, VS_SFX_HIT, &d);
    d = vs_tone(BMF_SFX_WAVE_NOISE, 0.6f, 900.0f, 0.03f, 0.35f);
    d.slide = -2.5f; d.lowpass = 3000.0f; d.lowpass_sweep = -3.0f; d.seed = 23;
    bmf_sfx_bind(cx, VS_SFX_EXPLODE, &d);
    d = vs_tone(BMF_SFX_WAVE_NOISE, 0.8f, 420.0f, 0.08f, 0.8f);
    d.slide = -1.2f; d.lowpass = 1600.0f; d.lowpass_sweep = -1.5f; d.seed = 37;
    bmf_sfx_bind(cx, VS_SFX_BIG_EXPLODE, &d);
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.22f, 1100.0f, 0.03f, 0.08f);
    d.jump = 7.0f; d.jump_time = 0.04f; d.lowpass = 7000.0f;
    bmf_sfx_bind(cx, VS_SFX_PICKUP, &d);
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.3f, 520.0f, 0.18f, 0.25f);
    d.slide = 1.5f; d.repeat = 0.1f; d.duty = 0.4f; d.lowpass = 5000.0f;
    bmf_sfx_bind(cx, VS_SFX_POWER, &d);
    d = vs_tone(BMF_SFX_WAVE_SAW, 0.5f, 300.0f, 0.08f, 0.25f);
    d.slide = -3.0f; d.lowpass = 2500.0f; d.vibrato_depth = 1.0f; d.vibrato_rate = 25.0f;
    bmf_sfx_bind(cx, VS_SFX_HURT, &d);
    d = vs_tone(BMF_SFX_WAVE_NOISE, 0.3f, 2500.0f, 0.05f, 0.12f);
    d.attack = 0.02f; d.slide = 2.0f; d.highpass = 1200.0f; d.highpass_sweep = 2.0f; d.seed = 5;
    bmf_sfx_bind(cx, VS_SFX_DASH, &d);
    d = vs_tone(BMF_SFX_WAVE_SINE, 0.7f, 240.0f, 0.1f, 0.8f);
    d.slide = -1.5f; d.vibrato_depth = 1.5f; d.vibrato_rate = 30.0f;
    bmf_sfx_bind(cx, VS_SFX_NOVA, &d);
    d = vs_tone(BMF_SFX_WAVE_TRIANGLE, 0.25f, 700.0f, 0.02f, 0.1f);
    d.slide = -3.0f;
    bmf_sfx_bind(cx, VS_SFX_ENEMY_SHOT, &d);
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.25f, 440.0f, 0.12f, 0.3f);
    d.duty = 0.25f; d.jump = 5.0f; d.jump_time = 0.08f; d.repeat = 0.16f; d.lowpass = 4000.0f;
    bmf_sfx_bind(cx, VS_SFX_WAVE, &d);
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.3f, 330.0f, 0.1f, 0.3f);
    d.duty = 0.5f; d.jump = 12.0f; d.jump_time = 0.07f; d.lowpass = 5000.0f;
    bmf_sfx_bind(cx, VS_SFX_START, &d);
    d = vs_tone(BMF_SFX_WAVE_TRIANGLE, 0.6f, 110.0f, 0.08f, 0.08f);
    d.attack = 0.005f; d.decay = 0.05f; d.sustain_level = 0.6f; d.lowpass = 900.0f;
    bmf_sfx_bind(cx, VS_SFX_BASS, &d);
    d = vs_tone(BMF_SFX_WAVE_SQUARE, 0.18f, 440.0f, 0.03f, 0.08f);
    d.attack = 0.003f; d.duty = 0.25f; d.lowpass = 3200.0f;
    bmf_sfx_bind(cx, VS_SFX_LEAD, &d);
    d = vs_tone(BMF_SFX_WAVE_NOISE, 0.15f, 9000.0f, 0.005f, 0.03f);
    d.highpass = 7000.0f; d.seed = 99;
    bmf_sfx_bind(cx, VS_SFX_HAT, &d);
    d = vs_tone(BMF_SFX_WAVE_SINE, 0.8f, 150.0f, 0.02f, 0.12f);
    d.slide = -6.0f;
    bmf_sfx_bind(cx, VS_SFX_KICK, &d);
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, 0.5f);
}

static void vs_make_textures(bmf_ctx* cx) {
    bmf_tex_image img;
    bmf_tex_shape_desc shape;
    // Soft glow: radial white to transparent (tinted, mostly drawn additive); falloff 1.5 gives
    // alpha (1 - t)^1.5, a brighter core with a soft tail.
    img = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_gradient_desc glow = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32.0f, 32.0f }, .to = { 32.0f, 1.0f },
                                   .from_color = 0xFFFFFFFFu, .to_color = 0xFFFFFF00u, .falloff = 1.5f };
    bmf_tex_gen_gradient(&img, &glow);
    bmf_tex_gen_atlas_add(VS_TEX_GLOW, &img);

    // Player: a cyan arrowhead with a white core.
    img = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_STAR; shape.center = bmf_v2_make(32.0f, 34.0f); shape.radius = 29.0f; shape.inner_radius = 13.0f;
    shape.points = 3; shape.fill = 0x1EC8F0FFu; shape.outline = 0xD8FAFFFFu; shape.outline_width = 3.0f;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(32.0f, 34.0f); shape.radius = 7.0f; shape.fill = 0xFFFFFFFFu;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_PLAYER, &img);

    // Drifter: magenta four-point star.
    img = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_STAR; shape.center = bmf_v2_make(24.0f, 24.0f); shape.radius = 22.0f; shape.inner_radius = 9.0f;
    shape.points = 4; shape.fill = 0xC42AA8FFu; shape.outline = 0xFFB8F0FFu; shape.outline_width = 2.5f;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(24.0f, 24.0f); shape.radius = 4.0f; shape.fill = 0xFFE6FAFFu;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_DRIFTER, &img);

    // Spitter: orange hexagon with a dark eye.
    img = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_POLYGON; shape.center = bmf_v2_make(32.0f, 32.0f); shape.radius = 29.0f; shape.points = 6;
    shape.fill = 0xC2561CFFu; shape.outline = 0xFFC890FFu; shape.outline_width = 3.0f;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(32.0f, 32.0f); shape.radius = 11.0f; shape.fill = 0x2A0E06FFu;
    shape.outline = 0xFFE0A0FFu; shape.outline_width = 2.0f;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_SPITTER, &img);

    // Brute: green octagon, armored rim, inner star.
    img = bmf_tex_gen_image(cx->frame, 96, 96, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_POLYGON; shape.center = bmf_v2_make(48.0f, 48.0f); shape.radius = 45.0f; shape.points = 8;
    shape.rotation = BMF_PI / 8.0f; shape.fill = 0x1F7A34FFu; shape.outline = 0xA8FFB0FFu; shape.outline_width = 5.0f;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_STAR; shape.center = bmf_v2_make(48.0f, 48.0f); shape.radius = 28.0f; shape.inner_radius = 14.0f;
    shape.points = 8; shape.fill = 0x46D060FFu;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(48.0f, 48.0f); shape.radius = 9.0f; shape.fill = 0xE6FFE8FFu;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_BRUTE, &img);

    // Dart: a yellow needle (two-point star), pointing up.
    img = bmf_tex_gen_image(cx->frame, 32, 64, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_STAR; shape.center = bmf_v2_make(16.0f, 32.0f); shape.radius = 30.0f; shape.inner_radius = 10.0f;
    shape.points = 2; shape.fill = 0xD8B41AFFu; shape.outline = 0xFFF6B0FFu; shape.outline_width = 2.0f;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_DART, &img);

    // Bullet: a hot white core with a soft edge (tinted).
    img = bmf_tex_gen_image(cx->frame, 32, 32, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(16.0f, 16.0f); shape.radius = 12.0f; shape.fill = 0xFFFFFFFFu;
    shape.softness = 6.0f;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_BULLET, &img);

    // Shard: cyan diamond.
    img = bmf_tex_gen_image(cx->frame, 32, 32, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_POLYGON; shape.center = bmf_v2_make(16.0f, 16.0f); shape.radius = 14.0f; shape.points = 4;
    shape.fill = 0x50F0FFFFu; shape.outline = 0xE8FFFFFFu; shape.outline_width = 2.0f;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_SHARD, &img);

    // Heart: two circles and a turned square.
    img = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_RECT; shape.center = bmf_v2_make(24.0f, 27.0f); shape.size = bmf_v2_make(22.0f, 22.0f);
    shape.rotation = BMF_PI / 4.0f; shape.corner = 2.0f; shape.fill = 0xFF3B5CFFu;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(16.5f, 19.0f); shape.radius = 9.0f; shape.fill = 0xFF3B5CFFu;
    bmf_tex_gen_shape(&img, &shape);
    shape.center = bmf_v2_make(31.5f, 19.0f);
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(15.0f, 17.0f); shape.radius = 3.0f; shape.fill = 0xFFC8D0FFu;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_HEART, &img);

    // Power cell: gold six-point star with a white core.
    img = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_STAR; shape.center = bmf_v2_make(24.0f, 24.0f); shape.radius = 22.0f; shape.inner_radius = 12.0f;
    shape.points = 6; shape.fill = 0xFFB020FFu; shape.outline = 0xFFF0B0FFu; shape.outline_width = 2.5f;
    bmf_tex_gen_shape(&img, &shape);
    shape = (bmf_tex_shape_desc){ 0 };
    shape.kind = BMF_TEX_SHAPE_CIRCLE; shape.center = bmf_v2_make(24.0f, 24.0f); shape.radius = 6.0f; shape.fill = 0xFFFFFFFFu;
    bmf_tex_gen_shape(&img, &shape);
    bmf_tex_gen_atlas_add(VS_TEX_POWER, &img);
}

static void vs_init(bmf_ctx* cx, void* state, u64 seed) {
    vs_state* s = (vs_state*)state;
    bmf_rng_seed(&s->rng, seed, 1);
    bmf_rng_seed(&s->sfx_rng, seed, 2);
    s->phase = VS_PHASE_TITLE;
    s->multiplier = 1;
    s->hp = VS_HP_MAX;
    s->aim = bmf_v2_make(1.0f, 0.0f);
    vs_save save = { 0 };
    if (bmf_save_read(cx, &save, (i32)sizeof save) == (i32)sizeof save && save.magic == VS_SAVE_MAGIC) {
        s->high_score = save.high_score;
        s->best_wave = save.best_wave;
        s->runs = save.runs;
    }
    // Touch controls are anchored to the window: pointer positions arrive in screen pixels.
    bmf_camera screen = bmf_camera_screen_default();
    bmf_input_set_pointer_camera(&screen);
    vs_bind_sounds(cx);
    vs_make_textures(cx);
}

// ---------------------------------------------------------------- tick
static void vs_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    vs_state* s = (vs_state*)state;
    f32 dt = cx->dt;
    s->fx_count = 0;
    s->phase_time += dt;
    s->player_prev = s->player_pos;
    s->camera_prev = s->camera_pos;
    bmf_v2 view = vs_view_from_input(in);

    // Pointers: the mouse (id 1) aims; a touch contact (id >= 2) switches the touch controls on.
    b32 any_pointer_pressed = 0;
    for (i32 p = 0; p < BMF_INPUT_MAX_POINTERS; p++) {
        const bmf_pointer* ptr = &in->pointer[p];
        if (ptr->id == 0) continue;
        if (ptr->pressed) {
            any_pointer_pressed = 1;
            s->last_pointer_id = (i32)ptr->id;
            s->touch_mode = ptr->id >= 2 ? 1 : 0;
        }
        if (ptr->id == 1) {
            s->mouse_seen = 1;
            s->mouse_screen = ptr->screen;
        }
    }
    bmf_touch_owners_update(&s->owners, in);
    vs_touch_layout layout = vs_touch_layout_for(view);
    bmf_touch_button_state fire_button = { 0, 0, 0 }, dash_button = { 0, 0, 0 };
    s->touch_move = bmf_v2_make(0.0f, 0.0f);
    if (s->touch_mode && s->phase == VS_PHASE_PLAY) {
        bmf_touch_claim(&s->owners, in, VS_CONTROL_FIRE, layout.fire, layout.fire_radius * 1.3f);
        bmf_touch_claim(&s->owners, in, VS_CONTROL_DASH, layout.dash, layout.dash_radius * 1.3f);
        bmf_touch_claim(&s->owners, in, VS_CONTROL_MOVE, layout.stick, layout.stick_radius * 1.8f);
        s->touch_move = bmf_touch_stick_owned(&s->owners, in, VS_CONTROL_MOVE, layout.stick, layout.stick_radius);
        fire_button = bmf_touch_button_owned(&s->owners, in, VS_CONTROL_FIRE);
        dash_button = bmf_touch_button_owned(&s->owners, in, VS_CONTROL_DASH);
    }
    s->touch_fire_down = fire_button.down;
    s->touch_dash_down = dash_button.down;

    // Music runs in every phase.
    s->music_time += dt;
    while (s->music_time >= VS_STEP_TIME) {
        s->music_time -= VS_STEP_TIME;
        vs_music_step(cx, s);
    }

    b32 any_press = any_pointer_pressed || bmf_input_pressed(in, VS_BUTTON_FIRE) || bmf_input_pressed(in, VS_BUTTON_DASH) ||
                    bmf_input_pressed(in, VS_BUTTON_START);
    if (s->phase == VS_PHASE_TITLE) {
        if (any_press) vs_start_run(cx, s);
    } else if (s->phase == VS_PHASE_OVER) {
        vs_update_world(cx, s, dt, 0);
        if (s->phase_time > 1.5f && any_press) vs_start_run(cx, s);
    } else {
        // Timers.
        if (s->chain_time > 0.0f) {
            s->chain_time -= dt;
            if (s->chain_time <= 0.0f) {
                s->chain = 0;
                s->multiplier = 1;
            }
        }
        if (s->invuln > 0.0f) s->invuln -= dt;
        if (s->dash_cooldown > 0.0f) s->dash_cooldown -= dt;
        if (s->power_time > 0.0f) s->power_time -= dt;
        if (s->charge >= VS_CHARGE_MAX) s->nova_armed = 1;

        // Movement input: keys / stick, plus the touch stick (screen space: flip y).
        bmf_v2 move = in->axis[VS_AXIS_MOVE];
        move = bmf_v2_add(move, bmf_v2_make(s->touch_move.x, -s->touch_move.y));
        f32 move_len = bmf_v2_length(move);
        if (move_len > 1.0f) move = bmf_v2_scale(move, 1.0f / move_len);

        // Aim and fire: the aim stick (arrows / right stick) wins, then the touch fire button and the
        // fire key (auto-aim at the nearest enemy), then the mouse.
        bmf_v2 aim_axis = in->axis[VS_AXIS_AIM];
        b32 firing = 0;
        b32 auto_aim = 0;
        if (bmf_v2_length(aim_axis) > 0.25f) {
            s->aim = bmf_v2_normalize_or_zero(aim_axis);
            firing = 1;
        } else if (fire_button.down || bmf_input_down(in, VS_BUTTON_FIRE)) {
            firing = 1;
            auto_aim = !s->mouse_seen || fire_button.down;
        }
        if (!firing && s->mouse_seen) {
            for (i32 p = 0; p < BMF_INPUT_MAX_POINTERS; p++)
                if (in->pointer[p].id == 1 && in->pointer[p].down && s->owners.control[p] == 0) firing = 1;
        }
        if (firing && auto_aim) {
            i32 target = vs_nearest_enemy(s, 12.0f);
            if (target >= 0) s->aim = bmf_v2_normalize_or_zero(bmf_v2_sub(s->enemy_pos[target], s->player_pos));
            else if (move_len > 0.1f) s->aim = bmf_v2_normalize_or_zero(move);
        } else if (s->mouse_seen && bmf_v2_length(aim_axis) <= 0.25f) {
            bmf_camera camera = vs_world_camera(view, s->camera_pos);
            bmf_v2 target = bmf_camera_screen_to_world(&camera, view, s->mouse_screen);
            bmf_v2 d = bmf_v2_sub(target, s->player_pos);
            if (bmf_v2_length_sq(d) > 0.01f) s->aim = bmf_v2_normalize_or_zero(d);
        }
        s->firing = firing;

        // Dash.
        b32 dash_pressed = bmf_input_pressed(in, VS_BUTTON_DASH) || dash_button.pressed;
        if (dash_pressed && s->dash_cooldown <= 0.0f && s->dash_time <= 0.0f) {
            s->dash_dir = move_len > 0.1f ? bmf_v2_normalize_or_zero(move) : s->aim;
            s->dash_time = VS_DASH_TIME;
            s->dash_cooldown = VS_DASH_COOLDOWN;
            s->dash_id++;
            s->dashes++;
            vs_sound(cx, s, VS_SFX_DASH, 0.6f, s->player_pos, 0.1f);
            if (s->nova_armed) vs_nova(cx, s);
        }

        // Player movement.
        if (s->dash_time > 0.0f) {
            s->dash_time -= dt;
            s->player_vel = bmf_v2_scale(s->dash_dir, VS_DASH_SPEED);
        } else {
            bmf_v2 target = bmf_v2_scale(move, VS_PLAYER_SPEED);
            f32 blend = bmf_fminf(1.0f, VS_PLAYER_RESPONSE * dt);
            s->player_vel = bmf_v2_add(s->player_vel, bmf_v2_scale(bmf_v2_sub(target, s->player_vel), blend));
        }
        bmf_v2 p = bmf_v2_add_scaled(s->player_pos, s->player_vel, dt);
        p.x = bmf_clampf(p.x, -VS_HALF_W + VS_PLAYER_RADIUS, VS_HALF_W - VS_PLAYER_RADIUS);
        p.y = bmf_clampf(p.y, -VS_HALF_H + VS_PLAYER_RADIUS, VS_HALF_H - VS_PLAYER_RADIUS);
        s->player_pos = p;

        // Shooting.
        if (s->fire_cooldown > 0.0f) s->fire_cooldown -= dt;
        if (firing) {
            f32 rate = s->power_time > 0.0f ? VS_POWER_FIRE_RATE : VS_FIRE_RATE;
            i32 volleys = 0;
            while (s->fire_cooldown <= 0.0f && volleys < 3) {
                s->fire_cooldown += 1.0f / rate;
                volleys++;
                bmf_v2 muzzle = bmf_v2_add_scaled(s->player_pos, s->aim, 0.4f);
                f32 jitter = bmf_rng_range_f32(&s->rng, -0.035f, 0.035f);
                vs_add_pbullet(s, muzzle, bmf_rot_apply(bmf_rot_from_angle(jitter), s->aim));
                if (s->power_time > 0.0f) {
                    vs_add_pbullet(s, muzzle, bmf_rot_apply(bmf_rot_from_angle(jitter + 0.16f), s->aim));
                    vs_add_pbullet(s, muzzle, bmf_rot_apply(bmf_rot_from_angle(jitter - 0.16f), s->aim));
                }
                s->shots++;
                vs_fx(s, VS_FX_MUZZLE, 0, muzzle);
                vs_sound(cx, s, VS_SFX_SHOOT, 0.22f, muzzle, 0.06f);
            }
        } else if (s->fire_cooldown < 0.0f) {
            s->fire_cooldown = 0.0f;
        }

        // Waves.
        if (s->wave_state == VS_WAVE_BANNER) {
            s->wave_timer -= dt;
            if (s->wave_timer <= 0.0f) s->wave_state = VS_WAVE_SPAWNING;
        } else if (s->wave_state == VS_WAVE_SPAWNING) {
            s->spawn_timer -= dt;
            if (s->spawn_timer <= 0.0f) {
                vs_spawn_pack(s);
                s->spawn_timer = bmf_fmaxf(0.3f, 1.2f - 0.08f * (f32)s->wave);
            }
            if (s->wave_spawned >= s->wave_total) s->wave_state = VS_WAVE_FIGHT;
        }

        vs_update_world(cx, s, dt, 1);

        if (s->phase == VS_PHASE_PLAY && s->wave_state == VS_WAVE_FIGHT && s->enemy_count == 0) {
            s->waves_cleared++;
            s->score += 100 * s->wave;
            vs_fx(s, VS_FX_WAVE, s->wave, s->player_pos);
            vs_sound(cx, s, VS_SFX_WAVE, 0.8f, s->player_pos, 0.0f);
            s->wave++;
            if (s->wave > s->best_wave) s->best_wave = s->wave;
            vs_start_wave(s);
        }
    }

    // Camera: follows the player with a little lead toward the aim, inside the arena.
    bmf_v2 target = s->player_pos;
    if (s->phase == VS_PHASE_PLAY) target = bmf_v2_add_scaled(target, s->aim, 1.2f);
    if (s->phase == VS_PHASE_TITLE) target = bmf_v2_make(0.0f, 0.0f);
    target.x = bmf_clampf(target.x, -VS_HALF_W * 0.62f, VS_HALF_W * 0.62f);
    target.y = bmf_clampf(target.y, -VS_HALF_H * 0.62f, VS_HALF_H * 0.62f);
    f32 follow = bmf_fminf(1.0f, 5.0f * dt);
    s->camera_pos = bmf_v2_add(s->camera_pos, bmf_v2_scale(bmf_v2_sub(target, s->camera_pos), follow));

    s->entity_count = s->enemy_count + s->ebullet_count + s->pbullet_count + s->pickup_count;
    if (s->entity_count > s->peak_entities) s->peak_entities = s->entity_count;
}

// ---------------------------------------------------------------- presentation update
static void vs_particle(vs_present* p, bmf_v2 at, bmf_v2 velocity, f32 life, f32 size, bmf_color color, i32 spark) {
    if (p->particle_count >= VS_MAX_PARTICLES) return;
    i32 i = p->particle_count++;
    p->particle_pos[i] = at;
    p->particle_vel[i] = velocity;
    p->particle_life[i] = life;
    p->particle_max_life[i] = life;
    p->particle_size[i] = size;
    p->particle_color[i] = color;
    p->particle_spark[i] = spark;
}

static void vs_burst(vs_present* p, bmf_v2 at, i32 count, f32 speed_min, f32 speed_max, f32 life, f32 size, bmf_color color, i32 spark) {
    for (i32 k = 0; k < count; k++) {
        bmf_v2 dir = vs_random_direction(&p->rng);
        f32 speed = bmf_rng_range_f32(&p->rng, speed_min, speed_max);
        f32 l = bmf_rng_range_f32(&p->rng, life * 0.6f, life);
        vs_particle(p, at, bmf_v2_scale(dir, speed), l, size, color, spark);
    }
}

static void vs_present_update(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    (void)in;
    const vs_state* s = (const vs_state*)state;
    vs_present* p = (vs_present*)present;
    f32 dt = cx->dt;
    if (p->rng.inc == 0) bmf_rng_seed(&p->rng, 0x5EED, 7);
    p->time += dt;

    // Particles age and slow down.
    f32 drag = bmf_fmaxf(0.0f, 1.0f - 2.5f * dt);
    for (i32 i = p->particle_count - 1; i >= 0; i--) {
        p->particle_life[i] -= dt;
        if (p->particle_life[i] <= 0.0f) {
            i32 last = --p->particle_count;
            p->particle_pos[i] = p->particle_pos[last];
            p->particle_vel[i] = p->particle_vel[last];
            p->particle_life[i] = p->particle_life[last];
            p->particle_max_life[i] = p->particle_max_life[last];
            p->particle_size[i] = p->particle_size[last];
            p->particle_color[i] = p->particle_color[last];
            p->particle_spark[i] = p->particle_spark[last];
            continue;
        }
        p->particle_pos[i] = bmf_v2_add_scaled(p->particle_pos[i], p->particle_vel[i], dt);
        p->particle_vel[i] = bmf_v2_scale(p->particle_vel[i], drag);
    }

    // The tick's events become particles, shake and flashes.
    for (i32 e = 0; e < s->fx_count; e++) {
        bmf_v2 at = s->fx_pos[e];
        i32 aux = s->fx_aux[e];
        switch (s->fx_kind[e]) {
        case VS_FX_KILL: {
            bmf_color c = VS_ENEMY_COLOR[aux];
            b32 big = aux == VS_BRUTE;
            vs_burst(p, at, big ? 34 : 12, 2.0f, big ? 11.0f : 8.0f, big ? 0.8f : 0.5f, 0.07f, c, 1);
            vs_burst(p, at, big ? 10 : 4, 0.5f, 2.5f, 0.6f, big ? 0.9f : 0.5f, vs_with_alpha(c, 0.5f), 0);
            vs_particle(p, at, bmf_v2_make(0.0f, 0.0f), 0.18f, big ? 3.2f : 1.6f, 0xFFFFFFB0u, 0);
            p->shake = bmf_fmaxf(p->shake, big ? 0.35f : 0.08f);
        } break;
        case VS_FX_HIT: vs_burst(p, at, 3, 2.0f, 6.0f, 0.18f, 0.05f, 0xFFF4D0FFu, 1); break;
        case VS_FX_PICKUP: {
            bmf_color c = aux == VS_SHARD ? 0x60F0FFFFu : (aux == VS_HEART ? 0xFF5070FFu : 0xFFC030FFu);
            vs_burst(p, at, aux == VS_SHARD ? 3 : 24, 1.0f, aux == VS_SHARD ? 3.0f : 7.0f, 0.35f, 0.05f, c, 1);
        } break;
        case VS_FX_HURT:
            vs_burst(p, at, 30, 3.0f, 10.0f, 0.6f, 0.07f, 0xFF4040FFu, 1);
            p->shake = bmf_fmaxf(p->shake, 0.45f);
            p->flash = 0.35f;
            p->flash_color = 0xFF203080u;
            break;
        case VS_FX_NOVA:
            p->nova_time = 0.6f;
            p->nova_pos = at;
            vs_burst(p, at, 90, 6.0f, 16.0f, 0.7f, 0.09f, 0xFFD860FFu, 1);
            p->shake = bmf_fmaxf(p->shake, 0.6f);
            p->flash = 0.25f;
            p->flash_color = 0xFFE09060u;
            break;
        case VS_FX_DEATH:
            vs_burst(p, at, 120, 2.0f, 14.0f, 1.4f, 0.09f, 0x40E0FFFFu, 1);
            vs_burst(p, at, 30, 0.5f, 3.0f, 1.2f, 1.0f, 0x2080FF60u, 0);
            p->shake = 0.9f;
            p->flash = 0.6f;
            p->flash_color = 0xFFFFFFA0u;
            break;
        case VS_FX_WAVE:
            p->banner_pulse = 1.0f;
            vs_burst(p, at, 40, 3.0f, 9.0f, 0.9f, 0.07f, 0x80FFC0FFu, 1);
            break;
        case VS_FX_GRAZE: vs_burst(p, at, 4, 1.0f, 4.0f, 0.25f, 0.05f, 0xFFFFFFFFu, 1); break;
        case VS_FX_MUZZLE: vs_particle(p, at, bmf_v2_scale(s->aim, 3.0f), 0.06f, 0.35f, 0x80F0FFC0u, 0); break;
        default: break;
        }
    }

    // Dash afterimages.
    for (i32 i = 0; i < p->trail_count; i++) p->trail_age[i] += dt;
    while (p->trail_count > 0 && p->trail_age[0] > 0.25f) {
        for (i32 i = 1; i < p->trail_count; i++) {
            p->trail_pos[i - 1] = p->trail_pos[i];
            p->trail_age[i - 1] = p->trail_age[i];
        }
        p->trail_count--;
    }
    if (s->phase == VS_PHASE_PLAY && s->dash_time > 0.0f && p->trail_count < VS_TRAIL) {
        p->trail_pos[p->trail_count] = s->player_pos;
        p->trail_age[p->trail_count] = 0.0f;
        p->trail_count++;
    }

    // Shake decays; the offset is a fresh random point in a disc each tick.
    p->shake = bmf_fmaxf(0.0f, p->shake - 1.6f * dt);
    bmf_v2 dir = vs_random_direction(&p->rng);
    f32 amount = p->shake * p->shake * 0.8f;
    p->shake_offset = bmf_v2_scale(dir, amount);
    p->flash = bmf_fmaxf(0.0f, p->flash - dt);
    p->nova_time = bmf_fmaxf(0.0f, p->nova_time - dt);
    p->banner_pulse = bmf_fmaxf(0.0f, p->banner_pulse - dt);
}

// ---------------------------------------------------------------- draw
enum {
    VS_LAYER_FLOOR = 0,
    VS_LAYER_PICKUPS = 1,
    VS_LAYER_ENEMIES = 2,
    VS_LAYER_BULLETS = 3,
    VS_LAYER_PLAYER = 4,
    VS_LAYER_PARTICLES = 5,
    VS_LAYER_HUD = 6,
    VS_LAYER_TOUCH = 7,
    VS_LAYER_TEXT = 8,
};

static void vs_text(i32 layer, bmf_v2 at, f32 size, bmf_color color, bmf_text_align align, const char* text) {
    bmf_draw_text(layer, at, size, 0.0f, color, align, bmf_str_from_cstr(text));
}

static void vs_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const vs_state* s = (const vs_state*)state;
    const vs_present* p = (const vs_present*)cx->present;
    bmf_v2 view = cx->view_size;
    f32 back = (1.0f - alpha) * cx->dt; // seconds to step back from the current tick (interpolation)
    f32 t = p->time;

    bmf_v2 cam_pos = bmf_v2_add(bmf_v2_lerp(s->camera_prev, s->camera_pos, alpha), p->shake_offset);
    bmf_camera camera = vs_world_camera(view, cam_pos);
    bmf_camera screen = bmf_camera_screen_default();
    for (i32 layer = VS_LAYER_FLOOR; layer <= VS_LAYER_PARTICLES; layer++) bmf_draw_camera_push(layer, &camera);
    for (i32 layer = VS_LAYER_HUD; layer <= VS_LAYER_TEXT; layer++) bmf_draw_camera_push(layer, &screen);
    f32 px = 1.0f / camera.pixels_per_unit; // one screen pixel in meters

    bmf_zone_begin(VS_ZONE_DRAW_WORLD);
    // ---- floor: void, tiles (baked asset), glowing walls
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
    bmf_draw_rect(VS_LAYER_FLOOR, cam_pos, bmf_v2_make(view.x * px + 4.0f, view.y * px + 4.0f), 0.0f, 0x05060CFFu);
    for (f32 y = -VS_HALF_H + 1.0f; y < VS_HALF_H; y += 2.0f)
        for (f32 x = -VS_HALF_W + 1.0f; x < VS_HALF_W; x += 2.0f) {
            if (bmf_fabsf(x - cam_pos.x) > view.x * px * 0.5f + 1.5f || bmf_fabsf(y - cam_pos.y) > view.y * px * 0.5f + 1.5f) continue;
            bmf_draw_sprite(VS_LAYER_FLOOR, BMF_ASSET_TEX_FLOOR, bmf_v2_make(x, y), bmf_v2_make(2.0f, 2.0f), 0.0f, 0xC8C8D8FFu);
        }
    bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    {
        bmf_v2 c00 = bmf_v2_make(-VS_HALF_W, -VS_HALF_H), c10 = bmf_v2_make(VS_HALF_W, -VS_HALF_H);
        bmf_v2 c11 = bmf_v2_make(VS_HALF_W, VS_HALF_H), c01 = bmf_v2_make(-VS_HALF_W, VS_HALF_H);
        f32 pulse = 0.75f + 0.25f * bmf_sinf(t * 2.0f);
        bmf_color wall_glow = vs_with_alpha(0x2A6CFF00u, 0.35f * pulse), wall = vs_with_alpha(0x7AB8FF00u, 0.9f);
        bmf_draw_line(VS_LAYER_FLOOR, c00, c10, 0.5f, wall_glow);
        bmf_draw_line(VS_LAYER_FLOOR, c10, c11, 0.5f, wall_glow);
        bmf_draw_line(VS_LAYER_FLOOR, c11, c01, 0.5f, wall_glow);
        bmf_draw_line(VS_LAYER_FLOOR, c01, c00, 0.5f, wall_glow);
        bmf_draw_line(VS_LAYER_FLOOR, c00, c10, 0.08f, wall);
        bmf_draw_line(VS_LAYER_FLOOR, c10, c11, 0.08f, wall);
        bmf_draw_line(VS_LAYER_FLOOR, c11, c01, 0.08f, wall);
        bmf_draw_line(VS_LAYER_FLOOR, c01, c00, 0.08f, wall);
    }

    // ---- pickups
    for (i32 i = 0; i < s->pickup_count; i++) {
        bmf_v2 at = bmf_v2_add_scaled(s->pickup_pos[i], s->pickup_vel[i], -back);
        i32 kind = s->pickup_kind[i];
        f32 life = s->pickup_life[i];
        if (life < 2.0f && bmf_fmodf(life, 0.2f) < 0.08f) continue; // blink before vanishing
        f32 bob = 1.0f + 0.12f * bmf_sinf(t * 6.0f + (f32)i);
        u32 tex = kind == VS_SHARD ? VS_TEX_SHARD : (kind == VS_HEART ? VS_TEX_HEART : VS_TEX_POWER);
        f32 size = kind == VS_SHARD ? 0.36f : 0.75f;
        bmf_color glow = kind == VS_SHARD ? 0x40E8FF60u : (kind == VS_HEART ? 0xFF305080u : 0xFFB02090u);
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        bmf_draw_sprite(VS_LAYER_PICKUPS, VS_TEX_GLOW, at, bmf_v2_make(size * 3.0f * bob, size * 3.0f * bob), 0.0f, glow);
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        f32 spin = kind == VS_SHARD ? t * 3.0f + (f32)i : 0.0f;
        bmf_draw_sprite(VS_LAYER_PICKUPS, tex, at, bmf_v2_make(size * bob, size * bob), spin, 0xFFFFFFFFu);
    }

    // ---- enemies: telegraph rings, additive glow under, sprite, hit flash
    for (i32 i = 0; i < s->enemy_count; i++) {
        i32 kind = s->enemy_kind[i];
        f32 r = VS_ENEMY_RADIUS[kind];
        bmf_color color = VS_ENEMY_COLOR[kind];
        bmf_v2 at = bmf_v2_add_scaled(s->enemy_pos[i], s->enemy_vel[i], -back);
        if (s->enemy_spawn[i] > 0.0f) {
            f32 k = bmf_saturatef(s->enemy_spawn[i] / VS_SPAWN_DELAY);
            bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
            bmf_draw_ring(VS_LAYER_ENEMIES, at, r * (1.0f + 2.5f * k), 0.06f, vs_with_alpha(color, 0.9f * (1.0f - k)));
            bmf_draw_sprite(VS_LAYER_ENEMIES, VS_TEX_GLOW, at, bmf_v2_make(r * 4.0f, r * 4.0f), 0.0f, vs_with_alpha(color, 0.35f * (1.0f - k)));
            continue;
        }
        f32 rotation;
        u32 tex;
        bmf_v2 size = bmf_v2_make(r * 2.3f, r * 2.3f);
        if (kind == VS_DRIFTER) {
            tex = VS_TEX_DRIFTER;
            rotation = t * 4.0f + (f32)i * 0.7f;
        } else if (kind == VS_SPITTER) {
            tex = VS_TEX_SPITTER;
            rotation = t * 0.8f + (f32)i;
        } else if (kind == VS_BRUTE) {
            tex = VS_TEX_BRUTE;
            rotation = -t * 0.5f + (f32)i;
        } else {
            tex = VS_TEX_DART;
            bmf_v2 v = s->enemy_vel[i];
            rotation = bmf_atan2f(v.y, v.x) - BMF_PI * 0.5f;
            size = bmf_v2_make(r * 1.6f, r * 3.2f);
        }
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        f32 glow_size = r * (kind == VS_DART && s->enemy_mode[i] == 1 ? 7.0f : 5.0f);
        bmf_draw_sprite(VS_LAYER_ENEMIES, VS_TEX_GLOW, at, bmf_v2_make(glow_size, glow_size), 0.0f, vs_with_alpha(color, 0.5f));
        if (s->enemy_flash[i] > 0.0f) bmf_draw_sprite(VS_LAYER_ENEMIES, VS_TEX_GLOW, at, bmf_v2_make(r * 3.0f, r * 3.0f), 0.0f, 0xFFFFFFFFu);
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        bmf_draw_sprite(VS_LAYER_ENEMIES, tex, at, size, rotation, 0xFFFFFFFFu);
    }

    // ---- bullets
    for (i32 i = 0; i < s->ebullet_count; i++) {
        bmf_v2 at = bmf_v2_add_scaled(s->ebullet_pos[i], s->ebullet_vel[i], -back);
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        bmf_draw_sprite(VS_LAYER_BULLETS, VS_TEX_GLOW, at, bmf_v2_make(0.8f, 0.8f), 0.0f, 0xFF507090u);
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        bmf_draw_sprite(VS_LAYER_BULLETS, VS_TEX_BULLET, at, bmf_v2_make(0.34f, 0.34f), 0.0f, 0xFFC8D8FFu);
    }
    bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    for (i32 i = 0; i < s->pbullet_count; i++) {
        bmf_v2 at = bmf_v2_add_scaled(s->pbullet_pos[i], s->pbullet_vel[i], -back);
        bmf_v2 tail = bmf_v2_add_scaled(at, s->pbullet_vel[i], -0.022f);
        bmf_draw_line(VS_LAYER_BULLETS, tail, at, 0.16f, 0x40C8FFC0u);
        bmf_draw_line(VS_LAYER_BULLETS, tail, at, 0.06f, 0xE8FFFFFFu);
    }

    // ---- player
    if (s->phase == VS_PHASE_PLAY) {
        bmf_v2 at = bmf_v2_lerp(s->player_prev, s->player_pos, alpha);
        f32 rotation = bmf_atan2f(s->aim.y, s->aim.x) - BMF_PI * 0.5f;
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        for (i32 i = 0; i < p->trail_count; i++) {
            f32 fade = 1.0f - p->trail_age[i] / 0.25f;
            bmf_draw_sprite(VS_LAYER_PLAYER, VS_TEX_PLAYER, p->trail_pos[i], bmf_v2_make(0.8f, 0.8f), rotation, vs_with_alpha(0x60D0FF00u, 0.45f * fade));
        }
        b32 armed = s->charge >= VS_CHARGE_MAX;
        f32 glow_pulse = armed ? 1.0f + 0.25f * bmf_sinf(t * 10.0f) : 1.0f;
        bmf_color glow = armed ? 0xFFD05090u : 0x30B0FF70u;
        bmf_draw_sprite(VS_LAYER_PLAYER, VS_TEX_GLOW, at, bmf_v2_make(2.4f * glow_pulse, 2.4f * glow_pulse), 0.0f, glow);
        if (s->power_time > 0.0f) bmf_draw_ring(VS_LAYER_PLAYER, at, 0.62f, 0.05f, vs_with_alpha(0xFFB03000u, 0.5f + 0.3f * bmf_sinf(t * 12.0f)));
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        b32 blink = s->invuln > 0.0f && s->phase == VS_PHASE_PLAY && bmf_fmodf(s->invuln, 0.16f) < 0.07f;
        if (!blink) bmf_draw_sprite(VS_LAYER_PLAYER, VS_TEX_PLAYER, at, bmf_v2_make(0.8f, 0.8f), rotation, 0xFFFFFFFFu);
        // Aim reticle (mouse players see where the cursor maps; others a short guide).
        if (s->phase == VS_PHASE_PLAY) {
            bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
            bmf_v2 tip = bmf_v2_add_scaled(at, s->aim, 1.4f);
            bmf_draw_circle(VS_LAYER_PLAYER, tip, 0.06f, 0x80E8FFB0u);
        }
    }

    // ---- nova shockwave
    if (p->nova_time > 0.0f) {
        f32 k = 1.0f - p->nova_time / 0.6f;
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        bmf_draw_ring(VS_LAYER_PARTICLES, p->nova_pos, VS_NOVA_RADIUS * k + 0.3f, 0.5f * (1.0f - k) + 0.05f, vs_with_alpha(0xFFD86000u, 1.0f - k));
        bmf_draw_sprite(VS_LAYER_PARTICLES, VS_TEX_GLOW, p->nova_pos, bmf_v2_make(VS_NOVA_RADIUS * 2.5f * k, VS_NOVA_RADIUS * 2.5f * k), 0.0f,
                        vs_with_alpha(0xFFA04000u, 0.5f * (1.0f - k)));
    }

    // ---- particles (all additive)
    bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    for (i32 i = 0; i < p->particle_count; i++) {
        f32 k = p->particle_life[i] / p->particle_max_life[i];
        bmf_color c = vs_scale_alpha(p->particle_color[i], k);
        bmf_v2 at = bmf_v2_add_scaled(p->particle_pos[i], p->particle_vel[i], -back);
        if (p->particle_spark[i]) {
            bmf_v2 tail = bmf_v2_add_scaled(at, p->particle_vel[i], -0.035f);
            bmf_draw_line(VS_LAYER_PARTICLES, tail, at, p->particle_size[i], c);
        } else {
            f32 size = p->particle_size[i] * (0.6f + 0.4f * k);
            bmf_draw_sprite(VS_LAYER_PARTICLES, VS_TEX_GLOW, at, bmf_v2_make(size, size), 0.0f, c);
        }
    }
    bmf_zone_end(VS_ZONE_DRAW_WORLD);

    // ---- HUD (screen pixels)
    bmf_zone_begin(VS_ZONE_DRAW_HUD);
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
    f32 u = bmf_clampf(bmf_fminf(view.x / 320.0f, view.y / 180.0f), 0.75f, 4.0f);
    f32 margin = 6.0f * u;
    char text[96];
    if (p->flash > 0.0f) bmf_draw_rect(VS_LAYER_HUD, bmf_v2_make(view.x * 0.5f, view.y * 0.5f), view, 0.0f, vs_scale_alpha(p->flash_color, bmf_saturatef(p->flash * 1.2f)));

    if (s->phase == VS_PHASE_TITLE) {
        bmf_draw_rect(VS_LAYER_HUD, bmf_v2_make(view.x * 0.5f, view.y * 0.5f), view, 0.0f, 0x05060CA0u);
        f32 pulse = 0.8f + 0.2f * bmf_sinf(t * 3.0f);
        bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
        bmf_draw_sprite(VS_LAYER_HUD, VS_TEX_GLOW, bmf_v2_make(view.x * 0.5f, view.y * 0.36f), bmf_v2_make(view.x * 0.9f, 60.0f * u), 0.0f,
                        vs_with_alpha(0x3070FF00u, 0.35f * pulse));
        bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
        bmf_draw_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.36f), 30.0f * u, 30.0f * u * 0.1f, 0xBFF4FFFFu,
                      (bmf_text_align)(BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE), bmf_str_from_cstr("VOLTSWARM"));
        vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.52f), 8.0f * u, 0x8FB0D8FFu, BMF_TEXT_ALIGN_CENTER,
                "shoot the swarm - shards charge your dash - full charge dash = NOVA");
        b32 on = bmf_fmodf(t, 1.0f) < 0.7f;
        if (on)
            vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.66f), 11.0f * u, 0xFFE070FFu, BMF_TEXT_ALIGN_CENTER,
                    s->touch_mode ? "TAP TO START" : "CLICK / ENTER / START");
        vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.80f), 7.0f * u, 0x7088A8FFu, BMF_TEXT_ALIGN_CENTER,
                "WASD move  mouse aim+fire  space dash   |   pad: twin stick, LT dash");
        bmf_fmt_buf(text, (i32)sizeof text, "HIGH SCORE %i   BEST WAVE %i", s->high_score, s->best_wave);
        vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.9f), 8.0f * u, 0xA0C8F0FFu, BMF_TEXT_ALIGN_CENTER, text);
    } else {
        // A dark band behind the top HUD line keeps it readable over the swarm.
        bmf_draw_rect(VS_LAYER_HUD, bmf_v2_make(view.x * 0.5f, 11.0f * u), bmf_v2_make(view.x, 22.0f * u), 0.0f, 0x05060C70u);
        // Score, multiplier, high score, wave.
        bmf_fmt_buf(text, (i32)sizeof text, "%i", s->score);
        vs_text(VS_LAYER_TEXT, bmf_v2_make(margin, margin), 13.0f * u, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, text);
        if (s->multiplier > 1) {
            bmf_fmt_buf(text, (i32)sizeof text, "x%i  chain %i", s->multiplier, s->chain);
            vs_text(VS_LAYER_TEXT, bmf_v2_make(margin, margin + 15.0f * u), 8.0f * u, 0xFFD060FFu, BMF_TEXT_ALIGN_LEFT, text);
        }
        bmf_fmt_buf(text, (i32)sizeof text, "HI %i", s->high_score > s->score ? s->high_score : s->score);
        vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x - margin, margin), 8.0f * u, 0x90A8C8FFu, BMF_TEXT_ALIGN_RIGHT, text);
        i32 left = s->enemy_count + (s->wave_total - s->wave_spawned);
        bmf_fmt_buf(text, (i32)sizeof text, "WAVE %i  -  %i LEFT", s->wave, left);
        vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, margin), 8.0f * u, 0xC8E0FFFFu, BMF_TEXT_ALIGN_CENTER, text);

        // Health pips and the charge meter (below the high score, top right).
        for (i32 i = 0; i < VS_HP_MAX; i++) {
            bmf_v2 c = bmf_v2_make(view.x - margin - 5.0f * u - (f32)(VS_HP_MAX - 1 - i) * 10.0f * u, margin + 16.0f * u);
            bmf_draw_sprite(VS_LAYER_HUD, VS_TEX_HEART, c, bmf_v2_make(9.0f * u, 9.0f * u), 0.0f, i < s->hp ? 0xFFFFFFFFu : 0xFFFFFF30u);
        }
        {
            f32 w = 48.0f * u, h = 4.0f * u;
            bmf_v2 c = bmf_v2_make(view.x - margin - w * 0.5f, margin + 25.0f * u);
            f32 k = (f32)s->charge / (f32)VS_CHARGE_MAX;
            b32 armed = s->charge >= VS_CHARGE_MAX;
            bmf_draw_rect(VS_LAYER_HUD, c, bmf_v2_make(w + 2.0f * u, h + 2.0f * u), 0.0f, 0x00000090u);
            bmf_draw_rect(VS_LAYER_HUD, bmf_v2_make(c.x - w * 0.5f + w * k * 0.5f, c.y), bmf_v2_make(w * k, h), 0.0f, armed ? 0xFFD040FFu : 0x40D8F0FFu);
            if (armed && bmf_fmodf(t, 0.5f) < 0.3f)
                vs_text(VS_LAYER_TEXT, bmf_v2_make(c.x, c.y + h), 7.0f * u, 0xFFE070FFu, BMF_TEXT_ALIGN_CENTER, "NOVA READY");
        }
        if (s->power_time > 0.0f) {
            bmf_fmt_buf(text, (i32)sizeof text, "TRIPLE %.1f", s->power_time);
            vs_text(VS_LAYER_TEXT, bmf_v2_make(margin, view.y - margin - 8.0f * u - (s->touch_mode ? 70.0f * u : 0.0f)), 8.0f * u, 0xFFB040FFu,
                    BMF_TEXT_ALIGN_LEFT, text);
        }

        if (s->phase == VS_PHASE_PLAY && s->wave_state == VS_WAVE_BANNER) {
            f32 k = bmf_saturatef(s->wave_timer / VS_BANNER_TIME);
            f32 a = bmf_saturatef(k * 3.0f) * bmf_saturatef((1.0f - k) * 6.0f + 0.2f);
            bmf_fmt_buf(text, (i32)sizeof text, "WAVE %i", s->wave);
            bmf_draw_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.38f), 24.0f * u, 0.0f, vs_with_alpha(0xFFFFFF00u, a),
                          (bmf_text_align)(BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE), bmf_str_from_cstr(text));
            if (s->waves_cleared > 0 && s->wave > 1)
                vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.48f), 9.0f * u, vs_with_alpha(0x80FFC000u, a), BMF_TEXT_ALIGN_CENTER,
                        "SECTOR CLEARED  +BONUS");
        }

        if (s->phase == VS_PHASE_OVER) {
            f32 a = bmf_saturatef(s->phase_time * 2.0f);
            bmf_draw_rect(VS_LAYER_HUD, bmf_v2_make(view.x * 0.5f, view.y * 0.5f), view, 0.0f, vs_with_alpha(0x05060C00u, 0.6f * a));
            bmf_draw_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.36f), 22.0f * u, 2.4f * u, vs_with_alpha(0xFF5A70FFu, a),
                          (bmf_text_align)(BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE), bmf_str_from_cstr("SWARMED"));
            bmf_fmt_buf(text, (i32)sizeof text, "SCORE %i   WAVE %i   KILLS %i", s->score, s->wave, s->kills);
            vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.5f), 9.0f * u, vs_with_alpha(0xFFFFFF00u, a), BMF_TEXT_ALIGN_CENTER, text);
            if (s->new_high)
                vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.6f), 10.0f * u, vs_with_alpha(0xFFE070FFu, a), BMF_TEXT_ALIGN_CENTER, "NEW HIGH SCORE");
            if (s->phase_time > 1.5f && bmf_fmodf(t, 1.0f) < 0.7f)
                vs_text(VS_LAYER_TEXT, bmf_v2_make(view.x * 0.5f, view.y * 0.72f), 9.0f * u, 0xC8E0FFFFu, BMF_TEXT_ALIGN_CENTER,
                        s->touch_mode ? "TAP TO RETRY" : "PRESS TO RETRY");
        }
    }

    // ---- touch controls
    if (s->touch_mode && s->phase == VS_PHASE_PLAY) {
        vs_touch_layout l = vs_touch_layout_for(view);
        bmf_draw_touch_stick(VS_LAYER_TOUCH, l.stick, l.stick_radius, s->touch_move, 0x9AC8FF70u);
        bmf_draw_touch_button(VS_LAYER_TOUCH, l.fire, l.fire_radius, s->touch_fire_down, 0x60E8FF70u);
        bmf_draw_touch_button(VS_LAYER_TOUCH, l.dash, l.dash_radius, s->touch_dash_down,
                              s->charge >= VS_CHARGE_MAX ? 0xFFD04090u : 0xFFFFFF60u);
        vs_text(VS_LAYER_TEXT, l.fire, 7.0f * u, 0xFFFFFFC0u, (bmf_text_align)(BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE), "FIRE");
        vs_text(VS_LAYER_TEXT, l.dash, 6.0f * u, 0xFFFFFFC0u, (bmf_text_align)(BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE), "DASH");
    }
    bmf_zone_end(VS_ZONE_DRAW_HUD);
}

// ---------------------------------------------------------------- the game
static const bmf_game_desc vs_game = {
    .api_version = BMF_API_VERSION,
    .name = "voltswarm",
    .state_size = (i32)sizeof(vs_state),
    .state_layout_hash = 0x70c3db3a74013afcull, // the debug build prints the right value after a field table change
    .tick_rate = 60,
    // Sized from `mem` and `profile` at the peak (wave 10, ~960 entities): level high water 463 KB
    // (the baked sounds), frame 3.9 MB with the default 65 536-instance capacity, scratch 5 KB,
    // permanent unused, instances_max 3483. Worst case by the capacities is about 11 600 instances
    // (3072 particles, 3 per enemy, 2 per bullet and pickup, floor, text), so 16 384 instances and
    // a frame arena of 120 bytes each plus the generated images made in init (~140 KB).
    .memory = { .permanent = 64 * 1024, .level = 1024 * 1024, .frame = 2560 * 1024, .scratch = 256 * 1024, .max_draw_instances = 16384 },
    .fields = vs_fields,
    .field_count = (i32)(sizeof vs_fields / sizeof vs_fields[0]),
    .actions = vs_actions,
    .action_count = (i32)(sizeof vs_actions / sizeof vs_actions[0]),
    .zone_names = vs_zone_names,
    .zone_name_count = (i32)(sizeof vs_zone_names / sizeof vs_zone_names[0]),
    .init = vs_init,
    .tick = vs_tick,
    .draw = vs_draw,
    .present_size = (i32)sizeof(vs_present),
    .present_fields = vs_present_fields,
    .present_field_count = (i32)(sizeof vs_present_fields / sizeof vs_present_fields[0]),
    .present = vs_present_update,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &vs_game; }
