// games/emberdeck: a menu-heavy deck-building card game (task 2-12, built from the public docs).
//
// A run is three fights (two foes, then the Ashen Warden). Each turn you get 3 energy and draw 5
// cards; play cards on the foe (attacks, block, heals, statuses), then end the turn and the foe
// does what its intent shows. After a won fight pick one of three reward cards (or rest). Winning
// a run unlocks new cards for the deck builder; the daily run uses a seed and deck made from the
// UTC date. The profile (unlocks, deck, settings) and an in-progress run are saved.
//
// Screens: title, deck builder (scrollable card list + detail panel), settings (bus volumes, text
// size, colour-blind palette), battle (hand, foe, detail panel, pause menu), reward, summary;
// confirmation dialogs over them. Every screen works with keys/gamepad (focus + confirm + back),
// mouse (hover, click, drag, the wheel scrolls the list) and touch (tap to focus, tap again to use, drag a card up to play it,
// drag the list to scroll).
//
// UI model: all UI state (screen, focus, scroll, drag) is simulation state, changed only in tick
// from bmf_input; widget rectangles come from one layout function (ui_build) that tick (hit tests,
// navigation) and present/draw (rendering) share. Layout is in a fixed 640 x 360 canvas fitted into
// the view; tick maps pointer.screen into the canvas from the recorded in->view_width/height.
// Animations (focus cursor, hand lift, popups, smoothed bars and scroll) live in the presentation
// block, advanced by game_present.
//
// bmf-lint: sim

#include "bmf.h"

// ---------------------------------------------------------------- constants
enum {
    CARD_KIND_COUNT = 18,
    CARD_START_UNLOCKED = 8,   // cards 0..7 are unlocked in a new profile
    HAND_MAX = 10,
    RUN_MAX_DECK = 40,
    DECK_MIN = 8,
    DECK_MAX = 16,
    DECK_COPY_MAX = 4,
    RUN_FIGHTS = 3,
    HAND_DRAW = 5,
    PLAYER_ENERGY = 3,
    PLAYER_MAX_HP = 50,
    REWARD_CHOICES = 3,
    REST_HEAL = 8,
    UI_MAX_WIDGETS = 48,
    POPUP_MAX = 16,
    TEXT_MAX_LINES = 12,
    VOLUME_STEPS = 10,
};

static const f32 CANVAS_W = 640.0f;
static const f32 CANVAS_H = 360.0f;
static const f32 PLAY_LINE_Y = 228.0f;      // a card dragged above this line and released is played
static const f32 DRAG_THRESHOLD = 6.0f;     // canvas units a press moves before it is a drag
static const f32 NAV_REPEAT_DELAY = 0.30f;  // seconds a direction is held before it repeats
static const f32 NAV_REPEAT_PERIOD = 0.09f; // seconds between repeats
static const f32 TOAST_SECONDS = 1.6f;

static const u32 SAVE_MAGIC = 0x4B444D45u;  // "EMDK"
static const u32 SAVE_VERSION = 1u;

// ---------------------------------------------------------------- cards
enum { CARD_TYPE_ATTACK = 0, CARD_TYPE_SKILL = 1, CARD_TYPE_POWER = 2 };
enum { ICON_SWORD = 0, ICON_SHIELD, ICON_HEART, ICON_CARDS, ICON_UP, ICON_DOWN, ICON_BOLT };

typedef struct card_def {
    const char* name;
    const char* short_text;   // the line on a small card
    const char* text;         // the full rules text
    i32 type, icon, cost;
    i32 damage, hits, block, heal, draw, energy, weak, vulnerable, strength, self_damage;
} card_def;

static const card_def CARDS[CARD_KIND_COUNT] = {
    { .name = "Strike", .short_text = "6 DMG", .text = "Deal 6 damage.", .type = CARD_TYPE_ATTACK, .icon = ICON_SWORD, .cost = 1, .damage = 6, .hits = 1 },
    { .name = "Guard", .short_text = "5 BLK", .text = "Gain 5 block.", .type = CARD_TYPE_SKILL, .icon = ICON_SHIELD, .cost = 1, .block = 5 },
    { .name = "Ember Bolt", .short_text = "12 DMG", .text = "Deal 12 damage.", .type = CARD_TYPE_ATTACK, .icon = ICON_SWORD, .cost = 2, .damage = 12, .hits = 1 },
    { .name = "Mend", .short_text = "+5 HP", .text = "Heal 5 HP.", .type = CARD_TYPE_SKILL, .icon = ICON_HEART, .cost = 1, .heal = 5 },
    { .name = "Spark", .short_text = "3 DMG", .text = "Deal 3 damage. Costs nothing.", .type = CARD_TYPE_ATTACK, .icon = ICON_BOLT, .cost = 0, .damage = 3, .hits = 1 },
    { .name = "Focus", .short_text = "DRAW 2", .text = "Draw 2 cards.", .type = CARD_TYPE_SKILL, .icon = ICON_CARDS, .cost = 0, .draw = 2 },
    { .name = "Bulwark", .short_text = "12 BLK", .text = "Gain 12 block.", .type = CARD_TYPE_SKILL, .icon = ICON_SHIELD, .cost = 2, .block = 12 },
    { .name = "Twin Cut", .short_text = "4 x2", .text = "Deal 4 damage twice.", .type = CARD_TYPE_ATTACK, .icon = ICON_SWORD, .cost = 1, .damage = 4, .hits = 2 },
    { .name = "Kindle", .short_text = "+1 EN", .text = "Gain 1 energy. Lose 2 HP (never below 1).", .type = CARD_TYPE_SKILL, .icon = ICON_BOLT, .cost = 0, .energy = 1, .self_damage = 2 },
    { .name = "Riposte", .short_text = "4 BLK 5 DMG", .text = "Gain 4 block. Deal 5 damage.", .type = CARD_TYPE_ATTACK, .icon = ICON_SWORD, .cost = 1, .damage = 5, .hits = 1, .block = 4 },
    { .name = "Siphon", .short_text = "8 DMG +4 HP", .text = "Deal 8 damage. Heal 4 HP.", .type = CARD_TYPE_ATTACK, .icon = ICON_HEART, .cost = 2, .damage = 8, .hits = 1, .heal = 4 },
    { .name = "Hex Ward", .short_text = "3 BLK WEAK 2", .text = "Gain 3 block. Apply 2 Weak.", .type = CARD_TYPE_SKILL, .icon = ICON_DOWN, .cost = 1, .block = 3, .weak = 2 },
    { .name = "Expose", .short_text = "VULN 2", .text = "Apply 2 Vulnerable. Draw 1 card.", .type = CARD_TYPE_SKILL, .icon = ICON_DOWN, .cost = 1, .vulnerable = 2, .draw = 1 },
    { .name = "Rally", .short_text = "+2 STR", .text = "Gain 2 Strength.", .type = CARD_TYPE_POWER, .icon = ICON_UP, .cost = 1, .strength = 2 },
    { .name = "Cinder Storm", .short_text = "6 x3", .text = "Deal 6 damage 3 times.", .type = CARD_TYPE_ATTACK, .icon = ICON_SWORD, .cost = 3, .damage = 6, .hits = 3 },
    { .name = "Bastion", .short_text = "6 BLK DRAW", .text = "Gain 6 block. Draw 1 card.", .type = CARD_TYPE_SKILL, .icon = ICON_SHIELD, .cost = 1, .block = 6, .draw = 1 },
    { .name = "Second Wind", .short_text = "+4 HP 4 BLK", .text = "Heal 4 HP. Gain 4 block.", .type = CARD_TYPE_SKILL, .icon = ICON_HEART, .cost = 1, .heal = 4, .block = 4 },
    { .name = "Overload", .short_text = "20 DMG", .text = "Deal 20 damage. Lose 4 HP (never below 1).", .type = CARD_TYPE_ATTACK, .icon = ICON_BOLT, .cost = 2, .damage = 20, .hits = 1, .self_damage = 4 },
};

// The default starting deck (counts per card kind).
static const i32 DEFAULT_DECK[CARD_KIND_COUNT] = { 4, 4, 0, 0, 1, 1 };

// ---------------------------------------------------------------- foes
enum { INTENT_ATTACK = 0, INTENT_BLOCK = 1, INTENT_BUFF = 2, INTENT_HEX = 3 };

typedef struct intent_def { i32 kind, value, hits; } intent_def;

typedef struct enemy_def {
    const char* name;
    const char* lore;
    i32 hp;
    bmf_color color;
    i32 pattern_len;
    intent_def pattern[4];
} enemy_def;

enum { ENEMY_NORMAL_COUNT = 4, ENEMY_BOSS = 4, ENEMY_KIND_COUNT = 5 };

static const enemy_def ENEMIES[ENEMY_KIND_COUNT] = {
    { "Gnasher", "A soot hound that bites twice as often as it thinks.", 30, 0xC8784AFF, 3,
      { { INTENT_ATTACK, 8, 1 }, { INTENT_ATTACK, 5, 2 }, { INTENT_BLOCK, 6, 0 } } },
    { "Mirelurk", "It hides in its shell, then hexes you from inside.", 34, 0x5E9C7AFF, 3,
      { { INTENT_BLOCK, 8, 0 }, { INTENT_ATTACK, 9, 1 }, { INTENT_HEX, 2, 0 } } },
    { "Thornling", "Grows sharper every time you look away.", 26, 0x9C6BC8FF, 3,
      { { INTENT_BUFF, 2, 0 }, { INTENT_ATTACK, 6, 1 }, { INTENT_ATTACK, 3, 3 } } },
    { "Cinder Imp", "Small, fast and very fond of fire.", 28, 0xE0A040FF, 3,
      { { INTENT_ATTACK, 4, 2 }, { INTENT_ATTACK, 9, 1 }, { INTENT_BLOCK, 5, 0 } } },
    { "Ashen Warden", "Keeper of the last ember. It does not forgive.", 64, 0xB04A4AFF, 4,
      { { INTENT_ATTACK, 12, 1 }, { INTENT_BLOCK, 12, 0 }, { INTENT_ATTACK, 5, 3 }, { INTENT_BUFF, 3, 0 } } },
};

// ---------------------------------------------------------------- screens, widgets, messages
enum { SCREEN_TITLE = 0, SCREEN_BUILDER = 1, SCREEN_SETTINGS = 2, SCREEN_BATTLE = 3, SCREEN_REWARD = 4, SCREEN_SUMMARY = 5 };
enum { OVERLAY_NONE = 0, OVERLAY_PAUSE = 1, OVERLAY_CONFIRM = 2 };
enum { CONFIRM_NONE = 0, CONFIRM_NEW_RUN = 1, CONFIRM_DAILY_RUN = 2, CONFIRM_SAVE_QUIT = 3, CONFIRM_ABANDON = 4, CONFIRM_RESET_PROFILE = 5 };

enum {
    W_NONE = 0,
    W_TITLE_CONTINUE = 1, W_TITLE_NEW = 2, W_TITLE_DAILY = 3, W_TITLE_DECK = 4, W_TITLE_SETTINGS = 5,
    W_BUILD_ROW = 10, W_BUILD_DONE = 11, W_BUILD_DEFAULT = 12,
    W_SET_SFX = 20, W_SET_MUSIC = 21, W_SET_TEXT = 22, W_SET_PALETTE = 23, W_SET_RESET = 24, W_SET_BACK = 25,
    W_HAND_CARD = 30, W_END_TURN = 31, W_ENEMY = 32, W_PAUSE = 33,
    W_PAUSE_RESUME = 40, W_PAUSE_SETTINGS = 41, W_PAUSE_SAVE_QUIT = 42, W_PAUSE_ABANDON = 43,
    W_CONFIRM_YES = 50, W_CONFIRM_NO = 51,
    W_REWARD_CARD = 60, W_REWARD_SKIP = 61,
    W_SUMMARY_CONTINUE = 70,
};
enum { WF_DISABLED = 1, WF_ADJUST = 2, WF_LIST = 4, WF_LOCKED = 8 };
enum { DIR_NONE = 0, DIR_UP = 1, DIR_DOWN = 2, DIR_LEFT = 3, DIR_RIGHT = 4 };

enum {
    TOAST_NONE = 0, TOAST_NO_ENERGY, TOAST_DECK_MIN, TOAST_DECK_MAX, TOAST_COPY_MAX, TOAST_LOCKED,
    TOAST_SAVED, TOAST_NO_DAILY, TOAST_PROFILE_RESET, TOAST_COUNT
};
static const char* const TOAST_TEXT[TOAST_COUNT] = {
    "", "Not enough energy", "A deck needs at least 8 cards", "A deck holds at most 16 cards",
    "At most 4 copies of a card", "Locked: win runs to unlock it", "Run saved", "Daily run needs today's date",
    "Profile reset",
};

// ---------------------------------------------------------------- sounds (procedural, bound in init)
enum { SND_MOVE = 1, SND_CONFIRM, SND_BACK, SND_DENIED, SND_ATTACK, SND_HURT, SND_BLOCK, SND_HEAL, SND_WIN, SND_LOSE, SND_NOTE, SND_TURN };

// ---------------------------------------------------------------- state
// The profile and the run are saved as they are (plain integers, no pointers), behind a header.
typedef struct profile_state {
    i32 runs_started, runs_won, runs_lost, fights_won;
    u32 unlocked;                       // bit per card kind
    i32 daily_day, daily_result;        // the last daily run: its day and result (1 won, 2 lost)
    i32 sfx_volume, music_volume;       // 0..VOLUME_STEPS
    i32 text_size;                      // 0 small, 1 normal, 2 large
    i32 palette;                        // 0 standard, 1 colour-blind
    i32 deck_counts[CARD_KIND_COUNT];   // the builder deck
} profile_state;

typedef struct run_state {
    bmf_rng rng;
    i32 active;                         // a run is in progress (resumable)
    i32 daily, day;
    i32 phase;                          // SCREEN_BATTLE or SCREEN_REWARD while active
    i32 result;                         // 0 none, 1 won, 2 lost (kept after the run for the summary)
    i32 fight_index, fight_count;
    i32 player_hp, player_max_hp, player_block, player_energy, player_strength, player_weak;
    i32 enemy_kind, enemy_hp, enemy_max_hp, enemy_block, enemy_strength, enemy_weak, enemy_vulnerable, enemy_step;
    i32 intent_kind, intent_value, intent_hits;
    i32 turn;
    i32 deck_count, draw_count, hand_count, discard_count;
    u8 deck[RUN_MAX_DECK];
    u8 draw_pile[RUN_MAX_DECK];
    u8 discard[RUN_MAX_DECK];
    u8 hand[HAND_MAX];
    u8 reward[REWARD_CHOICES];
    u8 reserved[3];
    i32 turns_total, damage_dealt, damage_taken, cards_played, fights_won, unlocked_count;
    i32 unlocked_cards[4];              // cards this run unlocked (summary)
} run_state;

typedef struct save_file {
    u32 magic, version;
    i32 size;
    u32 checksum;                       // low 32 bits of bmf_hash over profile and run
    profile_state profile;
    run_state run;
} save_file;

typedef struct game_state {
    u64 base_seed;
    i32 utc_day;                        // from bmf_utc_day in init (0 = unknown)
    i32 load_result;                    // 0 no save, 1 loaded, 2 rejected (bad or other version)
    i32 save_requests;                  // bmf_save_write calls (not their result: replays do not write)
    i32 screen, overlay, confirm_kind, confirm_return_overlay, settings_return;
    i32 focus_id, focus_arg;
    i32 focus_before_id, focus_before_arg;   // restored when an overlay closes
    i32 builder_scroll;                 // canvas units
    i32 nav_dir, nav_hold_ticks;
    i32 press_active, press_widget, press_arg, press_was_focused, press_in_list, press_scroll, dragging;
    u32 press_pointer;
    bmf_v2 press_pos, drag_pos, mouse_last;
    i32 toast, toast_ticks;
    i32 actions;                        // UI activations (for tests)
    profile_state profile;
    run_state run;
} game_state;

