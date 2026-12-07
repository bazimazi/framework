// games/gyrewatch: a turret-defense game with mouse-look and a menu-heavy UI (task B-20, built
// from the public docs: AGENTS.md, API.md, the module files, games/hello and games/emberdeck).
//
// You keep the Gyre, a lone watchtower in a drifting field. Motes, darts, hulks and splitters close
// in from every side; the view turns with the tower, so the lance always points up the screen and
// the world swings around you. Hold eight waves (the last brings the Maw). Between waves, spend scrap
// in the Workshop: an upgrade tree in a scrollable list with a detail panel. A run ends on the
// results screen; records and settings are saved.
//
// Screens: title, workshop (scrollable tree + detail panel), settings (bus volumes, text size, screen
// shake), controls (mouse mode, mouse and stick sensitivity, invert, key rebinding), play (HUD,
// radar drawn into a render target), results; pause, confirmation and key-capture overlays. Every
// screen works with keys, gamepad (focus + confirm + back, spatial navigation, hold to repeat),
// mouse (hover focuses through bmf_pointer.flags, click, drag, wheel) and touch (tap, tap again,
// drag to scroll).
//
// Turning (the mouse-look part; task B-21a migrated it to relative mouse motion and capture):
// - LOOK mode: a click on the field captures the mouse (bmf_mouse_capture: the cursor is hidden and
//   held) and its relative motion (bmf_mouse_delta) turns the tower, unbounded by the screen's edge.
//   Without the capture (before the click, phones, a browser that refused) the cursor's motion
//   between ticks turns it, drawn as a reticle (the OS cursor hidden), and while the cursor rests in
//   the outer edge band of the view the tower keeps turning that way at a rate, also for EDGE_GRACE
//   seconds after the cursor left the view through that band. Losing the focus or the capture
//   (alt-tab, Escape in a browser) pauses the game; leaving play releases the mouse;
// - STEER mode: the cursor's horizontal distance from the view center sets a turn rate (no capture);
// - Q/E (rebindable) or the arrows, the gamepad right (or left) stick, shoulder buttons;
// - touch: a drag anywhere outside the on-screen buttons turns by its horizontal motion.
//
// UI model (the UI helpers, API-ui.md; task B-21b): all UI state is simulation state changed only in
// tick; one layout function (ui_build) feeds tick (hit tests, navigation) and present/draw; a 640 x 360
// canvas is letterboxed into the view from in->view_width/height in tick and cx->view_size in draw.
//
// bmf-lint: sim

#include "bmf.h"

// ---------------------------------------------------------------- constants
enum {
    MAX_ENEMIES = 96,
    MAX_BOLTS = 96,
    MAX_EVENTS = 48,
    SPAWN_QUEUE_MAX = 64,
    WAVE_COUNT = 8,
    BIND_COUNT = 5,
    UI_MAX_WIDGETS = 40,
    VOLUME_STEPS = 10,
    SENS_MIN = 1,
    SENS_MAX = 10,
    PARTICLE_MAX = 320,
    POPUP_MAX = 12,
    STAR_COUNT = 150,
    START_HULL = 10,
};

static const f32 CANVAS_W = 640.0f;
static const f32 CANVAS_H = 360.0f;
static const f32 CANVAS_PX_PER_M = 13.0f;   // world scale on the canvas
static const f32 TOWER_RADIUS = 0.9f;       // m
static const f32 SPAWN_RADIUS = 14.0f;      // m
static const f32 BOLT_SPEED = 16.0f;        // m/s
static const f32 BOLT_RADIUS = 0.15f;       // m
static const f32 BOLT_MAX_RADIUS = 17.0f;   // m: bolts past it are gone
static const f32 FIRE_INTERVAL = 0.26f;     // s between volleys without upgrades
static const f32 PULSE_RADIUS = 4.8f;       // m
static const f32 PULSE_COOLDOWN = 6.0f;     // s
static const f32 PULSE_KNOCK = 9.0f;        // m/s outward
static const f32 TURN_RATE = 2.6f;          // rad/s: keys and a full stick at stick speed 5
static const f32 MOUSE_RAD_PER_PX = 0.0016f;// rad per logical pixel per sensitivity step (look mode)
static const f32 EDGE_RATE = 0.5f;          // rad/s per sensitivity step at the window edge (look mode)
static const f32 EDGE_BAND = 0.045f;        // the edge band, as a share of the view width
static const f32 EDGE_GRACE = 0.8f;         // s the edge push goes on after the cursor left the view through the band
static const f32 STEER_RATE = 0.7f;         // rad/s per sensitivity step with the cursor at the steer limit
static const f32 INTRO_SECONDS = 1.4f;
static const f32 CLEARED_SECONDS = 1.8f;
static const f32 DEAD_SECONDS = 1.6f;
static const f32 TOAST_SECONDS = 1.6f;
static const f32 RAD_TO_DEG = 57.29577951f;

static const u32 SAVE_MAGIC = 0x45525947u;  // "GYRE"
static const u32 SAVE_VERSION = 1u;

// ---------------------------------------------------------------- enemies and waves
enum { EK_MOTE = 0, EK_DART = 1, EK_HULK = 2, EK_SPLITTER = 3, EK_MAW = 4, EK_COUNT = 5 };

typedef struct enemy_def {
    const char* name;
    f32 radius, speed;     // m, m/s
    i32 hp, scrap, score, hull_damage;
    bmf_color color;
} enemy_def;

static const enemy_def ENEMY_DEFS[EK_COUNT] = {
    { "Mote", 0.45f, 1.6f, 2, 2, 10, 1, 0x5CE1E6FF },
    { "Dart", 0.38f, 2.8f, 1, 3, 15, 1, 0xFFC857FF },
    { "Hulk", 0.85f, 0.85f, 9, 8, 40, 3, 0xB388FFFF },
    { "Splitter", 0.62f, 1.25f, 4, 4, 25, 2, 0x7BE07BFF },
    { "Maw", 1.7f, 0.42f, 90, 40, 500, 99, 0xFF5A6EFF },
};

// Enemies per wave, by kind.
static const i32 WAVE_COUNTS[WAVE_COUNT][EK_COUNT] = {
    { 6, 0, 0, 0, 0 }, { 8, 2, 0, 0, 0 }, { 8, 4, 1, 0, 0 }, { 8, 4, 2, 2, 0 },
    { 10, 6, 2, 3, 0 }, { 10, 8, 3, 4, 0 }, { 12, 8, 4, 5, 0 }, { 8, 6, 0, 2, 1 },
};

// ---------------------------------------------------------------- upgrades (the workshop tree)
enum {
    UP_RAPID = 0, UP_COOLANT, UP_TWIN, UP_SPREAD, UP_HEAVY, UP_OVERCHARGE, UP_BARREL, UP_PIERCE,
    UP_PLATING, UP_CORE, UP_PATCH, UP_PULSE, UP_CAPACITOR, UP_SHOCK, UP_EMERGENCY, UP_SALVAGER, UP_GYRO, UP_SIGHTS,
    UP_COUNT
};

typedef struct upgrade_def {
    const char* name;
    const char* branch;
    const char* text;
    i32 max_level, cost, cost_step;   // the cost of level n+1 is cost + cost_step * n
    i32 requires, requires_level;     // another upgrade at a level (-1: none)
} upgrade_def;

static const upgrade_def UPGRADES[UP_COUNT] = {
    { "Rapid Coil", "LANCE", "The lance fires 25% faster per level.", 3, 12, 8, -1, 0 },
    { "Coolant Loop", "LANCE", "Another 15% fire rate on top of the coil.", 1, 26, 0, UP_RAPID, 2 },
    { "Twin Lance", "LANCE", "Every volley is two parallel bolts.", 1, 28, 0, UP_RAPID, 1 },
    { "Fan Lance", "LANCE", "Adds two bolts angled to the sides.", 1, 40, 0, UP_TWIN, 1 },
    { "Heavy Bolts", "LANCE", "Bolt damage +1 per level.", 2, 18, 12, -1, 0 },
    { "Overcharge", "LANCE", "Every fifth volley deals triple damage.", 1, 30, 0, UP_HEAVY, 1 },
    { "Long Barrel", "LANCE", "Bolts fly 30% faster.", 1, 10, 0, -1, 0 },
    { "Piercing Tips", "LANCE", "Bolts pass through one more target per level.", 2, 16, 10, UP_BARREL, 1 },
    { "Hull Plating", "HULL", "Max hull +3 per level, and repairs 3.", 2, 14, 10, -1, 0 },
    { "Braced Core", "HULL", "Every breach deals 1 less damage (at least 1).", 1, 35, 0, UP_PLATING, 2 },
    { "Patch Hull", "HULL", "Repairs 4 hull now. Can be bought again.", 5, 6, 2, -1, 0 },
    { "Pulse Ring", "PULSE", "Unlocks the pulse: a ring that hurts and pushes back everything near the tower.", 1, 20, 0, -1, 0 },
    { "Capacitor", "PULSE", "The pulse recharges 25% faster per level.", 2, 16, 8, UP_PULSE, 1 },
    { "Shock Pulse", "PULSE", "Pulse damage +2.", 1, 22, 0, UP_PULSE, 1 },
    { "Dead-Man Pulse", "PULSE", "When the hull drops to 3 or less, a free pulse fires (once per wave).", 1, 30, 0, UP_PULSE, 1 },
    { "Salvager", "UTILITY", "Scrap from kills +25%.", 1, 15, 0, -1, 0 },
    { "Gyro Assist", "UTILITY", "Keys and sticks turn the tower 40% faster.", 1, 8, 0, -1, 0 },
    { "Ion Sights", "UTILITY", "A sight line shows where the bolts fly.", 1, 6, 0, -1, 0 },
};

// ---------------------------------------------------------------- screens, widgets, messages
enum { SCREEN_TITLE = 0, SCREEN_WORKSHOP = 1, SCREEN_SETTINGS = 2, SCREEN_CONTROLS = 3, SCREEN_PLAY = 4, SCREEN_RESULTS = 5 };
enum { OVERLAY_NONE = 0, OVERLAY_PAUSE = 1, OVERLAY_CONFIRM = 2, OVERLAY_CAPTURE = 3 };
enum { CONFIRM_NONE = 0, CONFIRM_ABANDON = 1, CONFIRM_RESET_RECORDS = 2, CONFIRM_RESET_BINDINGS = 3, CONFIRM_START_UNSPENT = 4 };
enum { PHASE_INTRO = 0, PHASE_FIGHT = 1, PHASE_CLEARED = 2, PHASE_DEAD = 3 };
enum { MODE_LOOK = 0, MODE_STEER = 1 };

enum {
    W_NONE = 0,
    W_TITLE_START = 1, W_TITLE_SETTINGS = 2, W_TITLE_CONTROLS = 3,
    W_SHOP_ROW = 10, W_SHOP_BUY = 11, W_SHOP_START = 12, W_SHOP_MENU = 13,
    W_SET_SFX = 20, W_SET_MUSIC = 21, W_SET_TEXT = 22, W_SET_SHAKE = 23, W_SET_RESET = 24, W_SET_BACK = 25,
    W_CTL_MODE = 30, W_CTL_SENS = 31, W_CTL_STICK = 32, W_CTL_INVERT = 33, W_CTL_BIND = 34, W_CTL_RESET = 35, W_CTL_BACK = 36,
    W_PAUSE_RESUME = 50, W_PAUSE_SETTINGS = 51, W_PAUSE_CONTROLS = 52, W_PAUSE_ABANDON = 53,
    W_CONFIRM_YES = 60, W_CONFIRM_NO = 61,
    W_CAPTURE_CANCEL = 70,
    W_RES_RETRY = 80, W_RES_TITLE = 81,
};

enum {
    TOAST_NONE = 0, TOAST_NO_SCRAP, TOAST_LOCKED, TOAST_MAXED, TOAST_HULL_FULL, TOAST_BOUGHT, TOAST_BOUND, TOAST_SWAPPED,
    TOAST_BIND_FAILED, TOAST_RECORDS_RESET, TOAST_BINDINGS_RESET, TOAST_NO_PULSE, TOAST_COUNT
};
static const char* const TOAST_TEXT[TOAST_COUNT] = {
    "", "Not enough scrap", "Locked: buy the upgrade it needs first", "Already at its highest level", "The hull is whole",
    "Installed", "Key bound", "Key bound (swapped with the other action)", "That key cannot be bound", "Records reset",
    "Default keys restored", "Buy the Pulse Ring in the workshop first",
};

// ---------------------------------------------------------------- sounds (procedural, bound in init)
enum {
    SND_MOVE = 1, SND_CONFIRM, SND_BACK, SND_DENIED, SND_FIRE, SND_HIT, SND_KILL, SND_BIG_KILL, SND_BREACH,
    SND_PULSE, SND_BUY, SND_WAVE, SND_CLEAR, SND_WIN, SND_LOSE, SND_BASS, SND_NOTE, SND_EDGE
};

// ---------------------------------------------------------------- generated textures
enum {
    TEX_MOTE = BMF_TEX_GEN_ID_BASE + 0, TEX_DART, TEX_HULK, TEX_SPLITTER, TEX_MAW, TEX_TOWER, TEX_GLOW, TEX_NEBULA,
};
static const u32 RADAR_TARGET = BMF_DRAW_TARGET_ID_BASE + 0;

// ---------------------------------------------------------------- input
// BUTTON actions come first in the table, so a button's table index is its bit. The key-capture
// overlay reads the key itself (bmf_input_pressed_binding, task B-21a).
enum {
    BTN_UP = 0, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_CONFIRM, BTN_BACK, BTN_MENU, BTN_FIRE, BTN_PULSE, BTN_TURN_LEFT,
    BTN_TURN_RIGHT, BTN_PAGE_UP, BTN_PAGE_DOWN, BTN_WHEEL_UP, BTN_WHEEL_DOWN, BTN_COUNT,
};
enum { AXIS_NAV = 0, AXIS_LOOK = 1 };
static const bmf_ui_nav_actions NAV_ACTIONS = { BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, AXIS_NAV };

static const bmf_action game_actions[] = {
    { "up", BMF_ACTION_BUTTON, { BMF_KEY_UP, BMF_KEY_W, BMF_PAD_DPAD_UP } },
    { "down", BMF_ACTION_BUTTON, { BMF_KEY_DOWN, BMF_KEY_S, BMF_PAD_DPAD_DOWN } },
    { "left", BMF_ACTION_BUTTON, { BMF_KEY_LEFT, BMF_KEY_A, BMF_PAD_DPAD_LEFT } },
    { "right", BMF_ACTION_BUTTON, { BMF_KEY_RIGHT, BMF_KEY_D, BMF_PAD_DPAD_RIGHT } },
    { "confirm", BMF_ACTION_BUTTON, { BMF_KEY_ENTER, BMF_KEY_KP_ENTER, BMF_PAD_A } },
    { "back", BMF_ACTION_BUTTON, { BMF_KEY_ESCAPE, BMF_KEY_BACKSPACE, BMF_PAD_B } },
    { "menu", BMF_ACTION_BUTTON, { BMF_KEY_P, BMF_PAD_START } },
    { "fire", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_MOUSE_LEFT, BMF_PAD_RIGHT_TRIGGER, BMF_PAD_A } },
    { "pulse", BMF_ACTION_BUTTON, { BMF_KEY_LEFT_SHIFT, BMF_MOUSE_RIGHT, BMF_PAD_LEFT_TRIGGER, BMF_PAD_X } },
    { "turn_left", BMF_ACTION_BUTTON, { BMF_KEY_Q, BMF_KEY_LEFT, BMF_PAD_LEFT_SHOULDER } },
    { "turn_right", BMF_ACTION_BUTTON, { BMF_KEY_E, BMF_KEY_RIGHT, BMF_PAD_RIGHT_SHOULDER } },
    { "page_up", BMF_ACTION_BUTTON, { BMF_KEY_PAGE_UP, BMF_PAD_LEFT_SHOULDER } },
    { "page_down", BMF_ACTION_BUTTON, { BMF_KEY_PAGE_DOWN, BMF_PAD_RIGHT_SHOULDER } },
    { "wheel_up", BMF_ACTION_BUTTON, { BMF_MOUSE_WHEEL_UP } },
    { "wheel_down", BMF_ACTION_BUTTON, { BMF_MOUSE_WHEEL_DOWN } },
    { "nav", BMF_ACTION_AXIS2, { BMF_PAD_LEFT_STICK } },
    { "look", BMF_ACTION_AXIS2, { BMF_PAD_RIGHT_STICK } },
    { "pointer", BMF_ACTION_POINTER, { 0 } },
};
BMF_STATIC_ASSERT(BTN_COUNT <= BMF_INPUT_MAX_BUTTONS, "too many button actions");

// The rebindable actions (slot 0 of each is its keyboard key) and their default keys.
static const i32 BIND_ACTIONS[BIND_COUNT] = { BTN_FIRE, BTN_PULSE, BTN_TURN_LEFT, BTN_TURN_RIGHT, BTN_MENU };
static const u16 BIND_DEFAULTS[BIND_COUNT] = { BMF_KEY_SPACE, BMF_KEY_LEFT_SHIFT, BMF_KEY_Q, BMF_KEY_E, BMF_KEY_P };
static const char* const BIND_NAMES[BIND_COUNT] = { "Fire", "Pulse", "Turn left", "Turn right", "Pause" };

// What the key-capture overlay takes: any key but Escape (it cancels), any mouse button but the
// left one (it clicks the overlay's Cancel). Pad buttons keep their own bindings (slot 0 is the
// keyboard's); B cancels through the back action.
static b32 bindable(u16 binding) {
    return (binding >= 1 && binding < BMF_KEY_COUNT && binding != BMF_KEY_ESCAPE) || (binding >= BMF_MOUSE_RIGHT && binding <= BMF_MOUSE_X2);
}

// Touch controls: owners of the on-screen buttons.
enum { TOUCH_FIRE = 1, TOUCH_PULSE = 2 };

// Profiling zones of the game.
enum { ZONE_SIM = BMF_ZONE_GAME_FIRST + 0, ZONE_UI = BMF_ZONE_GAME_FIRST + 1 };
static const char* const game_zone_names[] = { "sim", "ui" };

// ---------------------------------------------------------------- state
// Settings, bindings and records: saved as they are (plain integers), behind a header.
typedef struct profile_state {
    i32 sfx_volume, music_volume;    // 0..VOLUME_STEPS
    i32 text_size;                   // 0 small, 1 normal, 2 large
    i32 shake;                       // screen shake on hits: 0 off, 1 on
    i32 mouse_mode;                  // MODE_LOOK or MODE_STEER
    i32 mouse_sens, stick_sens;      // SENS_MIN..SENS_MAX
    i32 invert;                      // 1: mouse and touch turn the other way
    u16 bindings[BIND_COUNT];        // slot-0 key per rebindable action, 0 = the default
    u16 reserved;
    i32 best_wave, best_score, runs, wins, total_kills;
} profile_state;

typedef struct run_state {
    bmf_rng rng;
    i32 active, wave, phase;         // wave 1..WAVE_COUNT
    f32 phase_time;                  // s since the phase began
    i32 hull, hull_max, scrap, score, kills, shots, hits, breaches, scrap_earned, pulses;
    i32 result, new_record;          // result: 0 running, 1 held all waves, 2 breached or abandoned
    i32 levels[UP_COUNT];
    i32 spawn_count, spawn_next;
    f32 spawn_timer;
    u8 spawn_queue[SPAWN_QUEUE_MAX];
    f32 fire_timer, pulse_timer;
    i32 volley_count, emergency_used;
    i32 fire_armed;                  // fire was up once since play (re)started: a click that started play does not shoot
    u32 enemy_serial;
    i32 enemy_count;
    i32 enemy_kind[MAX_ENEMIES];
    u32 enemy_id[MAX_ENEMIES];
    i32 enemy_hp[MAX_ENEMIES];
    f32 enemy_phase[MAX_ENEMIES];
    f32 enemy_timer[MAX_ENEMIES];
    bmf_v2 enemy_pos[MAX_ENEMIES], enemy_prev[MAX_ENEMIES], enemy_knock[MAX_ENEMIES];
    i32 bolt_count;
    bmf_v2 bolt_pos[MAX_BOLTS], bolt_prev[MAX_BOLTS], bolt_vel[MAX_BOLTS];
    i32 bolt_damage[MAX_BOLTS], bolt_pierce[MAX_BOLTS];
    u32 bolt_last_hit[MAX_BOLTS];
} run_state;

// Turning: the heading and where each part of it came from (for tests and the results screen).
typedef struct look_state {
    f32 heading, prev_heading;       // radians counter-clockwise from +y; the lance points along (-sin, cos)
    i32 revolutions;                 // net full turns, + counter-clockwise (heading stays in [-pi, pi])
    f32 total, mouse, edge, steer, keys, stick, touch;   // radians turned (absolute) per source
    i32 total_degrees, mouse_degrees, edge_degrees, steer_degrees, keys_degrees, stick_degrees, touch_degrees;
    i32 mouse_valid;                 // mouse_prev holds the cursor of the previous tick
    bmf_v2 mouse_prev;
    i32 captured;                    // bmf_mouse_captured on the last tick (a 1 -> 0 change during play pauses)
    f32 capture;                     // radians turned by captured motion (also counted in `mouse`)
    i32 capture_degrees;
    i32 edge_side;                   // -1 left band, 1 right band, 0 none
    i32 steer_active;                // steer mode with the cursor over the view; steer_offset -1..1 (for the gauge)
    f32 steer_offset;
    f32 edge_grace;                  // s of edge push left after the cursor left the view
    u32 touch_id[BMF_INPUT_MAX_POINTERS];
    f32 touch_prev_x[BMF_INPUT_MAX_POINTERS];
} look_state;

typedef struct save_file {
    u32 magic, version;
    i32 size;
    u32 checksum;                    // low 32 bits of bmf_hash over the profile
    profile_state profile;
} save_file;

enum { EV_FIRE = 0, EV_HIT = 1, EV_KILL = 2, EV_BREACH = 3, EV_PULSE = 4, EV_SCRAP = 5 };

typedef struct game_state {
    u64 base_seed;
    i32 load_result;                 // 0 no save, 1 loaded, 2 rejected
    i32 save_requests;               // bmf_save_write calls (replays do not write, so never their result)
    i32 screen, overlay, confirm_kind, confirm_return_overlay, settings_return, capture_index;
    bmf_ui_state ui;                 // focus, the focus under an overlay, the workshop's scroll, presses
    i32 shop_selected;               // the workshop row last focused (the detail panel and Install)
    i32 toast, toast_ticks, actions, touch_mode;
    bmf_touch_owners touch_owners;
    i32 touch_fire_down, touch_pulse_down;
    i32 event_count;                 // effects of this tick for `present` (cleared every tick)
    i32 event_kind[MAX_EVENTS], event_value[MAX_EVENTS];
    bmf_v2 event_pos[MAX_EVENTS];
    look_state look;
    profile_state profile;
    run_state run;
} game_state;

static const bmf_field game_fields[] = {
    { "load_result", BMF_FIELD_I32, offsetof(game_state, load_result), 1, 0 },
    { "save_requests", BMF_FIELD_I32, offsetof(game_state, save_requests), 1, 0 },
    { "screen", BMF_FIELD_I32, offsetof(game_state, screen), 1, 0 },
    { "overlay", BMF_FIELD_I32, offsetof(game_state, overlay), 1, 0 },
    { "confirm_kind", BMF_FIELD_I32, offsetof(game_state, confirm_kind), 1, 0 },
    { "capture_index", BMF_FIELD_I32, offsetof(game_state, capture_index), 1, 0 },
    { "focus_id", BMF_FIELD_I32, offsetof(game_state, ui.focus_id), 1, 0 },
    { "focus_arg", BMF_FIELD_I32, offsetof(game_state, ui.focus_arg), 1, 0 },
    { "shop_scroll", BMF_FIELD_I32, offsetof(game_state, ui.scroll), 1, 0 },
    { "shop_selected", BMF_FIELD_I32, offsetof(game_state, shop_selected), 1, 0 },
    { "dragging", BMF_FIELD_I32, offsetof(game_state, ui.dragging), 1, 0 },
    { "toast", BMF_FIELD_I32, offsetof(game_state, toast), 1, 0 },
    { "actions", BMF_FIELD_I32, offsetof(game_state, actions), 1, 0 },
    { "touch_mode", BMF_FIELD_I32, offsetof(game_state, touch_mode), 1, 0 },
    { "look.heading", BMF_FIELD_F32, offsetof(game_state, look.heading), 1, 0 },
    { "look.revolutions", BMF_FIELD_I32, offsetof(game_state, look.revolutions), 1, 0 },
    { "look.total_degrees", BMF_FIELD_I32, offsetof(game_state, look.total_degrees), 1, 0 },
    { "look.mouse_degrees", BMF_FIELD_I32, offsetof(game_state, look.mouse_degrees), 1, 0 },
    { "look.edge_degrees", BMF_FIELD_I32, offsetof(game_state, look.edge_degrees), 1, 0 },
    { "look.steer_degrees", BMF_FIELD_I32, offsetof(game_state, look.steer_degrees), 1, 0 },
    { "look.keys_degrees", BMF_FIELD_I32, offsetof(game_state, look.keys_degrees), 1, 0 },
    { "look.stick_degrees", BMF_FIELD_I32, offsetof(game_state, look.stick_degrees), 1, 0 },
    { "look.touch_degrees", BMF_FIELD_I32, offsetof(game_state, look.touch_degrees), 1, 0 },
    { "look.mouse_valid", BMF_FIELD_I32, offsetof(game_state, look.mouse_valid), 1, 0 },
    { "look.edge_side", BMF_FIELD_I32, offsetof(game_state, look.edge_side), 1, 0 },
    { "look.captured", BMF_FIELD_I32, offsetof(game_state, look.captured), 1, 0 },
    { "look.capture_degrees", BMF_FIELD_I32, offsetof(game_state, look.capture_degrees), 1, 0 },
    { "profile.sfx_volume", BMF_FIELD_I32, offsetof(game_state, profile.sfx_volume), 1, 0 },
    { "profile.music_volume", BMF_FIELD_I32, offsetof(game_state, profile.music_volume), 1, 0 },
    { "profile.text_size", BMF_FIELD_I32, offsetof(game_state, profile.text_size), 1, 0 },
    { "profile.shake", BMF_FIELD_I32, offsetof(game_state, profile.shake), 1, 0 },
    { "profile.mouse_mode", BMF_FIELD_I32, offsetof(game_state, profile.mouse_mode), 1, 0 },
    { "profile.mouse_sens", BMF_FIELD_I32, offsetof(game_state, profile.mouse_sens), 1, 0 },
    { "profile.stick_sens", BMF_FIELD_I32, offsetof(game_state, profile.stick_sens), 1, 0 },
    { "profile.invert", BMF_FIELD_I32, offsetof(game_state, profile.invert), 1, 0 },
    { "profile.best_wave", BMF_FIELD_I32, offsetof(game_state, profile.best_wave), 1, 0 },
    { "profile.best_score", BMF_FIELD_I32, offsetof(game_state, profile.best_score), 1, 0 },
    { "profile.runs", BMF_FIELD_I32, offsetof(game_state, profile.runs), 1, 0 },
    { "profile.wins", BMF_FIELD_I32, offsetof(game_state, profile.wins), 1, 0 },
    { "run.rng", BMF_FIELD_RNG, offsetof(game_state, run.rng), 1, 0 },
    { "run.active", BMF_FIELD_I32, offsetof(game_state, run.active), 1, 0 },
    { "run.wave", BMF_FIELD_I32, offsetof(game_state, run.wave), 1, 0 },
    { "run.phase", BMF_FIELD_I32, offsetof(game_state, run.phase), 1, 0 },
    { "run.hull", BMF_FIELD_I32, offsetof(game_state, run.hull), 1, 0 },
    { "run.hull_max", BMF_FIELD_I32, offsetof(game_state, run.hull_max), 1, 0 },
    { "run.scrap", BMF_FIELD_I32, offsetof(game_state, run.scrap), 1, 0 },
    { "run.score", BMF_FIELD_I32, offsetof(game_state, run.score), 1, 0 },
    { "run.kills", BMF_FIELD_I32, offsetof(game_state, run.kills), 1, 0 },
    { "run.shots", BMF_FIELD_I32, offsetof(game_state, run.shots), 1, 0 },
    { "run.hits", BMF_FIELD_I32, offsetof(game_state, run.hits), 1, 0 },
    { "run.breaches", BMF_FIELD_I32, offsetof(game_state, run.breaches), 1, 0 },
    { "run.pulses", BMF_FIELD_I32, offsetof(game_state, run.pulses), 1, 0 },
    { "run.result", BMF_FIELD_I32, offsetof(game_state, run.result), 1, 0 },
    { "run.levels", BMF_FIELD_I32, offsetof(game_state, run.levels), UP_COUNT, 0 },
    { "run.spawn_count", BMF_FIELD_I32, offsetof(game_state, run.spawn_count), 1, 0 },
    { "run.spawn_next", BMF_FIELD_I32, offsetof(game_state, run.spawn_next), 1, 0 },
    { "run.enemy_count", BMF_FIELD_I32, offsetof(game_state, run.enemy_count), 1, 0 },
    { "run.enemy_kind", BMF_FIELD_I32, offsetof(game_state, run.enemy_kind), MAX_ENEMIES, "run.enemy_count" },
    { "run.enemy_hp", BMF_FIELD_I32, offsetof(game_state, run.enemy_hp), MAX_ENEMIES, "run.enemy_count" },
    { "run.enemy_pos", BMF_FIELD_V2, offsetof(game_state, run.enemy_pos), MAX_ENEMIES, "run.enemy_count" },
    { "run.bolt_count", BMF_FIELD_I32, offsetof(game_state, run.bolt_count), 1, 0 },
    { "run.bolt_pos", BMF_FIELD_V2, offsetof(game_state, run.bolt_pos), MAX_BOLTS, "run.bolt_count" },
};

// ---------------------------------------------------------------- presentation block
typedef struct present_state {
    i32 initialized;
    f32 time;                           // s since start
    i32 last_screen, last_overlay;
    f32 screen_age;                     // s since the screen or overlay changed
    bmf_rect focus_rect;                // the animated focus cursor
    f32 scroll;                         // displayed workshop scroll
    bmf_rng rng;                        // effects randomness (seeded when inc is 0)
    i32 particle_count;
    bmf_v2 particle_pos[PARTICLE_MAX], particle_vel[PARTICLE_MAX];
    f32 particle_life[PARTICLE_MAX], particle_max[PARTICLE_MAX], particle_size[PARTICLE_MAX];
    bmf_color particle_color[PARTICLE_MAX];
    f32 shake;                          // 0..1
    bmf_v2 shake_offset;                // m
    f32 hurt_flash, pulse_age, muzzle, hull_shown, banner_age;
    i32 seen_phase, seen_wave;
    i32 popup_count;
    bmf_v2 popup_pos[POPUP_MAX];
    f32 popup_age[POPUP_MAX];
    i32 popup_value[POPUP_MAX];
    bmf_v2 star_pos[STAR_COUNT];        // the field's stars (m), made once
    f32 star_size[STAR_COUNT], star_rate[STAR_COUNT];
} present_state;

static const bmf_field present_fields[] = {
    { "time", BMF_FIELD_F32, offsetof(present_state, time), 1, 0 },
    { "screen_age", BMF_FIELD_F32, offsetof(present_state, screen_age), 1, 0 },
    { "focus_rect", BMF_FIELD_V4, offsetof(present_state, focus_rect), 1, 0 },
    { "scroll", BMF_FIELD_F32, offsetof(present_state, scroll), 1, 0 },
    { "particle_count", BMF_FIELD_I32, offsetof(present_state, particle_count), 1, 0 },
    { "shake", BMF_FIELD_F32, offsetof(present_state, shake), 1, 0 },
    { "popup_count", BMF_FIELD_I32, offsetof(present_state, popup_count), 1, 0 },
};

// ---------------------------------------------------------------- small helpers
static inline bmf_str str_c(const char* text) { return bmf_str_from_cstr(text); }

static f32 text_scale(const game_state* s) {
    static const f32 scales[3] = { 0.85f, 1.0f, 1.2f };
    return scales[bmf_clamp_i32(s->profile.text_size, 0, 2)];
}

static f32 volume_of(i32 steps) { return (f32)bmf_clamp_i32(steps, 0, VOLUME_STEPS) / (f32)VOLUME_STEPS; }

static void sfx(bmf_ctx* cx, u32 sound, f32 volume, f32 pitch) { bmf_sfx_play_ex(cx, sound, volume, 0.0f, pitch, BMF_SFX_BUS_SFX); }

static void toast(game_state* s, bmf_ctx* cx, i32 which) {
    s->toast = which;
    s->toast_ticks = bmf_f32_to_i32(TOAST_SECONDS * (f32)cx->tick_rate);
}

static i32 degrees_of(f32 radians) { return bmf_f32_to_i32(radians * RAD_TO_DEG); }

// Wraps an angle into [-pi, pi].
static f32 angle_wrap(f32 a) {
    while (a > BMF_PI) a -= BMF_TAU;
    while (a < -BMF_PI) a += BMF_TAU;
    return a;
}

static u16 bind_key(const profile_state* p, i32 index) { return p->bindings[index] ? p->bindings[index] : BIND_DEFAULTS[index]; }


// ---------------------------------------------------------------- upgrades
static i32 upgrade_cost(i32 u, i32 level) { return UPGRADES[u].cost + UPGRADES[u].cost_step * level; }

static b32 upgrade_unlocked(const run_state* r, i32 u) {
    const upgrade_def* d = &UPGRADES[u];
    return d->requires < 0 || r->levels[d->requires] >= d->requires_level;
}

static i32 upgrade_depth(i32 u) {
    i32 depth = 0;
    while (UPGRADES[u].requires >= 0 && depth < 4) {
        u = UPGRADES[u].requires;
        depth++;
    }
    return depth;
}

static b32 upgrade_affordable(const run_state* r, i32 u) {
    i32 level = r->levels[u];
    if (level >= UPGRADES[u].max_level || !upgrade_unlocked(r, u)) return 0;
    if (u == UP_PATCH && r->hull >= r->hull_max) return 0;
    return r->scrap >= upgrade_cost(u, level);
}

static b32 any_affordable(const run_state* r) {
    for (i32 u = 0; u < UP_COUNT; u++)
        if (upgrade_affordable(r, u)) return 1;
    return 0;
}

static f32 fire_interval(const run_state* r) {
    return FIRE_INTERVAL / (1.0f + 0.25f * (f32)r->levels[UP_RAPID] + 0.15f * (f32)r->levels[UP_COOLANT]);
}

static f32 pulse_cooldown(const run_state* r) { return PULSE_COOLDOWN / (1.0f + 0.25f * (f32)r->levels[UP_CAPACITOR]); }
static i32 pulse_damage(const run_state* r) { return 1 + 2 * r->levels[UP_SHOCK]; }
static f32 bolt_speed(const run_state* r) { return BOLT_SPEED * (r->levels[UP_BARREL] > 0 ? 1.3f : 1.0f); }

// ---------------------------------------------------------------- saving
static u32 save_checksum(const save_file* f) { return (u32)bmf_hash(&f->profile, (i64)sizeof f->profile, 0x6E7Eu); }

static void game_save(bmf_ctx* cx, game_state* s) {
    save_file f = { 0 };   // zeroed first, so padding bytes are defined in the file
    f.magic = SAVE_MAGIC;
    f.version = SAVE_VERSION;
    f.size = (i32)sizeof f;
    f.profile = s->profile;
    f.checksum = save_checksum(&f);
    bmf_save_write(cx, &f, (i32)sizeof f);
    s->save_requests++;
}

static void profile_defaults(profile_state* p) {
    profile_state fresh = { 0 };
    *p = fresh;
    p->sfx_volume = 8;
    p->music_volume = 5;
    p->text_size = 1;
    p->shake = 1;
    p->mouse_mode = MODE_LOOK;
    p->mouse_sens = 5;
    p->stick_sens = 5;
}

// 1 loaded, 2 rejected (another version or damaged), 0 none.
static i32 game_load(bmf_ctx* cx, game_state* s) {
    save_file f;
    i32 size = bmf_save_read(cx, &f, (i32)sizeof f);
    if (size == 0) return 0;
    if (size != (i32)sizeof f || f.magic != SAVE_MAGIC || f.size != (i32)sizeof f || f.version != SAVE_VERSION) return 2;
    if (f.checksum != save_checksum(&f)) return 2;
    profile_state* p = &s->profile;
    *p = f.profile;
    // Keep loaded values in range so a hand-edited file cannot index out of the tables.
    p->sfx_volume = bmf_clamp_i32(p->sfx_volume, 0, VOLUME_STEPS);
    p->music_volume = bmf_clamp_i32(p->music_volume, 0, VOLUME_STEPS);
    p->text_size = bmf_clamp_i32(p->text_size, 0, 2);
    p->shake = bmf_clamp_i32(p->shake, 0, 1);
    p->mouse_mode = bmf_clamp_i32(p->mouse_mode, 0, 1);
    p->mouse_sens = bmf_clamp_i32(p->mouse_sens, SENS_MIN, SENS_MAX);
    p->stick_sens = bmf_clamp_i32(p->stick_sens, SENS_MIN, SENS_MAX);
    p->invert = bmf_clamp_i32(p->invert, 0, 1);
    for (i32 i = 0; i < BIND_COUNT; i++)
        if (!bindable(p->bindings[i])) p->bindings[i] = 0;
    return 1;
}

// Applies the profile's bindings to the engine (init, and after a change).
static void bindings_apply(const profile_state* p) {
    bmf_input_reset_bindings();
    for (i32 i = 0; i < BIND_COUNT; i++)
        if (p->bindings[i] != 0) (void)bmf_input_bind(BIND_ACTIONS[i], 0, p->bindings[i]);
}

// Binds `key` to rebindable action `index`; a second action already on that key gets this one's
// old key (a swap), so every action keeps a key.
static void bindings_set(bmf_ctx* cx, game_state* s, i32 index, u16 key) {
    profile_state* p = &s->profile;
    u16 old = bind_key(p, index);
    b32 swapped = 0;
    for (i32 j = 0; j < BIND_COUNT; j++) {
        if (j == index || bind_key(p, j) != key) continue;
        p->bindings[j] = old;
        swapped = 1;
    }
    p->bindings[index] = key;
    bindings_apply(p);
    if (bmf_input_binding(BIND_ACTIONS[index], 0) != key) {
        p->bindings[index] = 0;
        bindings_apply(p);
        toast(s, cx, TOAST_BIND_FAILED);
        sfx(cx, SND_DENIED, 0.7f, 1.0f);
        return;
    }
    toast(s, cx, swapped ? TOAST_SWAPPED : TOAST_BOUND);
    sfx(cx, SND_CONFIRM, 0.7f, 1.2f);
}

// ---------------------------------------------------------------- simulation
static void event_add(game_state* s, i32 kind, bmf_v2 pos, i32 value) {
    if (s->event_count >= MAX_EVENTS) return;
    i32 i = s->event_count++;
    s->event_kind[i] = kind;
    s->event_pos[i] = pos;
    s->event_value[i] = value;
}

static void enemy_add(run_state* r, i32 kind, bmf_v2 pos, i32 hp) {
    if (r->enemy_count >= MAX_ENEMIES) return;
    i32 i = r->enemy_count++;
    r->enemy_serial++;
    r->enemy_kind[i] = kind;
    r->enemy_id[i] = r->enemy_serial;
    r->enemy_hp[i] = hp;
    r->enemy_phase[i] = 0.0f;
    r->enemy_timer[i] = 0.0f;
    r->enemy_pos[i] = pos;
    r->enemy_prev[i] = pos;
    r->enemy_knock[i] = bmf_v2_make(0.0f, 0.0f);
}

static void enemy_remove(run_state* r, i32 i) {
    i32 last = --r->enemy_count;
    r->enemy_kind[i] = r->enemy_kind[last];
    r->enemy_id[i] = r->enemy_id[last];
    r->enemy_hp[i] = r->enemy_hp[last];
    r->enemy_phase[i] = r->enemy_phase[last];
    r->enemy_timer[i] = r->enemy_timer[last];
    r->enemy_pos[i] = r->enemy_pos[last];
    r->enemy_prev[i] = r->enemy_prev[last];
    r->enemy_knock[i] = r->enemy_knock[last];
}

static void bolt_add(run_state* r, bmf_v2 pos, bmf_v2 vel, i32 damage) {
    if (r->bolt_count >= MAX_BOLTS) return;
    i32 i = r->bolt_count++;
    r->bolt_pos[i] = pos;
    r->bolt_prev[i] = pos;
    r->bolt_vel[i] = vel;
    r->bolt_damage[i] = damage;
    r->bolt_pierce[i] = r->levels[UP_PIERCE];
    r->bolt_last_hit[i] = 0;
    r->shots++;
}

static void bolt_remove(run_state* r, i32 i) {
    i32 last = --r->bolt_count;
    r->bolt_pos[i] = r->bolt_pos[last];
    r->bolt_prev[i] = r->bolt_prev[last];
    r->bolt_vel[i] = r->bolt_vel[last];
    r->bolt_damage[i] = r->bolt_damage[last];
    r->bolt_pierce[i] = r->bolt_pierce[last];
    r->bolt_last_hit[i] = r->bolt_last_hit[last];
}

// Kills enemy `i`: scrap, score, splitting; the enemy at the end moves into slot i.
static void enemy_kill(bmf_ctx* cx, game_state* s, i32 i) {
    run_state* r = &s->run;
    i32 kind = r->enemy_kind[i];
    const enemy_def* d = &ENEMY_DEFS[kind];
    bmf_v2 pos = r->enemy_pos[i];
    i32 gain = d->scrap;
    if (r->levels[UP_SALVAGER] > 0) gain = gain * 5 / 4;
    r->scrap += gain;
    r->scrap_earned += gain;
    r->score += d->score;
    r->kills++;
    event_add(s, EV_KILL, pos, kind);
    event_add(s, EV_SCRAP, pos, gain);
    enemy_remove(r, i);
    if (kind == EK_SPLITTER) {
        f32 length = bmf_v2_length(pos);
        bmf_v2 tangent = length > 0.0f ? bmf_v2_make(-pos.y / length, pos.x / length) : bmf_v2_make(1.0f, 0.0f);
        enemy_add(r, EK_MOTE, bmf_v2_add_scaled(pos, tangent, 0.6f), 1);
        enemy_add(r, EK_MOTE, bmf_v2_add_scaled(pos, tangent, -0.6f), 1);
    }
    if (kind == EK_HULK || kind == EK_MAW) sfx(cx, SND_BIG_KILL, 0.8f, kind == EK_MAW ? 0.6f : 1.0f);
    else sfx(cx, SND_KILL, 0.55f, kind == EK_DART ? 1.3f : 1.0f);
}