static const bmf_field game_fields[] = {
    { "utc_day", BMF_FIELD_I32, offsetof(game_state, utc_day), 1, 0 },
    { "load_result", BMF_FIELD_I32, offsetof(game_state, load_result), 1, 0 },
    { "save_requests", BMF_FIELD_I32, offsetof(game_state, save_requests), 1, 0 },
    { "screen", BMF_FIELD_I32, offsetof(game_state, screen), 1, 0 },
    { "overlay", BMF_FIELD_I32, offsetof(game_state, overlay), 1, 0 },
    { "confirm_kind", BMF_FIELD_I32, offsetof(game_state, confirm_kind), 1, 0 },
    { "focus_id", BMF_FIELD_I32, offsetof(game_state, focus_id), 1, 0 },
    { "focus_arg", BMF_FIELD_I32, offsetof(game_state, focus_arg), 1, 0 },
    { "builder_scroll", BMF_FIELD_I32, offsetof(game_state, builder_scroll), 1, 0 },
    { "dragging", BMF_FIELD_I32, offsetof(game_state, dragging), 1, 0 },
    { "toast", BMF_FIELD_I32, offsetof(game_state, toast), 1, 0 },
    { "actions", BMF_FIELD_I32, offsetof(game_state, actions), 1, 0 },
    { "profile.runs_started", BMF_FIELD_I32, offsetof(game_state, profile.runs_started), 1, 0 },
    { "profile.runs_won", BMF_FIELD_I32, offsetof(game_state, profile.runs_won), 1, 0 },
    { "profile.runs_lost", BMF_FIELD_I32, offsetof(game_state, profile.runs_lost), 1, 0 },
    { "profile.unlocked", BMF_FIELD_U32, offsetof(game_state, profile.unlocked), 1, 0 },
    { "profile.daily_day", BMF_FIELD_I32, offsetof(game_state, profile.daily_day), 1, 0 },
    { "profile.daily_result", BMF_FIELD_I32, offsetof(game_state, profile.daily_result), 1, 0 },
    { "profile.sfx_volume", BMF_FIELD_I32, offsetof(game_state, profile.sfx_volume), 1, 0 },
    { "profile.music_volume", BMF_FIELD_I32, offsetof(game_state, profile.music_volume), 1, 0 },
    { "profile.text_size", BMF_FIELD_I32, offsetof(game_state, profile.text_size), 1, 0 },
    { "profile.palette", BMF_FIELD_I32, offsetof(game_state, profile.palette), 1, 0 },
    { "profile.deck_counts", BMF_FIELD_I32, offsetof(game_state, profile.deck_counts), CARD_KIND_COUNT, 0 },
    { "run.rng", BMF_FIELD_RNG, offsetof(game_state, run.rng), 1, 0 },
    { "run.active", BMF_FIELD_I32, offsetof(game_state, run.active), 1, 0 },
    { "run.daily", BMF_FIELD_I32, offsetof(game_state, run.daily), 1, 0 },
    { "run.day", BMF_FIELD_I32, offsetof(game_state, run.day), 1, 0 },
    { "run.phase", BMF_FIELD_I32, offsetof(game_state, run.phase), 1, 0 },
    { "run.result", BMF_FIELD_I32, offsetof(game_state, run.result), 1, 0 },
    { "run.fight_index", BMF_FIELD_I32, offsetof(game_state, run.fight_index), 1, 0 },
    { "run.player_hp", BMF_FIELD_I32, offsetof(game_state, run.player_hp), 1, 0 },
    { "run.player_block", BMF_FIELD_I32, offsetof(game_state, run.player_block), 1, 0 },
    { "run.player_energy", BMF_FIELD_I32, offsetof(game_state, run.player_energy), 1, 0 },
    { "run.player_strength", BMF_FIELD_I32, offsetof(game_state, run.player_strength), 1, 0 },
    { "run.player_weak", BMF_FIELD_I32, offsetof(game_state, run.player_weak), 1, 0 },
    { "run.enemy_kind", BMF_FIELD_I32, offsetof(game_state, run.enemy_kind), 1, 0 },
    { "run.enemy_hp", BMF_FIELD_I32, offsetof(game_state, run.enemy_hp), 1, 0 },
    { "run.enemy_block", BMF_FIELD_I32, offsetof(game_state, run.enemy_block), 1, 0 },
    { "run.intent_kind", BMF_FIELD_I32, offsetof(game_state, run.intent_kind), 1, 0 },
    { "run.intent_value", BMF_FIELD_I32, offsetof(game_state, run.intent_value), 1, 0 },
    { "run.turn", BMF_FIELD_I32, offsetof(game_state, run.turn), 1, 0 },
    { "run.deck_count", BMF_FIELD_I32, offsetof(game_state, run.deck_count), 1, 0 },
    { "run.draw_count", BMF_FIELD_I32, offsetof(game_state, run.draw_count), 1, 0 },
    { "run.hand_count", BMF_FIELD_I32, offsetof(game_state, run.hand_count), 1, 0 },
    { "run.discard_count", BMF_FIELD_I32, offsetof(game_state, run.discard_count), 1, 0 },
    { "run.hand", BMF_FIELD_U8, offsetof(game_state, run.hand), HAND_MAX, "run.hand_count" },
    { "run.deck", BMF_FIELD_U8, offsetof(game_state, run.deck), RUN_MAX_DECK, "run.deck_count" },
    { "run.reward", BMF_FIELD_U8, offsetof(game_state, run.reward), REWARD_CHOICES, 0 },
    { "run.cards_played", BMF_FIELD_I32, offsetof(game_state, run.cards_played), 1, 0 },
    { "run.damage_dealt", BMF_FIELD_I32, offsetof(game_state, run.damage_dealt), 1, 0 },
    { "run.fights_won", BMF_FIELD_I32, offsetof(game_state, run.fights_won), 1, 0 },
};

// ---------------------------------------------------------------- presentation block
typedef struct present_state {
    i32 initialized;
    f32 time;                           // seconds since start
    i32 last_screen, last_overlay;
    f32 screen_age;                     // seconds since the screen or overlay changed
    bmf_rect focus_rect;                // the animated focus cursor
    f32 scroll;                         // displayed builder scroll
    f32 hand_lift[HAND_MAX];            // 0..1 per hand slot
    f32 enemy_hp_shown, player_hp_shown;
    f32 enemy_hurt, player_hurt;        // 1 -> 0 after a hit (shake and flash)
    i32 seen_key, seen_enemy_hp, seen_player_hp, seen_enemy_block, seen_player_block, seen_turn;
    f32 turn_banner;                    // seconds since the player's turn started
    i32 popup_count;
    bmf_v2 popup_pos[POPUP_MAX];
    f32 popup_age[POPUP_MAX];
    i32 popup_value[POPUP_MAX];
    i32 popup_kind[POPUP_MAX];          // 0 damage, 1 heal, 2 block
} present_state;

static const bmf_field present_fields[] = {
    { "time", BMF_FIELD_F32, offsetof(present_state, time), 1, 0 },
    { "screen_age", BMF_FIELD_F32, offsetof(present_state, screen_age), 1, 0 },
    { "focus_rect", BMF_FIELD_V4, offsetof(present_state, focus_rect), 1, 0 },
    { "scroll", BMF_FIELD_F32, offsetof(present_state, scroll), 1, 0 },
    { "popup_count", BMF_FIELD_I32, offsetof(present_state, popup_count), 1, 0 },
};

// ---------------------------------------------------------------- input
// Button bits in table order (BUTTON actions only).
enum { BTN_UP = 0, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_CONFIRM, BTN_BACK, BTN_END_TURN, BTN_PAGE_UP, BTN_PAGE_DOWN, BTN_MENU, BTN_WHEEL_UP, BTN_WHEEL_DOWN };
enum { AXIS_STICK = 0 };

static const bmf_action game_actions[] = {
    { "up", BMF_ACTION_BUTTON, { BMF_KEY_UP, BMF_KEY_W, BMF_PAD_DPAD_UP } },
    { "down", BMF_ACTION_BUTTON, { BMF_KEY_DOWN, BMF_KEY_S, BMF_PAD_DPAD_DOWN } },
    { "left", BMF_ACTION_BUTTON, { BMF_KEY_LEFT, BMF_KEY_A, BMF_PAD_DPAD_LEFT } },
    { "right", BMF_ACTION_BUTTON, { BMF_KEY_RIGHT, BMF_KEY_D, BMF_PAD_DPAD_RIGHT } },
    { "confirm", BMF_ACTION_BUTTON, { BMF_KEY_ENTER, BMF_KEY_SPACE, BMF_KEY_KP_ENTER, BMF_PAD_A } },
    { "back", BMF_ACTION_BUTTON, { BMF_KEY_ESCAPE, BMF_KEY_BACKSPACE, BMF_PAD_B } },
    { "end_turn", BMF_ACTION_BUTTON, { BMF_KEY_E, BMF_PAD_Y } },
    { "page_up", BMF_ACTION_BUTTON, { BMF_KEY_PAGE_UP, BMF_PAD_LEFT_SHOULDER } },
    { "page_down", BMF_ACTION_BUTTON, { BMF_KEY_PAGE_DOWN, BMF_PAD_RIGHT_SHOULDER } },
    { "menu", BMF_ACTION_BUTTON, { BMF_KEY_P, BMF_PAD_START } },
    { "wheel_up", BMF_ACTION_BUTTON, { BMF_MOUSE_WHEEL_UP } },       // one press per notch
    { "wheel_down", BMF_ACTION_BUTTON, { BMF_MOUSE_WHEEL_DOWN } },
    { "stick", BMF_ACTION_AXIS2, { BMF_PAD_LEFT_STICK } },
    { "pointer", BMF_ACTION_POINTER, { 0 } },
};

// ---------------------------------------------------------------- small helpers
static inline bmf_str str_c(const char* text) { return bmf_str_from_cstr(text); }

static f32 text_scale(const game_state* s) {
    static const f32 scales[3] = { 0.85f, 1.0f, 1.2f };
    return scales[bmf_clamp_i32(s->profile.text_size, 0, 2)];
}

static i32 deck_total(const profile_state* p) {
    i32 total = 0;
    for (i32 i = 0; i < CARD_KIND_COUNT; i++) total += p->deck_counts[i];
    return total;
}

static b32 card_unlocked(const profile_state* p, i32 kind) { return (p->unlocked >> kind) & 1u; }

static i32 unlocked_count(const profile_state* p) {
    i32 n = 0;
    for (i32 i = 0; i < CARD_KIND_COUNT; i++) n += card_unlocked(p, i) ? 1 : 0;
    return n;
}

static void profile_defaults(profile_state* p, b32 keep_settings) {
    i32 sfx = p->sfx_volume, music = p->music_volume, text = p->text_size, palette = p->palette;
    profile_state fresh = { 0 };
    *p = fresh;
    p->unlocked = (1u << CARD_START_UNLOCKED) - 1u;
    for (i32 i = 0; i < CARD_KIND_COUNT; i++) p->deck_counts[i] = DEFAULT_DECK[i];
    p->sfx_volume = 8;
    p->music_volume = 5;
    p->text_size = 1;
    p->palette = 0;
    if (keep_settings) {
        p->sfx_volume = sfx;
        p->music_volume = music;
        p->text_size = text;
        p->palette = palette;
    }
}

// Volume 0..1 of a settings step.
static f32 volume_of(i32 steps) { return (f32)bmf_clamp_i32(steps, 0, VOLUME_STEPS) / (f32)VOLUME_STEPS; }

static void sfx(bmf_ctx* cx, u32 sound, f32 volume, f32 pitch) {
    bmf_sfx_play_ex(cx, sound, volume, 0.0f, pitch, BMF_SFX_BUS_SFX);
}

static void toast(game_state* s, bmf_ctx* cx, i32 which) {
    s->toast = which;
    s->toast_ticks = bmf_f32_to_i32(TOAST_SECONDS * (f32)cx->tick_rate);
}

// ---------------------------------------------------------------- saving
static u32 save_checksum(const save_file* f) {
    bmf_hasher h;
    bmf_hasher_init(&h, 0x5EEDu);
    bmf_hasher_update(&h, &f->profile, (i64)sizeof f->profile);
    bmf_hasher_update(&h, &f->run, (i64)sizeof f->run);
    return (u32)bmf_hasher_final(&h);
}

// Writes the profile and the run (on events only: leaving the builder or settings, starting a
// fight, save and quit, the end of a run).
static void game_save(bmf_ctx* cx, game_state* s) {
    save_file f;
    f.magic = SAVE_MAGIC;
    f.version = SAVE_VERSION;
    f.size = (i32)sizeof f;
    f.profile = s->profile;
    f.run = s->run;
    f.checksum = save_checksum(&f);
    bmf_save_write(cx, &f, (i32)sizeof f);   // the result is not kept: replays do not write
    s->save_requests++;
}

// Reads the save in init: 1 when loaded, 2 when rejected (another version or damaged), 0 none.
static i32 game_load(bmf_ctx* cx, game_state* s) {
    save_file f;
    i32 size = bmf_save_read(cx, &f, (i32)sizeof f);
    if (size == 0) return 0;
    if (size != (i32)sizeof f || f.magic != SAVE_MAGIC || f.size != (i32)sizeof f) return 2;
    if (f.version != SAVE_VERSION) return 2;   // version 1 is the only format so far; migrate here
    if (f.checksum != save_checksum(&f)) return 2;
    s->profile = f.profile;
    s->run = f.run;
    // Keep loaded values in range so a hand-edited file cannot index out of the tables.
    profile_state* p = &s->profile;
    p->sfx_volume = bmf_clamp_i32(p->sfx_volume, 0, VOLUME_STEPS);
    p->music_volume = bmf_clamp_i32(p->music_volume, 0, VOLUME_STEPS);
    p->text_size = bmf_clamp_i32(p->text_size, 0, 2);
    p->palette = bmf_clamp_i32(p->palette, 0, 1);
    for (i32 i = 0; i < CARD_KIND_COUNT; i++) p->deck_counts[i] = card_unlocked(p, i) ? bmf_clamp_i32(p->deck_counts[i], 0, DECK_COPY_MAX) : 0;
    if (deck_total(p) < DECK_MIN || deck_total(p) > DECK_MAX)
        for (i32 i = 0; i < CARD_KIND_COUNT; i++) p->deck_counts[i] = DEFAULT_DECK[i];
    run_state* r = &s->run;
    b32 run_ok = r->deck_count > 0 && r->deck_count <= RUN_MAX_DECK && r->draw_count >= 0 && r->draw_count <= RUN_MAX_DECK &&
                 r->discard_count >= 0 && r->discard_count <= RUN_MAX_DECK && r->hand_count >= 0 && r->hand_count <= HAND_MAX &&
                 r->enemy_kind >= 0 && r->enemy_kind < ENEMY_KIND_COUNT;
    if (!run_ok) r->active = 0;
    return 1;
}

// ---------------------------------------------------------------- run simulation
static void run_shuffle(bmf_rng* rng, u8* cards, i32 count) {
    for (i32 i = count - 1; i > 0; i--) {
        i32 j = bmf_rng_range_i32(rng, 0, i);
        u8 t = cards[i];
        cards[i] = cards[j];
        cards[j] = t;
    }
}

static void run_draw(run_state* r, i32 count) {
    for (i32 k = 0; k < count; k++) {
        if (r->hand_count >= HAND_MAX) return;
        if (r->draw_count == 0) {
            if (r->discard_count == 0) return;
            for (i32 i = 0; i < r->discard_count; i++) r->draw_pile[i] = r->discard[i];
            r->draw_count = r->discard_count;
            r->discard_count = 0;
            run_shuffle(&r->rng, r->draw_pile, r->draw_count);
        }
        r->hand[r->hand_count++] = r->draw_pile[--r->draw_count];
    }
}

static void run_plan_enemy(run_state* r) {
    const enemy_def* e = &ENEMIES[r->enemy_kind];
    const intent_def* intent = &e->pattern[r->enemy_step % e->pattern_len];
    r->enemy_step++;
    r->intent_kind = intent->kind;
    r->intent_value = intent->value;
    r->intent_hits = intent->hits;
}

// Damage of one hit after strength and statuses (integer math).
static i32 run_hit_damage(i32 base, i32 strength, i32 attacker_weak, i32 target_vulnerable) {
    i32 damage = base + strength;
    if (damage < 0) damage = 0;
    if (attacker_weak > 0) damage = damage * 3 / 4;
    if (target_vulnerable > 0) damage = damage * 3 / 2;
    return damage;
}

static void run_start_player_turn(bmf_ctx* cx, run_state* r) {
    r->turn++;
    r->turns_total++;
    r->player_block = 0;
    r->player_energy = PLAYER_ENERGY;
    run_draw(r, HAND_DRAW);
    run_plan_enemy(r);
    sfx(cx, SND_TURN, 0.5f, 1.0f);
}

static void run_begin_fight(bmf_ctx* cx, run_state* r) {
    if (r->fight_index >= r->fight_count - 1) {
        r->enemy_kind = ENEMY_BOSS;
    } else {
        i32 previous = r->fight_index > 0 ? r->enemy_kind : -1;
        i32 kind = bmf_rng_range_i32(&r->rng, 0, ENEMY_NORMAL_COUNT - 1);
        if (kind == previous) kind = (kind + 1) % ENEMY_NORMAL_COUNT;
        r->enemy_kind = kind;
    }
    const enemy_def* e = &ENEMIES[r->enemy_kind];
    r->enemy_max_hp = e->hp + r->fight_index * 3;
    r->enemy_hp = r->enemy_max_hp;
    r->enemy_block = 0;
    r->enemy_strength = 0;
    r->enemy_weak = 0;
    r->enemy_vulnerable = 0;
    r->enemy_step = bmf_rng_range_i32(&r->rng, 0, e->pattern_len - 1);
    r->player_strength = 0;
    r->player_weak = 0;
    for (i32 i = 0; i < r->deck_count; i++) r->draw_pile[i] = r->deck[i];
    r->draw_count = r->deck_count;
    r->hand_count = 0;
    r->discard_count = 0;
    run_shuffle(&r->rng, r->draw_pile, r->draw_count);
    r->turn = 0;
    r->phase = SCREEN_BATTLE;
    run_start_player_turn(cx, r);
}

static void ui_set_focus(game_state* s, i32 id, i32 arg) {
    s->focus_id = id;
    s->focus_arg = arg;
}

static void game_go(game_state* s, i32 screen, i32 focus_id, i32 focus_arg) {
    s->screen = screen;
    s->overlay = OVERLAY_NONE;
    s->confirm_kind = CONFIRM_NONE;
    s->press_active = 0;
    s->dragging = 0;
    ui_set_focus(s, focus_id, focus_arg);
}

static void run_start(bmf_ctx* cx, game_state* s, b32 daily) {
    run_state fresh = { 0 };
    s->run = fresh;
    run_state* r = &s->run;
    profile_state* p = &s->profile;
    r->active = 1;
    r->daily = daily;
    r->day = daily ? s->utc_day : 0;
    if (daily) {
        // The daily seed and deck depend only on the date: everyone gets the same run.
        bmf_rng_seed(&r->rng, bmf_hash(&s->utc_day, (i64)sizeof s->utc_day, 0xDA117u), 7);
        for (i32 i = 0; i < 3; i++) r->deck[r->deck_count++] = 0;   // Strike
        for (i32 i = 0; i < 3; i++) r->deck[r->deck_count++] = 1;   // Guard
        for (i32 i = 0; i < 4; i++) {
            i32 kind = bmf_rng_range_i32(&r->rng, 2, CARD_KIND_COUNT - 1);
            r->deck[r->deck_count++] = (u8)kind;
        }
    } else {
        u64 mix[2] = { s->base_seed, (u64)p->runs_started };
        bmf_rng_seed(&r->rng, bmf_hash(mix, (i64)sizeof mix, 0xE3BE7u), 5);
        for (i32 kind = 0; kind < CARD_KIND_COUNT; kind++)
            for (i32 c = 0; c < p->deck_counts[kind] && r->deck_count < RUN_MAX_DECK; c++) r->deck[r->deck_count++] = (u8)kind;
    }
    r->player_max_hp = PLAYER_MAX_HP;
    r->player_hp = PLAYER_MAX_HP;
    r->fight_count = RUN_FIGHTS;
    r->fight_index = 0;
    p->runs_started++;
    run_begin_fight(cx, r);
    game_go(s, SCREEN_BATTLE, W_HAND_CARD, 0);
    game_save(cx, s);
    sfx(cx, SND_CONFIRM, 0.8f, 1.0f);
}