// Pulse: damages and pushes back everything within reach. Backwards, so a kill's swap moves an
// already handled enemy into the slot and new motes (appended) are not hit by this pulse.
static void pulse_fire(bmf_ctx* cx, game_state* s) {
    run_state* r = &s->run;
    r->pulse_timer = pulse_cooldown(r);
    r->pulses++;
    i32 damage = pulse_damage(r);
    for (i32 j = r->enemy_count - 1; j >= 0; j--) {
        if (j >= r->enemy_count) continue;
        const enemy_def* d = &ENEMY_DEFS[r->enemy_kind[j]];
        bmf_v2 pos = r->enemy_pos[j];
        f32 distance = bmf_v2_length(pos);
        if (distance > PULSE_RADIUS + d->radius) continue;
        bmf_v2 out = distance > 0.0f ? bmf_v2_scale(pos, 1.0f / distance) : bmf_v2_make(0.0f, 1.0f);
        r->enemy_knock[j] = bmf_v2_scale(out, PULSE_KNOCK * (r->enemy_kind[j] == EK_MAW ? 0.25f : 1.0f));
        r->enemy_hp[j] -= damage;
        if (r->enemy_hp[j] <= 0) enemy_kill(cx, s, j);
    }
    event_add(s, EV_PULSE, bmf_v2_make(0.0f, 0.0f), 0);
    sfx(cx, SND_PULSE, 0.8f, 1.0f);
}

static void fire_volley(bmf_ctx* cx, game_state* s) {
    run_state* r = &s->run;
    f32 sn, cs;
    bmf_sincosf(s->look.heading, &sn, &cs);
    bmf_v2 dir = bmf_v2_make(-sn, cs);
    bmf_v2 side = bmf_v2_make(cs, sn);
    f32 speed = bolt_speed(r);
    i32 damage = 1 + r->levels[UP_HEAVY];
    r->volley_count++;
    b32 charged = r->levels[UP_OVERCHARGE] > 0 && r->volley_count % 5 == 0;
    if (charged) damage *= 3;
    bmf_v2 muzzle = bmf_v2_scale(dir, TOWER_RADIUS + 0.25f);
    if (r->levels[UP_TWIN] > 0) {
        bolt_add(r, bmf_v2_add_scaled(muzzle, side, 0.22f), bmf_v2_scale(dir, speed), damage);
        bolt_add(r, bmf_v2_add_scaled(muzzle, side, -0.22f), bmf_v2_scale(dir, speed), damage);
    } else {
        bolt_add(r, muzzle, bmf_v2_scale(dir, speed), damage);
    }
    if (r->levels[UP_SPREAD] > 0) {
        for (i32 k = -1; k <= 1; k += 2) {
            f32 a = s->look.heading + 0.16f * (f32)k;
            f32 sa, ca;
            bmf_sincosf(a, &sa, &ca);
            bolt_add(r, muzzle, bmf_v2_make(-sa * speed, ca * speed), damage);
        }
    }
    event_add(s, EV_FIRE, muzzle, charged ? 1 : 0);
    sfx(cx, SND_FIRE, charged ? 0.5f : 0.28f, charged ? 0.7f : 1.0f);
}

static void wave_begin(game_state* s) {
    run_state* r = &s->run;
    r->wave++;
    r->spawn_count = 0;
    for (i32 kind = 0; kind < EK_COUNT; kind++)
        for (i32 n = 0; n < WAVE_COUNTS[r->wave - 1][kind] && r->spawn_count < SPAWN_QUEUE_MAX; n++) r->spawn_queue[r->spawn_count++] = (u8)kind;
    for (i32 i = r->spawn_count - 1; i > 0; i--) {
        i32 j = bmf_rng_range_i32(&r->rng, 0, i);
        u8 t = r->spawn_queue[i];
        r->spawn_queue[i] = r->spawn_queue[j];
        r->spawn_queue[j] = t;
    }
    // The Maw comes first (it is slow): move it to the front.
    for (i32 i = 0; i < r->spawn_count; i++) {
        if (r->spawn_queue[i] != EK_MAW) continue;
        u8 t = r->spawn_queue[0];
        r->spawn_queue[0] = r->spawn_queue[i];
        r->spawn_queue[i] = t;
    }
    r->spawn_next = 0;
    r->spawn_timer = 0.6f;
    r->enemy_count = 0;
    r->bolt_count = 0;
    r->phase = PHASE_INTRO;
    r->phase_time = 0.0f;
    r->emergency_used = 0;
    r->fire_armed = 0;
}

// A focused workshop row is the selected one (the detail panel, Install) until another row is.
static void ui_sync_selected(game_state* s) {
    if (s->ui.focus_id == W_SHOP_ROW) s->shop_selected = s->ui.focus_arg;
}

static void ui_set_focus(game_state* s, i32 id, i32 arg) {
    bmf_ui_set_focus(&s->ui, id, arg);
    ui_sync_selected(s);
}

static void game_go(game_state* s, i32 screen, i32 focus_id, i32 focus_arg) {
    s->screen = screen;
    s->overlay = OVERLAY_NONE;
    s->confirm_kind = CONFIRM_NONE;
    bmf_ui_cancel_press(&s->ui);
    ui_set_focus(s, focus_id, focus_arg);
}

static void run_start(bmf_ctx* cx, game_state* s) {
    run_state fresh = { 0 };
    s->run = fresh;
    run_state* r = &s->run;
    u64 mix[2] = { s->base_seed, (u64)s->profile.runs };
    bmf_rng_seed(&r->rng, bmf_hash(mix, (i64)sizeof mix, 0x67E3Eu), 11);
    r->active = 1;
    r->hull = START_HULL;
    r->hull_max = START_HULL;
    s->profile.runs++;
    bmf_touch_owners none = { 0 };
    s->touch_owners = none;
    wave_begin(s);
    game_go(s, SCREEN_PLAY, W_NONE, 0);
    sfx(cx, SND_CONFIRM, 0.8f, 1.0f);
}

static void run_end(bmf_ctx* cx, game_state* s, b32 won) {
    run_state* r = &s->run;
    profile_state* p = &s->profile;
    r->result = won ? 1 : 2;
    r->active = 0;
    i32 cleared = won ? WAVE_COUNT : r->wave - 1;
    if (won) r->score += r->hull * 25;
    r->new_record = cleared > p->best_wave || r->score > p->best_score;
    p->best_wave = bmf_max_i32(p->best_wave, cleared);
    p->best_score = bmf_max_i32(p->best_score, r->score);
    p->total_kills += r->kills;
    if (won) p->wins++;
    r->enemy_count = 0;
    r->bolt_count = 0;
    game_go(s, SCREEN_RESULTS, W_RES_RETRY, 0);
    game_save(cx, s);
    sfx(cx, won ? SND_WIN : SND_LOSE, 0.9f, 1.0f);
}

static void shop_scroll_to(game_state* s, i32 u);   // layout section below

static void shop_enter(bmf_ctx* cx, game_state* s) {
    i32 first = 0;
    for (i32 u = UP_COUNT - 1; u >= 0; u--)
        if (upgrade_affordable(&s->run, u)) first = u;
    game_go(s, SCREEN_WORKSHOP, W_SHOP_ROW, first);
    shop_scroll_to(s, first);
    sfx(cx, SND_CONFIRM, 0.6f, 0.8f);
}

static void shop_start_wave(bmf_ctx* cx, game_state* s) {
    wave_begin(s);
    game_go(s, SCREEN_PLAY, W_NONE, 0);
    sfx(cx, SND_CONFIRM, 0.8f, 1.0f);
}

static void shop_buy(bmf_ctx* cx, game_state* s, i32 u) {
    run_state* r = &s->run;
    const upgrade_def* d = &UPGRADES[u];
    i32 level = r->levels[u];
    i32 fail = TOAST_NONE;
    if (level >= d->max_level) fail = TOAST_MAXED;
    else if (!upgrade_unlocked(r, u)) fail = TOAST_LOCKED;
    else if (u == UP_PATCH && r->hull >= r->hull_max) fail = TOAST_HULL_FULL;
    else if (r->scrap < upgrade_cost(u, level)) fail = TOAST_NO_SCRAP;
    if (fail != TOAST_NONE) {
        toast(s, cx, fail);
        sfx(cx, SND_DENIED, 0.7f, 1.0f);
        return;
    }
    r->scrap -= upgrade_cost(u, level);
    r->levels[u]++;
    if (u == UP_PLATING) {
        r->hull_max += 3;
        r->hull += 3;
    }
    if (u == UP_PATCH) r->hull = bmf_min_i32(r->hull_max, r->hull + 4);
    s->actions++;
    toast(s, cx, TOAST_BOUGHT);
    sfx(cx, SND_BUY, 0.7f, 1.0f + 0.1f * (f32)level);
}

// Breach: an enemy reached the tower.
static void enemy_breach(bmf_ctx* cx, game_state* s, i32 i) {
    run_state* r = &s->run;
    i32 kind = r->enemy_kind[i];
    i32 damage = ENEMY_DEFS[kind].hull_damage;
    if (r->levels[UP_CORE] > 0) damage = bmf_max_i32(1, damage - 1);
    if (kind == EK_MAW) damage = r->hull;
    r->hull = bmf_max_i32(0, r->hull - damage);
    r->breaches++;
    event_add(s, EV_BREACH, r->enemy_pos[i], damage);
    enemy_remove(r, i);
    sfx(cx, SND_BREACH, 0.9f, 1.0f);
    if (r->hull > 0 && r->hull <= 3 && r->levels[UP_EMERGENCY] > 0 && r->levels[UP_PULSE] > 0 && !r->emergency_used) {
        r->emergency_used = 1;
        pulse_fire(cx, s);
    }
}

// One step of the play simulation: weapons, spawns, movement, collisions, the wave's phases.
static void sim_step(bmf_ctx* cx, game_state* s, b32 fire, b32 pulse) {
    run_state* r = &s->run;
    f32 dt = cx->dt;
    r->phase_time += dt;
    r->pulse_timer = bmf_fmaxf(0.0f, r->pulse_timer - dt);
    if (r->phase == PHASE_DEAD) {
        if (r->phase_time >= DEAD_SECONDS) run_end(cx, s, 0);
        return;
    }
    if (r->phase == PHASE_INTRO && r->phase_time >= INTRO_SECONDS) {
        r->phase = PHASE_FIGHT;
        r->phase_time = 0.0f;
        sfx(cx, SND_WAVE, 0.7f, r->wave == WAVE_COUNT ? 0.7f : 1.0f);
    }

    // Weapons.
    f32 interval = fire_interval(r);
    if (fire) {
        r->fire_timer -= dt;
        while (r->fire_timer <= 0.0f) {
            fire_volley(cx, s);
            r->fire_timer += interval;
        }
    } else {
        r->fire_timer = bmf_fmaxf(0.0f, r->fire_timer - dt);
    }
    if (pulse) {
        if (r->levels[UP_PULSE] == 0) {
            toast(s, cx, TOAST_NO_PULSE);
            sfx(cx, SND_DENIED, 0.5f, 1.0f);
        } else if (r->pulse_timer <= 0.0f) {
            pulse_fire(cx, s);
        } else {
            sfx(cx, SND_DENIED, 0.4f, 1.4f);
        }
    }

    // Spawns.
    if (r->phase == PHASE_FIGHT && r->spawn_next < r->spawn_count) {
        r->spawn_timer -= dt;
        if (r->spawn_timer <= 0.0f) {
            i32 kind = r->spawn_queue[r->spawn_next++];
            f32 angle = bmf_rng_range_f32(&r->rng, 0.0f, BMF_TAU);
            f32 sa, ca;
            bmf_sincosf(angle, &sa, &ca);
            enemy_add(r, kind, bmf_v2_make(ca * SPAWN_RADIUS, sa * SPAWN_RADIUS), ENEMY_DEFS[kind].hp);
            f32 phase = bmf_rng_range_f32(&r->rng, 0.0f, BMF_TAU);
            r->enemy_phase[r->enemy_count - 1] = phase;
            r->spawn_timer += bmf_fmaxf(0.55f, 1.7f - 0.15f * (f32)(r->wave - 1));
        }
    }

    // Enemies.
    f32 speed_scale = 1.0f + 0.04f * (f32)(r->wave - 1);
    f32 knock_keep = bmf_fmaxf(0.0f, 1.0f - 3.0f * dt);
    i32 i = 0;
    while (i < r->enemy_count) {
        i32 kind = r->enemy_kind[i];
        const enemy_def* d = &ENEMY_DEFS[kind];
        bmf_v2 pos = r->enemy_pos[i];
        f32 distance = bmf_v2_length(pos);
        bmf_v2 in = distance > 0.0f ? bmf_v2_scale(pos, -1.0f / distance) : bmf_v2_make(0.0f, 0.0f);
        bmf_v2 tangent = bmf_v2_perp(in);
        bmf_v2 vel = bmf_v2_scale(in, d->speed * speed_scale);
        r->enemy_phase[i] += dt;
        if (kind == EK_DART) vel = bmf_v2_add_scaled(vel, tangent, 2.2f * bmf_sinf(r->enemy_phase[i] * 4.2f));
        if (kind == EK_MAW) {
            vel = bmf_v2_add_scaled(vel, tangent, 0.8f);
            r->enemy_timer[i] += dt;
            if (r->enemy_timer[i] >= 3.2f) {
                r->enemy_timer[i] -= 3.2f;
                enemy_add(r, EK_MOTE, bmf_v2_add_scaled(pos, in, 2.0f), 1);
            }
        }
        pos = bmf_v2_add_scaled(pos, bmf_v2_add(vel, r->enemy_knock[i]), dt);
        r->enemy_knock[i] = bmf_v2_scale(r->enemy_knock[i], knock_keep);
        r->enemy_pos[i] = pos;
        f32 reach = TOWER_RADIUS + d->radius;
        if (bmf_v2_length_sq(pos) <= reach * reach) {
            enemy_breach(cx, s, i);
            continue;
        }
        i++;
    }

    // Bolts and hits.
    i32 b = 0;
    while (b < r->bolt_count) {
        bmf_v2 pos = bmf_v2_add_scaled(r->bolt_pos[b], r->bolt_vel[b], dt);
        r->bolt_pos[b] = pos;
        if (bmf_v2_length_sq(pos) > BOLT_MAX_RADIUS * BOLT_MAX_RADIUS) {
            bolt_remove(r, b);
            continue;
        }
        b32 removed = 0;
        for (i32 j = 0; j < r->enemy_count; j++) {
            if (r->enemy_id[j] == r->bolt_last_hit[b]) continue;
            f32 reach = ENEMY_DEFS[r->enemy_kind[j]].radius + BOLT_RADIUS;
            if (bmf_v2_distance_sq(pos, r->enemy_pos[j]) > reach * reach) continue;
            u32 id = r->enemy_id[j];
            r->hits++;
            r->enemy_hp[j] -= r->bolt_damage[b];
            event_add(s, EV_HIT, pos, r->bolt_damage[b]);
            if (r->enemy_hp[j] <= 0) enemy_kill(cx, s, j);
            else sfx(cx, SND_HIT, 0.35f, 1.0f);
            if (r->bolt_pierce[b] > 0) {
                r->bolt_pierce[b]--;
                r->bolt_last_hit[b] = id;
            } else {
                bolt_remove(r, b);
                removed = 1;
            }
            break;
        }
        if (!removed) b++;
    }

    // Phases.
    if (r->hull <= 0) {
        r->phase = PHASE_DEAD;
        r->phase_time = 0.0f;
        return;
    }
    if (r->phase == PHASE_FIGHT && r->spawn_next >= r->spawn_count && r->enemy_count == 0) {
        r->phase = PHASE_CLEARED;
        r->phase_time = 0.0f;
        i32 bonus = 5 + 2 * r->wave;
        r->scrap += bonus;
        r->scrap_earned += bonus;
        r->score += 50 * r->wave;
        sfx(cx, SND_CLEAR, 0.8f, 1.0f);
    }
    if (r->phase == PHASE_CLEARED && r->phase_time >= CLEARED_SECONDS) {
        if (r->wave >= WAVE_COUNT) run_end(cx, s, 1);
        else shop_enter(cx, s);
    }
}

// ---------------------------------------------------------------- layout (shared by tick, present and draw)
static const f32 SHOP_LIST_X = 20.0f, SHOP_LIST_Y = 64.0f, SHOP_LIST_W = 330.0f, SHOP_LIST_H = 244.0f;
static const f32 SHOP_PANEL_X = 366.0f, SHOP_PANEL_Y = 64.0f, SHOP_PANEL_W = 254.0f, SHOP_PANEL_H = 244.0f;

static f32 shop_row_height(const game_state* s) { return bmf_roundf(24.0f * text_scale(s)); }

// The workshop list's largest scroll from the state (also off the workshop: a text size change).
static i32 shop_max_scroll(const game_state* s) {
    f32 extra = shop_row_height(s) * (f32)UP_COUNT + 4.0f - SHOP_LIST_H;
    return extra > 0.0f ? bmf_f32_to_i32(bmf_ceilf(extra)) : 0;
}

static bmf_rect pause_button_rect(void) { return bmf_rect_make(8.0f, 8.0f, 34.0f, 26.0f); }

static b32 row_adjust_flags(const game_state* s, i32 id, u32* flags);   // adjustable rows, below

// The current screen's (or overlay's) widgets into `L` (begun over its array), the list at `scroll`.
// Up and down wrap inside a column; the Controls screen has two (keys; turning).
static void ui_build(const game_state* s, f32 scroll, bmf_ui_layout* L) {
    bmf_ui_layout_begin(L, L->widgets, L->capacity);
    L->wrap = 1;
    if (s->overlay == OVERLAY_PAUSE) {
        static const i32 ids[4] = { W_PAUSE_RESUME, W_PAUSE_SETTINGS, W_PAUSE_CONTROLS, W_PAUSE_ABANDON };
        for (i32 i = 0; i < 4; i++) bmf_ui_add(L, bmf_rect_make(220.0f, 118.0f + 42.0f * (f32)i, 200.0f, 34.0f), ids[i], 0, 0);
        return;
    }
    if (s->overlay == OVERLAY_CONFIRM) {
        bmf_ui_add(L, bmf_rect_make(172.0f, 222.0f, 136.0f, 34.0f), W_CONFIRM_YES, 0, 0);
        bmf_ui_add(L, bmf_rect_make(332.0f, 222.0f, 136.0f, 34.0f), W_CONFIRM_NO, 0, 0);
        return;
    }
    if (s->overlay == OVERLAY_CAPTURE) {
        bmf_ui_add(L, bmf_rect_make(250.0f, 226.0f, 140.0f, 34.0f), W_CAPTURE_CANCEL, 0, 0);
        return;
    }
    u32 flags = 0;
    switch (s->screen) {
    case SCREEN_TITLE: {
        static const i32 ids[3] = { W_TITLE_START, W_TITLE_SETTINGS, W_TITLE_CONTROLS };
        for (i32 i = 0; i < 3; i++) bmf_ui_add(L, bmf_rect_make(56.0f, 160.0f + 42.0f * (f32)i, 210.0f, 34.0f), ids[i], 0, 0);
    } break;
    case SCREEN_WORKSHOP: {
        f32 row = shop_row_height(s);
        bmf_ui_set_list(L, W_SHOP_ROW, bmf_rect_make(SHOP_LIST_X, SHOP_LIST_Y, SHOP_LIST_W, SHOP_LIST_H), row, 2.0f, UP_COUNT);
        for (i32 u = 0; u < UP_COUNT; u++)
            bmf_ui_add(L, bmf_rect_make(SHOP_LIST_X + 4.0f, bmf_ui_list_row_top(L, u, scroll), SHOP_LIST_W - 20.0f, row - 3.0f), W_SHOP_ROW, u, 0);
        bmf_ui_add(L, bmf_rect_make(SHOP_PANEL_X + 20.0f, SHOP_PANEL_Y + SHOP_PANEL_H - 44.0f, SHOP_PANEL_W - 40.0f, 34.0f), W_SHOP_BUY, 0, 0);
        bmf_ui_add(L, bmf_rect_make(20.0f, 318.0f, 120.0f, 32.0f), W_SHOP_MENU, 0, 0);
        bmf_ui_add(L, bmf_rect_make(370.0f, 318.0f, 250.0f, 32.0f), W_SHOP_START, 0, 0);
    } break;
    case SCREEN_SETTINGS: {
        static const i32 ids[4] = { W_SET_SFX, W_SET_MUSIC, W_SET_TEXT, W_SET_SHAKE };
        for (i32 i = 0; i < 4; i++)
            if (row_adjust_flags(s, ids[i], &flags)) bmf_ui_add(L, bmf_rect_make(90.0f, 70.0f + 46.0f * (f32)i, 460.0f, 36.0f), ids[i], 0, flags);
        bmf_ui_add(L, bmf_rect_make(90.0f, 300.0f, 200.0f, 34.0f), W_SET_RESET, 0, s->settings_return != SCREEN_TITLE ? BMF_UI_WIDGET_DISABLED : 0);
        bmf_ui_add(L, bmf_rect_make(350.0f, 300.0f, 200.0f, 34.0f), W_SET_BACK, 0, 0);
    } break;
    case SCREEN_CONTROLS: {
        static const i32 ids[4] = { W_CTL_MODE, W_CTL_SENS, W_CTL_STICK, W_CTL_INVERT };
        L->column = 2;   // turning: a value at its limit lets left reach the keys
        for (i32 i = 0; i < 4; i++)
            if (row_adjust_flags(s, ids[i], &flags)) bmf_ui_add(L, bmf_rect_make(316.0f, 70.0f + 46.0f * (f32)i, 300.0f, 36.0f), ids[i], 0, flags);
        L->column = 1;   // keys
        for (i32 i = 0; i < BIND_COUNT; i++) bmf_ui_add(L, bmf_rect_make(24.0f, 70.0f + 36.0f * (f32)i, 276.0f, 30.0f), W_CTL_BIND, i, 0);
        bmf_ui_add(L, bmf_rect_make(24.0f, 256.0f, 276.0f, 30.0f), W_CTL_RESET, 0, 0);
        L->column = 2;
        bmf_ui_add(L, bmf_rect_make(456.0f, 312.0f, 160.0f, 32.0f), W_CTL_BACK, 0, 0);
    } break;
    case SCREEN_RESULTS: {
        bmf_ui_add(L, bmf_rect_make(170.0f, 310.0f, 140.0f, 34.0f), W_RES_RETRY, 0, 0);
        bmf_ui_add(L, bmf_rect_make(330.0f, 310.0f, 140.0f, 34.0f), W_RES_TITLE, 0, 0);
    } break;
    default: break;   // play: no focusable widgets (the pause button is handled by the play input)
    }
}

static void ui_refresh(game_state* s, bmf_ui_layout* L) {
    ui_build(s, (f32)s->ui.scroll, L);
    bmf_ui_fix_focus(&s->ui, L);
    ui_sync_selected(s);
}

// Scrolls the workshop list to row `u` (the screen must be the workshop).
static void shop_scroll_to(game_state* s, i32 u) {
    bmf_ui_widget widgets[UI_MAX_WIDGETS];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, widgets, UI_MAX_WIDGETS);
    ui_build(s, (f32)s->ui.scroll, &L);
    bmf_ui_scroll_to(&s->ui, &L, u);
}

// ---------------------------------------------------------------- adjustable rows (sliders and option chips)
enum { ROW_SLIDER = 0, ROW_OPTIONS = 1 };

typedef struct row_info {
    i32 kind, min, max;
    const char* label;
    const char* const* options;
} row_info;

static const char* const TEXT_OPTIONS[3] = { "Small", "Normal", "Large" };
static const char* const OFF_ON_OPTIONS[2] = { "Off", "On" };
static const char* const MODE_OPTIONS[2] = { "Look", "Steer" };

static b32 row_info_of(i32 id, row_info* out) {
    row_info none = { 0 };
    *out = none;
    switch (id) {
    case W_SET_SFX: out->kind = ROW_SLIDER; out->min = 0; out->max = VOLUME_STEPS; out->label = "Effects volume"; return 1;
    case W_SET_MUSIC: out->kind = ROW_SLIDER; out->min = 0; out->max = VOLUME_STEPS; out->label = "Music volume"; return 1;
    case W_SET_TEXT: out->kind = ROW_OPTIONS; out->min = 0; out->max = 2; out->label = "Text size"; out->options = TEXT_OPTIONS; return 1;
    case W_SET_SHAKE: out->kind = ROW_OPTIONS; out->min = 0; out->max = 1; out->label = "Screen shake"; out->options = OFF_ON_OPTIONS; return 1;
    case W_CTL_MODE: out->kind = ROW_OPTIONS; out->min = 0; out->max = 1; out->label = "Mouse mode"; out->options = MODE_OPTIONS; return 1;
    case W_CTL_SENS: out->kind = ROW_SLIDER; out->min = SENS_MIN; out->max = SENS_MAX; out->label = "Mouse speed"; return 1;
    case W_CTL_STICK: out->kind = ROW_SLIDER; out->min = SENS_MIN; out->max = SENS_MAX; out->label = "Stick speed"; return 1;
    case W_CTL_INVERT: out->kind = ROW_OPTIONS; out->min = 0; out->max = 1; out->label = "Invert turn"; out->options = OFF_ON_OPTIONS; return 1;
    default: return 0;
    }
}

static i32 row_get(const game_state* s, i32 id) {
    const profile_state* p = &s->profile;
    switch (id) {
    case W_SET_SFX: return p->sfx_volume;
    case W_SET_MUSIC: return p->music_volume;
    case W_SET_TEXT: return p->text_size;
    case W_SET_SHAKE: return p->shake;
    case W_CTL_MODE: return p->mouse_mode;
    case W_CTL_SENS: return p->mouse_sens;
    case W_CTL_STICK: return p->stick_sens;
    case W_CTL_INVERT: return p->invert;
    default: return 0;
    }
}

static void row_set(bmf_ctx* cx, game_state* s, i32 id, i32 value) {
    row_info ri;
    if (!row_info_of(id, &ri)) return;
    value = bmf_clamp_i32(value, ri.min, ri.max);
    if (value == row_get(s, id)) {
        sfx(cx, SND_DENIED, 0.3f, 1.4f);
        return;
    }
    profile_state* p = &s->profile;
    switch (id) {
    case W_SET_SFX: p->sfx_volume = value; bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(value)); break;
    case W_SET_MUSIC: p->music_volume = value; bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(value)); break;
    case W_SET_TEXT: p->text_size = value; s->ui.scroll = bmf_clamp_i32(s->ui.scroll, 0, shop_max_scroll(s)); break;
    case W_SET_SHAKE: p->shake = value; break;
    case W_CTL_MODE: p->mouse_mode = value; s->look.mouse_valid = 0; break;
    case W_CTL_SENS: p->mouse_sens = value; break;
    case W_CTL_STICK: p->stick_sens = value; break;
    case W_CTL_INVERT: p->invert = value; break;
    default: break;
    }
    if (id == W_SET_MUSIC) bmf_sfx_play_ex(cx, SND_NOTE, 0.5f, 0.0f, 1.0f, BMF_SFX_BUS_MUSIC);
    else sfx(cx, SND_MOVE, 0.8f, 0.8f + 0.06f * (f32)value);
}

// An adjustable row's widget flags: ADJUST, and AT_MIN / AT_MAX at the ends of its range (so a fresh
// left or right there moves to the other column instead). 0 for any other id.
static b32 row_adjust_flags(const game_state* s, i32 id, u32* flags) {
    row_info ri;
    *flags = 0;
    if (!row_info_of(id, &ri)) return 0;
    i32 value = row_get(s, id);
    *flags = BMF_UI_WIDGET_ADJUST | (value <= ri.min ? (u32)BMF_UI_WIDGET_AT_MIN : 0u) | (value >= ri.max ? (u32)BMF_UI_WIDGET_AT_MAX : 0u);
    return 1;
}

// The value area of an adjustable row: [x0, x1] (as drawn); a slider's track ends 34 units early.
static f32 row_x0(bmf_rect r) { return r.x + (r.w > 400.0f ? 190.0f : 116.0f); }
static f32 row_x1(bmf_rect r) { return r.x + r.w - 12.0f; }

// Sets a row from a pointer x.
static void row_pointer(bmf_ctx* cx, game_state* s, const bmf_ui_widget* w, f32 x) {
    row_info ri;
    if (!row_info_of(w->id, &ri)) return;
    f32 x0 = row_x0(w->rect), x1 = row_x1(w->rect);
    i32 value = ri.kind == ROW_SLIDER ? bmf_ui_slider_value(x, x0, x1 - 34.0f, ri.min, ri.max) : bmf_ui_option_value(x, x0, x1, ri.min, ri.max);
    if (value != row_get(s, w->id)) row_set(cx, s, w->id, value);
}

// ---------------------------------------------------------------- UI actions
// Over the screen the focus is saved; over another overlay (a confirmation over the pause menu) only
// moved, so closing returns to the screen's focus.
static void overlay_open(game_state* s, i32 overlay, i32 focus_id) {
    if (s->overlay == OVERLAY_NONE) {
        bmf_ui_overlay_open(&s->ui, focus_id, 0);
    } else {
        bmf_ui_cancel_press(&s->ui);
        ui_set_focus(s, focus_id, 0);
    }
    s->overlay = overlay;
}

static void overlay_open_confirm(game_state* s, i32 kind) {
    s->confirm_return_overlay = s->overlay;
    overlay_open(s, OVERLAY_CONFIRM, W_CONFIRM_NO);   // questions default to No
    s->confirm_kind = kind;
}

static void overlay_close(game_state* s) {
    s->overlay = OVERLAY_NONE;
    s->confirm_kind = CONFIRM_NONE;
    bmf_ui_overlay_close(&s->ui);
    ui_sync_selected(s);
}

static void overlay_close_confirm(game_state* s) {
    if (s->confirm_return_overlay == OVERLAY_PAUSE) {
        s->overlay = OVERLAY_PAUSE;
        s->confirm_kind = CONFIRM_NONE;
        ui_set_focus(s, W_PAUSE_ABANDON, 0);
        return;
    }
    overlay_close(s);
}

static void pause_open(bmf_ctx* cx, game_state* s) {
    overlay_open(s, OVERLAY_PAUSE, W_PAUSE_RESUME);
    sfx(cx, SND_CONFIRM, 0.6f, 0.8f);
}

static void pause_close(bmf_ctx* cx, game_state* s) {
    overlay_close(s);
    s->run.fire_armed = 0;
    sfx(cx, SND_BACK, 0.6f, 1.0f);
}

static void options_open(bmf_ctx* cx, game_state* s, i32 screen) {
    s->settings_return = s->screen;
    game_go(s, screen, screen == SCREEN_SETTINGS ? W_SET_SFX : W_CTL_BIND, 0);
    sfx(cx, SND_CONFIRM, 0.7f, 1.0f);
}

static void options_leave(bmf_ctx* cx, game_state* s) {
    i32 from = s->screen;
    game_save(cx, s);
    if (s->settings_return == SCREEN_TITLE) {
        game_go(s, SCREEN_TITLE, from == SCREEN_SETTINGS ? W_TITLE_SETTINGS : W_TITLE_CONTROLS, 0);
    } else {
        game_go(s, s->settings_return, W_NONE, 0);
        s->overlay = OVERLAY_PAUSE;
        s->ui.saved_focus_id = s->settings_return == SCREEN_WORKSHOP ? W_SHOP_ROW : W_NONE;
        s->ui.saved_focus_arg = s->shop_selected;
        ui_set_focus(s, from == SCREEN_SETTINGS ? W_PAUSE_SETTINGS : W_PAUSE_CONTROLS, 0);
    }
    sfx(cx, SND_BACK, 0.7f, 1.0f);
}

static void confirm_yes(bmf_ctx* cx, game_state* s) {
    i32 kind = s->confirm_kind;
    s->confirm_kind = CONFIRM_NONE;
    s->overlay = OVERLAY_NONE;
    if (kind == CONFIRM_ABANDON) {
        run_end(cx, s, 0);
    } else if (kind == CONFIRM_RESET_RECORDS) {
        profile_state* p = &s->profile;
        p->best_wave = 0;
        p->best_score = 0;
        p->runs = 0;
        p->wins = 0;
        p->total_kills = 0;
        game_save(cx, s);
        toast(s, cx, TOAST_RECORDS_RESET);
        ui_set_focus(s, W_SET_RESET, 0);
        sfx(cx, SND_BACK, 0.8f, 0.8f);
    } else if (kind == CONFIRM_RESET_BINDINGS) {
        for (i32 i = 0; i < BIND_COUNT; i++) s->profile.bindings[i] = 0;
        bindings_apply(&s->profile);
        toast(s, cx, TOAST_BINDINGS_RESET);
        ui_set_focus(s, W_CTL_RESET, 0);
        sfx(cx, SND_BACK, 0.8f, 0.8f);
    } else if (kind == CONFIRM_START_UNSPENT) {
        shop_start_wave(cx, s);
    }
}

// Activates widget `w`. `from_pointer`: a click or tap at `pos`; `instant`: a mouse click or a tap on
// the widget that already had the focus (a first tap on a list row only focuses it).
static void ui_activate(bmf_ctx* cx, game_state* s, const bmf_ui_widget* w, b32 from_pointer, bmf_v2 pos, b32 instant) {
    if (w->flags & BMF_UI_WIDGET_DISABLED) {
        sfx(cx, SND_DENIED, 0.6f, 1.0f);
        return;
    }
    s->actions++;
    switch (w->id) {
    case W_TITLE_START: run_start(cx, s); break;
    case W_TITLE_SETTINGS: options_open(cx, s, SCREEN_SETTINGS); break;
    case W_TITLE_CONTROLS: options_open(cx, s, SCREEN_CONTROLS); break;
    case W_SHOP_ROW:
        if (from_pointer && !instant) {
            ui_set_focus(s, w->id, w->arg);
            sfx(cx, SND_MOVE, 0.5f, 1.0f);
        } else {
            ui_set_focus(s, w->id, w->arg);
            shop_buy(cx, s, w->arg);
        }
        break;
    case W_SHOP_BUY: shop_buy(cx, s, s->shop_selected); break;
    case W_SHOP_MENU: pause_open(cx, s); break;
    case W_SHOP_START:
        if (any_affordable(&s->run)) {
            overlay_open_confirm(s, CONFIRM_START_UNSPENT);
            sfx(cx, SND_MOVE, 0.7f, 1.0f);
        } else {
            shop_start_wave(cx, s);
        }
        break;
    case W_SET_SFX: case W_SET_MUSIC: case W_SET_TEXT: case W_SET_SHAKE:
    case W_CTL_MODE: case W_CTL_SENS: case W_CTL_STICK: case W_CTL_INVERT: {
        ui_set_focus(s, w->id, w->arg);
        row_info ri;
        row_info_of(w->id, &ri);
        if (from_pointer) row_pointer(cx, s, w, pos.x);
        else if (ri.kind == ROW_OPTIONS) row_set(cx, s, w->id, row_get(s, w->id) >= ri.max ? ri.min : row_get(s, w->id) + 1);
        else sfx(cx, SND_MOVE, 0.5f, 1.0f);
    } break;
    case W_SET_RESET: overlay_open_confirm(s, CONFIRM_RESET_RECORDS); sfx(cx, SND_MOVE, 0.7f, 1.0f); break;
    case W_SET_BACK: case W_CTL_BACK: options_leave(cx, s); break;
    case W_CTL_BIND:
        ui_set_focus(s, w->id, w->arg);
        s->capture_index = w->arg;
        overlay_open(s, OVERLAY_CAPTURE, W_CAPTURE_CANCEL);
        sfx(cx, SND_CONFIRM, 0.6f, 1.3f);
        break;
    case W_CTL_RESET: overlay_open_confirm(s, CONFIRM_RESET_BINDINGS); sfx(cx, SND_MOVE, 0.7f, 1.0f); break;
    case W_PAUSE_RESUME: pause_close(cx, s); break;
    case W_PAUSE_SETTINGS: options_open(cx, s, SCREEN_SETTINGS); break;
    case W_PAUSE_CONTROLS: options_open(cx, s, SCREEN_CONTROLS); break;
    case W_PAUSE_ABANDON: overlay_open_confirm(s, CONFIRM_ABANDON); sfx(cx, SND_MOVE, 0.7f, 1.0f); break;
    case W_CONFIRM_YES: confirm_yes(cx, s); break;
    case W_CONFIRM_NO: overlay_close_confirm(s); sfx(cx, SND_BACK, 0.6f, 1.0f); break;
    case W_CAPTURE_CANCEL: overlay_close(s); sfx(cx, SND_BACK, 0.6f, 1.0f); break;
    case W_RES_RETRY: run_start(cx, s); break;
    case W_RES_TITLE: game_go(s, SCREEN_TITLE, W_TITLE_START, 0); sfx(cx, SND_BACK, 0.7f, 1.0f); break;
    default: break;
    }
}

static void ui_back(bmf_ctx* cx, game_state* s) {
    if (s->overlay == OVERLAY_CONFIRM) {
        overlay_close_confirm(s);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        return;
    }
    if (s->overlay == OVERLAY_CAPTURE) {
        overlay_close(s);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        return;
    }
    if (s->overlay == OVERLAY_PAUSE) {
        pause_close(cx, s);
        return;
    }
    switch (s->screen) {
    case SCREEN_WORKSHOP: pause_open(cx, s); break;
    case SCREEN_SETTINGS: case SCREEN_CONTROLS: options_leave(cx, s); break;
    case SCREEN_RESULTS: game_go(s, SCREEN_TITLE, W_TITLE_START, 0); sfx(cx, SND_BACK, 0.7f, 1.0f); break;
    default: break;
    }
}

// ---------------------------------------------------------------- input handling
static const bmf_v2 CANVAS_SIZE = { 640.0f, 360.0f };

// The on-screen touch buttons, anchored to the bottom-right of the view (screen logical pixels).
static void touch_layout(bmf_v2 view, f32 scale, bmf_v2* fire, bmf_v2* pulse, f32* radius) {
    *radius = 34.0f * scale;
    *fire = bmf_v2_make(view.x - 58.0f * scale, view.y - 58.0f * scale);
    *pulse = bmf_v2_make(view.x - 136.0f * scale, view.y - 40.0f * scale);
}

// Pointers: hover-to-focus, taps (activate), slider drags.
static void ui_pointer(bmf_ctx* cx, game_state* s, const bmf_input* in, bmf_ui_layout* L) {
    bmf_ui_canvas canvas = bmf_ui_canvas_fit(CANVAS_SIZE, bmf_v2_make((f32)in->view_width, (f32)in->view_height));
    bmf_ui_pointer_event event = bmf_ui_pointer(&s->ui, L, in, canvas);
    if (event.kind == BMF_UI_POINTER_HOVER) sfx(cx, SND_MOVE, 0.25f, 1.2f);
    row_info ri;
    if (event.kind == BMF_UI_POINTER_DRAG && row_info_of(s->ui.press_id, &ri) && ri.kind == ROW_SLIDER) {
        i32 index = bmf_ui_find(L, s->ui.press_id, 0);
        if (index >= 0) row_pointer(cx, s, &L->widgets[index], event.position.x);
    }
    if (event.kind == BMF_UI_POINTER_TAP) {
        bmf_ui_widget w = L->widgets[event.index];
        ui_activate(cx, s, &w, 1, event.position, event.instant);
    }
    if (event.kind == BMF_UI_POINTER_TAP || event.kind == BMF_UI_POINTER_DRAG_END || event.kind == BMF_UI_POINTER_RELEASE) ui_refresh(s, L);
}

// Arrows, d-pad and stick: move the focus, or step a setting.
static void ui_navigate(bmf_ctx* cx, game_state* s, bmf_ui_layout* L, bmf_ui_direction dir) {
    bmf_ui_nav nav = bmf_ui_navigate(&s->ui, L, dir);
    if (nav.kind == BMF_UI_NAV_ADJUST) {
        i32 id = L->widgets[nav.index].id;
        row_set(cx, s, id, row_get(s, id) + nav.step);
    } else if (nav.kind == BMF_UI_NAV_MOVED) {
        sfx(cx, SND_MOVE, 0.4f, 1.0f);
    }
}

// Menus, the workshop and the overlays.
static void menu_tick(bmf_ctx* cx, game_state* s, const bmf_input* in) {
    bmf_ui_widget widgets[UI_MAX_WIDGETS];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, widgets, UI_MAX_WIDGETS);
    if (s->overlay == OVERLAY_CAPTURE) {
        // Key capture: the key (or mouse button) pressed on this tick becomes the binding.
        u16 pressed = bmf_input_pressed_binding(in);
        if (bindable(pressed)) {
            bindings_set(cx, s, s->capture_index, pressed);
            overlay_close(s);
            s->actions++;
            return;
        }
    }
    ui_refresh(s, &L);
    ui_pointer(cx, s, in, &L);
    ui_refresh(s, &L);
    bmf_ui_direction dir = bmf_ui_nav_read(&s->ui, in, &NAV_ACTIONS, cx->tick_rate);
    if (dir != BMF_UI_DIRECTION_NONE && !s->ui.press_active) {
        ui_navigate(cx, s, &L, dir);
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_CONFIRM)) {
        i32 index = bmf_ui_find(&L, s->ui.focus_id, s->ui.focus_arg);
        if (index >= 0) {
            bmf_ui_widget w = L.widgets[index];
            ui_activate(cx, s, &w, 0, bmf_v2_make(0.0f, 0.0f), 1);
        }
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_BACK)) {
        ui_back(cx, s);
        ui_refresh(s, &L);
    } else if (bmf_input_pressed(in, BTN_MENU) && s->overlay == OVERLAY_PAUSE) {
        pause_close(cx, s);
        ui_refresh(s, &L);
    } else if (bmf_input_pressed(in, BTN_MENU) && s->overlay == OVERLAY_NONE && s->screen == SCREEN_WORKSHOP) {
        pause_open(cx, s);
        ui_refresh(s, &L);
    }
    if (s->screen == SCREEN_WORKSHOP && s->overlay == OVERLAY_NONE) {
        if (bmf_input_pressed(in, BTN_PAGE_UP) || bmf_input_pressed(in, BTN_PAGE_DOWN)) {
            bmf_ui_scroll_page(&s->ui, &L, s->shop_selected, bmf_input_pressed(in, BTN_PAGE_DOWN) ? 1 : -1);
            ui_sync_selected(s);
            sfx(cx, SND_MOVE, 0.4f, 0.9f);
        }
        if (bmf_input_pressed(in, BTN_WHEEL_UP) || bmf_input_pressed(in, BTN_WHEEL_DOWN))
            bmf_ui_scroll_wheel(&s->ui, &L, bmf_input_pressed(in, BTN_WHEEL_DOWN) ? 1 : -1);
    }
}