// Ends the run: profile counters, unlocks, the daily record, the save, the summary screen.
static void run_end(bmf_ctx* cx, game_state* s, b32 won) {
    run_state* r = &s->run;
    profile_state* p = &s->profile;
    r->result = won ? 1 : 2;
    r->active = 0;
    if (won) p->runs_won++; else p->runs_lost++;
    i32 unlocks = won ? 3 : 1;
    r->unlocked_count = 0;
    for (i32 kind = 0; kind < CARD_KIND_COUNT && r->unlocked_count < unlocks; kind++) {
        if (card_unlocked(p, kind)) continue;
        p->unlocked |= 1u << kind;
        r->unlocked_cards[r->unlocked_count++] = kind;
    }
    if (r->daily) {
        // A daily run counts once a day: a win stays a win.
        if (p->daily_day != r->day || p->daily_result != 1) p->daily_result = r->result;
        p->daily_day = r->day;
    }
    r->hand_count = 0;
    game_go(s, SCREEN_SUMMARY, W_SUMMARY_CONTINUE, 0);
    game_save(cx, s);
    sfx(cx, won ? SND_WIN : SND_LOSE, 0.9f, 1.0f);
}

static void run_fight_won(bmf_ctx* cx, game_state* s) {
    run_state* r = &s->run;
    r->fights_won++;
    s->profile.fights_won++;
    for (i32 i = 0; i < r->hand_count; i++) r->discard[r->discard_count++] = r->hand[i];
    r->hand_count = 0;
    if (r->fight_index + 1 >= r->fight_count) {
        run_end(cx, s, 1);
        return;
    }
    // Three different reward cards from the unlocked pool (every card in a daily run).
    i32 pool[CARD_KIND_COUNT];
    i32 pool_count = 0;
    for (i32 kind = 0; kind < CARD_KIND_COUNT; kind++)
        if (r->daily || card_unlocked(&s->profile, kind)) pool[pool_count++] = kind;
    for (i32 i = 0; i < REWARD_CHOICES; i++) {
        i32 pick = bmf_rng_range_i32(&r->rng, i, pool_count - 1);
        i32 t = pool[i];
        pool[i] = pool[pick];
        pool[pick] = t;
        r->reward[i] = (u8)pool[i];
    }
    r->phase = SCREEN_REWARD;
    game_go(s, SCREEN_REWARD, W_REWARD_CARD, 1);
    sfx(cx, SND_WIN, 0.6f, 1.5f);
}

static void run_reward_taken(bmf_ctx* cx, game_state* s, i32 choice) {
    run_state* r = &s->run;
    if (choice >= 0 && r->deck_count < RUN_MAX_DECK) {
        r->deck[r->deck_count++] = r->reward[choice];
    } else {
        r->player_hp = bmf_min_i32(r->player_max_hp, r->player_hp + REST_HEAL);
        sfx(cx, SND_HEAL, 0.8f, 1.0f);
    }
    r->fight_index++;
    run_begin_fight(cx, r);
    game_go(s, SCREEN_BATTLE, W_HAND_CARD, 0);
    game_save(cx, s);   // autosave at the start of every fight
    sfx(cx, SND_CONFIRM, 0.8f, 1.0f);
}

// Plays hand card `index`. Returns 1 when played.
static b32 run_play_card(bmf_ctx* cx, game_state* s, i32 index) {
    run_state* r = &s->run;
    if (index < 0 || index >= r->hand_count) return 0;
    i32 kind = r->hand[index];
    const card_def* d = &CARDS[kind];
    if (d->cost > r->player_energy) {
        toast(s, cx, TOAST_NO_ENERGY);
        sfx(cx, SND_DENIED, 0.8f, 1.0f);
        return 0;
    }
    r->player_energy -= d->cost;
    for (i32 i = index; i < r->hand_count - 1; i++) r->hand[i] = r->hand[i + 1];
    r->hand_count--;
    r->discard[r->discard_count++] = (u8)kind;
    r->cards_played++;
    if (d->block > 0) {
        r->player_block += d->block;
        sfx(cx, SND_BLOCK, 0.7f, 1.0f);
    }
    for (i32 h = 0; h < d->hits; h++) {
        i32 damage = run_hit_damage(d->damage, r->player_strength, r->player_weak, r->enemy_vulnerable);
        i32 absorbed = bmf_min_i32(r->enemy_block, damage);
        r->enemy_block -= absorbed;
        damage -= absorbed;
        damage = bmf_min_i32(damage, r->enemy_hp);
        r->enemy_hp -= damage;
        r->damage_dealt += damage;
    }
    if (d->hits > 0) sfx(cx, SND_ATTACK, 0.8f, d->hits > 1 ? 1.25f : 1.0f);
    if (d->heal > 0) {
        r->player_hp = bmf_min_i32(r->player_max_hp, r->player_hp + d->heal);
        sfx(cx, SND_HEAL, 0.7f, 1.0f);
    }
    r->player_strength += d->strength;
    r->enemy_weak += d->weak;
    r->enemy_vulnerable += d->vulnerable;
    r->player_energy += d->energy;
    if (d->self_damage > 0) r->player_hp = bmf_max_i32(1, r->player_hp - d->self_damage);
    if (d->strength > 0 || d->weak > 0 || d->vulnerable > 0 || d->energy > 0) sfx(cx, SND_CONFIRM, 0.6f, 1.5f);
    run_draw(r, d->draw);
    if (r->enemy_hp <= 0) run_fight_won(cx, s);
    return 1;
}

static void run_end_turn(bmf_ctx* cx, game_state* s) {
    run_state* r = &s->run;
    for (i32 i = 0; i < r->hand_count; i++) r->discard[r->discard_count++] = r->hand[i];
    r->hand_count = 0;
    if (r->player_weak > 0) r->player_weak--;
    // The foe's turn: its old block expires, then it does what its intent said.
    r->enemy_block = 0;
    if (r->intent_kind == INTENT_ATTACK) {
        i32 taken_total = 0;
        for (i32 h = 0; h < r->intent_hits; h++) {
            i32 damage = run_hit_damage(r->intent_value, r->enemy_strength, r->enemy_weak, 0);
            i32 absorbed = bmf_min_i32(r->player_block, damage);
            r->player_block -= absorbed;
            damage -= absorbed;
            damage = bmf_min_i32(damage, r->player_hp);
            r->player_hp -= damage;
            r->damage_taken += damage;
            taken_total += damage;
        }
        sfx(cx, taken_total > 0 ? SND_HURT : SND_BLOCK, 0.9f, 1.0f);
    } else if (r->intent_kind == INTENT_BLOCK) {
        r->enemy_block += r->intent_value;
        sfx(cx, SND_BLOCK, 0.6f, 0.8f);
    } else if (r->intent_kind == INTENT_BUFF) {
        r->enemy_strength += r->intent_value;
        sfx(cx, SND_CONFIRM, 0.6f, 0.7f);
    } else {
        r->player_weak += r->intent_value;
        sfx(cx, SND_DENIED, 0.6f, 1.4f);
    }
    if (r->enemy_weak > 0) r->enemy_weak--;
    if (r->enemy_vulnerable > 0) r->enemy_vulnerable--;
    if (r->player_hp <= 0) {
        run_end(cx, s, 0);
        return;
    }
    run_start_player_turn(cx, r);
    ui_set_focus(s, W_HAND_CARD, 0);
}

// ---------------------------------------------------------------- layout (shared by tick, present and draw)
typedef struct ui_widget {
    bmf_rect rect;
    i32 id, arg, flags;
} ui_widget;

typedef struct ui_layout {
    i32 count;
    ui_widget w[UI_MAX_WIDGETS];
    b32 has_list;
    bmf_rect list_view;       // the clipped, scrollable area (builder)
    f32 list_content;         // height of the whole list
} ui_layout;

static void ui_add(ui_layout* L, f32 x, f32 y, f32 w, f32 h, i32 id, i32 arg, i32 flags) {
    if (L->count >= UI_MAX_WIDGETS) return;
    ui_widget* widget = &L->w[L->count++];
    widget->rect = bmf_rect_make(x, y, w, h);
    widget->id = id;
    widget->arg = arg;
    widget->flags = flags;
}

static f32 builder_row_height(const game_state* s) { return bmf_roundf(26.0f * text_scale(s)); }
static const f32 BUILDER_LIST_X = 20.0f, BUILDER_LIST_Y = 54.0f, BUILDER_LIST_W = 336.0f, BUILDER_LIST_H = 244.0f;

static i32 builder_max_scroll(const game_state* s) {
    f32 content = builder_row_height(s) * (f32)CARD_KIND_COUNT + 4.0f;
    f32 extra = content - BUILDER_LIST_H;
    return extra > 0.0f ? bmf_f32_to_i32(bmf_ceilf(extra)) : 0;
}

// Hand card rectangles: up to HAND_MAX cards fanned out along the bottom.
static const f32 HAND_CARD_W = 78.0f, HAND_CARD_H = 108.0f, HAND_Y = 246.0f;
static bmf_rect hand_card_rect(i32 count, i32 index) {
    f32 spacing = bmf_fminf(86.0f, 430.0f / (f32)bmf_max_i32(count, 1));
    f32 total = spacing * (f32)(count - 1) + HAND_CARD_W;
    f32 x0 = 300.0f - total * 0.5f;
    return bmf_rect_make(x0 + spacing * (f32)index, HAND_Y, HAND_CARD_W, HAND_CARD_H);
}

static void ui_build(const game_state* s, f32 scroll, ui_layout* L) {
    L->count = 0;
    L->has_list = 0;
    L->list_view = bmf_rect_make(0, 0, 0, 0);
    L->list_content = 0.0f;
    if (s->overlay == OVERLAY_PAUSE) {
        static const i32 ids[4] = { W_PAUSE_RESUME, W_PAUSE_SETTINGS, W_PAUSE_SAVE_QUIT, W_PAUSE_ABANDON };
        for (i32 i = 0; i < 4; i++) ui_add(L, 220.0f, 118.0f + 42.0f * (f32)i, 200.0f, 34.0f, ids[i], 0, 0);
        return;
    }
    if (s->overlay == OVERLAY_CONFIRM) {
        ui_add(L, 172.0f, 222.0f, 136.0f, 34.0f, W_CONFIRM_YES, 0, 0);
        ui_add(L, 332.0f, 222.0f, 136.0f, 34.0f, W_CONFIRM_NO, 0, 0);
        return;
    }
    switch (s->screen) {
    case SCREEN_TITLE: {
        static const i32 ids[5] = { W_TITLE_CONTINUE, W_TITLE_NEW, W_TITLE_DAILY, W_TITLE_DECK, W_TITLE_SETTINGS };
        for (i32 i = 0; i < 5; i++) {
            i32 flags = 0;
            if (ids[i] == W_TITLE_CONTINUE && !s->run.active) flags = WF_DISABLED;
            if (ids[i] == W_TITLE_DAILY && s->utc_day == 0) flags = WF_DISABLED;
            ui_add(L, 48.0f, 122.0f + 40.0f * (f32)i, 220.0f, 32.0f, ids[i], 0, flags);
        }
    } break;
    case SCREEN_BUILDER: {
        f32 row = builder_row_height(s);
        L->has_list = 1;
        L->list_view = bmf_rect_make(BUILDER_LIST_X, BUILDER_LIST_Y, BUILDER_LIST_W, BUILDER_LIST_H);
        L->list_content = row * (f32)CARD_KIND_COUNT + 4.0f;
        for (i32 kind = 0; kind < CARD_KIND_COUNT; kind++) {
            i32 flags = WF_ADJUST | WF_LIST | (card_unlocked(&s->profile, kind) ? 0 : WF_LOCKED);
            ui_add(L, BUILDER_LIST_X + 4.0f, BUILDER_LIST_Y + 2.0f + row * (f32)kind - scroll, BUILDER_LIST_W - 20.0f, row - 4.0f, W_BUILD_ROW, kind, flags);
        }
        ui_add(L, 20.0f, 310.0f, 130.0f, 34.0f, W_BUILD_DONE, 0, 0);
        ui_add(L, 160.0f, 310.0f, 150.0f, 34.0f, W_BUILD_DEFAULT, 0, 0);
    } break;
    case SCREEN_SETTINGS: {
        static const i32 ids[4] = { W_SET_SFX, W_SET_MUSIC, W_SET_TEXT, W_SET_PALETTE };
        for (i32 i = 0; i < 4; i++) ui_add(L, 90.0f, 66.0f + 44.0f * (f32)i, 460.0f, 36.0f, ids[i], 0, WF_ADJUST);
        ui_add(L, 90.0f, 300.0f, 200.0f, 34.0f, W_SET_RESET, 0, s->settings_return == SCREEN_BATTLE ? WF_DISABLED : 0);
        ui_add(L, 350.0f, 300.0f, 200.0f, 34.0f, W_SET_BACK, 0, 0);
    } break;
    case SCREEN_BATTLE: {
        ui_add(L, 600.0f, 4.0f, 34.0f, 24.0f, W_PAUSE, 0, 0);
        ui_add(L, 250.0f, 32.0f, 140.0f, 152.0f, W_ENEMY, 0, 0);
        ui_add(L, 518.0f, 194.0f, 110.0f, 36.0f, W_END_TURN, 0, 0);
        for (i32 i = 0; i < s->run.hand_count; i++) {
            bmf_rect r = hand_card_rect(s->run.hand_count, i);
            ui_add(L, r.x, r.y, r.w, r.h, W_HAND_CARD, i, 0);
        }
    } break;
    case SCREEN_REWARD: {
        for (i32 i = 0; i < REWARD_CHOICES; i++) ui_add(L, 105.0f + 150.0f * (f32)i, 60.0f, 130.0f, 182.0f, W_REWARD_CARD, i, 0);
        ui_add(L, 230.0f, 262.0f, 180.0f, 34.0f, W_REWARD_SKIP, 0, 0);
    } break;
    case SCREEN_SUMMARY: {
        ui_add(L, 250.0f, 300.0f, 140.0f, 34.0f, W_SUMMARY_CONTINUE, 0, 0);
    } break;
    default: break;
    }
}

static i32 ui_find(const ui_layout* L, i32 id, i32 arg) {
    for (i32 i = 0; i < L->count; i++)
        if (L->w[i].id == id && L->w[i].arg == arg) return i;
    return -1;
}

// Keeps the focus on an existing, enabled widget: the same id with the nearest arg (a played
// card's neighbour), else the first enabled widget.
static void ui_fix_focus(game_state* s, const ui_layout* L) {
    i32 index = ui_find(L, s->focus_id, s->focus_arg);
    if (index >= 0 && !(L->w[index].flags & WF_DISABLED)) return;
    i32 best = -1, best_distance = 1 << 30;
    for (i32 i = 0; i < L->count; i++) {
        if (L->w[i].id != s->focus_id || (L->w[i].flags & WF_DISABLED)) continue;
        i32 distance = L->w[i].arg > s->focus_arg ? L->w[i].arg - s->focus_arg : s->focus_arg - L->w[i].arg;
        if (distance < best_distance) { best = i; best_distance = distance; }
    }
    if (best < 0) {
        // A battle with an empty hand focuses "end turn".
        i32 end_turn = ui_find(L, W_END_TURN, 0);
        if (end_turn >= 0) best = end_turn;
    }
    if (best < 0)
        for (i32 i = 0; i < L->count; i++)
            if (!(L->w[i].flags & WF_DISABLED)) { best = i; break; }
    if (best >= 0) ui_set_focus(s, L->w[best].id, L->w[best].arg);
}

static void ui_refresh(game_state* s, ui_layout* L) {
    ui_build(s, (f32)s->builder_scroll, L);
    ui_fix_focus(s, L);
}

// The topmost enabled-or-not widget under `pos` (later widgets are on top); list rows only inside
// the list view.
static i32 ui_hit(const ui_layout* L, bmf_v2 pos) {
    for (i32 i = L->count - 1; i >= 0; i--) {
        if (!bmf_rect_contains(L->w[i].rect, pos)) continue;
        if ((L->w[i].flags & WF_LIST) && !bmf_rect_contains(L->list_view, pos)) continue;
        return i;
    }
    return -1;
}

// Spatial navigation: the nearest enabled widget in direction `dir` (distance along it plus twice
// the sideways distance).
static i32 ui_nav_target(const ui_layout* L, i32 from, i32 dir) {
    bmf_v2 c = bmf_rect_center(L->w[from].rect);
    i32 best = -1;
    f32 best_score = BMF_F32_MAX;
    for (i32 i = 0; i < L->count; i++) {
        if (i == from || (L->w[i].flags & WF_DISABLED)) continue;
        bmf_v2 d = bmf_v2_sub(bmf_rect_center(L->w[i].rect), c);
        f32 along = dir == DIR_UP ? -d.y : dir == DIR_DOWN ? d.y : dir == DIR_LEFT ? -d.x : d.x;
        f32 side = (dir == DIR_UP || dir == DIR_DOWN) ? bmf_fabsf(d.x) : bmf_fabsf(d.y);
        if (along <= 1.0f) continue;
        f32 score = along + side * 2.0f;
        if (score < best_score) { best_score = score; best = i; }
    }
    return best;
}

// Scrolls the builder list so row `kind` is fully visible.
static void builder_scroll_to(game_state* s, i32 kind) {
    f32 row = builder_row_height(s);
    i32 top = bmf_f32_to_i32(row * (f32)kind);
    i32 bottom = bmf_f32_to_i32(row * (f32)(kind + 1) + 4.0f);
    i32 view = bmf_f32_to_i32(BUILDER_LIST_H);
    if (top < s->builder_scroll) s->builder_scroll = top;
    if (bottom > s->builder_scroll + view) s->builder_scroll = bottom - view;
    s->builder_scroll = bmf_clamp_i32(s->builder_scroll, 0, builder_max_scroll(s));
}

// ---------------------------------------------------------------- UI actions
static void overlay_open_confirm(game_state* s, i32 kind) {
    s->confirm_return_overlay = s->overlay;
    if (s->overlay == OVERLAY_NONE) {
        s->focus_before_id = s->focus_id;
        s->focus_before_arg = s->focus_arg;
    }
    s->overlay = OVERLAY_CONFIRM;
    s->confirm_kind = kind;
    ui_set_focus(s, W_CONFIRM_NO, 0);   // destructive questions default to No
}

static void overlay_close_confirm(game_state* s) {
    s->overlay = s->confirm_return_overlay;
    s->confirm_kind = CONFIRM_NONE;
    if (s->overlay == OVERLAY_PAUSE) ui_set_focus(s, W_PAUSE_RESUME, 0);
    else ui_set_focus(s, s->focus_before_id, s->focus_before_arg);
}

static void builder_change(bmf_ctx* cx, game_state* s, i32 kind, i32 delta) {
    profile_state* p = &s->profile;
    if (!card_unlocked(p, kind)) { toast(s, cx, TOAST_LOCKED); sfx(cx, SND_DENIED, 0.7f, 1.0f); return; }
    if (delta > 0) {
        if (p->deck_counts[kind] >= DECK_COPY_MAX) { toast(s, cx, TOAST_COPY_MAX); sfx(cx, SND_DENIED, 0.7f, 1.0f); return; }
        if (deck_total(p) >= DECK_MAX) { toast(s, cx, TOAST_DECK_MAX); sfx(cx, SND_DENIED, 0.7f, 1.0f); return; }
        p->deck_counts[kind]++;
        sfx(cx, SND_CONFIRM, 0.6f, 1.2f);
    } else {
        if (p->deck_counts[kind] <= 0) { sfx(cx, SND_DENIED, 0.5f, 1.0f); return; }
        if (deck_total(p) <= DECK_MIN) { toast(s, cx, TOAST_DECK_MIN); sfx(cx, SND_DENIED, 0.7f, 1.0f); return; }
        p->deck_counts[kind]--;
        sfx(cx, SND_BACK, 0.6f, 1.0f);
    }
}

static void settings_adjust(bmf_ctx* cx, game_state* s, i32 id, i32 delta) {
    profile_state* p = &s->profile;
    if (id == W_SET_SFX) {
        p->sfx_volume = bmf_clamp_i32(p->sfx_volume + delta, 0, VOLUME_STEPS);
        bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(p->sfx_volume));
        sfx(cx, SND_MOVE, 0.9f, 1.0f);
    } else if (id == W_SET_MUSIC) {
        p->music_volume = bmf_clamp_i32(p->music_volume + delta, 0, VOLUME_STEPS);
        bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(p->music_volume));
        bmf_sfx_play_ex(cx, SND_NOTE, 0.5f, 0.0f, 1.0f, BMF_SFX_BUS_MUSIC);
    } else if (id == W_SET_TEXT) {
        p->text_size = bmf_clamp_i32(p->text_size + delta, 0, 2);
        sfx(cx, SND_MOVE, 0.7f, 1.0f);
        s->builder_scroll = bmf_clamp_i32(s->builder_scroll, 0, builder_max_scroll(s));
    } else if (id == W_SET_PALETTE) {
        p->palette = bmf_clamp_i32(p->palette + delta, 0, 1);
        sfx(cx, SND_MOVE, 0.7f, 1.0f);
    }
}

// Sets a settings row from a pointer x (sliders and option chips). Geometry as drawn.
static void settings_pointer(bmf_ctx* cx, game_state* s, const ui_widget* w, f32 x) {
    f32 x0 = w->rect.x + 190.0f, x1 = w->rect.x + w->rect.w - 16.0f;
    f32 t = bmf_saturatef((x - x0) / (x1 - x0));
    profile_state* p = &s->profile;
    if (w->id == W_SET_SFX || w->id == W_SET_MUSIC) {
        i32 value = bmf_f32_to_i32(bmf_roundf(t * (f32)VOLUME_STEPS));
        i32 current = w->id == W_SET_SFX ? p->sfx_volume : p->music_volume;
        if (value != current) settings_adjust(cx, s, w->id, value - current);
    } else if (w->id == W_SET_TEXT || w->id == W_SET_PALETTE) {
        i32 options = w->id == W_SET_TEXT ? 3 : 2;
        i32 value = bmf_clamp_i32(bmf_f32_to_i32(t * (f32)options), 0, options - 1);
        i32 current = w->id == W_SET_TEXT ? p->text_size : p->palette;
        if (value != current) settings_adjust(cx, s, w->id, value - current);
    }
}

static void screen_leave_settings(bmf_ctx* cx, game_state* s) {
    game_save(cx, s);
    if (s->settings_return == SCREEN_BATTLE) {
        game_go(s, SCREEN_BATTLE, W_PAUSE_SETTINGS, 0);
        s->overlay = OVERLAY_PAUSE;
    } else {
        game_go(s, SCREEN_TITLE, W_TITLE_SETTINGS, 0);
    }
    sfx(cx, SND_BACK, 0.7f, 1.0f);
}

static void confirm_yes(bmf_ctx* cx, game_state* s) {
    i32 kind = s->confirm_kind;
    s->confirm_kind = CONFIRM_NONE;
    s->overlay = OVERLAY_NONE;
    if (kind == CONFIRM_NEW_RUN || kind == CONFIRM_DAILY_RUN) {
        s->profile.runs_lost++;   // the abandoned saved run counts as lost
        run_start(cx, s, kind == CONFIRM_DAILY_RUN);
    } else if (kind == CONFIRM_SAVE_QUIT) {
        game_save(cx, s);
        toast(s, cx, TOAST_SAVED);
        game_go(s, SCREEN_TITLE, W_TITLE_CONTINUE, 0);
        sfx(cx, SND_CONFIRM, 0.7f, 1.0f);
    } else if (kind == CONFIRM_ABANDON) {
        run_end(cx, s, 0);
    } else if (kind == CONFIRM_RESET_PROFILE) {
        profile_defaults(&s->profile, 1);
        s->run.active = 0;
        game_save(cx, s);
        toast(s, cx, TOAST_PROFILE_RESET);
        ui_set_focus(s, W_SET_BACK, 0);
        sfx(cx, SND_BACK, 0.8f, 0.8f);
    }
}

// Activates widget `w`. `from_pointer`: a click or tap at `pos`; `instant`: a mouse click or a tap
// on the widget that already had the focus (a first tap on a card only focuses it).
static void ui_activate(bmf_ctx* cx, game_state* s, const ui_widget* w, b32 from_pointer, bmf_v2 pos, b32 instant) {
    if (w->flags & WF_DISABLED) {
        if (w->id == W_TITLE_DAILY) toast(s, cx, TOAST_NO_DAILY);
        sfx(cx, SND_DENIED, 0.6f, 1.0f);
        return;
    }
    s->actions++;
    switch (w->id) {
    case W_TITLE_CONTINUE:
        game_go(s, s->run.phase == SCREEN_REWARD ? SCREEN_REWARD : SCREEN_BATTLE, s->run.phase == SCREEN_REWARD ? W_REWARD_CARD : W_HAND_CARD, 0);
        sfx(cx, SND_CONFIRM, 0.8f, 1.0f);
        break;
    case W_TITLE_NEW:
        if (s->run.active) overlay_open_confirm(s, CONFIRM_NEW_RUN);
        else run_start(cx, s, 0);
        break;
    case W_TITLE_DAILY:
        if (s->run.active) overlay_open_confirm(s, CONFIRM_DAILY_RUN);
        else run_start(cx, s, 1);
        break;
    case W_TITLE_DECK:
        game_go(s, SCREEN_BUILDER, W_BUILD_ROW, 0);
        s->builder_scroll = 0;
        sfx(cx, SND_CONFIRM, 0.7f, 1.0f);
        break;
    case W_TITLE_SETTINGS:
        s->settings_return = SCREEN_TITLE;
        game_go(s, SCREEN_SETTINGS, W_SET_SFX, 0);
        sfx(cx, SND_CONFIRM, 0.7f, 1.0f);
        break;
    case W_BUILD_ROW: {
        ui_set_focus(s, w->id, w->arg);
        if (!from_pointer) { builder_change(cx, s, w->arg, 1); break; }
        // The row's - and + buttons (as drawn): the right end of the row.
        f32 plus_x = w->rect.x + w->rect.w - 30.0f, minus_x = w->rect.x + w->rect.w - 84.0f;
        if (pos.x >= plus_x) builder_change(cx, s, w->arg, 1);
        else if (pos.x >= minus_x && pos.x < minus_x + 26.0f) builder_change(cx, s, w->arg, -1);
        else sfx(cx, SND_MOVE, 0.5f, 1.0f);
    } break;
    case W_BUILD_DONE:
        game_save(cx, s);
        game_go(s, SCREEN_TITLE, W_TITLE_DECK, 0);
        sfx(cx, SND_BACK, 0.7f, 1.0f);
        break;
    case W_BUILD_DEFAULT:
        for (i32 i = 0; i < CARD_KIND_COUNT; i++) s->profile.deck_counts[i] = DEFAULT_DECK[i];
        sfx(cx, SND_CONFIRM, 0.7f, 0.8f);
        break;
    case W_SET_SFX: case W_SET_MUSIC: case W_SET_TEXT: case W_SET_PALETTE:
        ui_set_focus(s, w->id, w->arg);
        if (from_pointer) settings_pointer(cx, s, w, pos.x);
        else if (w->id == W_SET_TEXT) settings_adjust(cx, s, w->id, s->profile.text_size == 2 ? -2 : 1);
        else if (w->id == W_SET_PALETTE) settings_adjust(cx, s, w->id, s->profile.palette == 1 ? -1 : 1);
        else settings_adjust(cx, s, w->id, 0);
        break;
    case W_SET_RESET:
        overlay_open_confirm(s, CONFIRM_RESET_PROFILE);
        sfx(cx, SND_MOVE, 0.7f, 1.0f);
        break;
    case W_SET_BACK:
        screen_leave_settings(cx, s);
        break;
    case W_HAND_CARD:
        if (from_pointer && !instant) {
            ui_set_focus(s, w->id, w->arg);
            sfx(cx, SND_MOVE, 0.5f, 1.0f);
        } else {
            run_play_card(cx, s, w->arg);
        }
        break;
    case W_END_TURN:
        run_end_turn(cx, s);
        break;
    case W_ENEMY:
        ui_set_focus(s, w->id, w->arg);
        break;
    case W_PAUSE:
        s->focus_before_id = s->focus_id;
        s->focus_before_arg = s->focus_arg;
        s->overlay = OVERLAY_PAUSE;
        ui_set_focus(s, W_PAUSE_RESUME, 0);
        sfx(cx, SND_CONFIRM, 0.6f, 0.8f);
        break;
    case W_PAUSE_RESUME:
        s->overlay = OVERLAY_NONE;
        ui_set_focus(s, W_HAND_CARD, 0);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        break;
    case W_PAUSE_SETTINGS:
        s->settings_return = SCREEN_BATTLE;
        game_go(s, SCREEN_SETTINGS, W_SET_SFX, 0);
        sfx(cx, SND_CONFIRM, 0.7f, 1.0f);
        break;
    case W_PAUSE_SAVE_QUIT:
        overlay_open_confirm(s, CONFIRM_SAVE_QUIT);
        break;
    case W_PAUSE_ABANDON:
        overlay_open_confirm(s, CONFIRM_ABANDON);
        break;
    case W_CONFIRM_YES:
        confirm_yes(cx, s);
        break;
    case W_CONFIRM_NO:
        overlay_close_confirm(s);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        break;
    case W_REWARD_CARD:
        if (from_pointer && !instant) {
            ui_set_focus(s, w->id, w->arg);
            sfx(cx, SND_MOVE, 0.5f, 1.0f);
        } else {
            run_reward_taken(cx, s, w->arg);
        }
        break;
    case W_REWARD_SKIP:
        run_reward_taken(cx, s, -1);
        break;
    case W_SUMMARY_CONTINUE:
        game_go(s, SCREEN_TITLE, W_TITLE_NEW, 0);
        sfx(cx, SND_BACK, 0.7f, 1.0f);
        break;
    default: break;
    }
}

static void ui_back(bmf_ctx* cx, game_state* s) {
    if (s->overlay == OVERLAY_CONFIRM) {
        overlay_close_confirm(s);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        return;
    }
    if (s->overlay == OVERLAY_PAUSE) {
        s->overlay = OVERLAY_NONE;
        ui_set_focus(s, s->focus_before_id, s->focus_before_arg);
        sfx(cx, SND_BACK, 0.6f, 1.0f);
        return;
    }
    switch (s->screen) {
    case SCREEN_BUILDER:
        game_save(cx, s);
        game_go(s, SCREEN_TITLE, W_TITLE_DECK, 0);
        sfx(cx, SND_BACK, 0.7f, 1.0f);
        break;
    case SCREEN_SETTINGS: screen_leave_settings(cx, s); break;
    case SCREEN_BATTLE:
        s->focus_before_id = s->focus_id;
        s->focus_before_arg = s->focus_arg;
        s->overlay = OVERLAY_PAUSE;
        ui_set_focus(s, W_PAUSE_RESUME, 0);
        sfx(cx, SND_CONFIRM, 0.6f, 0.8f);
        break;
    case SCREEN_SUMMARY:
        game_go(s, SCREEN_TITLE, W_TITLE_NEW, 0);
        sfx(cx, SND_BACK, 0.7f, 1.0f);
        break;
    default: break;   // title and reward: nothing to go back to
    }
}

// ---------------------------------------------------------------- input handling
// The 640 x 360 canvas fitted (letterboxed) into a view of `view` logical pixels.
static void canvas_fit(bmf_v2 view, f32* scale, bmf_v2* offset) {
    if (view.x <= 0.0f || view.y <= 0.0f) {
        *scale = 1.0f;
        *offset = bmf_v2_make(0.0f, 0.0f);
        return;
    }
    *scale = bmf_fminf(view.x / CANVAS_W, view.y / CANVAS_H);
    *offset = bmf_v2_make((view.x - CANVAS_W * *scale) * 0.5f, (view.y - CANVAS_H * *scale) * 0.5f);
}

static void ui_pointer(bmf_ctx* cx, game_state* s, const bmf_input* in, ui_layout* L) {
    f32 scale;
    bmf_v2 offset;
    canvas_fit(bmf_v2_make((f32)in->view_width, (f32)in->view_height), &scale, &offset);
    // The pointer of the current press, else the first that went down this tick.
    i32 slot = -1;
    if (s->press_active) {
        for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++)
            if (in->pointer[i].id == s->press_pointer) slot = i;
        if (slot < 0) { s->press_active = 0; s->dragging = 0; }   // the contact is gone
    }
    if (slot < 0)
        for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS && slot < 0; i++)
            if (in->pointer[i].id != 0 && in->pointer[i].pressed) slot = i;
    if (slot < 0) {
        // Mouse hover (id 1, no button): moving onto a widget focuses it.
        const bmf_pointer* mouse = &in->pointer[0];
        if (mouse->id != 1) return;
        bmf_v2 pos = bmf_v2_div(bmf_v2_sub(mouse->screen, offset), scale);
        if (bmf_v2_equal(pos, s->mouse_last)) return;
        s->mouse_last = pos;
        i32 hit = ui_hit(L, pos);
        if (hit < 0 || (L->w[hit].flags & WF_DISABLED)) return;
        if (L->w[hit].id == s->focus_id && L->w[hit].arg == s->focus_arg) return;
        ui_set_focus(s, L->w[hit].id, L->w[hit].arg);
        sfx(cx, SND_MOVE, 0.25f, 1.2f);
        return;
    }
    const bmf_pointer* p = &in->pointer[slot];
    bmf_v2 pos = bmf_v2_div(bmf_v2_sub(p->screen, offset), scale);
    if (p->id == 1) s->mouse_last = pos;
    if (p->pressed && !s->press_active) {
        i32 hit = ui_hit(L, pos);
        s->press_active = 1;
        s->press_pointer = p->id;
        s->press_pos = pos;
        s->drag_pos = pos;
        s->dragging = 0;
        s->press_widget = hit >= 0 ? L->w[hit].id : W_NONE;
        s->press_arg = hit >= 0 ? L->w[hit].arg : 0;
        s->press_was_focused = hit >= 0 && L->w[hit].id == s->focus_id && L->w[hit].arg == s->focus_arg;
        s->press_in_list = L->has_list && bmf_rect_contains(L->list_view, pos);
        s->press_scroll = s->builder_scroll;
    }
    if (!s->press_active) return;
    if (p->down) {
        s->drag_pos = pos;
        if (!s->dragging && bmf_v2_distance(pos, s->press_pos) > DRAG_THRESHOLD) s->dragging = 1;
        if (s->dragging && s->press_in_list) {
            i32 delta = bmf_f32_to_i32(bmf_roundf(pos.y - s->press_pos.y));
            s->builder_scroll = bmf_clamp_i32(s->press_scroll - delta, 0, builder_max_scroll(s));
        }
        if (s->dragging && (s->press_widget == W_SET_SFX || s->press_widget == W_SET_MUSIC)) {
            i32 index = ui_find(L, s->press_widget, 0);
            if (index >= 0) settings_pointer(cx, s, &L->w[index], pos.x);
        }
    }
    if (p->released) {
        b32 was_drag = s->dragging;
        s->press_active = 0;
        s->dragging = 0;
        if (!was_drag) {
            i32 hit = ui_hit(L, pos);
            if (hit >= 0 && L->w[hit].id == s->press_widget && L->w[hit].arg == s->press_arg) {
                ui_widget w = L->w[hit];
                ui_activate(cx, s, &w, 1, pos, p->id == 1 || s->press_was_focused);
            }
        } else if (s->press_widget == W_HAND_CARD && s->screen == SCREEN_BATTLE && s->overlay == OVERLAY_NONE) {
            if (pos.y < PLAY_LINE_Y) {
                ui_set_focus(s, W_HAND_CARD, s->press_arg);
                run_play_card(cx, s, s->press_arg);
            }
        }
        ui_refresh(s, L);
    }
}

// The navigation direction of this tick: a new press, or a held one repeating.
static i32 nav_read(bmf_ctx* cx, game_state* s, const bmf_input* in) {
    i32 dir = DIR_NONE;
    if (bmf_input_down(in, BTN_UP)) dir = DIR_UP;
    else if (bmf_input_down(in, BTN_DOWN)) dir = DIR_DOWN;
    else if (bmf_input_down(in, BTN_LEFT)) dir = DIR_LEFT;
    else if (bmf_input_down(in, BTN_RIGHT)) dir = DIR_RIGHT;
    bmf_v2 stick = in->axis[AXIS_STICK];
    if (dir == DIR_NONE && bmf_v2_length_sq(stick) > 0.25f) {
        if (bmf_fabsf(stick.x) > bmf_fabsf(stick.y)) dir = stick.x > 0.0f ? DIR_RIGHT : DIR_LEFT;
        else dir = stick.y > 0.0f ? DIR_UP : DIR_DOWN;   // axes are +y up
    }
    if (dir == DIR_NONE) {
        s->nav_dir = DIR_NONE;
        s->nav_hold_ticks = 0;
        return DIR_NONE;
    }
    b32 fresh = dir != s->nav_dir;
    if (bmf_input_pressed(in, BTN_UP) || bmf_input_pressed(in, BTN_DOWN) || bmf_input_pressed(in, BTN_LEFT) || bmf_input_pressed(in, BTN_RIGHT)) fresh = 1;
    if (fresh) {
        s->nav_dir = dir;
        s->nav_hold_ticks = 0;
        return dir;
    }
    s->nav_hold_ticks++;
    i32 delay = bmf_f32_to_i32(NAV_REPEAT_DELAY * (f32)cx->tick_rate);
    i32 period = bmf_max_i32(1, bmf_f32_to_i32(NAV_REPEAT_PERIOD * (f32)cx->tick_rate));
    if (s->nav_hold_ticks >= delay && (s->nav_hold_ticks - delay) % period == 0) return dir;
    return DIR_NONE;
}