// Turning and weapons during play.
static void play_tick(bmf_ctx* cx, game_state* s, const bmf_input* in) {
    run_state* r = &s->run;
    look_state* lk = &s->look;
    const profile_state* pr = &s->profile;
    f32 dt = cx->dt;
    bmf_v2 view = bmf_v2_make((f32)in->view_width, (f32)in->view_height);
    bmf_ui_canvas canvas = bmf_ui_canvas_fit(CANVAS_SIZE, view);
    f32 scale = canvas.scale;

    // Pause when the window loses the focus, or when a held capture ends (Escape in a browser).
    b32 captured = bmf_mouse_captured(in);
    b32 capture_lost = lk->captured && !captured;
    lk->captured = captured;
    if (bmf_input_pressed(in, BTN_BACK) || bmf_input_pressed(in, BTN_MENU) || !bmf_input_focused(in) || capture_lost) {
        pause_open(cx, s);
        return;
    }
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++) {
        const bmf_pointer* p = &in->pointer[i];
        if (p->id == 0 || !p->pressed) continue;
        if (bmf_rect_contains(pause_button_rect(), bmf_ui_canvas_point(canvas, p->screen))) {
            pause_open(cx, s);
            return;
        }
    }

    // On-screen buttons (touch only: they are claimed while the last input was a touch).
    bmf_touch_owners_update(&s->touch_owners, in);
    bmf_v2 fire_center, pulse_center;
    f32 radius;
    touch_layout(view, scale, &fire_center, &pulse_center, &radius);
    if (s->touch_mode) {
        (void)bmf_touch_claim(&s->touch_owners, in, TOUCH_FIRE, fire_center, radius);
        (void)bmf_touch_claim(&s->touch_owners, in, TOUCH_PULSE, pulse_center, radius);
    }
    bmf_touch_button_state touch_fire = bmf_touch_button_owned(&s->touch_owners, in, TOUCH_FIRE);
    bmf_touch_button_state touch_pulse = bmf_touch_button_owned(&s->touch_owners, in, TOUCH_PULSE);
    s->touch_fire_down = touch_fire.down;
    s->touch_pulse_down = touch_pulse.down;

    f32 invert = pr->invert ? -1.0f : 1.0f;
    f32 mouse_sens = (f32)pr->mouse_sens;
    f32 turn = 0.0f;   // radians this tick, + = counter-clockwise (left)

    // Keys and sticks: a rate.
    f32 key_rate = TURN_RATE * (0.5f + 0.1f * (f32)pr->stick_sens) * (r->levels[UP_GYRO] > 0 ? 1.4f : 1.0f);
    i32 key_dir = (bmf_input_down(in, BTN_TURN_LEFT) ? 1 : 0) - (bmf_input_down(in, BTN_TURN_RIGHT) ? 1 : 0);
    if (key_dir != 0) {
        f32 t = (f32)key_dir * key_rate * dt;
        turn += t;
        lk->keys += bmf_fabsf(t);
    }
    f32 stick_x = bmf_fabsf(in->axis[AXIS_LOOK].x) >= bmf_fabsf(in->axis[AXIS_NAV].x) ? in->axis[AXIS_LOOK].x : in->axis[AXIS_NAV].x;
    if (bmf_fabsf(stick_x) > 0.12f) {
        f32 shaped = (bmf_fabsf(stick_x) - 0.12f) / 0.88f;
        shaped = shaped * shaped * (stick_x > 0.0f ? 1.0f : -1.0f);   // finer near the center
        f32 t = -shaped * key_rate * 1.25f * dt;
        turn += t;
        lk->stick += bmf_fabsf(t);
    }

    // The mouse (slot 0, id 1, while over the view).
    const bmf_pointer* m = &in->pointer[0];
    b32 hover = m->id == 1 && (m->flags & BMF_POINTER_FLAG_HOVER) != 0;
    if (pr->mouse_mode == MODE_LOOK && !captured && hover && m->pressed && !s->touch_mode) {
        bmf_mouse_capture(1);   // a click on the field takes the mouse (it does not shoot)
        r->fire_armed = 0;
    }
    if (pr->mouse_mode == MODE_LOOK && captured) {
        // Captured: the mouse's own motion, unbounded by the screen (counts are about pixels).
        f32 t = -bmf_mouse_delta(in).x * MOUSE_RAD_PER_PX * mouse_sens * invert;
        turn += t;
        lk->mouse += bmf_fabsf(t);
        lk->capture += bmf_fabsf(t);
        lk->mouse_valid = 0;
        lk->edge_side = 0;
        lk->steer_active = 0;
    } else if (pr->mouse_mode == MODE_LOOK) {
        if (hover) {
            if (lk->mouse_valid && (m->flags & BMF_POINTER_FLAG_MOVED)) {
                f32 t = -(m->screen.x - lk->mouse_prev.x) * MOUSE_RAD_PER_PX * mouse_sens * invert;
                turn += t;
                lk->mouse += bmf_fabsf(t);
            }
            lk->mouse_prev = m->screen;
            lk->mouse_valid = 1;
            // The edge band: the cursor cannot move further, so resting there keeps turning.
            f32 band = bmf_fmaxf(8.0f, view.x * EDGE_BAND);
            i32 side = 0;
            f32 depth = 0.0f;
            if (m->screen.x >= view.x - band) {
                side = 1;
                depth = bmf_saturatef((m->screen.x - (view.x - band)) / band);
            } else if (m->screen.x <= band) {
                side = -1;
                depth = bmf_saturatef((band - m->screen.x) / band);
            }
            if (side != 0) {
                f32 t = -(f32)side * EDGE_RATE * mouse_sens * (0.35f + 0.65f * depth) * dt * invert;
                turn += t;
                lk->edge += bmf_fabsf(t);
            }
            lk->edge_side = side;
            lk->edge_grace = EDGE_GRACE;
        } else {
            lk->mouse_valid = 0;
            // The cursor left the view through an edge band: keep pushing for a moment.
            if (lk->edge_side != 0 && lk->edge_grace > 0.0f) {
                f32 t = -(f32)lk->edge_side * EDGE_RATE * mouse_sens * dt * invert;
                turn += t;
                lk->edge += bmf_fabsf(t);
                lk->edge_grace -= dt;
                if (lk->edge_grace <= 0.0f) lk->edge_side = 0;
            }
        }
    } else {
        lk->mouse_valid = 0;
        lk->edge_side = 0;
        lk->steer_active = hover && view.x > 0.0f;
        if (lk->steer_active) {
            f32 off = bmf_clampf((m->screen.x - view.x * 0.5f) / (view.x * 0.4f), -1.0f, 1.0f);
            lk->steer_offset = off;
            f32 mag = bmf_fmaxf(0.0f, (bmf_fabsf(off) - 0.06f) / 0.94f);
            if (mag > 0.0f) {
                f32 t = -(off > 0.0f ? 1.0f : -1.0f) * mag * STEER_RATE * mouse_sens * dt * invert;
                turn += t;
                lk->steer += bmf_fabsf(t);
            }
        }
    }

    // Touch drags (contacts nobody owns) turn by their horizontal motion, in canvas units.
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++) {
        const bmf_pointer* p = &in->pointer[i];
        b32 dragging = p->id >= 2 && p->down && s->touch_owners.control[i] == 0;
        if (!dragging) {
            lk->touch_id[i] = 0;
            continue;
        }
        if (lk->touch_id[i] == p->id) {
            f32 t = -(p->screen.x - lk->touch_prev_x[i]) / scale * MOUSE_RAD_PER_PX * mouse_sens * invert;
            turn += t;
            lk->touch += bmf_fabsf(t);
        }
        lk->touch_id[i] = p->id;
        lk->touch_prev_x[i] = p->screen.x;
    }

    // The heading stays in [-pi, pi]; prev_heading moves with it so draw interpolates across the wrap.
    lk->heading += turn;
    lk->total += bmf_fabsf(turn);
    if (lk->heading > BMF_PI) {
        lk->heading -= BMF_TAU;
        lk->prev_heading -= BMF_TAU;
        lk->revolutions++;
    } else if (lk->heading < -BMF_PI) {
        lk->heading += BMF_TAU;
        lk->prev_heading += BMF_TAU;
        lk->revolutions--;
    }
    lk->total_degrees = degrees_of(lk->total);
    lk->mouse_degrees = degrees_of(lk->mouse);
    lk->capture_degrees = degrees_of(lk->capture);
    lk->edge_degrees = degrees_of(lk->edge);
    lk->steer_degrees = degrees_of(lk->steer);
    lk->keys_degrees = degrees_of(lk->keys);
    lk->stick_degrees = degrees_of(lk->stick);
    lk->touch_degrees = degrees_of(lk->touch);

    // Weapons: firing needs the fire input to have been up once since play started or resumed.
    b32 fire = bmf_input_down(in, BTN_FIRE) || touch_fire.down;
    if (!fire) r->fire_armed = 1;
    if (!r->fire_armed) fire = 0;
    b32 pulse = bmf_input_pressed(in, BTN_PULSE) || touch_pulse.pressed;
    sim_step(cx, s, fire, pulse);
}

// ---------------------------------------------------------------- init and tick
static void game_bind_sounds(bmf_ctx* cx) {
    bmf_sfx_desc move = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    move.sustain = 0.01f;
    move.release = 0.04f;
    move.gain = 0.35f;
    bmf_sfx_bind(cx, SND_MOVE, &move);

    bmf_sfx_desc confirm = bmf_sfx_preset(BMF_SFX_PRESET_COIN);
    confirm.gain = 0.4f;
    bmf_sfx_bind(cx, SND_CONFIRM, &confirm);

    bmf_sfx_desc back = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    back.frequency *= 0.6f;
    back.slide = -2.0f;
    back.gain = 0.35f;
    bmf_sfx_bind(cx, SND_BACK, &back);

    bmf_sfx_desc denied = { 0 };
    denied.wave = BMF_SFX_WAVE_SQUARE;
    denied.gain = 0.3f;
    denied.attack = 0.005f;
    denied.sustain = 0.08f;
    denied.release = 0.06f;
    denied.sustain_level = 1.0f;
    denied.frequency = 110.0f;
    denied.lowpass = 1200.0f;
    bmf_sfx_bind(cx, SND_DENIED, &denied);

    bmf_sfx_desc fire = bmf_sfx_preset(BMF_SFX_PRESET_LASER);
    fire.gain = 0.35f;
    fire.release *= 0.6f;
    fire.lowpass = 5000.0f;
    bmf_sfx_bind(cx, SND_FIRE, &fire);

    bmf_sfx_desc hit = bmf_sfx_preset(BMF_SFX_PRESET_HIT);
    hit.gain = 0.4f;
    hit.frequency *= 1.6f;
    bmf_sfx_bind(cx, SND_HIT, &hit);

    bmf_sfx_desc kill = bmf_sfx_preset(BMF_SFX_PRESET_EXPLOSION);
    kill.gain = 0.45f;
    kill.sustain *= 0.4f;
    kill.release *= 0.5f;
    kill.highpass = 300.0f;
    bmf_sfx_bind(cx, SND_KILL, &kill);

    bmf_sfx_desc big = bmf_sfx_preset(BMF_SFX_PRESET_EXPLOSION);
    big.gain = 0.6f;
    big.release_curve = 6.0f;
    bmf_sfx_bind(cx, SND_BIG_KILL, &big);

    bmf_sfx_desc breach = { 0 };
    breach.wave = BMF_SFX_WAVE_SAW;
    breach.gain = 0.5f;
    breach.attack = 0.005f;
    breach.sustain_level = 1.0f;
    breach.sustain = 0.12f;
    breach.release = 0.3f;
    breach.release_curve = 4.0f;
    breach.frequency = 140.0f;
    breach.slide = -2.5f;
    breach.lowpass = 1600.0f;
    breach.lowpass_resonance = 0.5f;
    bmf_sfx_bind(cx, SND_BREACH, &breach);

    bmf_sfx_desc pulse = { 0 };
    pulse.wave = BMF_SFX_WAVE_NOISE;
    pulse.gain = 0.55f;
    pulse.attack = 0.01f;
    pulse.sustain_level = 1.0f;
    pulse.sustain = 0.1f;
    pulse.release = 0.45f;
    pulse.release_curve = 5.0f;
    pulse.frequency = 3000.0f;
    pulse.bandpass = 500.0f;
    pulse.bandpass_sweep = 2.5f;
    pulse.bandpass_q = 3.0f;
    pulse.seed = 7;
    bmf_sfx_bind(cx, SND_PULSE, &pulse);

    bmf_sfx_desc buy = bmf_sfx_preset(BMF_SFX_PRESET_POWER_UP);
    buy.gain = 0.4f;
    bmf_sfx_bind(cx, SND_BUY, &buy);

    bmf_sfx_desc wave = { 0 };
    wave.wave = BMF_SFX_WAVE_TRIANGLE;
    wave.gain = 0.5f;
    wave.attack = 0.02f;
    wave.sustain_level = 1.0f;
    wave.sustain = 0.25f;
    wave.release = 0.4f;
    wave.frequency = 220.0f;
    wave.jump = 7.0f;
    wave.jump_time = 0.15f;
    wave.vibrato_depth = 0.2f;
    wave.vibrato_rate = 6.0f;
    bmf_sfx_bind(cx, SND_WAVE, &wave);

    bmf_sfx_desc clear = bmf_sfx_preset(BMF_SFX_PRESET_POWER_UP);
    clear.gain = 0.45f;
    clear.frequency *= 1.25f;
    bmf_sfx_bind(cx, SND_CLEAR, &clear);

    bmf_sfx_desc win = bmf_sfx_preset(BMF_SFX_PRESET_POWER_UP);
    win.gain = 0.5f;
    win.sustain += 0.3f;
    win.repeat = 0.12f;
    bmf_sfx_bind(cx, SND_WIN, &win);

    bmf_sfx_desc lose = { 0 };
    lose.wave = BMF_SFX_WAVE_TRIANGLE;
    lose.gain = 0.5f;
    lose.attack = 0.01f;
    lose.sustain_level = 1.0f;
    lose.sustain = 0.4f;
    lose.release = 0.5f;
    lose.frequency = 330.0f;
    lose.slide = -1.2f;
    bmf_sfx_bind(cx, SND_LOSE, &lose);

    bmf_sfx_desc bass = { 0 };
    bass.wave = BMF_SFX_WAVE_SQUARE;
    bass.gain = 0.3f;
    bass.attack = 0.005f;
    bass.decay = 0.1f;
    bass.sustain_level = 0.4f;
    bass.sustain = 0.05f;
    bass.release = 0.15f;
    bass.decay_curve = 4.0f;
    bass.frequency = 55.0f;
    bass.duty = 0.3f;
    bass.lowpass = 600.0f;
    bmf_sfx_bind(cx, SND_BASS, &bass);

    bmf_sfx_desc note = { 0 };
    note.wave = BMF_SFX_WAVE_TRIANGLE;
    note.gain = 0.3f;
    note.attack = 0.02f;
    note.decay = 0.15f;
    note.sustain_level = 0.4f;
    note.sustain = 0.05f;
    note.release = 0.35f;
    note.release_curve = 3.0f;
    note.frequency = 440.0f;
    note.vibrato_depth = 0.08f;
    note.vibrato_rate = 5.0f;
    note.lowpass = 2400.0f;
    bmf_sfx_bind(cx, SND_NOTE, &note);

    bmf_sfx_desc edge = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    edge.gain = 0.2f;
    edge.frequency *= 0.5f;
    bmf_sfx_bind(cx, SND_EDGE, &edge);
}

// Sprites, generated once in init.
static void game_make_textures(bmf_ctx* cx) {
    bmf_tex_image glow = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_gradient_desc glow_gradient = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32.0f, 32.0f }, .to = { 32.0f, 1.0f },
                                            .from_color = 0xFFFFFFFFu, .to_color = 0xFFFFFF00u, .falloff = 1.6f };
    bmf_tex_gen_gradient(&glow, &glow_gradient);
    bmf_tex_gen_atlas_add(TEX_GLOW, &glow);

    // Mote: a lit sphere.
    bmf_tex_image mote = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_gradient_stop mote_stops[3] = { { 0.0f, 0xE8FFFFFFu }, { 0.45f, 0x5CE1E6FFu }, { 1.0f, 0x0E4D5CFFu } };
    bmf_tex_gradient_desc mote_gradient = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 24.0f, 22.0f }, .to = { 24.0f, 64.0f },
                                            .stops = mote_stops, .stop_count = 3 };
    bmf_tex_gen_gradient(&mote, &mote_gradient);
    bmf_tex_shape_desc mote_clip = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32.0f, 32.0f }, .radius = 30.0f };
    bmf_tex_gen_clip(&mote, &mote_clip);
    bmf_tex_gen_atlas_add(TEX_MOTE, &mote);

    // Dart: a three-point star.
    bmf_tex_image dart = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_shape_desc dart_shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 32.0f, 34.0f }, .radius = 30.0f, .inner_radius = 11.0f,
                                      .points = 3, .fill = 0xFFC857FFu, .outline = 0x8A5A10FFu, .outline_width = 3.0f };
    bmf_tex_gen_shape(&dart, &dart_shape);
    bmf_tex_gen_atlas_add(TEX_DART, &dart);

    // Hulk: an armoured hexagon.
    bmf_tex_image hulk = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_shape_desc hulk_shape = { .kind = BMF_TEX_SHAPE_POLYGON, .center = { 32.0f, 32.0f }, .radius = 30.0f, .points = 6,
                                      .fill = 0x5B3C9AFFu, .outline = 0xD2B8FFFFu, .outline_width = 4.0f };
    bmf_tex_gen_shape(&hulk, &hulk_shape);
    bmf_tex_shape_desc hulk_core = { .kind = BMF_TEX_SHAPE_POLYGON, .center = { 32.0f, 32.0f }, .radius = 13.0f, .points = 6,
                                     .rotation = 0.5236f, .fill = 0xB388FFFFu };
    bmf_tex_gen_shape(&hulk, &hulk_core);
    bmf_tex_gen_atlas_add(TEX_HULK, &hulk);

    // Splitter: a four-point star with a core.
    bmf_tex_image split = bmf_tex_gen_image(cx->frame, 64, 64, 0);
    bmf_tex_shape_desc split_shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 32.0f, 32.0f }, .radius = 30.0f, .inner_radius = 14.0f,
                                       .points = 4, .fill = 0x3F9A4FFFu, .outline = 0xB9F5B9FFu, .outline_width = 3.0f };
    bmf_tex_gen_shape(&split, &split_shape);
    bmf_tex_shape_desc split_core = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32.0f, 32.0f }, .radius = 7.0f, .fill = 0xE8FFE8FFu };
    bmf_tex_gen_shape(&split, &split_core);
    bmf_tex_gen_atlas_add(TEX_SPLITTER, &split);

    // Maw: a toothed ring around a dark throat.
    bmf_tex_image maw = bmf_tex_gen_image(cx->frame, 128, 128, 0);
    bmf_tex_shape_desc maw_shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 64.0f, 64.0f }, .radius = 62.0f, .inner_radius = 48.0f,
                                     .points = 14, .fill = 0xC23A4CFFu, .outline = 0xFF9AA6FFu, .outline_width = 3.0f };
    bmf_tex_gen_shape(&maw, &maw_shape);
    bmf_tex_shape_desc throat = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 64.0f, 64.0f }, .radius = 34.0f, .fill = 0x12030AFFu,
                                  .outline = 0xFF5A6EFFu, .outline_width = 2.0f };
    bmf_tex_gen_shape(&maw, &throat);
    bmf_tex_gen_atlas_add(TEX_MAW, &maw);

    // The tower: an octagon with a glowing core.
    bmf_tex_image tower = bmf_tex_gen_image(cx->frame, 96, 96, 0);
    bmf_tex_shape_desc tower_base = { .kind = BMF_TEX_SHAPE_POLYGON, .center = { 48.0f, 48.0f }, .radius = 46.0f, .points = 8,
                                      .rotation = 0.3927f, .fill = 0x2E3A52FFu, .outline = 0x8FA8CCFFu, .outline_width = 3.0f };
    bmf_tex_gen_shape(&tower, &tower_base);
    bmf_tex_shape_desc tower_ring = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 48.0f, 48.0f }, .radius = 26.0f, .fill = 0x1A2236FFu,
                                      .outline = 0x5CE1E6FFu, .outline_width = 2.5f };
    bmf_tex_gen_shape(&tower, &tower_ring);
    bmf_tex_shape_desc tower_core = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 48.0f, 48.0f }, .radius = 10.0f, .fill = 0x9FF6F8FFu, .softness = 3.0f };
    bmf_tex_gen_shape(&tower, &tower_core);
    bmf_tex_gen_atlas_add(TEX_TOWER, &tower);

    // A tileable nebula for the field.
    bmf_tex_image nebula = bmf_tex_gen_image(cx->frame, 256, 256, 0x060A14FFu);
    bmf_tex_noise_desc clouds = { .kind = BMF_TEX_NOISE_GRADIENT, .seed = 31, .frequency = 3.0f, .octaves = 5, .tile = 1,
                                  .low = 0x05081200u, .high = 0x3A2C6AFFu };
    bmf_tex_gen_noise(&nebula, &clouds);
    bmf_tex_noise_desc haze = { .kind = BMF_TEX_NOISE_VALUE, .seed = 77, .frequency = 6.0f, .octaves = 3, .tile = 1,
                                .low = 0x00000000u, .high = 0x14506080u };
    bmf_tex_gen_noise(&nebula, &haze);
    bmf_tex_gen_atlas_add(TEX_NEBULA, &nebula);
}

static void game_init(bmf_ctx* cx, void* state, u64 seed) {
    game_state* s = (game_state*)state;
    s->base_seed = seed;
    profile_defaults(&s->profile);
    s->load_result = game_load(cx, s);
    bindings_apply(&s->profile);
    // Pointer positions in tick are mapped by hand from pointer.screen; the pointer camera is the
    // identity screen camera so pointer.world (used by the touch helpers) is in screen pixels too.
    bmf_camera screen = bmf_camera_screen_default();
    bmf_input_set_pointer_camera(&screen);
    game_bind_sounds(cx);
    game_make_textures(cx);
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(s->profile.sfx_volume));
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(s->profile.music_volume));
    game_go(s, SCREEN_TITLE, W_TITLE_START, 0);
}

// A minor-pentatonic line over a pulsing bass (ratios of 220 Hz); faster during a fight.
static const f32 MUSIC_PITCH[16] = { 1.0f, 1.19f, 1.5f, 1.78f, 1.5f, 1.19f, 1.33f, 1.0f, 0.89f, 1.0f, 1.19f, 1.33f, 1.5f, 1.33f, 1.19f, 0.89f };