static void ui_navigate(bmf_ctx* cx, game_state* s, ui_layout* L, i32 dir) {
    i32 from = ui_find(L, s->focus_id, s->focus_arg);
    if (from < 0) return;
    const ui_widget* w = &L->w[from];
    if ((w->flags & WF_ADJUST) && (dir == DIR_LEFT || dir == DIR_RIGHT)) {
        i32 delta = dir == DIR_RIGHT ? 1 : -1;
        if (w->id == W_BUILD_ROW) builder_change(cx, s, w->arg, delta);
        else settings_adjust(cx, s, w->id, delta);
        return;
    }
    i32 to = ui_nav_target(L, from, dir);
    if (to < 0) return;
    ui_set_focus(s, L->w[to].id, L->w[to].arg);
    if (L->w[to].id == W_BUILD_ROW) builder_scroll_to(s, L->w[to].arg);
    sfx(cx, SND_MOVE, 0.4f, 1.0f);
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

    bmf_sfx_desc attack = bmf_sfx_preset(BMF_SFX_PRESET_HIT);
    attack.gain = 0.5f;
    bmf_sfx_bind(cx, SND_ATTACK, &attack);

    bmf_sfx_desc hurt = bmf_sfx_preset(BMF_SFX_PRESET_EXPLOSION);
    hurt.gain = 0.45f;
    hurt.sustain = 0.05f;
    hurt.release = 0.2f;
    bmf_sfx_bind(cx, SND_HURT, &hurt);

    bmf_sfx_desc block = bmf_sfx_preset(BMF_SFX_PRESET_BOUNCE);
    block.gain = 0.4f;
    bmf_sfx_bind(cx, SND_BLOCK, &block);

    bmf_sfx_desc heal = { 0 };
    heal.wave = BMF_SFX_WAVE_SINE;
    heal.gain = 0.4f;
    heal.attack = 0.01f;
    heal.decay = 0.05f;
    heal.sustain_level = 0.6f;
    heal.sustain = 0.08f;
    heal.release = 0.15f;
    heal.frequency = 520.0f;
    heal.jump = 7.0f;
    heal.jump_time = 0.08f;
    bmf_sfx_bind(cx, SND_HEAL, &heal);

    bmf_sfx_desc win = bmf_sfx_preset(BMF_SFX_PRESET_POWER_UP);
    win.gain = 0.45f;
    bmf_sfx_bind(cx, SND_WIN, &win);

    bmf_sfx_desc lose = { 0 };
    lose.wave = BMF_SFX_WAVE_TRIANGLE;
    lose.gain = 0.5f;
    lose.attack = 0.01f;
    lose.sustain_level = 1.0f;
    lose.sustain = 0.4f;
    lose.release = 0.4f;
    lose.frequency = 330.0f;
    lose.slide = -1.2f;
    bmf_sfx_bind(cx, SND_LOSE, &lose);

    bmf_sfx_desc note = { 0 };
    note.wave = BMF_SFX_WAVE_TRIANGLE;
    note.gain = 0.35f;
    note.attack = 0.03f;
    note.decay = 0.2f;
    note.sustain_level = 0.4f;
    note.sustain = 0.1f;
    note.release = 0.5f;
    note.frequency = 220.0f;
    note.vibrato_depth = 0.1f;
    note.vibrato_rate = 5.0f;
    note.lowpass = 1800.0f;
    bmf_sfx_bind(cx, SND_NOTE, &note);

    bmf_sfx_desc turn = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    turn.frequency *= 1.5f;
    turn.gain = 0.3f;
    bmf_sfx_bind(cx, SND_TURN, &turn);
}

static void game_init(bmf_ctx* cx, void* state, u64 seed) {
    game_state* s = (game_state*)state;
    s->base_seed = seed;
    profile_defaults(&s->profile, 0);
    s->load_result = game_load(cx, s);
    s->utc_day = bmf_utc_day(cx);
    game_bind_sounds(cx);
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(s->profile.sfx_volume));
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(s->profile.music_volume));
    game_go(s, SCREEN_TITLE, s->run.active ? W_TITLE_CONTINUE : W_TITLE_NEW, 0);
}

// A slow pentatonic arpeggio on the music bus: one note every half second (ratios of 220 Hz).
static const f32 MUSIC_PITCH[16] = { 1.0f, 1.5f, 1.2f, 1.5f, 0.89f, 1.33f, 1.2f, 1.33f, 1.0f, 1.5f, 1.78f, 1.5f, 0.75f, 1.12f, 1.0f, 0.89f };

static void game_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    game_state* s = (game_state*)state;
    ui_layout L;
    ui_refresh(s, &L);
    ui_pointer(cx, s, in, &L);
    ui_refresh(s, &L);

    i32 dir = nav_read(cx, s, in);
    if (dir != DIR_NONE && !s->press_active) {
        ui_navigate(cx, s, &L, dir);
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_CONFIRM)) {
        i32 index = ui_find(&L, s->focus_id, s->focus_arg);
        if (index >= 0) {
            ui_widget w = L.w[index];
            ui_activate(cx, s, &w, 0, bmf_v2_make(0.0f, 0.0f), 1);
        }
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_BACK)) {
        ui_back(cx, s);
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_MENU) && s->screen == SCREEN_BATTLE) {
        if (s->overlay == OVERLAY_NONE) {
            ui_widget pause = { .id = W_PAUSE };
            ui_activate(cx, s, &pause, 0, bmf_v2_make(0.0f, 0.0f), 1);
        } else if (s->overlay == OVERLAY_PAUSE) {
            ui_back(cx, s);
        }
        ui_refresh(s, &L);
    }
    if (bmf_input_pressed(in, BTN_END_TURN) && s->screen == SCREEN_BATTLE && s->overlay == OVERLAY_NONE) {
        s->actions++;
        run_end_turn(cx, s);
        ui_refresh(s, &L);
    }
    if (s->screen == SCREEN_BUILDER && s->overlay == OVERLAY_NONE && (bmf_input_pressed(in, BTN_PAGE_UP) || bmf_input_pressed(in, BTN_PAGE_DOWN))) {
        // A page: as many rows as the view shows, moving the focus with the scroll.
        i32 rows = bmf_max_i32(1, bmf_f32_to_i32(BUILDER_LIST_H / builder_row_height(s)) - 1);
        i32 delta = bmf_input_pressed(in, BTN_PAGE_DOWN) ? rows : -rows;
        i32 kind = s->focus_id == W_BUILD_ROW ? s->focus_arg : 0;
        kind = bmf_clamp_i32(kind + delta, 0, CARD_KIND_COUNT - 1);
        ui_set_focus(s, W_BUILD_ROW, kind);
        s->builder_scroll = bmf_clamp_i32(s->builder_scroll + bmf_f32_to_i32(builder_row_height(s) * (f32)delta), 0, builder_max_scroll(s));
        builder_scroll_to(s, kind);
        sfx(cx, SND_MOVE, 0.4f, 0.9f);
    }
    if (s->screen == SCREEN_BUILDER && s->overlay == OVERLAY_NONE && (bmf_input_pressed(in, BTN_WHEEL_UP) || bmf_input_pressed(in, BTN_WHEEL_DOWN))) {
        // The mouse wheel scrolls the list three rows per notch; the focus stays where it is.
        i32 step = bmf_f32_to_i32(builder_row_height(s) * 3.0f);
        i32 delta = bmf_input_pressed(in, BTN_WHEEL_DOWN) ? step : -step;
        s->builder_scroll = bmf_clamp_i32(s->builder_scroll + delta, 0, builder_max_scroll(s));
    }
    if (s->toast_ticks > 0 && --s->toast_ticks == 0) s->toast = TOAST_NONE;

    // Bus volumes from the settings (cheap; also right after a load or a replay seek).
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, volume_of(s->profile.sfx_volume));
    bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, volume_of(s->profile.music_volume));
    i32 beat = bmf_max_i32(1, cx->tick_rate / 2);
    if (cx->tick % beat == 0) {
        i32 step = (i32)((cx->tick / beat) % 16);
        f32 pitch = MUSIC_PITCH[step] * (s->screen == SCREEN_BATTLE && s->run.enemy_kind == ENEMY_BOSS ? 0.75f : 1.0f);
        bmf_sfx_play_ex(cx, SND_NOTE, 0.5f, step % 2 == 0 ? -0.3f : 0.3f, pitch, BMF_SFX_BUS_MUSIC);
    }
}

// ---------------------------------------------------------------- presentation update (deterministic)
static void present_popup(present_state* p, bmf_v2 at, i32 value, i32 kind) {
    if (p->popup_count >= POPUP_MAX) {
        for (i32 i = 1; i < POPUP_MAX; i++) {
            p->popup_pos[i - 1] = p->popup_pos[i];
            p->popup_age[i - 1] = p->popup_age[i];
            p->popup_value[i - 1] = p->popup_value[i];
            p->popup_kind[i - 1] = p->popup_kind[i];
        }
        p->popup_count--;
    }
    i32 i = p->popup_count++;
    p->popup_pos[i] = bmf_v2_make(at.x + (f32)((i % 3) - 1) * 34.0f, at.y + (f32)(i % 2) * 12.0f);
    p->popup_age[i] = 0.0f;
    p->popup_value[i] = value;
    p->popup_kind[i] = kind;
}

static void game_present(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    (void)in;
    const game_state* s = (const game_state*)state;
    present_state* p = (present_state*)present;
    f32 dt = cx->dt;
    p->time += dt;
    f32 fast = 1.0f - bmf_expf(-18.0f * dt);
    f32 slow = 1.0f - bmf_expf(-7.0f * dt);

    b32 changed = !p->initialized || s->screen != p->last_screen || s->overlay != p->last_overlay;
    if (changed) p->screen_age = 0.0f; else p->screen_age += dt;

    ui_layout L;
    p->scroll = changed ? (f32)s->builder_scroll : bmf_lerpf(p->scroll, (f32)s->builder_scroll, fast);
    if (bmf_fabsf(p->scroll - (f32)s->builder_scroll) < 0.05f) p->scroll = (f32)s->builder_scroll;
    ui_build(s, p->scroll, &L);
    i32 focus = ui_find(&L, s->focus_id, s->focus_arg);
    if (focus >= 0) {
        bmf_rect target = L.w[focus].rect;
        if (s->screen == SCREEN_BATTLE && s->overlay == OVERLAY_NONE && s->focus_id == W_HAND_CARD) target.y -= 16.0f;
        if (changed || p->focus_rect.w <= 0.0f) {
            p->focus_rect = target;
        } else {
            p->focus_rect.x = bmf_lerpf(p->focus_rect.x, target.x, fast);
            p->focus_rect.y = bmf_lerpf(p->focus_rect.y, target.y, fast);
            p->focus_rect.w = bmf_lerpf(p->focus_rect.w, target.w, fast);
            p->focus_rect.h = bmf_lerpf(p->focus_rect.h, target.h, fast);
        }
    }
    for (i32 i = 0; i < HAND_MAX; i++) {
        b32 lifted = s->screen == SCREEN_BATTLE && s->focus_id == W_HAND_CARD && s->focus_arg == i && s->overlay == OVERLAY_NONE;
        p->hand_lift[i] = bmf_lerpf(p->hand_lift[i], lifted ? 1.0f : 0.0f, fast);
    }

    // Battle feedback: compare the run with what was seen last tick.
    const run_state* r = &s->run;
    i32 key = (s->screen == SCREEN_BATTLE ? 1 : 0) + (r->fight_index + 1) * 16 + r->enemy_kind * 256 + s->profile.runs_started * 4096;
    if (!p->initialized || key != p->seen_key) {
        p->seen_key = key;
        p->seen_enemy_hp = r->enemy_hp;
        p->seen_player_hp = r->player_hp;
        p->seen_enemy_block = r->enemy_block;
        p->seen_player_block = r->player_block;
        p->seen_turn = r->turn;
        p->enemy_hp_shown = (f32)r->enemy_hp;
        p->player_hp_shown = (f32)r->player_hp;
        p->popup_count = 0;
        p->turn_banner = 0.0f;
    }
    if (s->screen == SCREEN_BATTLE) {
        bmf_v2 enemy_at = bmf_v2_make(320.0f, 90.0f), player_at = bmf_v2_make(100.0f, 184.0f);
        if (r->enemy_hp < p->seen_enemy_hp) { present_popup(p, enemy_at, p->seen_enemy_hp - r->enemy_hp, 0); p->enemy_hurt = 1.0f; }
        if (r->player_hp < p->seen_player_hp) { present_popup(p, player_at, p->seen_player_hp - r->player_hp, 0); p->player_hurt = 1.0f; }
        if (r->player_hp > p->seen_player_hp) present_popup(p, player_at, r->player_hp - p->seen_player_hp, 1);
        if (r->player_block > p->seen_player_block) present_popup(p, bmf_v2_add(player_at, bmf_v2_make(60.0f, 0.0f)), r->player_block - p->seen_player_block, 2);
        if (r->enemy_block > p->seen_enemy_block) present_popup(p, bmf_v2_add(enemy_at, bmf_v2_make(60.0f, 0.0f)), r->enemy_block - p->seen_enemy_block, 2);
        if (r->turn != p->seen_turn) p->turn_banner = 0.0f;
        p->seen_enemy_hp = r->enemy_hp;
        p->seen_player_hp = r->player_hp;
        p->seen_enemy_block = r->enemy_block;
        p->seen_player_block = r->player_block;
        p->seen_turn = r->turn;
    }
    p->turn_banner += dt;
    p->enemy_hp_shown = bmf_lerpf(p->enemy_hp_shown, (f32)r->enemy_hp, slow);
    p->player_hp_shown = bmf_lerpf(p->player_hp_shown, (f32)r->player_hp, slow);
    p->enemy_hurt = bmf_fmaxf(0.0f, p->enemy_hurt - dt * 3.0f);
    p->player_hurt = bmf_fmaxf(0.0f, p->player_hurt - dt * 3.0f);
    i32 kept = 0;
    for (i32 i = 0; i < p->popup_count; i++) {
        f32 age = p->popup_age[i] + dt;
        if (age >= 1.1f) continue;
        p->popup_pos[kept] = bmf_v2_add(p->popup_pos[i], bmf_v2_make(0.0f, -28.0f * dt));
        p->popup_age[kept] = age;
        p->popup_value[kept] = p->popup_value[i];
        p->popup_kind[kept] = p->popup_kind[i];
        kept++;
    }
    p->popup_count = kept;

    p->last_screen = s->screen;
    p->last_overlay = s->overlay;
    p->initialized = 1;
}

// ---------------------------------------------------------------- drawing
typedef struct palette {
    bmf_color damage, block, heal, energy, buff, debuff, attack, skill, power;
} palette;

// 0: standard; 1: colour-blind safe (Okabe-Ito hues: orange / sky blue / yellow instead of
// red / green), and every status also has its own icon shape.
static const palette PALETTES[2] = {
    { 0xE5534BFF, 0x4C9AFFFF, 0x57C26AFF, 0xF2C14EFF, 0xD07CF0FF, 0x9AA36BFF, 0xC4553FFF, 0x3F78C4FF, 0x8E5BC4FF },
    { 0xE69F00FF, 0x56B4E9FF, 0xF0E442FF, 0xFFFFFFFF, 0xCC79A7FF, 0x8C8C8CFF, 0xD55E00FF, 0x0072B2FF, 0xCC79A7FF },
};

static const bmf_color COL_BG = 0x12141AFF, COL_PANEL = 0x1D2230FF, COL_PANEL_EDGE = 0x353D50FF, COL_TEXT = 0xE8EAF0FF;
static const bmf_color COL_DIM = 0x8F98AAFF, COL_FOCUS = 0xF2C14EFF, COL_BUTTON = 0x2A3245FF, COL_BUTTON_HOT = 0x3A4562FF;
static const bmf_color COL_CARD = 0x262B38FF, COL_DARK = 0x0B0D12FF;

enum {
    LAYER_BG = 0, LAYER_UI = 1, LAYER_LIST = 2, LAYER_CARDS = 3, LAYER_FOCUS = 4, LAYER_POPUP = 5,
    LAYER_DRAG = 6, LAYER_OVERLAY = 7, LAYER_OVERLAY_UI = 8, LAYER_OVERLAY_FOCUS = 9, LAYER_TOAST = 10, LAYER_FADE = 11, LAYER_COUNT = 12
};

static bmf_color color_alpha(bmf_color c, f32 alpha) {
    i32 a = bmf_f32_to_i32(bmf_roundf((f32)bmf_color_a(c) * bmf_saturatef(alpha)));
    return (c & 0xFFFFFF00u) | (u32)a;
}