static void game_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    game_state* s = (game_state*)state;
    run_state* r = &s->run;
    s->event_count = 0;
    s->look.prev_heading = s->look.heading;
    for (i32 i = 0; i < r->enemy_count; i++) r->enemy_prev[i] = r->enemy_pos[i];
    for (i32 i = 0; i < r->bolt_count; i++) r->bolt_prev[i] = r->bolt_pos[i];

    // Which kind of input came last: a touch shows the on-screen buttons, a mouse or key hides them.
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++)
        if (in->pointer[i].pressed && in->pointer[i].id >= 2) s->touch_mode = 1;
    if ((in->pointer[0].pressed && in->pointer[0].id == 1) || (in->pressed & ~((1ull << BTN_WHEEL_UP) | (1ull << BTN_WHEEL_DOWN))) != 0) s->touch_mode = 0;

    if (s->screen == SCREEN_PLAY && s->overlay == OVERLAY_NONE) {
        bmf_zone_begin(ZONE_SIM);
        play_tick(cx, s, in);
        bmf_zone_end(ZONE_SIM);
    } else {
        bmf_zone_begin(ZONE_UI);
        menu_tick(cx, s, in);
        bmf_zone_end(ZONE_UI);
    }
    if (s->toast_ticks > 0 && --s->toast_ticks == 0) s->toast = TOAST_NONE;

    // The mouse belongs to the field only during play: anywhere else it is let go (also a request
    // still waiting for the browser). Uncaptured look mode draws its own reticle at the cursor.
    b32 playing = s->screen == SCREEN_PLAY && s->overlay == OVERLAY_NONE;
    if (!playing) {
        bmf_mouse_capture(0);
        s->look.captured = 0;
    }
    bmf_mouse_show_cursor(!(playing && s->profile.mouse_mode == MODE_LOOK && !s->touch_mode));

    // Bus volumes from the settings (cheap; also right after a load or a replay seek), and music.
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(s->profile.sfx_volume));
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(s->profile.music_volume));
    b32 fight = s->screen == SCREEN_PLAY && s->overlay == OVERLAY_NONE;
    i32 beat = bmf_max_i32(1, fight ? cx->tick_rate / 4 : cx->tick_rate / 2);
    if (cx->tick % beat == 0) {
        i32 step = (i32)((cx->tick / beat) % 16);
        f32 low = fight && r->wave == WAVE_COUNT ? 0.84f : 1.0f;
        if (step % 4 == 0) bmf_sfx_play_ex(cx, SND_BASS, 0.6f, 0.0f, (step % 8 == 0 ? 1.0f : 0.75f) * low, BMF_SFX_BUS_MUSIC);
        if (fight || step % 2 == 0) bmf_sfx_play_ex(cx, SND_NOTE, 0.35f, step % 2 == 0 ? -0.3f : 0.3f, MUSIC_PITCH[step] * low * 0.5f, BMF_SFX_BUS_MUSIC);
    }
}

// ---------------------------------------------------------------- presentation update (deterministic)
static void particle_add(present_state* p, bmf_v2 pos, bmf_v2 vel, f32 life, f32 size, bmf_color color) {
    i32 i;
    if (p->particle_count < PARTICLE_MAX) i = p->particle_count++;
    else i = bmf_f32_to_i32(bmf_rng_f32(&p->rng) * (f32)PARTICLE_MAX) % PARTICLE_MAX;   // full: replace one
    p->particle_pos[i] = pos;
    p->particle_vel[i] = vel;
    p->particle_life[i] = life;
    p->particle_max[i] = life;
    p->particle_size[i] = size;
    p->particle_color[i] = color;
}

static void particle_burst(present_state* p, bmf_v2 at, i32 count, f32 speed, f32 life, f32 size, bmf_color color) {
    for (i32 k = 0; k < count; k++) {
        f32 a = bmf_rng_range_f32(&p->rng, 0.0f, BMF_TAU);
        f32 v = bmf_rng_range_f32(&p->rng, speed * 0.3f, speed);
        f32 l = bmf_rng_range_f32(&p->rng, life * 0.5f, life);
        f32 sa, ca;
        bmf_sincosf(a, &sa, &ca);
        particle_add(p, at, bmf_v2_make(ca * v, sa * v), l, size, color);
    }
}

static void game_present(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    (void)in;
    const game_state* s = (const game_state*)state;
    present_state* p = (present_state*)present;
    const run_state* r = &s->run;
    f32 dt = cx->dt;
    if (p->rng.inc == 0) bmf_rng_seed(&p->rng, 0x51A7E5u, 3);
    if (!p->initialized) {
        for (i32 i = 0; i < STAR_COUNT; i++) {
            u64 h = bmf_hash(&i, (i64)sizeof i, 0x57A2u);
            f32 a = (f32)(h & 0xFFFFu) / 65536.0f * BMF_TAU;
            f32 d = 2.0f + (f32)((h >> 16) & 0xFFFFu) / 65536.0f * 22.0f;
            f32 sa, ca;
            bmf_sincosf(a, &sa, &ca);
            p->star_pos[i] = bmf_v2_make(ca * d, sa * d);
            p->star_size[i] = 0.03f + (f32)((h >> 32) & 0xFFu) / 255.0f * 0.07f;
            p->star_rate[i] = 0.15f + 0.1f * (f32)((h >> 40) & 0x7u);
        }
    }
    p->time += dt;
    f32 slow = 1.0f - bmf_expf(-6.0f * dt);

    b32 changed = !p->initialized || s->screen != p->last_screen || s->overlay != p->last_overlay;
    if (changed) p->screen_age = 0.0f; else p->screen_age += dt;

    bmf_ui_widget widgets[UI_MAX_WIDGETS];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, widgets, UI_MAX_WIDGETS);
    p->scroll = bmf_ui_present_scroll(p->scroll, s->ui.scroll, changed, dt);
    ui_build(s, p->scroll, &L);
    i32 focus = bmf_ui_find(&L, s->ui.focus_id, s->ui.focus_arg);
    if (focus >= 0) {
        p->focus_rect = bmf_ui_present_rect(p->focus_rect, L.widgets[focus].rect, changed, dt);
    } else {
        p->focus_rect = bmf_rect_make(0.0f, 0.0f, 0.0f, 0.0f);
    }

    // Effects from this tick's events.
    for (i32 i = 0; i < s->event_count; i++) {
        bmf_v2 at = s->event_pos[i];
        switch (s->event_kind[i]) {
        case EV_FIRE: p->muzzle = s->event_value[i] ? 1.0f : 0.7f; break;
        case EV_HIT: particle_burst(p, at, 4, 5.0f, 0.25f, 0.18f, 0xFFF4D8FFu); break;
        case EV_KILL: {
            i32 kind = s->event_value[i];
            b32 big = kind == EK_HULK || kind == EK_MAW;
            particle_burst(p, at, big ? 40 : 18, big ? 8.0f : 6.0f, big ? 0.9f : 0.6f, big ? 0.4f : 0.28f, ENEMY_DEFS[kind].color);
            particle_burst(p, at, big ? 12 : 5, 3.0f, 0.35f, big ? 0.9f : 0.5f, 0xFFFFFFFFu);
            if (big && s->profile.shake) p->shake = bmf_fminf(1.0f, p->shake + 0.45f);
        } break;
        case EV_BREACH:
            particle_burst(p, at, 30, 7.0f, 0.7f, 0.35f, 0xFF5A6EFFu);
            p->hurt_flash = 1.0f;
            if (s->profile.shake) p->shake = bmf_fminf(1.0f, p->shake + 0.8f);
            break;
        case EV_PULSE:
            p->pulse_age = 0.0f;
            for (i32 k = 0; k < 36; k++) {
                f32 a = BMF_TAU * (f32)k / 36.0f;
                f32 sa, ca;
                bmf_sincosf(a, &sa, &ca);
                particle_add(p, bmf_v2_make(ca * 1.2f, sa * 1.2f), bmf_v2_make(ca * 9.0f, sa * 9.0f), 0.45f, 0.35f, 0x8FE9FFFFu);
            }
            if (s->profile.shake) p->shake = bmf_fminf(1.0f, p->shake + 0.3f);
            break;
        case EV_SCRAP:
            if (p->popup_count < POPUP_MAX) {
                i32 k = p->popup_count++;
                p->popup_pos[k] = at;
                p->popup_age[k] = 0.0f;
                p->popup_value[k] = s->event_value[i];
            }
            break;
        default: break;
        }
    }

    // Particles, popups, shake and flashes.
    i32 kept = 0;
    f32 drag = bmf_fmaxf(0.0f, 1.0f - 2.5f * dt);
    for (i32 i = 0; i < p->particle_count; i++) {
        f32 life = p->particle_life[i] - dt;
        if (life <= 0.0f) continue;
        p->particle_pos[kept] = bmf_v2_add_scaled(p->particle_pos[i], p->particle_vel[i], dt);
        p->particle_vel[kept] = bmf_v2_scale(p->particle_vel[i], drag);
        p->particle_life[kept] = life;
        p->particle_max[kept] = p->particle_max[i];
        p->particle_size[kept] = p->particle_size[i];
        p->particle_color[kept] = p->particle_color[i];
        kept++;
    }
    p->particle_count = kept;
    kept = 0;
    for (i32 i = 0; i < p->popup_count; i++) {
        f32 age = p->popup_age[i] + dt;
        if (age >= 0.9f) continue;
        p->popup_pos[kept] = p->popup_pos[i];
        p->popup_age[kept] = age;
        p->popup_value[kept] = p->popup_value[i];
        kept++;
    }
    p->popup_count = kept;
    p->shake = bmf_fmaxf(0.0f, p->shake - dt * 2.2f);
    if (p->shake > 0.0f) {
        f32 sx = bmf_rng_range_f32(&p->rng, -1.0f, 1.0f);
        f32 sy = bmf_rng_range_f32(&p->rng, -1.0f, 1.0f);
        p->shake_offset = bmf_v2_make(sx * p->shake * 0.35f, sy * p->shake * 0.35f);
    } else {
        p->shake_offset = bmf_v2_make(0.0f, 0.0f);
    }
    p->hurt_flash = bmf_fmaxf(0.0f, p->hurt_flash - dt * 2.5f);
    p->muzzle = bmf_fmaxf(0.0f, p->muzzle - dt * 9.0f);
    p->pulse_age += dt;
    if (!p->initialized || r->wave != p->seen_wave || r->phase != p->seen_phase) {
        p->banner_age = 0.0f;
        p->seen_wave = r->wave;
        p->seen_phase = r->phase;
    }
    p->banner_age += dt;
    p->hull_shown = changed && s->screen == SCREEN_PLAY && p->hull_shown <= 0.0f ? (f32)r->hull : bmf_lerpf(p->hull_shown, (f32)r->hull, slow);
    if (s->screen != SCREEN_PLAY) {
        p->particle_count = 0;
        p->popup_count = 0;
    }
    p->last_screen = s->screen;
    p->last_overlay = s->overlay;
    p->initialized = 1;
}

// ---------------------------------------------------------------- drawing
static const bmf_color COL_BG = 0x070B14FFu, COL_PANEL = 0x141B2BF0u, COL_PANEL_EDGE = 0x2C3A55FFu, COL_TEXT = 0xE6EEF8FFu;
static const bmf_color COL_DIM = 0x8494ADFFu, COL_FOCUS = 0x5CE1E6FFu, COL_ACCENT = 0xFFB84DFFu, COL_BUTTON = 0x1E2840FFu;
static const bmf_color COL_BUTTON_HOT = 0x2B3A5CFFu, COL_DANGER = 0xFF5A6EFFu, COL_GOOD = 0x7BE07BFFu, COL_DARK = 0x05070DFFu;

enum {
    L_BG = 0, L_STARS = 1, L_ENEMY = 2, L_FX = 3, L_TOWER = 4, L_HUD = 5, L_RADAR_SPRITE = 6, L_HUD_TEXT = 7, L_TOUCH = 8,
    L_UI_BG = 10, L_UI = 11, L_LIST = 12, L_FOCUS = 13, L_OVERLAY = 14, L_OVERLAY_UI = 15, L_OVERLAY_FOCUS = 16, L_TOAST = 17, L_FADE = 18,
    L_RADAR_BG = 40, L_RADAR = 41,
};

static bmf_color color_alpha(bmf_color c, f32 alpha) {
    i32 a = bmf_f32_to_i32(bmf_roundf((f32)bmf_color_a(c) * bmf_saturatef(alpha)));
    return (c & 0xFFFFFF00u) | (u32)a;
}

static void draw_rect_tl(i32 layer, bmf_rect r, f32 radius, bmf_color color) {
    bmf_draw_rect_rounded(layer, bmf_rect_center(r), bmf_v2_make(r.w, r.h), 0.0f, radius, color);
}

static void draw_panel(i32 layer, bmf_rect r, bmf_color fill, bmf_color edge) {
    draw_rect_tl(layer, r, 8.0f, edge);
    draw_rect_tl(layer, bmf_rect_make(r.x + 1.5f, r.y + 1.5f, r.w - 3.0f, r.h - 3.0f), 7.0f, fill);
}

static void text_at(i32 layer, f32 x, f32 y, f32 size, bmf_color color, i32 align, bmf_str text) {
    bmf_draw_text(layer, bmf_v2_make(x, y), size, 0.0f, color, (bmf_text_align)align, text);
}

static void textf(i32 layer, f32 x, f32 y, f32 size, bmf_color color, i32 align, const char* fmt, ...) {
    char buffer[160];
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    i32 length = bmf_fmt_va(buffer, (i32)sizeof buffer, fmt, args);
    __builtin_va_end(args);
    if (length > (i32)sizeof buffer - 1) length = (i32)sizeof buffer - 1;
    text_at(layer, x, y, size, color, align, bmf_str_make(buffer, length));
}

static void text_box(i32 layer, f32 x, f32 y, f32 width, f32 size, bmf_color color, i32 align, bmf_str text) {
    bmf_draw_text_box(layer, bmf_v2_make(x, y), size, 0.0f, color, (bmf_text_align)align, width, 1.3f, text);
}

static void draw_button(i32 layer, const game_state* s, bmf_rect r, const char* label, b32 focused, b32 enabled) {
    f32 ts = text_scale(s);
    bmf_color fill = !enabled ? 0x121826FFu : focused ? COL_BUTTON_HOT : COL_BUTTON;
    draw_rect_tl(layer, r, 6.0f, focused ? COL_FOCUS : COL_PANEL_EDGE);
    draw_rect_tl(layer, bmf_rect_make(r.x + 1.5f, r.y + 1.5f, r.w - 3.0f, r.h - 3.0f), 5.0f, fill);
    bmf_str text = str_c(label);
    bmf_v2 c = bmf_rect_center(r);
    text_at(layer, c.x, c.y, bmf_ui_text_fit(13.0f * ts, r.w - 14.0f, text), enabled ? COL_TEXT : 0x4A5468FFu, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, text);
}

static void draw_bar(i32 layer, bmf_rect r, f32 fraction, bmf_color color) {
    draw_rect_tl(layer, r, r.h * 0.5f, COL_DARK);
    f32 w = (r.w - 4.0f) * bmf_saturatef(fraction);
    if (w > 0.5f) draw_rect_tl(layer, bmf_rect_make(r.x + 2.0f, r.y + 2.0f, w, r.h - 4.0f), (r.h - 4.0f) * 0.5f, color);
}

static void draw_focus(i32 layer, const present_state* p) {
    bmf_rect r = p->focus_rect;
    if (r.w <= 0.0f) return;
    f32 pulse = 0.7f + 0.3f * bmf_sinf(p->time * 6.0f);
    bmf_color c = color_alpha(COL_FOCUS, pulse);
    f32 g = 3.0f, k = 8.0f;
    // Corner brackets.
    bmf_v2 corners[4] = { { r.x - g, r.y - g }, { r.x + r.w + g, r.y - g }, { r.x - g, r.y + r.h + g }, { r.x + r.w + g, r.y + r.h + g } };
    for (i32 i = 0; i < 4; i++) {
        f32 sx = (i % 2) ? -1.0f : 1.0f, sy = (i / 2) ? -1.0f : 1.0f;
        bmf_draw_line(layer, corners[i], bmf_v2_make(corners[i].x + sx * k, corners[i].y), 2.0f, c);
        bmf_draw_line(layer, corners[i], bmf_v2_make(corners[i].x, corners[i].y + sy * k), 2.0f, c);
    }
    bmf_draw_line(layer, bmf_v2_make(r.x + k, r.y - g), bmf_v2_make(r.x + r.w - k, r.y - g), 1.0f, color_alpha(COL_FOCUS, 0.35f));
    bmf_draw_line(layer, bmf_v2_make(r.x + k, r.y + r.h + g), bmf_v2_make(r.x + r.w - k, r.y + r.h + g), 1.0f, color_alpha(COL_FOCUS, 0.35f));
}

static const char* widget_label(const game_state* s, i32 id) {
    switch (id) {
    case W_TITLE_START: return "Start Watch";
    case W_TITLE_SETTINGS: return "Settings";
    case W_TITLE_CONTROLS: return "Controls";
    case W_SHOP_BUY: return "Install";
    case W_SHOP_MENU: return "Menu";
    case W_SHOP_START: return s->run.wave + 1 >= WAVE_COUNT ? "Face the Maw" : "Start next wave";
    case W_SET_RESET: return "Reset records";
    case W_SET_BACK: case W_CTL_BACK: return s->settings_return == SCREEN_TITLE ? "Back" : "Back to run";
    case W_CTL_RESET: return "Default keys";
    case W_PAUSE_RESUME: return "Resume";
    case W_PAUSE_SETTINGS: return "Settings";
    case W_PAUSE_CONTROLS: return "Controls";
    case W_PAUSE_ABANDON: return "Abandon run";
    case W_CONFIRM_YES: return "Yes";
    case W_CONFIRM_NO: return "No";
    case W_CAPTURE_CANCEL: return "Cancel";
    case W_RES_RETRY: return "Watch again";
    case W_RES_TITLE: return "Title";
    default: return "";
    }
}

static void draw_header(const game_state* s, const char* title, const char* hint) {
    f32 ts = text_scale(s);
    text_at(L_UI, 24.0f, 14.0f, 22.0f, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(title));
    bmf_draw_line(L_UI, bmf_v2_make(24.0f, 44.0f), bmf_v2_make(616.0f, 44.0f), 1.5f, COL_PANEL_EDGE);
    if (hint) text_at(L_UI, 616.0f, 22.0f, bmf_ui_text_fit(9.5f * ts, 330.0f, str_c(hint)), COL_DIM, BMF_TEXT_ALIGN_RIGHT, str_c(hint));
}

// A slider or option chips row (geometry as row_pointer reads it).
static void draw_adjust_row(i32 layer, const game_state* s, const bmf_ui_widget* w) {
    row_info ri;
    if (!row_info_of(w->id, &ri)) return;
    f32 ts = text_scale(s);
    b32 focused = bmf_ui_focused(&s->ui, w);
    bmf_rect r = w->rect;
    draw_rect_tl(layer, r, 6.0f, focused ? COL_BUTTON_HOT : COL_PANEL);
    f32 cy = r.y + r.h * 0.5f;
    f32 x0 = row_x0(r), x1 = row_x1(r);
    bmf_str label = str_c(ri.label);
    text_at(layer, r.x + 12.0f, cy, bmf_ui_text_fit(12.0f * ts, x0 - r.x - 18.0f, label), COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, label);
    i32 value = row_get(s, w->id);
    if (ri.kind == ROW_SLIDER) {
        f32 t = (f32)(value - ri.min) / (f32)(ri.max - ri.min);
        f32 track_end = x1 - 34.0f;
        draw_bar(layer, bmf_rect_make(x0, cy - 5.0f, track_end - x0, 10.0f), t, focused ? COL_FOCUS : COL_ACCENT);
        bmf_draw_circle(layer, bmf_v2_make(x0 + 2.0f + (track_end - x0 - 4.0f) * t, cy), 7.0f, COL_TEXT);
        textf(layer, x1, cy, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, "%i", value);
    } else {
        i32 n = ri.max - ri.min + 1;
        f32 cw = (x1 - x0) / (f32)n;
        for (i32 i = 0; i < n; i++) {
            b32 on = value == ri.min + i;
            bmf_rect chip = bmf_rect_make(x0 + cw * (f32)i + 2.0f, cy - 11.0f, cw - 4.0f, 22.0f);
            draw_rect_tl(layer, chip, 5.0f, on ? (focused ? COL_FOCUS : COL_ACCENT) : COL_BUTTON);
            bmf_str option = str_c(ri.options[i]);
            text_at(layer, chip.x + chip.w * 0.5f, cy, bmf_ui_text_fit(10.5f * ts, chip.w - 6.0f, option), on ? COL_DARK : COL_DIM,
                    BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, option);
        }
    }
}

// The field: nebula tiles and stars in world space (they turn with the camera).
static void draw_field(const present_state* p) {
    f32 tile = 26.0f;
    for (i32 y = -1; y <= 1; y++)   // 3 x 3 tiles: +-39 m covers the view's diagonal at any turn
        for (i32 x = -1; x <= 1; x++)
            bmf_draw_sprite(L_BG, TEX_NEBULA, bmf_v2_make((f32)x * tile, (f32)y * tile), bmf_v2_make(tile + 0.02f, tile + 0.02f), 0.0f, 0xFFFFFFFFu);
    // Stars from the presentation block; a triangle-wave twinkle (no transcendental per star and frame).
    for (i32 i = 0; i < STAR_COUNT; i++) {
        f32 phase = p->time * p->star_rate[i] + (f32)i * 0.37f;
        phase -= bmf_floorf(phase);
        f32 twinkle = 0.55f + 0.45f * bmf_fabsf(2.0f * phase - 1.0f);
        bmf_draw_circle(L_STARS, p->star_pos[i], p->star_size[i], color_alpha(0xCFE4FFFFu, twinkle));
    }
}

static u32 enemy_texture(i32 kind) {
    static const u32 textures[EK_COUNT] = { TEX_MOTE, TEX_DART, TEX_HULK, TEX_SPLITTER, TEX_MAW };
    return textures[kind];
}

static void draw_world(const game_state* s, const present_state* p, f32 alpha, f32 heading) {
    const run_state* r = &s->run;
    // The spawn ring and the pulse reach.
    bmf_draw_ring(L_STARS, bmf_v2_make(0.0f, 0.0f), SPAWN_RADIUS, 0.06f, 0x2C3A5580u);
    if (r->levels[UP_PULSE] > 0) bmf_draw_ring(L_STARS, bmf_v2_make(0.0f, 0.0f), PULSE_RADIUS, 0.04f, r->pulse_timer <= 0.0f ? 0x5CE1E640u : 0x5CE1E618u);
    // Enemies.
    for (i32 i = 0; i < r->enemy_count; i++) {
        i32 kind = r->enemy_kind[i];
        const enemy_def* d = &ENEMY_DEFS[kind];
        bmf_v2 pos = bmf_v2_lerp(r->enemy_prev[i], r->enemy_pos[i], alpha);
        f32 spin = kind == EK_DART ? bmf_atan2f(-pos.y, -pos.x) - BMF_PI * 0.5f : p->time * (kind == EK_MAW ? 0.4f : 1.2f) + (f32)(r->enemy_id[i] % 7u);
        f32 size = d->radius * 2.3f;
        bmf_draw_sprite(L_ENEMY, enemy_texture(kind), pos, bmf_v2_make(size, size), spin, 0xFFFFFFFFu);
        if (kind == EK_HULK || kind == EK_MAW || r->enemy_hp[i] < d->hp) {
            f32 frac = (f32)r->enemy_hp[i] / (f32)d->hp;
            bmf_draw_arc(L_TOWER, pos, d->radius + 0.25f, BMF_PI * 0.5f, BMF_PI * 0.5f + BMF_TAU * frac * 0.999f, 0.09f, color_alpha(d->color, 0.85f));
        }
    }
    // Light: bolts, particles, the pulse ring, the muzzle.
    bmf_draw_set_blend(BMF_DRAW_BLEND_ADD);
    for (i32 i = 0; i < r->bolt_count; i++) {
        bmf_v2 head = bmf_v2_lerp(r->bolt_prev[i], r->bolt_pos[i], alpha);
        bmf_v2 tail = bmf_v2_add_scaled(head, r->bolt_vel[i], -0.035f);
        b32 charged = r->bolt_damage[i] > 2 + r->levels[UP_HEAVY];
        bmf_color c = charged ? 0xFFB84DFFu : 0x8FF6FFFFu;
        bmf_draw_line(L_FX, tail, head, charged ? 0.2f : 0.12f, c);
        bmf_draw_sprite(L_FX, TEX_GLOW, head, bmf_v2_make(0.7f, 0.7f), 0.0f, color_alpha(c, 0.5f));
    }
    for (i32 i = 0; i < p->particle_count; i++) {
        f32 t = p->particle_life[i] / p->particle_max[i];
        f32 size = p->particle_size[i] * (0.5f + 0.5f * t) * 2.0f;
        bmf_draw_sprite(L_FX, TEX_GLOW, p->particle_pos[i], bmf_v2_make(size, size), 0.0f, color_alpha(p->particle_color[i], t));
    }
    if (p->pulse_age < 0.5f) {
        f32 t = p->pulse_age / 0.5f;
        bmf_draw_ring(L_FX, bmf_v2_make(0.0f, 0.0f), PULSE_RADIUS * (0.2f + 0.8f * t), 0.35f * (1.0f - t) + 0.05f, color_alpha(0x8FE9FFFFu, 1.0f - t));
    }
    f32 sn, cs;
    bmf_sincosf(heading, &sn, &cs);
    bmf_v2 dir = bmf_v2_make(-sn, cs);
    if (p->muzzle > 0.0f) bmf_draw_sprite(L_FX, TEX_GLOW, bmf_v2_scale(dir, TOWER_RADIUS + 0.35f), bmf_v2_make(1.3f, 1.3f), 0.0f, color_alpha(0x8FF6FFFFu, p->muzzle));
    if (r->levels[UP_SIGHTS] > 0) bmf_draw_line(L_FX, bmf_v2_scale(dir, TOWER_RADIUS + 0.4f), bmf_v2_scale(dir, SPAWN_RADIUS), 0.04f, 0xFF3D5A60u);
    bmf_draw_set_blend(BMF_DRAW_BLEND_NORMAL);
    // The tower and its lance.
    bmf_draw_sprite(L_ENEMY, TEX_TOWER, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(TOWER_RADIUS * 2.2f, TOWER_RADIUS * 2.2f), heading, 0xFFFFFFFFu);
    bmf_draw_line(L_TOWER, bmf_v2_scale(dir, 0.2f), bmf_v2_scale(dir, TOWER_RADIUS + 0.3f), 0.26f, 0x8FA8CCFFu);
    bmf_draw_line(L_TOWER, bmf_v2_scale(dir, 0.2f), bmf_v2_scale(dir, TOWER_RADIUS + 0.22f), 0.12f, 0x9FF6F8FFu);
    if (r->levels[UP_TWIN] > 0) {
        bmf_v2 side = bmf_v2_make(cs, sn);
        for (i32 k = -1; k <= 1; k += 2) {
            bmf_v2 base = bmf_v2_scale(side, 0.22f * (f32)k);
            bmf_draw_line(L_TOWER, base, bmf_v2_add_scaled(base, dir, TOWER_RADIUS + 0.2f), 0.14f, 0x8FA8CCFFu);
        }
    }
}

// The radar, drawn into a render target: heading-up like the view.
static void draw_radar_target(const game_state* s, const present_state* p, f32 alpha, f32 heading, f32 size) {
    const run_state* r = &s->run;
    bmf_draw_target(RADAR_TARGET, L_RADAR_BG, L_RADAR, bmf_v2_make(size, size), 0);
    f32 reach = SPAWN_RADIUS + 1.0f;
    bmf_camera camera = bmf_camera_world_default();
    camera.pixels_per_unit = size * 0.5f / reach;
    camera.rotation = heading;
    bmf_draw_camera_push(L_RADAR_BG, &camera);
    bmf_draw_camera_push(L_RADAR, &camera);
    bmf_draw_circle(L_RADAR_BG, bmf_v2_make(0.0f, 0.0f), reach, 0x08141CE8u);
    bmf_draw_ring(L_RADAR_BG, bmf_v2_make(0.0f, 0.0f), reach, reach * 0.04f, 0x5CE1E6A0u);
    bmf_draw_ring(L_RADAR_BG, bmf_v2_make(0.0f, 0.0f), reach * 0.5f, reach * 0.015f, 0x5CE1E640u);
    // The sweep: a fading fan of lines (in world angles, so it turns with the view too).
    for (i32 k = 0; k < 8; k++) {
        f32 a = p->time * 2.5f - 0.06f * (f32)k;
        f32 sa, ca;
        bmf_sincosf(a, &sa, &ca);
        bmf_draw_line(L_RADAR_BG, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(ca * reach, sa * reach), reach * 0.03f, color_alpha(0x5CE1E6FFu, 0.35f - 0.04f * (f32)k));
    }
    f32 sn, cs;
    bmf_sincosf(heading, &sn, &cs);
    bmf_v2 dir = bmf_v2_make(-sn, cs), side = bmf_v2_make(cs, sn);
    bmf_v2 tip = bmf_v2_scale(dir, reach * 0.9f);
    bmf_draw_triangle(L_RADAR_BG, bmf_v2_make(0.0f, 0.0f), bmf_v2_add_scaled(tip, side, reach * 0.18f), bmf_v2_add_scaled(tip, side, -reach * 0.18f), 0x5CE1E630u);
    for (i32 i = 0; i < r->enemy_count; i++) {
        const enemy_def* d = &ENEMY_DEFS[r->enemy_kind[i]];
        bmf_v2 pos = bmf_v2_lerp(r->enemy_prev[i], r->enemy_pos[i], alpha);
        bmf_draw_circle(L_RADAR, pos, bmf_fmaxf(0.55f, d->radius), d->color);
    }
    bmf_draw_circle(L_RADAR, bmf_v2_make(0.0f, 0.0f), 0.8f, 0xE6EEF8FFu);
}

static void draw_hud(const game_state* s, const present_state* p, bmf_v2 view, f32 scale) {
    const run_state* r = &s->run;
    f32 ts = text_scale(s);
    // Top-left: pause button, wave and progress.
    bmf_rect pause = pause_button_rect();
    draw_rect_tl(L_HUD, pause, 6.0f, 0x1E2840D0u);
    bmf_draw_rect(L_HUD_TEXT, bmf_v2_make(pause.x + 13.0f, pause.y + 13.0f), bmf_v2_make(4.0f, 12.0f), 0.0f, COL_TEXT);
    bmf_draw_rect(L_HUD_TEXT, bmf_v2_make(pause.x + 21.0f, pause.y + 13.0f), bmf_v2_make(4.0f, 12.0f), 0.0f, COL_TEXT);
    textf(L_HUD_TEXT, 52.0f, 10.0f, 13.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "WAVE %i/%i", r->wave, WAVE_COUNT);
    i32 left = r->spawn_count - r->spawn_next + r->enemy_count;
    textf(L_HUD_TEXT, 52.0f, 28.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, "%i foes left", left);
    // Top-right: scrap and score (the radar sits below them).
    textf(L_HUD_TEXT, 620.0f, 8.0f, 12.0f * ts, COL_ACCENT, BMF_TEXT_ALIGN_RIGHT, "%i SCRAP", r->scrap);
    textf(L_HUD_TEXT, 620.0f, 24.0f, 10.0f * ts, COL_DIM, BMF_TEXT_ALIGN_RIGHT, "SCORE %i", r->score);
    bmf_draw_sprite(L_RADAR_SPRITE, RADAR_TARGET, bmf_v2_make(578.0f, 88.0f), bmf_v2_make(84.0f, 84.0f), 0.0f, 0xFFFFFFFFu);
    // Bottom-left: hull.
    f32 frac = p->hull_shown / (f32)bmf_max_i32(1, r->hull_max);
    bmf_color hull_color = r->hull <= 3 ? COL_DANGER : r->hull <= r->hull_max / 2 ? COL_ACCENT : COL_GOOD;
    text_at(L_HUD_TEXT, 20.0f, 318.0f, 10.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("HULL"));
    draw_bar(L_HUD, bmf_rect_make(20.0f, 334.0f, 170.0f, 12.0f), frac, hull_color);
    textf(L_HUD_TEXT, 196.0f, 340.0f, 10.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "%i/%i", r->hull, r->hull_max);
    // Pulse charge.
    if (r->levels[UP_PULSE] > 0) {
        bmf_v2 c = bmf_v2_make(262.0f, 334.0f);
        f32 charge = 1.0f - r->pulse_timer / pulse_cooldown(r);
        bmf_draw_ring(L_HUD, c, 11.0f, 3.0f, 0x1E2840FFu);
        bmf_draw_arc(L_HUD_TEXT, c, 9.5f, BMF_PI * 0.5f, BMF_PI * 0.5f - BMF_TAU * 0.999f * bmf_saturatef(charge), 3.0f, charge >= 1.0f ? COL_FOCUS : COL_DIM);
        text_at(L_HUD_TEXT, 278.0f, 334.0f, 9.0f * ts, charge >= 1.0f ? COL_FOCUS : COL_DIM, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c("PULSE"));
    }
    // Banners.
    f32 banner_alpha = bmf_saturatef(p->banner_age * 4.0f);
    if (r->phase == PHASE_INTRO) {
        textf(L_HUD_TEXT, 320.0f, 112.0f, 26.0f, color_alpha(COL_TEXT, banner_alpha), BMF_TEXT_ALIGN_CENTER, "WAVE %i", r->wave);
        const char* sub = r->wave == WAVE_COUNT ? "The Maw rises. Hold the Gyre." : r->wave == 1 ? "Turn with the mouse, stick or Q/E. Hold fire to shoot." : "They come from every side.";
        text_at(L_HUD_TEXT, 320.0f, 146.0f, 11.0f * ts, color_alpha(COL_DIM, banner_alpha), BMF_TEXT_ALIGN_CENTER, str_c(sub));
    } else if (r->phase == PHASE_CLEARED) {
        text_at(L_HUD_TEXT, 320.0f, 112.0f, 24.0f, color_alpha(COL_GOOD, banner_alpha), BMF_TEXT_ALIGN_CENTER, str_c(r->wave == WAVE_COUNT ? "THE WATCH HOLDS" : "WAVE CLEARED"));
        textf(L_HUD_TEXT, 320.0f, 144.0f, 11.0f * ts, color_alpha(COL_ACCENT, banner_alpha), BMF_TEXT_ALIGN_CENTER, "+%i scrap", 5 + 2 * r->wave);
    } else if (r->phase == PHASE_DEAD) {
        text_at(L_HUD_TEXT, 320.0f, 112.0f, 24.0f, color_alpha(COL_DANGER, banner_alpha), BMF_TEXT_ALIGN_CENTER, str_c("HULL BREACHED"));
    }
    // The steer gauge (steer mode): the cursor's offset from the middle and the dead zone.
    if (s->profile.mouse_mode == MODE_STEER && s->look.steer_active) {
        f32 cx0 = 320.0f, half = 90.0f, gy = 52.0f;
        bmf_draw_line(L_HUD, bmf_v2_make(cx0 - half, gy), bmf_v2_make(cx0 + half, gy), 3.0f, 0x2C3A55C0u);
        bmf_draw_rect(L_HUD, bmf_v2_make(cx0, gy), bmf_v2_make(half * 0.12f, 7.0f), 0.0f, 0x2C3A55FFu);
        f32 x = cx0 + half * s->look.steer_offset;
        bmf_draw_line(L_HUD_TEXT, bmf_v2_make(cx0, gy), bmf_v2_make(x, gy), 3.0f, COL_FOCUS);
        bmf_draw_triangle(L_HUD_TEXT, bmf_v2_make(x, gy - 3.0f), bmf_v2_make(x - 5.0f, gy - 11.0f), bmf_v2_make(x + 5.0f, gy - 11.0f), COL_FOCUS);
    }
    // The edge band, lit while it turns the view (look mode).
    if (s->profile.mouse_mode == MODE_LOOK && s->look.edge_side != 0) {
        f32 band = bmf_fmaxf(8.0f, view.x * EDGE_BAND);
        f32 x = s->look.edge_side > 0 ? view.x - band * 0.5f : band * 0.5f;
        bmf_draw_rect(L_TOUCH, bmf_v2_make(x, view.y * 0.5f), bmf_v2_make(band, view.y), 0.0f, 0x5CE1E622u);
        f32 ax = s->look.edge_side > 0 ? view.x - band * 0.5f : band * 0.5f, dx = (f32)s->look.edge_side * band * 0.3f;
        bmf_draw_triangle(L_TOUCH, bmf_v2_make(ax + dx, view.y * 0.5f), bmf_v2_make(ax - dx, view.y * 0.5f - band * 0.5f), bmf_v2_make(ax - dx, view.y * 0.5f + band * 0.5f), 0x5CE1E690u);
    }
    // Look mode without the capture: the OS cursor is hidden (tick), a reticle shows where it is,
    // and a hint says how to take the mouse (task B-21a).
    if (s->profile.mouse_mode == MODE_LOOK && !s->touch_mode && !s->look.captured && s->look.mouse_valid) {
        bmf_v2 at = s->look.mouse_prev;
        f32 arm = 7.0f * scale;
        bmf_draw_ring(L_TOUCH, at, 4.5f * scale, 1.5f * scale, 0xE6EEF8C0u);
        bmf_draw_line(L_TOUCH, bmf_v2_make(at.x - arm - 3.0f * scale, at.y), bmf_v2_make(at.x - 4.0f * scale, at.y), 1.5f * scale, 0xE6EEF8C0u);
        bmf_draw_line(L_TOUCH, bmf_v2_make(at.x + 4.0f * scale, at.y), bmf_v2_make(at.x + arm + 3.0f * scale, at.y), 1.5f * scale, 0xE6EEF8C0u);
        text_at(L_TOUCH, view.x * 0.5f, view.y - 14.0f * scale, 9.0f * scale, 0xE6EEF880u, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("click the field to take the mouse"));
    }
    // Touch buttons (screen space, from the same layout as tick).
    if (s->touch_mode) {
        bmf_v2 fire_center, pulse_center;
        f32 radius;
        touch_layout(view, scale, &fire_center, &pulse_center, &radius);
        bmf_draw_touch_button(L_TOUCH, fire_center, radius, s->touch_fire_down, 0x5CE1E6A0u);
        bmf_draw_touch_button(L_TOUCH, pulse_center, radius * 0.75f, s->touch_pulse_down, r->levels[UP_PULSE] > 0 ? 0xFFB84DA0u : 0x606878A0u);
        text_at(L_TOUCH, fire_center.x, fire_center.y, 11.0f * scale, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("FIRE"));
        text_at(L_TOUCH, pulse_center.x, pulse_center.y, 8.5f * scale, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("PULSE"));
        text_at(L_TOUCH, view.x * 0.5f, view.y - 14.0f * scale, 9.0f * scale, 0xE6EEF880u, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("drag anywhere to turn"));
    }
    // A red flash when the hull is hit.
    if (p->hurt_flash > 0.0f) bmf_draw_rect(L_HUD, bmf_v2_make(320.0f, 180.0f), bmf_v2_make(CANVAS_W, CANVAS_H), 0.0f, color_alpha(0xFF203880u, p->hurt_flash * 0.5f));
    // Scrap popups (world positions mapped onto the canvas by draw_game, here as given).
}