static bmf_color color_mix(bmf_color a, bmf_color b, f32 t) {
    return bmf_color_from_v4(bmf_v4_lerp(bmf_color_to_v4(a), bmf_color_to_v4(b), t));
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

// A font size no larger than `size` at which `text` fits in `width`.
static f32 text_fit(f32 size, f32 width, bmf_str text) {
    f32 w = bmf_text_measure(size, text).x;
    return w > width && w > 0.0f ? size * width / w : size;
}

// Greedy word wrap into lines no wider than `width` (a word longer than a line gets its own line).
typedef struct text_lines {
    i32 count;
    i32 start[TEXT_MAX_LINES], length[TEXT_MAX_LINES];
} text_lines;

static void text_wrap(f32 size, f32 width, bmf_str text, text_lines* out) {
    out->count = 0;
    f32 space = bmf_text_measure(size, str_c(" ")).x;
    i32 line_start = 0, line_end = 0;
    f32 line_width = 0.0f;
    b32 line_used = 0;
    i32 i = 0;
    while (i < text.len && out->count < TEXT_MAX_LINES) {
        u8 c = text.ptr[i];
        if (c == '\n') {
            out->start[out->count] = line_start;
            out->length[out->count] = line_used ? line_end - line_start : 0;
            out->count++;
            i++;
            line_used = 0;
            line_width = 0.0f;
            continue;
        }
        if (c == ' ') { i++; continue; }
        i32 word_start = i;
        while (i < text.len && text.ptr[i] != ' ' && text.ptr[i] != '\n') i++;
        f32 word_width = bmf_text_measure(size, bmf_str_slice(text, word_start, i)).x;
        if (!line_used) {
            line_start = word_start;
            line_end = i;
            line_width = word_width;
            line_used = 1;
        } else if (line_width + space + word_width <= width) {
            line_end = i;
            line_width += space + word_width;
        } else {
            out->start[out->count] = line_start;
            out->length[out->count] = line_end - line_start;
            out->count++;
            line_start = word_start;
            line_end = i;
            line_width = word_width;
        }
    }
    if (line_used && out->count < TEXT_MAX_LINES) {
        out->start[out->count] = line_start;
        out->length[out->count] = line_end - line_start;
        out->count++;
    }
}

// Draws wrapped text starting at (x, y) (the left edge, center or right edge per `align`), line
// height 1.3 x size. Returns the height used.
static f32 text_wrapped(i32 layer, f32 x, f32 y, f32 width, f32 size, bmf_color color, i32 align, bmf_str text) {
    text_lines lines;
    text_wrap(size, width, text, &lines);
    f32 line_height = size * 1.3f;
    for (i32 i = 0; i < lines.count; i++)
        text_at(layer, x, y + line_height * (f32)i, size, color, align, bmf_str_slice(text, lines.start[i], lines.start[i] + lines.length[i]));
    return line_height * (f32)lines.count;
}

static void draw_icon(i32 layer, i32 icon, bmf_v2 c, f32 r, bmf_color color) {
    switch (icon) {
    case ICON_SWORD:
        bmf_draw_line(layer, bmf_v2_make(c.x - r * 0.7f, c.y + r * 0.7f), bmf_v2_make(c.x + r * 0.75f, c.y - r * 0.75f), r * 0.22f, color);
        bmf_draw_line(layer, bmf_v2_make(c.x - r * 0.65f, c.y + r * 0.05f), bmf_v2_make(c.x - r * 0.05f, c.y + r * 0.65f), r * 0.18f, color);
        bmf_draw_circle(layer, bmf_v2_make(c.x - r * 0.8f, c.y + r * 0.8f), r * 0.16f, color);
        break;
    case ICON_SHIELD:
        bmf_draw_rect_rounded(layer, bmf_v2_make(c.x, c.y - r * 0.3f), bmf_v2_make(r * 1.5f, r * 0.9f), 0.0f, r * 0.2f, color);
        bmf_draw_triangle(layer, bmf_v2_make(c.x - r * 0.75f, c.y - r * 0.05f), bmf_v2_make(c.x + r * 0.75f, c.y - r * 0.05f), bmf_v2_make(c.x, c.y + r * 0.95f), color);
        break;
    case ICON_HEART:
        bmf_draw_rect(layer, c, bmf_v2_make(r * 1.6f, r * 0.5f), 0.0f, color);
        bmf_draw_rect(layer, c, bmf_v2_make(r * 0.5f, r * 1.6f), 0.0f, color);
        break;
    case ICON_CARDS:
        bmf_draw_rect_rounded(layer, bmf_v2_make(c.x - r * 0.3f, c.y + r * 0.1f), bmf_v2_make(r * 0.9f, r * 1.3f), -0.25f, r * 0.12f, color_alpha(color, 0.6f));
        bmf_draw_rect_rounded(layer, bmf_v2_make(c.x + r * 0.3f, c.y - r * 0.05f), bmf_v2_make(r * 0.9f, r * 1.3f), 0.2f, r * 0.12f, color);
        break;
    case ICON_UP:
        bmf_draw_triangle(layer, bmf_v2_make(c.x, c.y - r), bmf_v2_make(c.x - r * 0.85f, c.y), bmf_v2_make(c.x + r * 0.85f, c.y), color);
        bmf_draw_rect(layer, bmf_v2_make(c.x, c.y + r * 0.45f), bmf_v2_make(r * 0.6f, r * 0.9f), 0.0f, color);
        break;
    case ICON_DOWN:
        bmf_draw_triangle(layer, bmf_v2_make(c.x, c.y + r), bmf_v2_make(c.x - r * 0.85f, c.y), bmf_v2_make(c.x + r * 0.85f, c.y), color);
        bmf_draw_rect(layer, bmf_v2_make(c.x, c.y - r * 0.45f), bmf_v2_make(r * 0.6f, r * 0.9f), 0.0f, color);
        break;
    case ICON_BOLT:
        bmf_draw_triangle(layer, bmf_v2_make(c.x + r * 0.35f, c.y - r), bmf_v2_make(c.x - r * 0.55f, c.y + r * 0.15f), bmf_v2_make(c.x + r * 0.1f, c.y + r * 0.1f), color);
        bmf_draw_triangle(layer, bmf_v2_make(c.x - r * 0.35f, c.y + r), bmf_v2_make(c.x + r * 0.55f, c.y - r * 0.15f), bmf_v2_make(c.x - r * 0.1f, c.y - r * 0.1f), color);
        break;
    default: break;
    }
}

static bmf_color card_type_color(const palette* pal, i32 type) {
    return type == CARD_TYPE_ATTACK ? pal->attack : type == CARD_TYPE_SKILL ? pal->skill : pal->power;
}

static bmf_color card_icon_color(const palette* pal, const card_def* d) {
    switch (d->icon) {
    case ICON_SWORD: return pal->damage;
    case ICON_SHIELD: return pal->block;
    case ICON_HEART: return pal->heal;
    case ICON_UP: return pal->buff;
    case ICON_DOWN: return pal->debuff;
    case ICON_BOLT: return pal->energy;
    default: return COL_TEXT;
    }
}

// A card centered at `c`, `w` x `h`. `big` shows the full rules text; `dim` greys it (unaffordable
// or locked).
static void draw_card(i32 layer, const game_state* s, bmf_v2 c, f32 w, f32 h, i32 kind, b32 big, b32 dim) {
    const card_def* d = &CARDS[kind];
    const palette* pal = &PALETTES[s->profile.palette];
    f32 ts = text_scale(s);
    bmf_color band = card_type_color(pal, d->type);
    if (dim) band = color_mix(band, 0x404040FF, 0.6f);
    f32 top = c.y - h * 0.5f, left = c.x - w * 0.5f;
    bmf_draw_rect_rounded(layer, bmf_v2_make(c.x + 2.0f, c.y + 3.0f), bmf_v2_make(w, h), 0.0f, 7.0f, 0x00000070);
    bmf_draw_rect_rounded(layer, c, bmf_v2_make(w, h), 0.0f, 7.0f, band);
    bmf_draw_rect_rounded(layer, c, bmf_v2_make(w - 4.0f, h - 4.0f), 0.0f, 6.0f, dim ? 0x1E2129FF : COL_CARD);
    // Name band.
    f32 band_h = big ? 24.0f : 18.0f;
    bmf_draw_rect_rounded(layer, bmf_v2_make(c.x, top + 4.0f + band_h * 0.5f), bmf_v2_make(w - 8.0f, band_h), 0.0f, 4.0f, color_alpha(band, 0.55f));
    bmf_str name = str_c(d->name);
    f32 name_size = text_fit((big ? 13.0f : 9.5f) * ts, w - (big ? 44.0f : 30.0f), name);
    text_at(layer, c.x + (big ? 8.0f : 7.0f), top + 4.0f + band_h * 0.5f, name_size, dim ? COL_DIM : COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, name);
    // Cost orb.
    f32 orb_r = big ? 12.0f : 9.0f;
    bmf_v2 orb = bmf_v2_make(left + orb_r + 1.0f, top + orb_r + 1.0f);
    bmf_draw_circle(layer, orb, orb_r + 1.5f, COL_DARK);
    bmf_draw_circle(layer, orb, orb_r, dim ? 0x6A6A6AFF : pal->energy);
    textf(layer, orb.x, orb.y, orb_r * 1.3f, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "%i", d->cost);
    // Art: the icon on a dark disc.
    f32 art_y = top + (big ? 66.0f : 50.0f);
    f32 art_r = big ? 26.0f : 17.0f;
    bmf_draw_circle(layer, bmf_v2_make(c.x, art_y), art_r, 0x161A22FF);
    draw_icon(layer, d->icon, bmf_v2_make(c.x, art_y), art_r * 0.62f, dim ? COL_DIM : card_icon_color(pal, d));
    if (big) {
        static const char* const type_names[3] = { "ATTACK", "SKILL", "POWER" };
        text_at(layer, c.x, art_y + art_r + 6.0f, 8.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c(type_names[d->type]));
        text_wrapped(layer, c.x, art_y + art_r + 20.0f, w - 16.0f, 10.5f * ts, dim ? COL_DIM : COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c(d->text));
    } else {
        bmf_str line = str_c(d->short_text);
        text_at(layer, c.x, top + h - 20.0f, text_fit(10.0f * ts, w - 10.0f, line), dim ? COL_DIM : COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, line);
    }
}

static void draw_button(i32 layer, const game_state* s, bmf_rect r, const char* label, b32 focused, b32 enabled) {
    f32 ts = text_scale(s);
    bmf_color fill = !enabled ? 0x1A1E28FF : focused ? COL_BUTTON_HOT : COL_BUTTON;
    draw_rect_tl(layer, r, 6.0f, focused ? COL_FOCUS : COL_PANEL_EDGE);
    draw_rect_tl(layer, bmf_rect_make(r.x + 1.5f, r.y + 1.5f, r.w - 3.0f, r.h - 3.0f), 5.0f, fill);
    bmf_str text = str_c(label);
    bmf_v2 c = bmf_rect_center(r);
    text_at(layer, c.x, c.y, text_fit(13.0f * ts, r.w - 14.0f, text), enabled ? COL_TEXT : 0x5A6272FF, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, text);
}

static void draw_bar(i32 layer, bmf_rect r, f32 fraction, bmf_color color) {
    draw_rect_tl(layer, r, r.h * 0.5f, COL_DARK);
    f32 w = (r.w - 4.0f) * bmf_saturatef(fraction);
    if (w > 0.5f) draw_rect_tl(layer, bmf_rect_make(r.x + 2.0f, r.y + 2.0f, w, r.h - 4.0f), (r.h - 4.0f) * 0.5f, color);
}

static b32 widget_focused(const game_state* s, const ui_widget* w) { return w->id == s->focus_id && w->arg == s->focus_arg; }

// The focus cursor: a ring around the animated focus rectangle.
static void draw_focus(i32 layer, const present_state* p) {
    bmf_rect r = p->focus_rect;
    if (r.w <= 0.0f) return;
    f32 pulse = 0.75f + 0.25f * bmf_sinf(p->time * 6.0f);
    bmf_color c = color_alpha(COL_FOCUS, pulse);
    f32 g = 3.0f;
    bmf_draw_line(layer, bmf_v2_make(r.x - g, r.y - g), bmf_v2_make(r.x + r.w + g, r.y - g), 2.0f, c);
    bmf_draw_line(layer, bmf_v2_make(r.x - g, r.y + r.h + g), bmf_v2_make(r.x + r.w + g, r.y + r.h + g), 2.0f, c);
    bmf_draw_line(layer, bmf_v2_make(r.x - g, r.y - g), bmf_v2_make(r.x - g, r.y + r.h + g), 2.0f, c);
    bmf_draw_line(layer, bmf_v2_make(r.x + r.w + g, r.y - g), bmf_v2_make(r.x + r.w + g, r.y + r.h + g), 2.0f, c);
}

static const char* title_hint(const game_state* s, i32 id) {
    switch (id) {
    case W_TITLE_CONTINUE: return s->run.active ? "Resume the saved run where you left it." : "No run in progress.";
    case W_TITLE_NEW: return "Three fights with your deck. Winning unlocks new cards.";
    case W_TITLE_DAILY: return s->utc_day ? "Today's seed and deck: the same run for everyone." : "No date known (offline test run).";
    case W_TITLE_DECK: return "Choose the cards your runs start with.";
    case W_TITLE_SETTINGS: return "Volume, text size and colours.";
    default: return "";
    }
}

static const char* widget_label(const game_state* s, i32 id) {
    switch (id) {
    case W_TITLE_CONTINUE: return "Continue";
    case W_TITLE_NEW: return "New Run";
    case W_TITLE_DAILY: return "Daily Run";
    case W_TITLE_DECK: return "Deck Builder";
    case W_TITLE_SETTINGS: return "Settings";
    case W_BUILD_DONE: return "Done";
    case W_BUILD_DEFAULT: return "Default Deck";
    case W_SET_RESET: return "Reset Profile";
    case W_SET_BACK: return s->settings_return == SCREEN_BATTLE ? "Back to Run" : "Back";
    case W_END_TURN: return "End Turn";
    case W_PAUSE_RESUME: return "Resume";
    case W_PAUSE_SETTINGS: return "Settings";
    case W_PAUSE_SAVE_QUIT: return "Save & Quit";
    case W_PAUSE_ABANDON: return "Abandon Run";
    case W_CONFIRM_YES: return "Yes";
    case W_CONFIRM_NO: return "No";
    case W_REWARD_SKIP: return "Rest (+8 HP)";
    case W_SUMMARY_CONTINUE: return "Continue";
    default: return "";
    }
}

static void draw_header(const game_state* s, const char* title, const char* hint) {
    f32 ts = text_scale(s);
    text_at(LAYER_UI, 20.0f, 16.0f, 20.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(title));
    if (hint) text_at(LAYER_UI, 620.0f, 22.0f, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_RIGHT, str_c(hint));
}

static void draw_title(const game_state* s, const ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const palette* pal = &PALETTES[s->profile.palette];
    // A slow ember glow behind the title.
    // Embers rising from the bottom edge, fading as they climb.
    for (i32 i = 0; i < 18; i++) {
        f32 rise = bmf_fmodf(p->time * (10.0f + (f32)(i % 5) * 3.0f) + (f32)i * 37.0f, 380.0f);
        f32 x = 20.0f + bmf_fmodf((f32)i * 113.0f, 600.0f) + 10.0f * bmf_sinf(p->time * 0.8f + (f32)i);
        f32 y = 370.0f - rise;
        f32 glow = 1.0f - rise / 380.0f;
        bmf_draw_circle(LAYER_BG, bmf_v2_make(x, y), 3.0f + (f32)(i % 3), color_alpha(pal->energy, 0.10f * glow));
        bmf_draw_circle(LAYER_BG, bmf_v2_make(x, y), 1.2f + (f32)(i % 2) * 0.6f, color_alpha(pal->energy, 0.55f * glow));
    }
    text_at(LAYER_UI, 48.0f, 30.0f, 44.0f, pal->energy, BMF_TEXT_ALIGN_LEFT, str_c("EMBERDECK"));
    text_at(LAYER_UI, 50.0f, 84.0f, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("Build a deck. Survive three fights. Keep the ember."));
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        draw_button(LAYER_UI, s, w->rect, widget_label(s, w->id), widget_focused(s, w), !(w->flags & WF_DISABLED));
    }
    // Profile panel.
    bmf_rect panel = bmf_rect_make(320.0f, 122.0f, 296.0f, 192.0f);
    draw_panel(LAYER_UI, panel, COL_PANEL, COL_PANEL_EDGE);
    f32 x = panel.x + 14.0f, y = panel.y + 12.0f, line = 17.0f * ts;
    text_at(LAYER_UI, x, y, 12.0f * ts, COL_FOCUS, BMF_TEXT_ALIGN_LEFT, str_c("PROFILE"));
    y += line + 4.0f;
    const profile_state* pr = &s->profile;
    textf(LAYER_UI, x, y, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "Runs won %i   lost %i", pr->runs_won, pr->runs_lost);
    y += line;
    textf(LAYER_UI, x, y, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "Cards unlocked %i / %i", unlocked_count(pr), CARD_KIND_COUNT);
    y += line;
    textf(LAYER_UI, x, y, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "Deck %i cards", deck_total(pr));
    y += line;
    if (s->utc_day == 0) textf(LAYER_UI, x, y, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, "Daily: no date");
    else if (pr->daily_day == s->utc_day) textf(LAYER_UI, x, y, 11.0f * ts, pr->daily_result == 1 ? pal->heal : pal->damage, BMF_TEXT_ALIGN_LEFT, "Daily %i: %s", s->utc_day, pr->daily_result == 1 ? "won" : "lost");
    else textf(LAYER_UI, x, y, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "Daily %i: not played", s->utc_day);
    y += line + 6.0f;
    if (s->run.active) {
        textf(LAYER_UI, x, y, 11.0f * ts, pal->energy, BMF_TEXT_ALIGN_LEFT, "Saved run: fight %i/%i, HP %i/%i", s->run.fight_index + 1, s->run.fight_count, s->run.player_hp, s->run.player_max_hp);
    }
    // The focused item's hint (a tooltip line).
    text_at(LAYER_UI, 48.0f, 330.0f, 10.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(title_hint(s, s->focus_id)));
}

static void draw_builder(const game_state* s, const ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const palette* pal = &PALETTES[s->profile.palette];
    const profile_state* pr = &s->profile;
    draw_header(s, "DECK BUILDER", "Left/Right or -/+: remove/add   PgUp/PgDn: page   Esc: done");
    i32 total = deck_total(pr);
    textf(LAYER_UI, 356.0f, 36.0f, 11.0f * ts, total < DECK_MIN || total > DECK_MAX ? pal->damage : COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "Deck %i cards (%i-%i)", total, DECK_MIN, DECK_MAX);
    // The list: a panel, rows clipped to the view, a scroll bar.
    bmf_rect view = L->list_view;
    draw_panel(LAYER_BG, bmf_rect_make(view.x - 2.0f, view.y - 2.0f, view.w + 4.0f, view.h + 4.0f), COL_PANEL, COL_PANEL_EDGE);
    bmf_draw_set_clip(LAYER_LIST, view);
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        if (w->id != W_BUILD_ROW) continue;
        bmf_rect r = w->rect;
        if (r.y + r.h < view.y || r.y > view.y + view.h) continue;   // outside the view: nothing to draw
        b32 locked = (w->flags & WF_LOCKED) != 0;
        const card_def* d = &CARDS[w->arg];
        b32 focused = widget_focused(s, w);
        draw_rect_tl(LAYER_LIST, r, 5.0f, focused ? COL_BUTTON_HOT : (w->arg % 2 ? 0x222837FF : 0x252B3BFF));
        f32 cy = r.y + r.h * 0.5f;
        bmf_draw_circle(LAYER_LIST, bmf_v2_make(r.x + 12.0f, cy), 8.0f, locked ? 0x50555FFF : pal->energy);
        textf(LAYER_LIST, r.x + 12.0f, cy, 10.0f, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "%i", d->cost);
        bmf_draw_rect(LAYER_LIST, bmf_v2_make(r.x + 26.0f, cy), bmf_v2_make(3.0f, r.h - 8.0f), 0.0f, locked ? 0x50555FFF : card_type_color(pal, d->type));
        text_at(LAYER_LIST, r.x + 34.0f, cy, 11.0f * ts, locked ? COL_DIM : COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c(d->name));
        if (locked) {
            text_at(LAYER_LIST, r.x + r.w - 10.0f, cy, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, str_c("LOCKED"));
            continue;
        }
        text_at(LAYER_LIST, r.x + 150.0f * ts, cy, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c(d->short_text));
        // - count + (positions match ui_activate's hit zones).
        f32 minus_x = r.x + r.w - 84.0f, plus_x = r.x + r.w - 30.0f, button = bmf_fminf(r.h - 4.0f, 22.0f);
        draw_rect_tl(LAYER_LIST, bmf_rect_make(minus_x, cy - button * 0.5f, 26.0f, button), 4.0f, COL_BUTTON);
        text_at(LAYER_LIST, minus_x + 13.0f, cy, 12.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("-"));
        draw_rect_tl(LAYER_LIST, bmf_rect_make(plus_x, cy - button * 0.5f, 26.0f, button), 4.0f, COL_BUTTON);
        text_at(LAYER_LIST, plus_x + 13.0f, cy, 12.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c("+"));
        i32 count = pr->deck_counts[w->arg];
        textf(LAYER_LIST, (minus_x + 26.0f + plus_x) * 0.5f, cy, 11.0f * ts, count > 0 ? pal->energy : COL_DIM, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "x%i", count);
    }
    bmf_draw_clear_clip(LAYER_LIST);
    // Scroll bar.
    f32 max_scroll = (f32)builder_max_scroll(s);
    if (max_scroll > 0.0f) {
        f32 track_x = view.x + view.w - 9.0f;
        f32 thumb_h = bmf_fmaxf(24.0f, view.h * view.h / L->list_content);
        f32 thumb_y = view.y + (view.h - thumb_h) * bmf_saturatef(p->scroll / max_scroll);
        draw_rect_tl(LAYER_UI, bmf_rect_make(track_x, view.y + 2.0f, 5.0f, view.h - 4.0f), 2.5f, 0x161A22FF);
        draw_rect_tl(LAYER_UI, bmf_rect_make(track_x, thumb_y, 5.0f, thumb_h), 2.5f, COL_DIM);
    }
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        if (w->id == W_BUILD_DONE || w->id == W_BUILD_DEFAULT) draw_button(LAYER_UI, s, w->rect, widget_label(s, w->id), widget_focused(s, w), 1);
    }
    // Detail panel of the focused card.
    bmf_rect panel = bmf_rect_make(372.0f, 52.0f, 250.0f, 292.0f);
    draw_panel(LAYER_UI, panel, COL_PANEL, COL_PANEL_EDGE);
    i32 kind = s->focus_id == W_BUILD_ROW ? s->focus_arg : -1;
    if (kind < 0) {
        text_wrapped(LAYER_UI, panel.x + panel.w * 0.5f, panel.y + 120.0f, panel.w - 30.0f, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("Pick a card in the list to see it here."));
        return;
    }
    b32 locked = !card_unlocked(pr, kind);
    draw_card(LAYER_UI, s, bmf_v2_make(panel.x + panel.w * 0.5f, panel.y + 100.0f), 136.0f, 180.0f, kind, 1, locked);
    f32 y = panel.y + 200.0f;
    const card_def* d = &CARDS[kind];
    if (locked) {
        text_wrapped(LAYER_UI, panel.x + panel.w * 0.5f, y, panel.w - 24.0f, 10.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("Locked. Win a run to unlock three new cards (a lost run unlocks one)."));
        return;
    }
    textf(LAYER_UI, panel.x + panel.w * 0.5f, y, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_CENTER, "In deck: %i of %i", pr->deck_counts[kind], DECK_COPY_MAX);
    y += 16.0f * ts;
    const char* glossary = d->weak ? "Weak: deals 25% less attack damage." :
                           d->vulnerable ? "Vulnerable: takes 50% more attack damage." :
                           d->strength ? "Strength: +1 damage per hit for each point, this fight." :
                           d->block ? "Block: absorbs damage until your next turn." :
                           d->draw ? "Drawing from an empty pile reshuffles your discard pile." : "Energy: 3 per turn; unspent energy is lost.";
    text_wrapped(LAYER_UI, panel.x + panel.w * 0.5f, y, panel.w - 24.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c(glossary));
}

static void draw_settings(const game_state* s, const ui_layout* L) {
    f32 ts = text_scale(s);
    const palette* pal = &PALETTES[s->profile.palette];
    const profile_state* pr = &s->profile;
    draw_header(s, "SETTINGS", "Left/Right: change   Esc: back");
    static const char* const text_names[3] = { "Small", "Normal", "Large" };
    static const char* const palette_names[2] = { "Standard", "Colour-blind" };
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        b32 focused = widget_focused(s, w);
        if (w->id == W_SET_RESET || w->id == W_SET_BACK) {
            draw_button(LAYER_UI, s, w->rect, widget_label(s, w->id), focused, !(w->flags & WF_DISABLED));
            continue;
        }
        bmf_rect r = w->rect;
        draw_rect_tl(LAYER_UI, r, 6.0f, focused ? COL_BUTTON_HOT : COL_PANEL);
        f32 cy = r.y + r.h * 0.5f;
        static const char* const labels[4] = { "Effects volume", "Music volume", "Text size", "Palette" };
        text_at(LAYER_UI, r.x + 14.0f, cy, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, str_c(labels[w->id - W_SET_SFX]));
        f32 x0 = r.x + 190.0f, x1 = r.x + r.w - 16.0f;
        if (w->id == W_SET_SFX || w->id == W_SET_MUSIC) {
            i32 value = w->id == W_SET_SFX ? pr->sfx_volume : pr->music_volume;
            f32 t = volume_of(value);
            draw_bar(LAYER_UI, bmf_rect_make(x0, cy - 5.0f, x1 - x0 - 40.0f, 10.0f), t, focused ? COL_FOCUS : pal->block);
            bmf_draw_circle(LAYER_UI, bmf_v2_make(x0 + 2.0f + (x1 - x0 - 44.0f) * t, cy), 7.0f, COL_TEXT);
            textf(LAYER_UI, x1, cy, 11.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, "%i", value * 10);
        } else {
            i32 options = w->id == W_SET_TEXT ? 3 : 2;
            i32 value = w->id == W_SET_TEXT ? pr->text_size : pr->palette;
            f32 chip_w = (x1 - x0) / (f32)options;
            for (i32 o = 0; o < options; o++) {
                bmf_rect chip = bmf_rect_make(x0 + chip_w * (f32)o + 2.0f, cy - 12.0f, chip_w - 4.0f, 24.0f);
                draw_rect_tl(LAYER_UI, chip, 5.0f, o == value ? (focused ? COL_FOCUS : pal->block) : COL_BUTTON);
                const char* name = w->id == W_SET_TEXT ? text_names[o] : palette_names[o];
                text_at(LAYER_UI, chip.x + chip.w * 0.5f, cy, text_fit(11.0f * ts, chip.w - 8.0f, str_c(name)), o == value ? COL_DARK : COL_TEXT,
                        BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, str_c(name));
            }
        }
    }
    // Palette preview: the gameplay colours with their icons.
    static const char* const names[5] = { "Damage", "Block", "Heal", "Buff", "Weak" };
    const bmf_color colors[5] = { pal->damage, pal->block, pal->heal, pal->buff, pal->debuff };
    static const i32 icons[5] = { ICON_SWORD, ICON_SHIELD, ICON_HEART, ICON_UP, ICON_DOWN };
    for (i32 i = 0; i < 5; i++) {
        f32 x = 120.0f + 100.0f * (f32)i;
        draw_icon(LAYER_UI, icons[i], bmf_v2_make(x, 256.0f), 9.0f, colors[i]);
        text_at(LAYER_UI, x, 272.0f, 10.0f * ts, colors[i], BMF_TEXT_ALIGN_CENTER, str_c(names[i]));
    }
}

static void draw_intent(i32 layer, const game_state* s, bmf_v2 c) {
    const run_state* r = &s->run;
    const palette* pal = &PALETTES[s->profile.palette];
    f32 ts = text_scale(s);
    if (r->intent_kind == INTENT_ATTACK) {
        i32 damage = run_hit_damage(r->intent_value, r->enemy_strength, r->enemy_weak, 0);
        draw_icon(layer, ICON_SWORD, bmf_v2_make(c.x - 14.0f, c.y), 9.0f, pal->damage);
        if (r->intent_hits > 1) textf(layer, c.x - 2.0f, c.y, 13.0f * ts, pal->damage, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "%ix%i", damage, r->intent_hits);
        else textf(layer, c.x - 2.0f, c.y, 13.0f * ts, pal->damage, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "%i", damage);
    } else if (r->intent_kind == INTENT_BLOCK) {
        draw_icon(layer, ICON_SHIELD, bmf_v2_make(c.x - 14.0f, c.y), 9.0f, pal->block);
        textf(layer, c.x - 2.0f, c.y, 13.0f * ts, pal->block, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "%i", r->intent_value);
    } else if (r->intent_kind == INTENT_BUFF) {
        draw_icon(layer, ICON_UP, bmf_v2_make(c.x - 14.0f, c.y), 9.0f, pal->buff);
        textf(layer, c.x - 2.0f, c.y, 13.0f * ts, pal->buff, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "+%i", r->intent_value);
    } else {
        draw_icon(layer, ICON_DOWN, bmf_v2_make(c.x - 14.0f, c.y), 9.0f, pal->debuff);
        textf(layer, c.x - 2.0f, c.y, 13.0f * ts, pal->debuff, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "Weak %i", r->intent_value);
    }
}

static const char* intent_explain(const game_state* s, char* buffer, i32 capacity) {
    const run_state* r = &s->run;
    if (r->intent_kind == INTENT_ATTACK) {
        i32 damage = run_hit_damage(r->intent_value, r->enemy_strength, r->enemy_weak, 0);
        if (r->intent_hits > 1) bmf_fmt_buf(buffer, capacity, "Intends to attack for %i damage, %i times.", damage, r->intent_hits);
        else bmf_fmt_buf(buffer, capacity, "Intends to attack for %i damage.", damage);
    } else if (r->intent_kind == INTENT_BLOCK) {
        bmf_fmt_buf(buffer, capacity, "Intends to gain %i block.", r->intent_value);
    } else if (r->intent_kind == INTENT_BUFF) {
        bmf_fmt_buf(buffer, capacity, "Intends to gain %i Strength (its attacks hit harder).", r->intent_value);
    } else {
        bmf_fmt_buf(buffer, capacity, "Intends to make you Weak for %i turns (25%% less damage).", r->intent_value);
    }
    return buffer;
}

static void draw_statuses(i32 layer, const game_state* s, f32 x, f32 y, i32 strength, i32 weak, i32 vulnerable) {
    const palette* pal = &PALETTES[s->profile.palette];
    f32 ts = text_scale(s);
    if (strength > 0) {
        draw_icon(layer, ICON_UP, bmf_v2_make(x + 6.0f, y), 6.0f, pal->buff);
        textf(layer, x + 15.0f, y, 10.0f * ts, pal->buff, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "Str %i", strength);
        x += 58.0f;
    }
    if (weak > 0) {
        draw_icon(layer, ICON_DOWN, bmf_v2_make(x + 6.0f, y), 6.0f, pal->debuff);
        textf(layer, x + 15.0f, y, 10.0f * ts, pal->debuff, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "Weak %i", weak);
        x += 62.0f;
    }
    if (vulnerable > 0) {
        draw_icon(layer, ICON_DOWN, bmf_v2_make(x + 6.0f, y), 6.0f, pal->damage);
        textf(layer, x + 15.0f, y, 10.0f * ts, pal->damage, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "Vuln %i", vulnerable);
    }
}