static void draw_title(const game_state* s, const bmf_ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const profile_state* pr = &s->profile;
    f32 glow = 0.75f + 0.25f * bmf_sinf(p->time * 1.5f);
    text_at(L_UI, 56.0f, 52.0f, 46.0f, color_alpha(COL_FOCUS, glow), BMF_TEXT_ALIGN_LEFT, str_c("GYREWATCH"));
    text_at(L_UI, 58.0f, 106.0f, 12.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("Keep the tower. Turn with the field. Hold eight waves."));
    for (i32 i = 0; i < L->count; i++) draw_button(L_UI, s, L->widgets[i].rect, widget_label(s, L->widgets[i].id), bmf_ui_focused(&s->ui, &L->widgets[i]), 1);
    draw_panel(L_UI_BG, bmf_rect_make(392.0f, 160.0f, 220.0f, 118.0f), COL_PANEL, COL_PANEL_EDGE);
    text_at(L_UI, 408.0f, 172.0f, 12.0f * ts, COL_ACCENT, BMF_TEXT_ALIGN_LEFT, str_c("RECORDS"));
    static const char* const record_labels[4] = { "Best wave", "Best score", "Watches (held)", "Foes downed" };
    for (i32 i = 0; i < 4; i++) text_at(L_UI, 408.0f, 196.0f + 18.0f * (f32)i, 10.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(record_labels[i]));
    textf(L_UI, 596.0f, 196.0f, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i/%i", pr->best_wave, WAVE_COUNT);
    textf(L_UI, 596.0f, 214.0f, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i", pr->best_score);
    textf(L_UI, 596.0f, 232.0f, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i (%i)", pr->runs, pr->wins);
    textf(L_UI, 596.0f, 250.0f, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i", pr->total_kills);
    static const char* const hints[4] = { "", "Eight waves; spend scrap between them.", "Volumes, text size, screen shake.", "Mouse mode, speeds, invert, keys." };
    i32 hint = s->ui.focus_id >= W_TITLE_START && s->ui.focus_id <= W_TITLE_CONTROLS ? s->ui.focus_id : 0;
    text_at(L_UI, 56.0f, 300.0f, 10.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(hints[hint]));
    text_at(L_UI, 56.0f, 330.0f, 9.0f * ts, 0x5A6478FFu, BMF_TEXT_ALIGN_LEFT, str_c("Arrows/stick: move   Enter/A: choose   Esc/B: back"));
}

static void upgrade_effect_text(const run_state* r, i32 u, char* out, i32 capacity) {
    i32 level = r->levels[u];
    if (level >= UPGRADES[u].max_level && u != UP_PATCH) {
        bmf_fmt_buf(out, capacity, "%s", "Fully installed.");
        return;
    }
    switch (u) {
    case UP_RAPID: case UP_COOLANT: {
        run_state next = *r;
        next.levels[u] = bmf_min_i32(level + 1, UPGRADES[u].max_level);
        bmf_fmt_buf(out, capacity, "Fire rate %.1f -> %.1f per second", 1.0f / fire_interval(r), 1.0f / fire_interval(&next));
    } break;
    case UP_HEAVY: bmf_fmt_buf(out, capacity, "Bolt damage %i -> %i", 1 + level, 2 + level); break;
    case UP_PIERCE: bmf_fmt_buf(out, capacity, "Targets per bolt %i -> %i", 1 + level, 2 + level); break;
    case UP_PLATING: bmf_fmt_buf(out, capacity, "Max hull %i -> %i", r->hull_max, r->hull_max + 3); break;
    case UP_PATCH: bmf_fmt_buf(out, capacity, "Hull %i -> %i of %i", r->hull, bmf_min_i32(r->hull_max, r->hull + 4), r->hull_max); break;
    case UP_CAPACITOR: {
        run_state next = *r;
        next.levels[u] = bmf_min_i32(level + 1, UPGRADES[u].max_level);
        bmf_fmt_buf(out, capacity, "Recharge %.1f s -> %.1f s", pulse_cooldown(r), pulse_cooldown(&next));
    } break;
    case UP_SHOCK: bmf_fmt_buf(out, capacity, "Pulse damage %i -> %i", pulse_damage(r), pulse_damage(r) + 2); break;
    default: bmf_fmt_buf(out, capacity, "%s", level > 0 ? "Installed." : "Not installed yet."); break;
    }
}

static void draw_workshop(const game_state* s, const bmf_ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const run_state* r = &s->run;
    char title[48];
    bmf_fmt_buf(title, (i32)sizeof title, "WORKSHOP  -  before wave %i", r->wave + 1);
    draw_header(s, title, "Enter/A or click: install   PgUp/PgDn: page   Esc: menu");
    textf(L_UI, 350.0f, 48.0f, 11.0f * ts, COL_ACCENT, BMF_TEXT_ALIGN_RIGHT, "%i scrap", r->scrap);
    textf(L_UI, 24.0f, 48.0f, 11.0f * ts, r->hull <= 3 ? COL_DANGER : COL_DIM, BMF_TEXT_ALIGN_LEFT, "Hull %i/%i", r->hull, r->hull_max);
    // The list: a panel, rows clipped to the view, a scroll bar.
    bmf_rect view = L->list_view;
    draw_panel(L_UI_BG, bmf_rect_make(view.x - 2.0f, view.y - 2.0f, view.w + 4.0f, view.h + 4.0f), COL_PANEL, COL_PANEL_EDGE);
    bmf_draw_set_clip(L_LIST, view);
    for (i32 i = 0; i < L->count; i++) {
        const bmf_ui_widget* w = &L->widgets[i];
        if (w->id != W_SHOP_ROW) continue;
        bmf_rect rr = w->rect;
        if (rr.y + rr.h < view.y || rr.y > view.y + view.h) continue;
        i32 u = w->arg;
        const upgrade_def* d = &UPGRADES[u];
        i32 level = r->levels[u];
        b32 unlocked = upgrade_unlocked(r, u);
        b32 maxed = level >= d->max_level;
        b32 focused = bmf_ui_focused(&s->ui, w);
        draw_rect_tl(L_LIST, rr, 5.0f, focused ? COL_BUTTON_HOT : (u % 2 ? 0x18203250u : 0x1C253A70u));
        f32 cy = rr.y + rr.h * 0.5f;
        i32 depth = upgrade_depth(u);
        f32 x = rr.x + 10.0f + 14.0f * (f32)depth;
        if (depth > 0) {
            bmf_draw_line(L_LIST, bmf_v2_make(x - 10.0f, cy - rr.h * 0.6f), bmf_v2_make(x - 10.0f, cy), 1.5f, COL_PANEL_EDGE);
            bmf_draw_line(L_LIST, bmf_v2_make(x - 10.0f, cy), bmf_v2_make(x - 3.0f, cy), 1.5f, COL_PANEL_EDGE);
        }
        bmf_color name_color = !unlocked ? 0x5A6478FFu : maxed ? COL_GOOD : COL_TEXT;
        text_at(L_LIST, x, cy, bmf_ui_text_fit(11.0f * ts, 150.0f, str_c(d->name)), name_color, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c(d->name));
        // Level pips.
        f32 pip_x = rr.x + rr.w - 112.0f;
        for (i32 k = 0; k < d->max_level; k++)
            draw_rect_tl(L_LIST, bmf_rect_make(pip_x + 9.0f * (f32)k, cy - 4.0f, 6.0f, 8.0f), 1.5f, k < level ? COL_FOCUS : 0x2C3A55FFu);
        if (maxed) {
            text_at(L_LIST, rr.x + rr.w - 8.0f, cy, 9.5f * ts, COL_GOOD, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, str_c("MAX"));
        } else if (!unlocked) {
            text_at(L_LIST, rr.x + rr.w - 8.0f, cy, 9.5f * ts, 0x5A6478FFu, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, str_c("LOCKED"));
        } else {
            i32 cost = upgrade_cost(u, level);
            textf(L_LIST, rr.x + rr.w - 8.0f, cy, 10.5f * ts, r->scrap >= cost ? COL_ACCENT : 0x8A5A40FFu, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, "%i", cost);
        }
    }
    bmf_draw_clear_clip(L_LIST);
    bmf_v2 thumb = bmf_ui_scroll_thumb(L, p->scroll, 24.0f);   // (top, length)
    if (thumb.y > 0.0f) {
        f32 track_x = view.x + view.w - 9.0f;
        draw_rect_tl(L_UI, bmf_rect_make(track_x, view.y + 2.0f, 5.0f, view.h - 4.0f), 2.5f, 0x0E1420FFu);
        draw_rect_tl(L_UI, bmf_rect_make(track_x, thumb.x, 5.0f, thumb.y), 2.5f, COL_DIM);
    }
    // Detail panel of the selected upgrade.
    bmf_rect panel = bmf_rect_make(SHOP_PANEL_X, SHOP_PANEL_Y, SHOP_PANEL_W, SHOP_PANEL_H);
    draw_panel(L_UI_BG, panel, COL_PANEL, COL_PANEL_EDGE);
    i32 u = bmf_clamp_i32(s->shop_selected, 0, UP_COUNT - 1);
    const upgrade_def* d = &UPGRADES[u];
    i32 level = r->levels[u];
    f32 x = panel.x + 16.0f, y = panel.y + 14.0f, width = panel.w - 32.0f;
    text_at(L_UI, x, y, 8.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(d->branch));
    text_at(L_UI, x, y + 14.0f, bmf_ui_text_fit(17.0f * ts, width, str_c(d->name)), COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(d->name));
    textf(L_UI, x, y + 40.0f, 10.0f * ts, COL_FOCUS, BMF_TEXT_ALIGN_LEFT, "Level %i of %i", level, d->max_level);
    text_box(L_UI, x, y + 60.0f, width, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(d->text));
    char effect[96];
    upgrade_effect_text(r, u, effect, (i32)sizeof effect);
    text_box(L_UI, x, y + 116.0f, width, 9.5f * ts, COL_ACCENT, BMF_TEXT_ALIGN_LEFT, str_c(effect));
    if (!upgrade_unlocked(r, u)) {
        textf(L_UI, x, y + 150.0f, 9.5f * ts, COL_DANGER, BMF_TEXT_ALIGN_LEFT, "Needs %s %i", UPGRADES[d->requires].name, d->requires_level);
    } else if (level < d->max_level) {
        i32 cost = upgrade_cost(u, level);
        textf(L_UI, x, y + 150.0f, 10.0f * ts, r->scrap >= cost ? COL_TEXT : COL_DANGER, BMF_TEXT_ALIGN_LEFT, "Cost %i scrap (you have %i)", cost, r->scrap);
    }
    for (i32 i = 0; i < L->count; i++) {
        const bmf_ui_widget* w = &L->widgets[i];
        if (w->id == W_SHOP_ROW) continue;
        b32 enabled = w->id != W_SHOP_BUY || upgrade_affordable(r, u);
        draw_button(L_UI, s, w->rect, widget_label(s, w->id), bmf_ui_focused(&s->ui, w), enabled);
    }
}

static void draw_settings(const game_state* s, const bmf_ui_layout* L) {
    f32 ts = text_scale(s);
    draw_header(s, "SETTINGS", "Left/Right or click: change   Esc: back");
    for (i32 i = 0; i < L->count; i++) {
        const bmf_ui_widget* w = &L->widgets[i];
        if (w->flags & BMF_UI_WIDGET_ADJUST) draw_adjust_row(L_UI, s, w);
        else draw_button(L_UI, s, w->rect, widget_label(s, w->id), bmf_ui_focused(&s->ui, w), !(w->flags & BMF_UI_WIDGET_DISABLED));
    }
    text_at(L_UI, 90.0f, 262.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(s->settings_return == SCREEN_TITLE ? "Records: best wave, best score, watches and foes downed." : "Records can be reset from the title's settings."));
}

static void draw_controls(const game_state* s, const bmf_ui_layout* L) {
    f32 ts = text_scale(s);
    const profile_state* pr = &s->profile;
    draw_header(s, "CONTROLS", "Enter on a key row, then press the new key");
    text_at(L_UI, 316.0f, 52.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("TURNING"));
    text_at(L_UI, 24.0f, 52.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("KEYS"));
    for (i32 i = 0; i < L->count; i++) {
        const bmf_ui_widget* w = &L->widgets[i];
        b32 focused = bmf_ui_focused(&s->ui, w);
        if (w->flags & BMF_UI_WIDGET_ADJUST) {
            draw_adjust_row(L_UI, s, w);
        } else if (w->id == W_CTL_BIND) {
            bmf_rect r = w->rect;
            f32 cy = r.y + r.h * 0.5f;
            draw_rect_tl(L_UI, r, 6.0f, focused ? COL_BUTTON_HOT : COL_PANEL);
            text_at(L_UI, r.x + 12.0f, cy, 11.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c(BIND_NAMES[w->arg]));
            bmf_str key = str_c(bmf_binding_name(bind_key(pr, w->arg)));
            f32 kw = bmf_fmaxf(44.0f, bmf_text_measure(10.5f * ts, key).x + 16.0f);
            bmf_rect cap = bmf_rect_make(r.x + r.w - 10.0f - kw, cy - 10.0f, kw, 20.0f);
            draw_rect_tl(L_UI, cap, 4.0f, pr->bindings[w->arg] ? COL_ACCENT : 0x3A4A68FFu);
            text_at(L_UI, cap.x + cap.w * 0.5f, cy, 10.5f * ts, pr->bindings[w->arg] ? COL_DARK : COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, key);
        } else {
            draw_button(L_UI, s, w->rect, widget_label(s, w->id), focused, 1);
        }
    }
    const char* mode_hint = pr->mouse_mode == MODE_LOOK
        ? "Look: click the field to take the mouse; moving it turns the tower. Untaken, rest the cursor at an edge to keep turning."
        : "Steer: the further the cursor is from the middle, the faster the tower turns.";
    text_box(L_UI, 316.0f, 252.0f, 300.0f, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(mode_hint));
    text_box(L_UI, 24.0f, 296.0f, 276.0f, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("Mouse: left fires, right pulses. Pad: RT fires, LT pulses, right stick or LB/RB turns."));
}

static void draw_results(const game_state* s, const bmf_ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const run_state* r = &s->run;
    const look_state* lk = &s->look;
    b32 won = r->result == 1;
    text_at(L_UI, 320.0f, 26.0f, 30.0f, won ? COL_GOOD : COL_DANGER, BMF_TEXT_ALIGN_CENTER, str_c(won ? "THE WATCH HELD" : "THE GYRE FELL"));
    if (r->new_record) {
        f32 glow = 0.7f + 0.3f * bmf_sinf(p->time * 5.0f);
        text_at(L_UI, 320.0f, 64.0f, 12.0f * ts, color_alpha(COL_ACCENT, glow), BMF_TEXT_ALIGN_CENTER, str_c("NEW RECORD"));
    }
    bmf_rect panel = bmf_rect_make(150.0f, 86.0f, 340.0f, 210.0f);
    draw_panel(L_UI_BG, panel, COL_PANEL, COL_PANEL_EDGE);
    i32 cleared = won ? WAVE_COUNT : r->wave - 1;
    i32 accuracy = r->shots > 0 ? r->hits * 100 / r->shots : 0;
    struct { const char* label; i32 value; const char* suffix; } rows[7] = {
        { "Waves held", cleared, "" }, { "Score", r->score, "" }, { "Foes downed", r->kills, "" }, { "Accuracy", accuracy, "%" },
        { "Scrap earned", r->scrap_earned, "" }, { "Hull breaches", r->breaches, "" }, { "Degrees turned", lk->total_degrees, "" },
    };
    for (i32 i = 0; i < 7; i++) {
        f32 y = panel.y + 16.0f + 24.0f * (f32)i;
        text_at(L_UI, panel.x + 20.0f, y, 11.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(rows[i].label));
        textf(L_UI, panel.x + panel.w - 20.0f, y, 11.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i%s", rows[i].value, rows[i].suffix);
    }
    textf(L_UI, 320.0f, panel.y + panel.h - 26.0f, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, "mouse %i  edge %i  steer %i  keys %i  stick %i  touch %i",
          lk->mouse_degrees, lk->edge_degrees, lk->steer_degrees, lk->keys_degrees, lk->stick_degrees, lk->touch_degrees);
    for (i32 i = 0; i < L->count; i++) draw_button(L_UI, s, L->widgets[i].rect, widget_label(s, L->widgets[i].id), bmf_ui_focused(&s->ui, &L->widgets[i]), 1);
}

static void draw_overlay(const game_state* s, const bmf_ui_layout* L) {
    f32 ts = text_scale(s);
    bmf_draw_rect(L_OVERLAY, bmf_v2_make(320.0f, 180.0f), bmf_v2_make(CANVAS_W * 2.0f, CANVAS_H * 2.0f), 0.0f, 0x020408B8u);
    if (s->overlay == OVERLAY_PAUSE) {
        draw_panel(L_OVERLAY, bmf_rect_make(196.0f, 60.0f, 248.0f, 244.0f), COL_PANEL, COL_PANEL_EDGE);
        text_at(L_OVERLAY_UI, 320.0f, 74.0f, 18.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c("PAUSED"));
        textf(L_OVERLAY_UI, 320.0f, 98.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, "Wave %i   hull %i/%i   %i scrap", s->run.wave, s->run.hull, s->run.hull_max, s->run.scrap);
    } else if (s->overlay == OVERLAY_CONFIRM) {
        static const char* const questions[5] = { "", "Abandon this watch? The run ends here.", "Reset every record to zero?", "Restore the default keys?",
                                                  "Upgrades you can afford are left. Start the wave anyway?" };
        draw_panel(L_OVERLAY, bmf_rect_make(150.0f, 120.0f, 340.0f, 152.0f), COL_PANEL, COL_DANGER);
        text_at(L_OVERLAY_UI, 320.0f, 136.0f, 16.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c("ARE YOU SURE?"));
        text_box(L_OVERLAY_UI, 320.0f, 168.0f, 300.0f, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c(questions[bmf_clamp_i32(s->confirm_kind, 0, 4)]));
    } else if (s->overlay == OVERLAY_CAPTURE) {
        draw_panel(L_OVERLAY, bmf_rect_make(150.0f, 110.0f, 340.0f, 166.0f), COL_PANEL, COL_FOCUS);
        i32 index = bmf_clamp_i32(s->capture_index, 0, BIND_COUNT - 1);
        textf(L_OVERLAY_UI, 320.0f, 126.0f, 15.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER, "PRESS A KEY FOR %s", index == 0 ? "FIRE" : index == 1 ? "PULSE" : index == 2 ? "TURN LEFT" : index == 3 ? "TURN RIGHT" : "PAUSE");
        textf(L_OVERLAY_UI, 320.0f, 156.0f, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, "Now: %s", bmf_binding_name(bind_key(&s->profile, index)));
        text_box(L_OVERLAY_UI, 320.0f, 178.0f, 300.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("Any key, or a mouse button other than the left. Esc cancels."));
    }
    for (i32 i = 0; i < L->count; i++) draw_button(L_OVERLAY_UI, s, L->widgets[i].rect, widget_label(s, L->widgets[i].id), bmf_ui_focused(&s->ui, &L->widgets[i]), 1);
}

static void game_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const game_state* s = (const game_state*)state;
    const present_state* p = (const present_state*)cx->present;
    const run_state* r = &s->run;
    bmf_v2 view = cx->view_size;
    bmf_ui_canvas fit = bmf_ui_canvas_fit(CANVAS_SIZE, view);
    f32 scale = fit.scale;
    bmf_draw_set_clear_color(COL_BG);
    b32 playing = s->screen == SCREEN_PLAY;
    f32 heading = playing ? bmf_lerpf(s->look.prev_heading, s->look.heading, alpha) : angle_wrap(p->time * 0.05f);

    // The radar target first: its layers must have no camera or shape yet this frame.
    if (playing) draw_radar_target(s, p, alpha, heading, bmf_roundf(84.0f * scale));

    // The world, turned so the lance points up.
    bmf_camera world = bmf_camera_world_default();
    world.pixels_per_unit = CANVAS_PX_PER_M * scale;
    world.rotation = heading;
    world.position = playing ? p->shake_offset : bmf_v2_make(0.0f, 0.0f);
    for (i32 layer = L_BG; layer <= L_TOWER; layer++) bmf_draw_camera_push(layer, &world);
    draw_field(p);
    if (playing) draw_world(s, p, alpha, heading);

    // The canvas (UI and HUD) and the raw screen (touch buttons, edge band).
    bmf_camera canvas = bmf_ui_canvas_camera(fit);
    for (i32 layer = L_HUD; layer <= L_FADE; layer++)
        if (layer != L_TOUCH) bmf_draw_camera_push(layer, &canvas);
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(L_TOUCH, &screen);

    bmf_ui_widget widgets[UI_MAX_WIDGETS];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, widgets, UI_MAX_WIDGETS);
    game_state below = *s;
    below.overlay = OVERLAY_NONE;
    ui_build(&below, p->scroll, &L);
    if (playing) {
        draw_hud(s, p, view, scale);
        // Scrap popups: world points mapped to the canvas with the world camera.
        for (i32 i = 0; i < p->popup_count; i++) {
            bmf_v2 at = bmf_camera_world_to_screen(&world, view, p->popup_pos[i]);
            bmf_v2 c = bmf_ui_canvas_point(fit, at);
            f32 t = p->popup_age[i] / 0.9f;
            textf(L_HUD_TEXT, c.x, c.y - 12.0f - 18.0f * t, 10.0f, color_alpha(COL_ACCENT, 1.0f - t), BMF_TEXT_ALIGN_CENTER, "+%i", p->popup_value[i]);
        }
    } else {
        // Menus over a dimmed field.
        bmf_draw_rect(L_UI_BG, bmf_v2_make(320.0f, 180.0f), bmf_v2_make(CANVAS_W * 3.0f, CANVAS_H * 3.0f), 0.0f, 0x070B14A0u);
    }
    switch (s->screen) {
    case SCREEN_TITLE: draw_title(s, &L, p); break;
    case SCREEN_WORKSHOP: draw_workshop(s, &L, p); break;
    case SCREEN_SETTINGS: draw_settings(s, &L); break;
    case SCREEN_CONTROLS: draw_controls(s, &L); break;
    case SCREEN_RESULTS: draw_results(s, &L, p); break;
    default: break;
    }
    if (s->overlay != OVERLAY_NONE) {
        ui_build(s, p->scroll, &L);
        draw_overlay(s, &L);
        draw_focus(L_OVERLAY_FOCUS, p);
    } else if (!playing) {
        if (s->screen == SCREEN_WORKSHOP && s->ui.focus_id == W_SHOP_ROW)
            bmf_draw_set_clip(L_FOCUS, bmf_rect_make(SHOP_LIST_X - 4.0f, SHOP_LIST_Y - 2.0f, SHOP_LIST_W + 8.0f, SHOP_LIST_H + 4.0f));
        draw_focus(L_FOCUS, p);
    }
    if (s->toast != TOAST_NONE) {
        f32 ts = text_scale(s);
        bmf_str text = str_c(TOAST_TEXT[s->toast]);
        f32 w = bmf_text_measure(11.0f * ts, text).x + 24.0f;
        f32 y = playing ? 200.0f : 330.0f;
        draw_rect_tl(L_TOAST, bmf_rect_make(320.0f - w * 0.5f, y - 12.0f, w, 24.0f), 12.0f, 0x000000D0u);
        text_at(L_TOAST, 320.0f, y, 11.0f * ts, COL_ACCENT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, text);
    }
    f32 fade = 1.0f - bmf_saturatef(p->screen_age * 6.0f);
    if (fade > 0.0f && s->overlay == OVERLAY_NONE)
        bmf_draw_rect(L_FADE, bmf_v2_make(320.0f, 180.0f), bmf_v2_make(CANVAS_W * 3.0f, CANVAS_H * 3.0f), 0.0f, color_alpha(COL_BG, fade));
    (void)r;
}

// ---------------------------------------------------------------- the game
static const bmf_game_desc game_desc = {
    .api_version = BMF_API_VERSION,
    .name = "gyrewatch",
    .state_size = (i32)sizeof(game_state),
    .state_layout_hash = 0xa12aa3438ec81a63ull,   // of game_fields; a debug run with a stale value prints the right one
    .tick_rate = 60,
    // Sized from `mem` and `profile` over the golden replays at 1280x720: level high water 780 KB
    // (the baked sounds), instances_max 4 882 (combat: stars, glyph strokes, particles); the frame
    // arena also holds init's texgen images (about 0.5 MB). Scratch and permanent are unused. About
    // 2x headroom each.
    .memory = {
        .permanent = 64 * 1024,
        .level = 1536 * 1024,
        .frame = 2560 * 1024,
        .scratch = 64 * 1024,
        .max_draw_instances = 10240,
    },
    .fields = game_fields,
    .field_count = (i32)(sizeof game_fields / sizeof game_fields[0]),
    .actions = game_actions,
    .action_count = (i32)(sizeof game_actions / sizeof game_actions[0]),
    .zone_names = game_zone_names,
    .zone_name_count = (i32)(sizeof game_zone_names / sizeof game_zone_names[0]),
    .init = game_init,
    .tick = game_tick,
    .draw = game_draw,
    .present_size = (i32)sizeof(present_state),
    .present_fields = present_fields,
    .present_field_count = (i32)(sizeof present_fields / sizeof present_fields[0]),
    .present = game_present,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &game_desc; }