static void draw_battle(const game_state* s, const ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    const palette* pal = &PALETTES[s->profile.palette];
    const run_state* r = &s->run;
    const enemy_def* e = &ENEMIES[r->enemy_kind];
    // Top bar.
    draw_rect_tl(LAYER_BG, bmf_rect_make(0.0f, 0.0f, CANVAS_W, 32.0f), 0.0f, 0x181C26FF);
    textf(LAYER_UI, 14.0f, 16.0f, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "%sFight %i/%i", r->daily ? "Daily - " : "", r->fight_index + 1, r->fight_count);
    textf(LAYER_UI, 300.0f, 16.0f, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "Turn %i", r->turn);
    textf(LAYER_UI, 588.0f, 16.0f, 10.0f * ts, COL_DIM, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, "Draw %i  Discard %i  Deck %i", r->draw_count, r->discard_count, r->deck_count);
    // The foe: a blob with eyes, shaking and flashing when hit.
    i32 enemy_index = ui_find(L, W_ENEMY, 0);
    bmf_rect er = L->w[enemy_index].rect;
    bmf_v2 ec = bmf_v2_make(er.x + er.w * 0.5f, 104.0f);
    ec.x += bmf_sinf(p->time * 70.0f) * 5.0f * p->enemy_hurt;
    ec.y += bmf_sinf(p->time * 1.8f) * 2.0f;
    f32 body = r->enemy_kind == ENEMY_BOSS ? 44.0f : 36.0f;
    bmf_color enemy_color = color_mix(e->color, 0xFFFFFFFF, p->enemy_hurt * 0.7f);
    if (r->enemy_kind == ENEMY_BOSS) {
        bmf_draw_triangle(LAYER_UI, bmf_v2_make(ec.x - 30.0f, ec.y - 28.0f), bmf_v2_make(ec.x - 14.0f, ec.y - 36.0f), bmf_v2_make(ec.x - 40.0f, ec.y - 58.0f), 0xD8C9A8FF);
        bmf_draw_triangle(LAYER_UI, bmf_v2_make(ec.x + 30.0f, ec.y - 28.0f), bmf_v2_make(ec.x + 14.0f, ec.y - 36.0f), bmf_v2_make(ec.x + 40.0f, ec.y - 58.0f), 0xD8C9A8FF);
    }
    bmf_draw_circle(LAYER_UI, bmf_v2_make(ec.x, ec.y + body * 0.9f), body * 0.9f, 0x00000040);
    bmf_draw_circle(LAYER_UI, ec, body, enemy_color);
    bmf_draw_circle(LAYER_UI, bmf_v2_make(ec.x - body * 0.35f, ec.y - body * 0.15f), body * 0.18f, 0xF8F4E8FF);
    bmf_draw_circle(LAYER_UI, bmf_v2_make(ec.x + body * 0.35f, ec.y - body * 0.15f), body * 0.18f, 0xF8F4E8FF);
    bmf_draw_circle(LAYER_UI, bmf_v2_make(ec.x - body * 0.32f, ec.y - body * 0.12f), body * 0.08f, COL_DARK);
    bmf_draw_circle(LAYER_UI, bmf_v2_make(ec.x + body * 0.38f, ec.y - body * 0.12f), body * 0.08f, COL_DARK);
    bmf_draw_line(LAYER_UI, bmf_v2_make(ec.x - body * 0.3f, ec.y + body * 0.35f), bmf_v2_make(ec.x + body * 0.3f, ec.y + body * 0.3f), 2.5f, COL_DARK);
    // Intent bubble above, name and HP bar below.
    draw_rect_tl(LAYER_UI, bmf_rect_make(ec.x - 42.0f, 36.0f, 84.0f, 22.0f), 11.0f, 0x10131AE0);
    draw_intent(LAYER_UI, s, bmf_v2_make(ec.x, 47.0f));
    text_at(LAYER_UI, 320.0f, 150.0f, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c(e->name));
    bmf_rect hp_bar = bmf_rect_make(255.0f, 166.0f, 130.0f, 12.0f);
    draw_bar(LAYER_UI, hp_bar, p->enemy_hp_shown / (f32)bmf_max_i32(1, r->enemy_max_hp), pal->damage);
    textf(LAYER_UI, 320.0f, 172.0f, 9.0f, COL_TEXT, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "%i/%i", r->enemy_hp, r->enemy_max_hp);
    if (r->enemy_block > 0) {
        draw_icon(LAYER_UI, ICON_SHIELD, bmf_v2_make(238.0f, 172.0f), 9.0f, pal->block);
        textf(LAYER_UI, 238.0f, 171.0f, 9.0f, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "%i", r->enemy_block);
    }
    draw_statuses(LAYER_UI, s, 262.0f, 190.0f, r->enemy_strength, r->enemy_weak, r->enemy_vulnerable);
    // The player: HP, block, energy, statuses.
    bmf_rect panel = bmf_rect_make(12.0f, 174.0f, 200.0f, 54.0f);
    draw_panel(LAYER_UI, panel, color_mix(COL_PANEL, pal->damage, p->player_hurt * 0.5f), COL_PANEL_EDGE);
    textf(LAYER_UI, panel.x + 10.0f, panel.y + 7.0f, 10.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "HP %i/%i", r->player_hp, r->player_max_hp);
    draw_bar(LAYER_UI, bmf_rect_make(panel.x + 10.0f, panel.y + 21.0f, 120.0f, 10.0f), p->player_hp_shown / (f32)bmf_max_i32(1, r->player_max_hp), pal->heal);
    if (r->player_block > 0) {
        draw_icon(LAYER_UI, ICON_SHIELD, bmf_v2_make(panel.x + 150.0f, panel.y + 22.0f), 11.0f, pal->block);
        textf(LAYER_UI, panel.x + 150.0f, panel.y + 21.0f, 10.0f, COL_DARK, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "%i", r->player_block);
    }
    for (i32 i = 0; i < PLAYER_ENERGY + 2; i++) {
        bmf_v2 orb = bmf_v2_make(panel.x + 16.0f + 16.0f * (f32)i, panel.y + 43.0f);
        if (i < r->player_energy) bmf_draw_circle(LAYER_UI, orb, 6.0f, pal->energy);
        else if (i < PLAYER_ENERGY) bmf_draw_ring(LAYER_UI, orb, 6.0f, 1.5f, color_alpha(pal->energy, 0.6f));
    }
    textf(LAYER_UI, panel.x + 104.0f, panel.y + 43.0f, 10.0f * ts, pal->energy, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, "Energy %i", r->player_energy);
    draw_statuses(LAYER_UI, s, panel.x + 2.0f, panel.y - 10.0f, r->player_strength, r->player_weak, 0);
    // Buttons: pause and end turn.
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        if (w->id == W_END_TURN) draw_button(LAYER_UI, s, w->rect, widget_label(s, w->id), widget_focused(s, w), 1);
        if (w->id == W_PAUSE) {
            draw_rect_tl(LAYER_UI, w->rect, 5.0f, widget_focused(s, w) ? COL_BUTTON_HOT : COL_BUTTON);
            bmf_v2 c = bmf_rect_center(w->rect);
            bmf_draw_rect(LAYER_UI, bmf_v2_make(c.x - 4.0f, c.y), bmf_v2_make(4.0f, 12.0f), 0.0f, COL_TEXT);
            bmf_draw_rect(LAYER_UI, bmf_v2_make(c.x + 4.0f, c.y), bmf_v2_make(4.0f, 12.0f), 0.0f, COL_TEXT);
        }
    }
    text_at(LAYER_UI, 573.0f, 240.0f, 8.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("E / Y"));
    // The hand: cards in order, the focused one lifted and drawn last, the dragged one at the pointer.
    i32 dragged = s->press_active && s->dragging && s->press_widget == W_HAND_CARD ? s->press_arg : -1;
    i32 focused_card = s->focus_id == W_HAND_CARD && s->overlay == OVERLAY_NONE ? s->focus_arg : -1;
    for (i32 pass = 0; pass < 2; pass++) {
        for (i32 i = 0; i < r->hand_count; i++) {
            if (i == dragged || (pass == 0) == (i == focused_card)) continue;
            bmf_rect cr = hand_card_rect(r->hand_count, i);
            f32 lift = p->hand_lift[i] * 16.0f;
            b32 affordable = CARDS[r->hand[i]].cost <= r->player_energy;
            draw_card(LAYER_CARDS, s, bmf_v2_make(cr.x + cr.w * 0.5f, cr.y + cr.h * 0.5f - lift), cr.w, cr.h, r->hand[i], 0, !affordable);
        }
    }
    if (dragged >= 0 && dragged < r->hand_count) {
        b32 will_play = s->drag_pos.y < PLAY_LINE_Y;
        bmf_draw_line(LAYER_DRAG, bmf_v2_make(20.0f, PLAY_LINE_Y), bmf_v2_make(500.0f, PLAY_LINE_Y), 1.0f, color_alpha(will_play ? COL_FOCUS : COL_DIM, 0.5f));
        draw_card(LAYER_DRAG, s, s->drag_pos, HAND_CARD_W, HAND_CARD_H, r->hand[dragged], 0, CARDS[r->hand[dragged]].cost > r->player_energy);
        if (will_play) text_at(LAYER_DRAG, s->drag_pos.x, s->drag_pos.y - HAND_CARD_H * 0.5f - 14.0f, 10.0f * ts, COL_FOCUS, BMF_TEXT_ALIGN_CENTER, str_c("release to play"));
    }
    // The detail panel (tooltip) for the focused card or the foe.
    if (s->overlay == OVERLAY_NONE && dragged < 0) {
        bmf_rect panel_r = bmf_rect_make(452.0f, 40.0f, 178.0f, 146.0f);
        if (focused_card >= 0 && focused_card < r->hand_count) {
            const card_def* d = &CARDS[r->hand[focused_card]];
            draw_panel(LAYER_POPUP, panel_r, 0x1A1F2CF0, card_type_color(pal, d->type));
            textf(LAYER_POPUP, panel_r.x + 10.0f, panel_r.y + 9.0f, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, "%s", d->name);
            textf(LAYER_POPUP, panel_r.x + panel_r.w - 10.0f, panel_r.y + 9.0f, 12.0f * ts, pal->energy, BMF_TEXT_ALIGN_RIGHT, "%i", d->cost);
            f32 y = panel_r.y + 30.0f * ts;
            y += text_wrapped(LAYER_POPUP, panel_r.x + 10.0f, y, panel_r.w - 20.0f, 10.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(d->text));
            if (d->cost > r->player_energy) text_wrapped(LAYER_POPUP, panel_r.x + 10.0f, y + 4.0f, panel_r.w - 20.0f, 9.5f * ts, pal->damage, BMF_TEXT_ALIGN_LEFT, str_c("Not enough energy."));
            else text_wrapped(LAYER_POPUP, panel_r.x + 10.0f, y + 4.0f, panel_r.w - 20.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c("Enter / A, click, or drag it up to play."));
        } else if (s->focus_id == W_ENEMY) {
            char buffer[120];
            draw_panel(LAYER_POPUP, panel_r, 0x1A1F2CF0, e->color);
            text_at(LAYER_POPUP, panel_r.x + 10.0f, panel_r.y + 9.0f, 12.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(e->name));
            f32 y = panel_r.y + 30.0f * ts;
            y += text_wrapped(LAYER_POPUP, panel_r.x + 10.0f, y, panel_r.w - 20.0f, 10.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_LEFT, str_c(intent_explain(s, buffer, (i32)sizeof buffer)));
            text_wrapped(LAYER_POPUP, panel_r.x + 10.0f, y + 4.0f, panel_r.w - 20.0f, 9.0f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(e->lore));
        }
    }
    // Popups: rising numbers.
    for (i32 i = 0; i < p->popup_count; i++) {
        f32 a = 1.0f - bmf_smoothstepf(0.6f, 1.1f, p->popup_age[i]);
        i32 kind = p->popup_kind[i];
        bmf_color c = kind == 0 ? pal->damage : kind == 1 ? pal->heal : pal->block;
        textf(LAYER_POPUP, p->popup_pos[i].x, p->popup_pos[i].y, 18.0f, color_alpha(c, a), BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, kind == 0 ? "-%i" : "+%i", p->popup_value[i]);
    }
    // "Your turn" banner for the first second of a turn.
    if (p->turn_banner < 1.0f && s->overlay == OVERLAY_NONE) {
        f32 a = 1.0f - bmf_smoothstepf(0.5f, 1.0f, p->turn_banner);
        textf(LAYER_POPUP, 300.0f, 214.0f, 14.0f * ts, color_alpha(COL_FOCUS, a), BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, "Turn %i", r->turn);
    }
}

static void draw_reward(const game_state* s, const ui_layout* L) {
    f32 ts = text_scale(s);
    const run_state* r = &s->run;
    text_at(LAYER_UI, 320.0f, 18.0f, 20.0f * ts, COL_FOCUS, BMF_TEXT_ALIGN_CENTER, str_c("FIGHT WON"));
    textf(LAYER_UI, 320.0f, 42.0f, 10.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, "Add one card to your run deck (%i cards), or rest.   HP %i/%i", r->deck_count, r->player_hp, r->player_max_hp);
    for (i32 i = 0; i < L->count; i++) {
        const ui_widget* w = &L->w[i];
        if (w->id == W_REWARD_CARD) {
            bmf_rect cr = w->rect;
            f32 lift = widget_focused(s, w) ? 4.0f : 0.0f;
            draw_card(LAYER_CARDS, s, bmf_v2_make(cr.x + cr.w * 0.5f, cr.y + cr.h * 0.5f - lift), cr.w, cr.h, r->reward[w->arg], 1, 0);
        } else {
            draw_button(LAYER_UI, s, w->rect, widget_label(s, w->id), widget_focused(s, w), 1);
        }
    }
    text_at(LAYER_UI, 320.0f, 312.0f, 9.5f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("Arrows / D-pad choose   Enter / A take   Tap twice on touch"));
}

static void draw_summary(const game_state* s, const ui_layout* L) {
    f32 ts = text_scale(s);
    const palette* pal = &PALETTES[s->profile.palette];
    const run_state* r = &s->run;
    bmf_rect panel = bmf_rect_make(150.0f, 24.0f, 340.0f, 266.0f);
    draw_panel(LAYER_UI, panel, COL_PANEL, r->result == 1 ? pal->heal : pal->damage);
    text_at(LAYER_UI, 320.0f, 40.0f, 24.0f * ts, r->result == 1 ? pal->heal : pal->damage, BMF_TEXT_ALIGN_CENTER, str_c(r->result == 1 ? "RUN WON" : "RUN LOST"));
    if (r->daily) textf(LAYER_UI, 320.0f, 70.0f * ts, 10.5f * ts, COL_FOCUS, BMF_TEXT_ALIGN_CENTER, "Daily run %i", r->day);
    f32 y = 96.0f, line = 18.0f * ts;
    static const char* const labels[6] = { "Fights won", "Turns", "Cards played", "Damage dealt", "Damage taken", "Deck size" };
    const i32 values[6] = { r->fights_won, r->turns_total, r->cards_played, r->damage_dealt, r->damage_taken, r->deck_count };
    for (i32 i = 0; i < 6; i++) {
        text_at(LAYER_UI, 190.0f, y, 11.5f * ts, COL_DIM, BMF_TEXT_ALIGN_LEFT, str_c(labels[i]));
        textf(LAYER_UI, 450.0f, y, 11.5f * ts, COL_TEXT, BMF_TEXT_ALIGN_RIGHT, "%i", values[i]);
        y += line;
    }
    y += 4.0f;
    if (r->unlocked_count > 0) {
        char buffer[160];
        i32 length = bmf_fmt_buf(buffer, (i32)sizeof buffer, "Unlocked:");
        for (i32 i = 0; i < r->unlocked_count; i++)
            length += bmf_fmt_buf(buffer + length, (i32)sizeof buffer - length, "%s %s", i ? "," : "", CARDS[r->unlocked_cards[i]].name);
        text_wrapped(LAYER_UI, 320.0f, y, 300.0f, 11.0f * ts, pal->energy, BMF_TEXT_ALIGN_CENTER, bmf_str_make(buffer, bmf_min_i32(length, (i32)sizeof buffer - 1)));
    } else {
        text_at(LAYER_UI, 320.0f, y, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c("Every card is unlocked."));
    }
    for (i32 i = 0; i < L->count; i++) draw_button(LAYER_UI, s, L->w[i].rect, widget_label(s, L->w[i].id), widget_focused(s, &L->w[i]), 1);
}

static const char* confirm_text(i32 kind, const char** title) {
    switch (kind) {
    case CONFIRM_NEW_RUN: *title = "Start a new run?"; return "Your saved run will be abandoned and counted as lost.";
    case CONFIRM_DAILY_RUN: *title = "Start the daily run?"; return "Your saved run will be abandoned and counted as lost.";
    case CONFIRM_SAVE_QUIT: *title = "Save and quit?"; return "The run is saved. Continue it later from the title screen.";
    case CONFIRM_ABANDON: *title = "Abandon this run?"; return "It ends now and counts as a lost run.";
    case CONFIRM_RESET_PROFILE: *title = "Reset your profile?"; return "Unlocks, statistics, your deck and any saved run are deleted. Settings stay.";
    default: *title = ""; return "";
    }
}

static void draw_overlay(const game_state* s, const ui_layout* L, const present_state* p) {
    f32 ts = text_scale(s);
    f32 fade = bmf_saturatef(p->screen_age * 8.0f);
    bmf_draw_rect(LAYER_OVERLAY, bmf_v2_make(CANVAS_W * 0.5f, CANVAS_H * 0.5f), bmf_v2_make(CANVAS_W * 3.0f, CANVAS_H * 3.0f), 0.0f, color_alpha(0x05060AFF, 0.78f * fade));
    if (s->overlay == OVERLAY_PAUSE) {
        bmf_rect panel = bmf_rect_make(200.0f, 62.0f, 240.0f, 236.0f);
        draw_panel(LAYER_OVERLAY, panel, COL_PANEL, COL_PANEL_EDGE);
        text_at(LAYER_OVERLAY_UI, 320.0f, 80.0f, 18.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c("PAUSED"));
    } else {
        const char* title;
        const char* message = confirm_text(s->confirm_kind, &title);
        bmf_rect panel = bmf_rect_make(150.0f, 108.0f, 340.0f, 162.0f);
        f32 scale_in = 0.9f + 0.1f * bmf_smoothstepf(0.0f, 0.15f, p->screen_age);
        bmf_v2 c = bmf_rect_center(panel);
        panel = bmf_rect_make(c.x - panel.w * 0.5f * scale_in, c.y - panel.h * 0.5f * scale_in, panel.w * scale_in, panel.h * scale_in);
        draw_panel(LAYER_OVERLAY, panel, COL_PANEL, COL_FOCUS);
        text_at(LAYER_OVERLAY_UI, 320.0f, 124.0f, 16.0f * ts, COL_TEXT, BMF_TEXT_ALIGN_CENTER, str_c(title));
        text_wrapped(LAYER_OVERLAY_UI, 320.0f, 152.0f, 300.0f, 11.0f * ts, COL_DIM, BMF_TEXT_ALIGN_CENTER, str_c(message));
    }
    for (i32 i = 0; i < L->count; i++) draw_button(LAYER_OVERLAY_UI, s, L->w[i].rect, widget_label(s, L->w[i].id), widget_focused(s, &L->w[i]), 1);
}

static void game_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    (void)alpha;
    const game_state* s = (const game_state*)state;
    const present_state* p = (const present_state*)cx->present;
    // The canvas camera: 640 x 360 units fitted into the view, centered.
    f32 scale;
    bmf_v2 offset;
    canvas_fit(cx->view_size, &scale, &offset);
    bmf_camera camera = bmf_camera_screen_default();
    camera.pixels_per_unit = scale;
    camera.position = bmf_v2_make(-offset.x / scale, -offset.y / scale);
    for (i32 layer = 0; layer < LAYER_COUNT; layer++) bmf_draw_camera_push(layer, &camera);
    bmf_draw_set_clear_color(0x0A0B0FFF);
    bmf_draw_rect(LAYER_BG, bmf_v2_make(CANVAS_W * 0.5f, CANVAS_H * 0.5f), bmf_v2_make(CANVAS_W, CANVAS_H), 0.0f, COL_BG);

    ui_layout L;
    // The screen below an overlay is drawn from its own layout.
    game_state below = *s;
    below.overlay = OVERLAY_NONE;
    ui_build(&below, p->scroll, &L);
    switch (s->screen) {
    case SCREEN_TITLE: draw_title(s, &L, p); break;
    case SCREEN_BUILDER: draw_builder(s, &L, p); break;
    case SCREEN_SETTINGS: draw_settings(s, &L); break;
    case SCREEN_BATTLE: draw_battle(s, &L, p); break;
    case SCREEN_REWARD: draw_reward(s, &L); break;
    case SCREEN_SUMMARY: draw_summary(s, &L); break;
    default: break;
    }
    if (s->overlay != OVERLAY_NONE) {
        ui_build(s, p->scroll, &L);
        draw_overlay(s, &L, p);
        draw_focus(LAYER_OVERLAY_FOCUS, p);
    } else {
        // A focused list row's cursor is clipped to the list (its row may be half scrolled out).
        if (s->screen == SCREEN_BUILDER && s->focus_id == W_BUILD_ROW)
            bmf_draw_set_clip(LAYER_FOCUS, bmf_rect_make(BUILDER_LIST_X - 4.0f, BUILDER_LIST_Y - 2.0f, BUILDER_LIST_W + 8.0f, BUILDER_LIST_H + 4.0f));
        if (!(s->press_active && s->dragging && s->press_widget == W_HAND_CARD)) draw_focus(LAYER_FOCUS, p);
    }
    if (s->toast != TOAST_NONE) {
        f32 ts = text_scale(s);
        bmf_str text = str_c(TOAST_TEXT[s->toast]);
        f32 w = bmf_text_measure(11.0f * ts, text).x + 24.0f;
        draw_rect_tl(LAYER_TOAST, bmf_rect_make(320.0f - w * 0.5f, 322.0f - 154.0f * (s->screen == SCREEN_BATTLE ? 1.0f : 0.0f), w, 24.0f), 12.0f, 0x000000D0);
        text_at(LAYER_TOAST, 320.0f, 334.0f - 154.0f * (s->screen == SCREEN_BATTLE ? 1.0f : 0.0f), 11.0f * ts, COL_FOCUS, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, text);
    }
    // Fade in after a screen change.
    f32 fade = 1.0f - bmf_saturatef(p->screen_age * 6.0f);
    if (fade > 0.0f && s->overlay == OVERLAY_NONE)
        bmf_draw_rect(LAYER_FADE, bmf_v2_make(CANVAS_W * 0.5f, CANVAS_H * 0.5f), bmf_v2_make(CANVAS_W, CANVAS_H), 0.0f, color_alpha(COL_BG, fade));
}

// ---------------------------------------------------------------- the game
static const bmf_game_desc game_desc = {
    .api_version = BMF_API_VERSION,
    .name = "emberdeck",
    .state_size = (i32)sizeof(game_state),
    .state_layout_hash = 0x23008a6dfae1d565ull,   // of game_fields; a debug run with a stale value prints the right one
    .tick_rate = 60,
    // Sized from `mem` and `profile` over the golden replays: level high water 382 KB (the baked
    // sounds), frame high water 0.7 MB, instances_max 3838 (scroll_settings, large text); scratch and
    // permanent unused. About 2x headroom each.
    .memory = {
        .permanent = 64 * 1024,
        .level = 768 * 1024,
        .frame = 1280 * 1024,
        .scratch = 64 * 1024,
        .max_draw_instances = 8192,
    },
    .fields = game_fields,
    .field_count = (i32)(sizeof game_fields / sizeof game_fields[0]),
    .actions = game_actions,
    .action_count = (i32)(sizeof game_actions / sizeof game_actions[0]),
    .init = game_init,
    .tick = game_tick,
    .draw = game_draw,
    .present_size = (i32)sizeof(present_state),
    .present_fields = present_fields,
    .present_field_count = (i32)(sizeof present_fields / sizeof present_fields[0]),
    .present = game_present,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &game_desc; }
