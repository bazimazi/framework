// games/marblewright: a physics puzzle game (task 2-10, built from the public docs only).
//
// Every level has a marble held at its start, a cup (the goal) and some machinery: walls,
// pegs, trampolines, crates and glass panes the player may tap away, ropes the player may cut,
// seesaws and spinners. The player places a few pieces from the level's stock (long and short
// planks at any 15-degree angle, round bumpers), then presses GO: the marble drops and the
// physics runs. The marble resting in the cup for half a second clears the level. STOP puts
// everything back (the placed pieces stay); RETRY also clears the placed pieces.
//
// Controls: mouse or touch: tap a tool, tap the board to place, tap a placed piece to take it
// back, tap a crate or glass pane to remove it, tap a rope to cut it. Keyboard: 1/2/3 tools,
// Q/E rotate, arrows or WASD move the cursor, Enter places/removes/cuts at the cursor, Space
// GO/STOP, R retry, Escape level select, N next level after a win.
//
// The state holds a physics world (BMF_PHYS_DECL) plus the level's object table; the world is
// rebuilt from the level description and the placed pieces on every STOP and RETRY.
//
// bmf-lint: sim

#include "bmf.h"

// ---------------------------------------------------------------- constants
enum {
    MW_LEVEL_COUNT = 8,
    MW_MAX_OBJECTS = 40,
    MW_MAX_PIECES = 12,
    MW_TOOL_COUNT = 3,
    MW_MAX_BODIES = 64,
    MW_MAX_SHAPES = 128,
    MW_MAX_JOINTS = 16,
    MW_MAX_CONTACTS = 256,
    MW_CONFETTI = 96,
    MW_TRAIL = 14,
};

enum { MW_SCREEN_MENU = 0, MW_SCREEN_PLAY = 1, MW_SCREEN_WIN = 2 };
enum { MW_MODE_EDIT = 0, MW_MODE_RUN = 1 };
enum { MW_TOOL_LONG = 0, MW_TOOL_SHORT = 1, MW_TOOL_BUMPER = 2 };

// Level element and object kinds.
enum {
    MW_E_NONE = 0,
    MW_E_WALL,     // static box
    MW_E_BOUNCE,   // static box, very bouncy (trampoline)
    MW_E_PEG,      // static circle (w = radius)
    MW_E_CRATE,    // dynamic box, tap to remove
    MW_E_GLASS,    // static box, tap to remove
    MW_E_SEESAW,   // dynamic plank on a pivot at its center
    MW_E_HANG,     // dynamic box hanging from (ax, ay) by a rope, tap the rope to cut
    MW_E_SPINNER,  // kinematic bar turning at `speed` rad/s while the machine runs
    MW_E_PIECE,    // a placed piece (objects only)
    MW_E_BALL,     // the marble (objects only)
    MW_E_GOAL,     // the cup (objects only)
};

static const f32 MW_FIELD_W = 32.0f;          // m: the view shows 32 x 18 m
static const f32 MW_FIELD_H = 18.0f;
static const f32 MW_TOOLBAR_H = 2.0f;         // m: the bottom strip holds the toolbar
static const f32 MW_BALL_RADIUS = 0.45f;
static const f32 MW_GOAL_DEPTH = 1.2f;        // m: inner depth of the cup
static const f32 MW_GOAL_WALL = 0.3f;         // m: cup wall thickness
static const f32 MW_WIN_SECONDS = 0.5f;       // marble in the cup this long clears the level
static const f32 MW_ANGLE_STEP = 0.261799388f; // 15 degrees
static const f32 MW_CURSOR_SPEED = 9.0f;      // m/s with the arrow keys
static const f32 MW_ROPE_PICK = 0.4f;         // m: a tap this close to a rope cuts it
static const f32 MW_PLANK_HALF_H = 0.16f;
static const f32 MW_LONG_HALF_W = 2.0f;
static const f32 MW_SHORT_HALF_W = 1.1f;
static const f32 MW_BUMPER_RADIUS = 0.55f;

// ---------------------------------------------------------------- levels
typedef struct mw_elem {
    i32 kind;
    f32 x, y;       // center (m)
    f32 w, h;       // full size (PEG: w = radius)
    f32 angle;      // radians
    f32 ax, ay;     // HANG: rope anchor
    f32 speed;      // SPINNER: rad/s
} mw_elem;

typedef struct mw_level {
    const char* name;
    const char* hint;
    bmf_v2 ball;            // marble start
    b32 ball_rope;          // the marble hangs from ball_anchor (a pendulum)
    bmf_v2 ball_anchor;
    bmf_v2 goal;            // x: cup center, y: top of the cup's floor
    f32 goal_width;         // inner width
    f32 goal_left, goal_right; // wall heights above the cup's floor
    i32 tools[MW_TOOL_COUNT];
    i32 angle_step;         // starting tool angle in 15-degree steps
    const mw_elem* elems;   // the level's own array (MW_ELEMS_<n>)
    i32 elem_count;
} mw_level;

// Each level's elements are a static array of their own; the level points at it and counts
// it with sizeof (no sentinel, no fixed capacity). Rows name their fields: those left out are 0.
static const mw_elem MW_ELEMS_1[] = {
    { .kind = MW_E_WALL, .x = 11.4f, .y = 3.1f, .w = 22.8f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 29.7f, .y = 3.1f, .w = 4.6f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_2[] = {
    { .kind = MW_E_WALL, .x = 5.0f, .y = 12.0f, .w = 8.0f, .h = 0.5f, .angle = -0.28f },
    { .kind = MW_E_GLASS, .x = 9.2f, .y = 11.3f, .w = 0.4f, .h = 1.6f },
    { .kind = MW_E_WALL, .x = 6.5f, .y = 3.1f, .w = 13.0f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 22.35f, .y = 3.1f, .w = 5.9f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 30.5f, .y = 3.1f, .w = 3.0f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_3[] = {
    { .kind = MW_E_WALL, .x = 4.0f, .y = 12.8f, .w = 8.0f, .h = 0.5f, .angle = -0.10f },
    { .kind = MW_E_WALL, .x = 21.6f, .y = 8.1f, .w = 7.4f, .h = 0.5f },
    { .kind = MW_E_WALL, .x = 30.9f, .y = 8.1f, .w = 2.2f, .h = 0.5f },
    { .kind = MW_E_WALL, .x = 16.0f, .y = 2.5f, .w = 32.0f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_4[] = {
    { .kind = MW_E_WALL, .x = 12.2f, .y = 3.1f, .w = 24.4f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 30.6f, .y = 3.1f, .w = 2.8f, .h = 1.0f },
    { .kind = MW_E_BOUNCE, .x = 10.0f, .y = 3.8f, .w = 3.0f, .h = 0.4f },
    { .kind = MW_E_WALL, .x = 15.0f, .y = 7.0f, .w = 0.6f, .h = 7.0f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_5[] = {
    { .kind = MW_E_WALL, .x = 12.6f, .y = 3.1f, .w = 25.2f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 31.2f, .y = 3.1f, .w = 1.6f, .h = 1.0f },
    { .kind = MW_E_SEESAW, .x = 12.0f, .y = 7.0f, .w = 9.0f, .h = 0.4f },
    { .kind = MW_E_WALL, .x = 12.0f, .y = 5.0f, .w = 0.5f, .h = 3.4f },
    { .kind = MW_E_CRATE, .x = 15.5f, .y = 7.9f, .w = 1.4f, .h = 1.4f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_6[] = {
    { .kind = MW_E_WALL, .x = 27.5f, .y = 5.7f, .w = 4.2f, .h = 5.4f },
    { .kind = MW_E_WALL, .x = 16.0f, .y = 2.5f, .w = 32.0f, .h = 1.0f },
    { .kind = MW_E_PEG, .x = 18.5f, .y = 9.0f, .w = 0.4f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_7[] = {
    { .kind = MW_E_WALL, .x = 6.5f, .y = 11.5f, .w = 12.0f, .h = 0.5f, .angle = -0.35f },
    { .kind = MW_E_WALL, .x = 12.6f, .y = 3.1f, .w = 25.2f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = 30.9f, .y = 3.1f, .w = 2.2f, .h = 1.0f },
    { .kind = MW_E_SPINNER, .x = 18.0f, .y = 7.0f, .w = 6.0f, .h = 0.4f, .speed = -1.4f },
    { .kind = MW_E_WALL, .x = 18.0f, .y = 13.0f, .w = 9.0f, .h = 0.5f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};
static const mw_elem MW_ELEMS_8[] = {
    { .kind = MW_E_WALL, .x = 6.0f, .y = 11.2f, .w = 8.4f, .h = 0.5f, .angle = -0.2f },
    { .kind = MW_E_WALL, .x = 10.9f, .y = 9.7f, .w = 1.6f, .h = 0.4f },
    { .kind = MW_E_CRATE, .x = 10.9f, .y = 10.6f, .w = 1.4f, .h = 1.4f },
    { .kind = MW_E_GLASS, .x = 16.0f, .y = 6.0f, .w = 6.0f, .h = 0.4f },
    { .kind = MW_E_BOUNCE, .x = 15.5f, .y = 3.8f, .w = 3.0f, .h = 0.4f },
    { .kind = MW_E_WALL, .x = 28.0f, .y = 5.15f, .w = 4.4f, .h = 5.1f },
    { .kind = MW_E_PEG, .x = 22.0f, .y = 12.5f, .w = 0.4f },
    { .kind = MW_E_WALL, .x = 16.0f, .y = 2.5f, .w = 32.0f, .h = 1.0f },
    { .kind = MW_E_WALL, .x = -0.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
    { .kind = MW_E_WALL, .x = 32.3f, .y = 10.0f, .w = 0.6f, .h = 16.0f },
};

static const mw_level MW_LEVELS[MW_LEVEL_COUNT] = {
    // 1: one plank turns a straight drop into a roll to the cup.
    {
        .name = "First Drop",
        .hint = "Place a plank so the marble rolls to the cup",
        .ball = { 5.0f, 15.5f },
        .goal = { 25.0f, 2.4f }, .goal_width = 3.4f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 1, 0, 0 }, .angle_step = -2,
        .elems = MW_ELEMS_1, .elem_count = (i32)(sizeof MW_ELEMS_1 / sizeof MW_ELEMS_1[0]),
    },
    // 2: a glass stopper holds the marble on a shelf; break it, then bridge the gap.
    {
        .name = "Glass Floor",
        .hint = "Tap glass to break it, then bridge the gap",
        .ball = { 3.0f, 15.5f },
        .goal = { 27.0f, 2.4f }, .goal_width = 3.4f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 1, 1, 0 }, .angle_step = 0,
        .elems = MW_ELEMS_2, .elem_count = (i32)(sizeof MW_ELEMS_2 / sizeof MW_ELEMS_2[0]),
    },
    // 3: a high shelf and a wide gap to the cup's ledge: build a ramp across.
    {
        .name = "Mind the Gap",
        .hint = "Planks rotate with Q and E",
        .ball = { 2.5f, 15.0f },
        .goal = { 27.6f, 7.4f }, .goal_width = 3.2f, .goal_left = 0.95f, .goal_right = 2.4f,
        .tools = { 2, 1, 0 }, .angle_step = -1,
        .elems = MW_ELEMS_3, .elem_count = (i32)(sizeof MW_ELEMS_3 / sizeof MW_ELEMS_3[0]),
    },
    // 4: a trampoline and a wall: kick the bounce sideways.
    {
        .name = "Bounce House",
        .hint = "Trampolines and bumpers are springy",
        .ball = { 4.0f, 16.0f },
        .goal = { 26.5f, 2.4f }, .goal_width = 3.4f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 1, 1, 1 }, .angle_step = 2,
        .elems = MW_ELEMS_4, .elem_count = (i32)(sizeof MW_ELEMS_4 / sizeof MW_ELEMS_4[0]),
    },
    // 5: a seesaw held down by a crate: take the crate away at the right moment.
    {
        .name = "Seesaw",
        .hint = "Crates can be tapped away, even while it runs",
        .ball = { 9.0f, 15.5f },
        .goal = { 27.0f, 2.4f }, .goal_width = 3.4f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 0, 1, 0 }, .angle_step = 0,
        .elems = MW_ELEMS_5, .elem_count = (i32)(sizeof MW_ELEMS_5 / sizeof MW_ELEMS_5[0]),
    },
    // 6: the marble swings on a rope; cut it at the right moment.
    {
        .name = "Pendulum",
        .hint = "Tap the rope to cut it",
        .ball = { 6.0f, 14.0f }, .ball_rope = 1, .ball_anchor = { 12.0f, 16.5f },
        .goal = { 27.5f, 8.4f }, .goal_width = 3.0f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 1, 0, 1 }, .angle_step = 0,
        .elems = MW_ELEMS_6, .elem_count = (i32)(sizeof MW_ELEMS_6 / sizeof MW_ELEMS_6[0]),
    },
    // 7: a windmill sweeps the tunnel to the cup.
    {
        .name = "Windmill",
        .hint = "Timing matters once the machine runs",
        .ball = { 3.0f, 16.5f },
        .goal = { 27.0f, 2.4f }, .goal_width = 3.4f, .goal_left = 1.2f, .goal_right = 2.2f,
        .tools = { 2, 1, 1 }, .angle_step = -1,
        .elems = MW_ELEMS_7, .elem_count = (i32)(sizeof MW_ELEMS_7 / sizeof MW_ELEMS_7[0]),
    },
    // 8: everything at once.
    {
        .name = "Grand Machine",
        .hint = "Cut, break and build",
        .ball = { 5.0f, 13.7f }, .ball_rope = 1, .ball_anchor = { 5.0f, 16.6f },
        .goal = { 28.0f, 8.0f }, .goal_width = 3.2f, .goal_left = 1.2f, .goal_right = 2.4f,
        .tools = { 2, 1, 1 }, .angle_step = -1,
        .elems = MW_ELEMS_8, .elem_count = (i32)(sizeof MW_ELEMS_8 / sizeof MW_ELEMS_8[0]),
    },
};

// ---------------------------------------------------------------- state
typedef struct mw_state {
    BMF_PHYS_DECL(MW_MAX_BODIES, MW_MAX_SHAPES, MW_MAX_JOINTS, MW_MAX_CONTACTS) phys; // first: 64-byte aligned
    i32 screen;                 // MW_SCREEN_*
    i32 level;                  // 0-based
    i32 mode;                   // MW_MODE_*
    u32 completed;              // bit per cleared level (saved)
    i32 menu_cursor;
    i32 request_level;          // protocol aid: `set request_level N` opens level N (1-based)
    i32 tool;                   // MW_TOOL_*
    i32 angle_step;             // tool angle in 15-degree steps
    i32 inventory[MW_TOOL_COUNT];
    bmf_v2 cursor;              // m: where Enter and the ghost piece act
    bmf_v2 last_pointer;        // the mouse position seen last tick (hover moves the cursor)
    // Placed pieces (rebuilt with the world).
    i32 piece_count;
    i32 piece_tool[MW_MAX_PIECES];
    bmf_v2 piece_pos[MW_MAX_PIECES];
    i32 piece_angle_step[MW_MAX_PIECES];
    i32 piece_object[MW_MAX_PIECES];
    // Objects of the current world (level elements, pieces, the marble, the cup).
    i32 object_count;
    i32 object_kind[MW_MAX_OBJECTS];
    bmf_handle object_body[MW_MAX_OBJECTS];
    bmf_handle object_joint[MW_MAX_OBJECTS];   // rope or pivot, 0 = none (or cut)
    bmf_v2 object_size[MW_MAX_OBJECTS];         // full box size, or (radius, 0)
    bmf_v2 object_anchor[MW_MAX_OBJECTS];       // rope anchor (world); SPINNER: (speed, 0)
    i32 object_removed[MW_MAX_OBJECTS];
    bmf_handle ground;          // static body without shapes: joints anchor to it
    i32 ball_object;
    bmf_handle ball_body, ball_shape, goal_shape;
    bmf_v2 ball_previous;       // position at the end of the previous tick (draw interpolates)
    f32 ball_previous_angle;
    b32 ball_in_goal;
    f32 goal_time;              // s the marble has been in the cup
    b32 won;
    b32 lost;
    f32 run_time;               // s since GO
    f32 screen_time;            // s since the current screen opened
    f32 deny_time;              // s left of the "cannot place here" flash
    bmf_v2 deny_pos;
    // Counters (rate-independent, for `expect`).
    i32 wins, placements, removals, cuts, launches, level_starts;
} mw_state;

static const bmf_field mw_fields[] = {
    { "phys", BMF_FIELD_PHYS, offsetof(mw_state, phys.world), 1, 0 },
    { "screen", BMF_FIELD_I32, offsetof(mw_state, screen), 1, 0 },
    { "level", BMF_FIELD_I32, offsetof(mw_state, level), 1, 0 },
    { "mode", BMF_FIELD_I32, offsetof(mw_state, mode), 1, 0 },
    { "completed", BMF_FIELD_U32, offsetof(mw_state, completed), 1, 0 },
    { "menu_cursor", BMF_FIELD_I32, offsetof(mw_state, menu_cursor), 1, 0 },
    { "request_level", BMF_FIELD_I32, offsetof(mw_state, request_level), 1, 0 },
    { "tool", BMF_FIELD_I32, offsetof(mw_state, tool), 1, 0 },
    { "angle_step", BMF_FIELD_I32, offsetof(mw_state, angle_step), 1, 0 },
    { "inventory", BMF_FIELD_I32, offsetof(mw_state, inventory), MW_TOOL_COUNT, 0 },
    { "cursor", BMF_FIELD_V2, offsetof(mw_state, cursor), 1, 0 },
    { "last_pointer", BMF_FIELD_V2, offsetof(mw_state, last_pointer), 1, 0 },
    { "piece_count", BMF_FIELD_I32, offsetof(mw_state, piece_count), 1, 0 },
    { "piece_tool", BMF_FIELD_I32, offsetof(mw_state, piece_tool), MW_MAX_PIECES, "piece_count" },
    { "piece_pos", BMF_FIELD_V2, offsetof(mw_state, piece_pos), MW_MAX_PIECES, "piece_count" },
    { "piece_angle_step", BMF_FIELD_I32, offsetof(mw_state, piece_angle_step), MW_MAX_PIECES, "piece_count" },
    { "piece_object", BMF_FIELD_I32, offsetof(mw_state, piece_object), MW_MAX_PIECES, "piece_count" },
    { "object_count", BMF_FIELD_I32, offsetof(mw_state, object_count), 1, 0 },
    { "object_kind", BMF_FIELD_I32, offsetof(mw_state, object_kind), MW_MAX_OBJECTS, "object_count" },
    { "object_body", BMF_FIELD_HANDLE, offsetof(mw_state, object_body), MW_MAX_OBJECTS, "object_count" },
    { "object_joint", BMF_FIELD_HANDLE, offsetof(mw_state, object_joint), MW_MAX_OBJECTS, "object_count" },
    { "object_size", BMF_FIELD_V2, offsetof(mw_state, object_size), MW_MAX_OBJECTS, "object_count" },
    { "object_anchor", BMF_FIELD_V2, offsetof(mw_state, object_anchor), MW_MAX_OBJECTS, "object_count" },
    { "object_removed", BMF_FIELD_I32, offsetof(mw_state, object_removed), MW_MAX_OBJECTS, "object_count" },
    { "ground", BMF_FIELD_HANDLE, offsetof(mw_state, ground), 1, 0 },
    { "ball_object", BMF_FIELD_I32, offsetof(mw_state, ball_object), 1, 0 },
    { "ball_body", BMF_FIELD_HANDLE, offsetof(mw_state, ball_body), 1, 0 },
    { "ball_shape", BMF_FIELD_HANDLE, offsetof(mw_state, ball_shape), 1, 0 },
    { "goal_shape", BMF_FIELD_HANDLE, offsetof(mw_state, goal_shape), 1, 0 },
    { "ball_previous", BMF_FIELD_V2, offsetof(mw_state, ball_previous), 1, 0 },
    { "ball_previous_angle", BMF_FIELD_F32, offsetof(mw_state, ball_previous_angle), 1, 0 },
    { "ball_in_goal", BMF_FIELD_B32, offsetof(mw_state, ball_in_goal), 1, 0 },
    { "goal_time", BMF_FIELD_F32, offsetof(mw_state, goal_time), 1, 0 },
    { "won", BMF_FIELD_B32, offsetof(mw_state, won), 1, 0 },
    { "lost", BMF_FIELD_B32, offsetof(mw_state, lost), 1, 0 },
    { "run_time", BMF_FIELD_F32, offsetof(mw_state, run_time), 1, 0 },
    { "screen_time", BMF_FIELD_F32, offsetof(mw_state, screen_time), 1, 0 },
    { "deny_time", BMF_FIELD_F32, offsetof(mw_state, deny_time), 1, 0 },
    { "deny_pos", BMF_FIELD_V2, offsetof(mw_state, deny_pos), 1, 0 },
    { "wins", BMF_FIELD_I32, offsetof(mw_state, wins), 1, 0 },
    { "placements", BMF_FIELD_I32, offsetof(mw_state, placements), 1, 0 },
    { "removals", BMF_FIELD_I32, offsetof(mw_state, removals), 1, 0 },
    { "cuts", BMF_FIELD_I32, offsetof(mw_state, cuts), 1, 0 },
    { "launches", BMF_FIELD_I32, offsetof(mw_state, launches), 1, 0 },
    { "level_starts", BMF_FIELD_I32, offsetof(mw_state, level_starts), 1, 0 },
};

// Presentation block: confetti after a win (not hashed, not recorded).
typedef struct mw_present {
    bmf_rng rng;
    i32 seen_wins;
    i32 confetti_count;
    bmf_v2 confetti_pos[MW_CONFETTI];
    bmf_v2 confetti_vel[MW_CONFETTI];
    f32 confetti_angle[MW_CONFETTI];
    f32 confetti_spin[MW_CONFETTI];
    f32 confetti_life[MW_CONFETTI];
    bmf_color confetti_color[MW_CONFETTI];
    i32 trail_count, trail_head;
    bmf_v2 trail[MW_TRAIL];
} mw_present;

// ---------------------------------------------------------------- input
// Button bits: BUTTON actions in table order.
enum {
    MW_BUTTON_GO = 0, MW_BUTTON_RESTART, MW_BUTTON_MENU, MW_BUTTON_CONFIRM, MW_BUTTON_TOOL1, MW_BUTTON_TOOL2,
    MW_BUTTON_TOOL3, MW_BUTTON_ROTATE_LEFT, MW_BUTTON_ROTATE_RIGHT, MW_BUTTON_LEFT, MW_BUTTON_RIGHT,
    MW_BUTTON_UP, MW_BUTTON_DOWN, MW_BUTTON_NEXT,
};

static const bmf_action mw_actions[] = {
    { "go", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_PAD_A } },
    { "restart", BMF_ACTION_BUTTON, { BMF_KEY_R, BMF_PAD_Y } },
    { "menu", BMF_ACTION_BUTTON, { BMF_KEY_ESCAPE, BMF_PAD_BACK } },
    { "confirm", BMF_ACTION_BUTTON, { BMF_KEY_ENTER, BMF_KEY_KP_ENTER, BMF_PAD_X } },
    { "tool1", BMF_ACTION_BUTTON, { BMF_KEY_1, BMF_KEY_KP_1 } },
    { "tool2", BMF_ACTION_BUTTON, { BMF_KEY_2, BMF_KEY_KP_2 } },
    { "tool3", BMF_ACTION_BUTTON, { BMF_KEY_3, BMF_KEY_KP_3 } },
    { "rotate_left", BMF_ACTION_BUTTON, { BMF_KEY_Q, BMF_PAD_LEFT_SHOULDER } },
    { "rotate_right", BMF_ACTION_BUTTON, { BMF_KEY_E, BMF_PAD_RIGHT_SHOULDER } },
    { "left", BMF_ACTION_BUTTON, { BMF_KEY_LEFT, BMF_KEY_A, BMF_PAD_DPAD_LEFT } },
    { "right", BMF_ACTION_BUTTON, { BMF_KEY_RIGHT, BMF_KEY_D, BMF_PAD_DPAD_RIGHT } },
    { "up", BMF_ACTION_BUTTON, { BMF_KEY_UP, BMF_KEY_W, BMF_PAD_DPAD_UP } },
    { "down", BMF_ACTION_BUTTON, { BMF_KEY_DOWN, BMF_KEY_S, BMF_PAD_DPAD_DOWN } },
    { "next", BMF_ACTION_BUTTON, { BMF_KEY_N, BMF_PAD_START } },
    { "point", BMF_ACTION_POINTER, { 0 } },
};

// ---------------------------------------------------------------- sounds and textures
enum {
    MW_SND_PLACE = 1, MW_SND_TAKE, MW_SND_CUT, MW_SND_GO, MW_SND_STOP, MW_SND_TOCK, MW_SND_BOING, MW_SND_WIN,
    MW_SND_LOST, MW_SND_CLICK, MW_SND_DENY, MW_SND_GLASS, MW_SND_CHIME,
};
enum {
    MW_TEX_SKY = BMF_TEX_GEN_ID_BASE + 0,
    MW_TEX_BALL = BMF_TEX_GEN_ID_BASE + 1,
    MW_TEX_STAR = BMF_TEX_GEN_ID_BASE + 2,
    MW_TEX_BUMPER = BMF_TEX_GEN_ID_BASE + 3,
};

// ---------------------------------------------------------------- UI layout (world meters)
typedef struct mw_button { bmf_v2 center, size; } mw_button;

enum {
    MW_TB_LONG = 0, MW_TB_SHORT, MW_TB_BUMPER, MW_TB_ROT_LEFT, MW_TB_ROT_RIGHT, MW_TB_MENU, MW_TB_RETRY, MW_TB_GO,
    MW_TB_COUNT,
};
static mw_button mw_toolbar_button(i32 i) {
    static const f32 x[MW_TB_COUNT] = { 2.1f, 5.7f, 9.3f, 12.3f, 14.3f, 22.4f, 25.6f, 29.6f };
    static const f32 w[MW_TB_COUNT] = { 3.4f, 3.4f, 3.4f, 1.7f, 1.7f, 2.9f, 2.9f, 4.2f };
    mw_button b = { { x[i], 1.0f }, { w[i], 1.5f } };
    return b;
}

enum { MW_WB_LEVELS = 0, MW_WB_RETRY, MW_WB_NEXT, MW_WB_COUNT };
static mw_button mw_win_button(i32 i) {
    static const f32 x[MW_WB_COUNT] = { 11.2f, 16.0f, 20.8f };
    mw_button b = { { x[i], 7.7f }, { 4.2f, 1.5f } };
    return b;
}

static mw_button mw_menu_tile(i32 i) {
    i32 column = i % 4, row = i / 4;
    mw_button b = { { 5.0f + 7.333333f * (f32)column, 10.8f - 5.2f * (f32)row }, { 6.4f, 4.4f } };
    return b;
}

static b32 mw_button_hit(mw_button b, bmf_v2 p) {
    return bmf_fabsf(p.x - b.center.x) <= b.size.x * 0.5f && bmf_fabsf(p.y - b.center.y) <= b.size.y * 0.5f;
}

// ---------------------------------------------------------------- world building
static bmf_phys_geometry mw_tool_geometry(i32 tool) {
    if (tool == MW_TOOL_BUMPER) return bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), MW_BUMPER_RADIUS);
    f32 half_w = tool == MW_TOOL_LONG ? MW_LONG_HALF_W : MW_SHORT_HALF_W;
    return bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(half_w, MW_PLANK_HALF_H));
}

static i32 mw_object_add(mw_state* s, i32 kind, bmf_handle body, bmf_v2 size) {
    i32 o = s->object_count++;
    s->object_kind[o] = kind;
    s->object_body[o] = body;
    s->object_joint[o] = 0;
    s->object_size[o] = size;
    s->object_anchor[o] = bmf_v2_make(0.0f, 0.0f);
    s->object_removed[o] = 0;
    return o;
}

static bmf_handle mw_body(mw_state* s, bmf_phys_body_type type, bmf_v2 position, f32 angle) {
    bmf_phys_body_desc body = bmf_phys_body_desc_default();
    body.type = type;
    body.position = position;
    body.angle = angle;
    return bmf_phys_body_create(&s->phys.world, &body);
}

static void mw_box_shape(mw_state* s, bmf_handle body, bmf_v2 size, f32 friction, f32 restitution, f32 density, i32 object) {
    bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
    shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(size.x * 0.5f, size.y * 0.5f));
    shape.friction = friction;
    shape.restitution = restitution;
    shape.density = density;
    shape.user_data = (u32)(object + 1);
    bmf_phys_shape_create(&s->phys.world, body, &shape);
}

static i32 mw_piece_build(mw_state* s, i32 tool, bmf_v2 position, i32 angle_step) {
    bmf_handle body = mw_body(s, BMF_PHYS_BODY_STATIC, position, (f32)angle_step * MW_ANGLE_STEP);
    bmf_v2 size = tool == MW_TOOL_BUMPER ? bmf_v2_make(MW_BUMPER_RADIUS, 0.0f)
                : bmf_v2_make(2.0f * (tool == MW_TOOL_LONG ? MW_LONG_HALF_W : MW_SHORT_HALF_W), 2.0f * MW_PLANK_HALF_H);
    i32 o = mw_object_add(s, MW_E_PIECE, body, size);
    bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
    shape.geometry = mw_tool_geometry(tool);
    shape.friction = tool == MW_TOOL_BUMPER ? 0.2f : 0.5f;
    shape.restitution = tool == MW_TOOL_BUMPER ? 0.9f : 0.1f;
    shape.user_data = (u32)(o + 1);
    bmf_phys_shape_create(&s->phys.world, body, &shape);
    return o;
}

static void mw_build_world(mw_state* s) {
    const mw_level* level = &MW_LEVELS[s->level];
    bmf_phys_world_desc desc = bmf_phys_world_desc_default();
    desc.max_bodies = MW_MAX_BODIES;
    desc.max_shapes = MW_MAX_SHAPES;
    desc.max_joints = MW_MAX_JOINTS;
    desc.max_contacts = MW_MAX_CONTACTS;
    desc.hit_speed = 1.5f;
    bmf_phys_init(&s->phys.world, sizeof s->phys, &desc);
    bmf_phys_world* world = &s->phys.world;
    s->object_count = 0;
    s->ground = mw_body(s, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, 0.0f), 0.0f);

    for (i32 i = 0; i < level->elem_count; i++) {
        const mw_elem* e = &level->elems[i];
        bmf_v2 at = bmf_v2_make(e->x, e->y), size = bmf_v2_make(e->w, e->h);
        if (e->kind == MW_E_WALL || e->kind == MW_E_BOUNCE || e->kind == MW_E_GLASS) {
            bmf_handle body = mw_body(s, BMF_PHYS_BODY_STATIC, at, e->angle);
            i32 o = mw_object_add(s, e->kind, body, size);
            mw_box_shape(s, body, size, 0.6f, e->kind == MW_E_BOUNCE ? 0.95f : 0.05f, 1.0f, o);
        } else if (e->kind == MW_E_PEG) {
            bmf_handle body = mw_body(s, BMF_PHYS_BODY_STATIC, at, 0.0f);
            i32 o = mw_object_add(s, e->kind, body, bmf_v2_make(e->w, 0.0f));
            bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
            shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), e->w);
            shape.restitution = 0.3f;
            shape.user_data = (u32)(o + 1);
            bmf_phys_shape_create(world, body, &shape);
        } else if (e->kind == MW_E_CRATE) {
            bmf_handle body = mw_body(s, BMF_PHYS_BODY_DYNAMIC, at, e->angle);
            i32 o = mw_object_add(s, e->kind, body, size);
            mw_box_shape(s, body, size, 0.8f, 0.0f, 4.0f, o);
        } else if (e->kind == MW_E_SEESAW) {
            bmf_handle body = mw_body(s, BMF_PHYS_BODY_DYNAMIC, at, e->angle);
            i32 o = mw_object_add(s, e->kind, body, size);
            mw_box_shape(s, body, size, 0.6f, 0.0f, 0.5f, o);
            bmf_phys_joint_desc joint = { 0 };
            joint.type = BMF_PHYS_JOINT_REVOLUTE;
            joint.body_a = s->ground;
            joint.body_b = body;
            joint.local_anchor_a = at;
            joint.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
            joint.enable_limit = 1;
            joint.lower_angle = -0.25f;
            joint.upper_angle = 0.25f;
            joint.user_data = (u32)(o + 1);
            s->object_joint[o] = bmf_phys_joint_create(world, &joint);
        } else if (e->kind == MW_E_HANG) {
            bmf_handle body = mw_body(s, BMF_PHYS_BODY_DYNAMIC, at, e->angle);
            i32 o = mw_object_add(s, e->kind, body, size);
            mw_box_shape(s, body, size, 0.6f, 0.0f, 2.0f, o);
            bmf_v2 anchor = bmf_v2_make(e->ax, e->ay), attach = bmf_v2_make(0.0f, e->h * 0.5f);
            f32 length = bmf_v2_distance(anchor, bmf_v2_add(at, attach));
            bmf_phys_joint_desc joint = { 0 };
            joint.type = BMF_PHYS_JOINT_DISTANCE;
            joint.body_a = s->ground;
            joint.body_b = body;
            joint.local_anchor_a = anchor;
            joint.local_anchor_b = attach;
            joint.length = length;
            joint.enable_limit = 1;
            joint.min_length = 0.05f;
            joint.max_length = length;
            joint.user_data = (u32)(o + 1);
            s->object_joint[o] = bmf_phys_joint_create(world, &joint);
            s->object_anchor[o] = anchor;
        } else if (e->kind == MW_E_SPINNER) {
            bmf_phys_body_desc body_desc = bmf_phys_body_desc_default();
            body_desc.type = BMF_PHYS_BODY_KINEMATIC;
            body_desc.position = at;
            body_desc.angle = e->angle;
            bmf_handle body = bmf_phys_body_create(world, &body_desc);
            i32 o = mw_object_add(s, e->kind, body, size);
            s->object_anchor[o] = bmf_v2_make(e->speed, 0.0f);   // the speed, applied at GO
            mw_box_shape(s, body, size, 0.4f, 0.2f, 1.0f, o);
        }
    }

    // The cup: floor and two walls on one static body, a sensor inside.
    {
        bmf_handle body = mw_body(s, BMF_PHYS_BODY_STATIC, level->goal, 0.0f);
        i32 o = mw_object_add(s, MW_E_GOAL, body, bmf_v2_make(level->goal_width, MW_GOAL_DEPTH));
        f32 half = level->goal_width * 0.5f, t = MW_GOAL_WALL;
        bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
        shape.user_data = (u32)(o + 1);
        shape.friction = 0.8f;
        shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(half + t, t * 0.5f, bmf_v2_make(0.0f, -t * 0.5f), 0.0f));
        bmf_phys_shape_create(world, body, &shape);
        shape.geometry = bmf_phys_geometry_polygon(
            bmf_phys_polygon_make_offset_box(t * 0.5f, level->goal_left * 0.5f + t * 0.5f, bmf_v2_make(-half - t * 0.5f, level->goal_left * 0.5f - t * 0.5f), 0.0f));
        bmf_phys_shape_create(world, body, &shape);
        shape.geometry = bmf_phys_geometry_polygon(
            bmf_phys_polygon_make_offset_box(t * 0.5f, level->goal_right * 0.5f + t * 0.5f, bmf_v2_make(half + t * 0.5f, level->goal_right * 0.5f - t * 0.5f), 0.0f));
        bmf_phys_shape_create(world, body, &shape);
        shape.sensor = 1;
        shape.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_offset_box(half - 0.05f, 0.5f, bmf_v2_make(0.0f, 0.5f), 0.0f));
        s->goal_shape = bmf_phys_shape_create(world, body, &shape);
    }

    // The marble.
    {
        bmf_phys_body_desc body_desc = bmf_phys_body_desc_default();
        body_desc.position = level->ball;
        body_desc.bullet = 1;
        bmf_handle body = bmf_phys_body_create(world, &body_desc);
        i32 o = mw_object_add(s, MW_E_BALL, body, bmf_v2_make(MW_BALL_RADIUS, 0.0f));
        bmf_phys_shape_desc shape = bmf_phys_shape_desc_default();
        shape.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), MW_BALL_RADIUS);
        shape.density = 2.0f;
        shape.friction = 0.5f;
        shape.restitution = 0.3f;
        shape.rolling_resistance = 0.03f;   // a marble on wood: it rolls to a stop (spin in the air is kept)
        shape.user_data = (u32)(o + 1);
        s->ball_shape = bmf_phys_shape_create(world, body, &shape);
        s->ball_body = body;
        s->ball_object = o;
        if (level->ball_rope) {
            f32 length = bmf_v2_distance(level->ball_anchor, level->ball);
            bmf_phys_joint_desc joint = { 0 };
            joint.type = BMF_PHYS_JOINT_DISTANCE;
            joint.body_a = s->ground;
            joint.body_b = body;
            joint.local_anchor_a = level->ball_anchor;
            joint.local_anchor_b = bmf_v2_make(0.0f, 0.0f);
            joint.length = length;
            joint.enable_limit = 1;
            joint.min_length = 0.05f;
            joint.max_length = length;
            joint.user_data = (u32)(o + 1);
            s->object_joint[o] = bmf_phys_joint_create(world, &joint);
            s->object_anchor[o] = level->ball_anchor;
        }
        s->ball_previous = level->ball;
        s->ball_previous_angle = 0.0f;
    }

    for (i32 i = 0; i < s->piece_count; i++)
        s->piece_object[i] = mw_piece_build(s, s->piece_tool[i], s->piece_pos[i], s->piece_angle_step[i]);

    s->mode = MW_MODE_EDIT;
    s->ball_in_goal = 0;
    s->goal_time = 0.0f;
    s->won = 0;
    s->lost = 0;
    s->run_time = 0.0f;
}

static void mw_load_level(mw_state* s, i32 level) {
    const mw_level* l = &MW_LEVELS[level];
    s->level = level;
    s->screen = MW_SCREEN_PLAY;
    s->screen_time = 0.0f;
    s->piece_count = 0;
    for (i32 t = 0; t < MW_TOOL_COUNT; t++) s->inventory[t] = l->tools[t];
    s->tool = 0;
    for (i32 t = MW_TOOL_COUNT - 1; t >= 0; t--)
        if (l->tools[t] > 0) s->tool = t;
    s->angle_step = l->angle_step;
    s->cursor = bmf_v2_make(16.0f, 10.0f);
    s->deny_time = 0.0f;
    s->level_starts++;
    mw_build_world(s);
}

// ---------------------------------------------------------------- placement rules (tick and draw)
// Whether a piece of `tool` fits at `position`: inside the board, clear of every shape and of the cup.
static b32 mw_can_place(const mw_state* s, i32 tool, bmf_v2 position, i32 angle_step) {
    if (position.x < 0.6f || position.x > MW_FIELD_W - 0.6f) return 0;
    if (position.y < MW_TOOLBAR_H + 0.6f || position.y > MW_FIELD_H - 0.4f) return 0;
    const mw_level* level = &MW_LEVELS[s->level];
    f32 reach = tool == MW_TOOL_LONG ? MW_LONG_HALF_W : tool == MW_TOOL_SHORT ? MW_SHORT_HALF_W : MW_BUMPER_RADIUS;
    if (bmf_fabsf(position.x - level->goal.x) < level->goal_width * 0.5f + reach * 0.5f && position.y > level->goal.y - 0.3f &&
        position.y < level->goal.y + MW_GOAL_DEPTH + 0.3f)
        return 0;
    // No exact shape-overlap query exists: a cast with zero translation reports every shape the
    // piece already touches as a hit at fraction 0 (sensors skipped, so the cup's sensor is checked above).
    bmf_phys_geometry geometry = mw_tool_geometry(tool);
    bmf_phys_query_hit hits[1];
    i32 count = bmf_phys_cast_shape(&s->phys.world, &geometry, bmf_phys_transform_make(position, (f32)angle_step * MW_ANGLE_STEP),
                                    bmf_v2_make(0.0f, 0.0f), bmf_phys_query_filter_all(), hits, 1);
    return count == 0;
}

// ---------------------------------------------------------------- tick
static void mw_save(bmf_ctx* cx, const mw_state* s) {
    u32 data[3] = { 0x5257574Du, 1u, s->completed };   // "MWWR", version 1, completed bits
    bmf_save_write(cx, data, (i32)sizeof data);
}

static void mw_remove_object(mw_state* s, i32 o) {
    bmf_phys_world* world = &s->phys.world;
    if (s->object_joint[o] && bmf_phys_joint_valid(world, s->object_joint[o])) bmf_phys_joint_destroy(world, s->object_joint[o]);
    s->object_joint[o] = 0;
    bmf_phys_body_destroy(world, s->object_body[o]);
    s->object_body[o] = 0;
    s->object_removed[o] = 1;
}

// A tap or Enter on the board at `p`. Returns 1 when it did something.
static void mw_board_action(bmf_ctx* cx, mw_state* s, bmf_v2 p) {
    bmf_phys_world* world = &s->phys.world;
    if (s->won) return;
    // 1. Something removable under the point (sensors included by the query: skip the cup).
    bmf_handle shapes[8];
    i32 count = bmf_phys_overlap_point(world, p, bmf_phys_query_filter_all(), shapes, 8);
    if (count > 8) count = 8;
    for (i32 i = 0; i < count; i++) {
        i32 o = (i32)bmf_phys_shape_get(world, shapes[i]).user_data - 1;
        if (o < 0 || o >= s->object_count) continue;
        i32 kind = s->object_kind[o];
        if (kind == MW_E_CRATE || kind == MW_E_GLASS || kind == MW_E_HANG) {
            bmf_v2 at = bmf_phys_body_position(world, s->object_body[o]);
            mw_remove_object(s, o);
            s->removals++;
            bmf_sfx_play(cx, kind == MW_E_GLASS ? MW_SND_GLASS : MW_SND_TAKE, 0.8f, bmf_clampf((at.x - 16.0f) / 16.0f, -1.0f, 1.0f));
            return;
        }
        if (kind == MW_E_PIECE && s->mode == MW_MODE_EDIT) {
            for (i32 k = 0; k < s->piece_count; k++) {
                if (s->piece_object[k] != o) continue;
                s->inventory[s->piece_tool[k]]++;
                s->tool = s->piece_tool[k];
                for (i32 j = k; j + 1 < s->piece_count; j++) {
                    s->piece_tool[j] = s->piece_tool[j + 1];
                    s->piece_pos[j] = s->piece_pos[j + 1];
                    s->piece_angle_step[j] = s->piece_angle_step[j + 1];
                    s->piece_object[j] = s->piece_object[j + 1];
                }
                s->piece_count--;
                break;
            }
            mw_remove_object(s, o);
            s->removals++;
            bmf_sfx_play(cx, MW_SND_TAKE, 0.7f, 0.0f);
            return;
        }
    }
    // 2. A rope near the point (nearest first; a seesaw's pivot is a joint too, not a rope).
    bmf_handle joints[4];
    i32 joint_count = bmf_phys_overlap_joints(world, p, MW_ROPE_PICK, joints, 4);
    if (joint_count > 4) joint_count = 4;
    for (i32 i = 0; i < joint_count; i++) {
        i32 o = (i32)bmf_phys_joint_get(world, joints[i]).user_data - 1;
        if (o < 0 || o >= s->object_count || (s->object_kind[o] != MW_E_HANG && s->object_kind[o] != MW_E_BALL)) continue;
        bmf_phys_joint_destroy(world, s->object_joint[o]);
        s->object_joint[o] = 0;
        s->cuts++;
        bmf_sfx_play(cx, MW_SND_CUT, 0.8f, 0.0f);
        return;
    }
    // 3. Place a piece (while editing).
    if (s->mode != MW_MODE_EDIT) return;
    if (s->inventory[s->tool] <= 0 || s->piece_count >= MW_MAX_PIECES || !mw_can_place(s, s->tool, p, s->angle_step)) {
        s->deny_time = 0.4f;
        s->deny_pos = p;
        bmf_sfx_play(cx, MW_SND_DENY, 0.6f, 0.0f);
        return;
    }
    i32 k = s->piece_count++;
    s->piece_tool[k] = s->tool;
    s->piece_pos[k] = p;
    s->piece_angle_step[k] = s->tool == MW_TOOL_BUMPER ? 0 : s->angle_step;
    s->piece_object[k] = mw_piece_build(s, s->tool, p, s->piece_angle_step[k]);
    s->inventory[s->tool]--;
    s->placements++;
    bmf_sfx_play(cx, MW_SND_PLACE, 0.8f, bmf_clampf((p.x - 16.0f) / 16.0f, -1.0f, 1.0f));
}

static void mw_go(bmf_ctx* cx, mw_state* s) {
    if (s->mode == MW_MODE_EDIT) {
        s->mode = MW_MODE_RUN;
        s->run_time = 0.0f;
        s->launches++;
        for (i32 o = 0; o < s->object_count; o++)
            if (s->object_kind[o] == MW_E_SPINNER && !s->object_removed[o])
                bmf_phys_body_set_angular_velocity(&s->phys.world, s->object_body[o], s->object_anchor[o].x);
        bmf_sfx_play(cx, MW_SND_GO, 0.7f, 0.0f);
    } else {
        mw_build_world(s);   // STOP: everything back, the pieces stay
        bmf_sfx_play(cx, MW_SND_STOP, 0.6f, 0.0f);
    }
}

static void mw_restart(bmf_ctx* cx, mw_state* s) {
    i32 starts = s->level_starts;
    mw_load_level(s, s->level);
    s->level_starts = starts;
    bmf_sfx_play(cx, MW_SND_STOP, 0.6f, 0.0f);
}

static void mw_select_tool(bmf_ctx* cx, mw_state* s, i32 tool) {
    s->tool = tool;
    bmf_sfx_play(cx, MW_SND_CLICK, 0.5f, 0.0f);
}

static void mw_rotate(bmf_ctx* cx, mw_state* s, i32 delta) {
    s->angle_step += delta;
    if (s->angle_step > 6) s->angle_step -= 12;   // planks are symmetric: keep -90..90 degrees
    if (s->angle_step < -5) s->angle_step += 12;
    bmf_sfx_play(cx, MW_SND_CLICK, 0.4f, 0.0f);
}

static void mw_init(bmf_ctx* cx, void* state, u64 seed) {
    mw_state* s = (mw_state*)state;
    (void)seed;   // nothing random in the simulation
    u32 save[3] = { 0, 0, 0 };
    if (bmf_save_read(cx, save, (i32)sizeof save) == (i32)sizeof save && save[0] == 0x5257574Du && save[1] == 1u)
        s->completed = save[2] & ((1u << MW_LEVEL_COUNT) - 1u);
    s->screen = MW_SCREEN_MENU;
    s->level = 0;
    mw_build_world(s);   // a world for the menu background (level 1, never stepped)

    // Sounds.
    bmf_sfx_desc d = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    d.frequency = 520.0f;
    bmf_sfx_bind(cx, MW_SND_PLACE, &d);
    d = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    d.frequency = 700.0f;
    d.slide = -3.0f;
    bmf_sfx_bind(cx, MW_SND_TAKE, &d);
    d = bmf_sfx_preset(BMF_SFX_PRESET_LASER);
    d.frequency = 1400.0f;
    bmf_sfx_bind(cx, MW_SND_CUT, &d);
    d = bmf_sfx_preset(BMF_SFX_PRESET_JUMP);
    bmf_sfx_bind(cx, MW_SND_GO, &d);
    d = bmf_sfx_preset(BMF_SFX_PRESET_JUMP);
    d.slide = -d.slide;
    if (d.slide < -50.0f) d.slide = -50.0f;
    bmf_sfx_bind(cx, MW_SND_STOP, &d);
    bmf_sfx_desc tock = { 0 };
    tock.wave = BMF_SFX_WAVE_TRIANGLE;
    tock.gain = 0.8f;
    tock.decay = 0.07f;
    tock.release = 0.02f;
    tock.frequency = 330.0f;
    tock.slide = -2.0f;
    tock.lowpass = 2500.0f;
    bmf_sfx_bind(cx, MW_SND_TOCK, &tock);
    d = bmf_sfx_preset(BMF_SFX_PRESET_BOUNCE);
    bmf_sfx_bind(cx, MW_SND_BOING, &d);
    d = bmf_sfx_preset(BMF_SFX_PRESET_POWER_UP);
    bmf_sfx_bind(cx, MW_SND_WIN, &d);
    bmf_sfx_desc lost = { 0 };
    lost.wave = BMF_SFX_WAVE_SAW;
    lost.gain = 0.5f;
    lost.sustain_level = 1.0f;
    lost.sustain = 0.25f;
    lost.release = 0.2f;
    lost.frequency = 300.0f;
    lost.slide = -1.5f;
    lost.lowpass = 1800.0f;
    bmf_sfx_bind(cx, MW_SND_LOST, &lost);
    d = bmf_sfx_preset(BMF_SFX_PRESET_BLIP);
    d.frequency = 1100.0f;
    bmf_sfx_bind(cx, MW_SND_CLICK, &d);
    bmf_sfx_desc deny = { 0 };
    deny.wave = BMF_SFX_WAVE_SQUARE;
    deny.gain = 0.35f;
    deny.sustain_level = 1.0f;
    deny.sustain = 0.08f;
    deny.release = 0.05f;
    deny.frequency = 140.0f;
    deny.jump = -5.0f;
    deny.jump_time = 0.06f;
    bmf_sfx_bind(cx, MW_SND_DENY, &deny);
    bmf_sfx_desc glass = { 0 };
    glass.wave = BMF_SFX_WAVE_NOISE;
    glass.gain = 0.6f;
    glass.decay = 0.3f;
    glass.release = 0.05f;
    glass.frequency = 9000.0f;
    glass.highpass = 2500.0f;
    glass.seed = 7;
    bmf_sfx_bind(cx, MW_SND_GLASS, &glass);
    d = bmf_sfx_preset(BMF_SFX_PRESET_COIN);
    bmf_sfx_bind(cx, MW_SND_CHIME, &d);

    // Textures: a sky, the marble, a star, a bumper.
    {
        bmf_tex_image sky = bmf_tex_gen_image(cx->frame, 128, 72, 0);
        bmf_tex_gradient_desc gradient = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0, 0 }, .to = { 0, 72 }, .from_color = 0x2B3A67FF, .to_color = 0xE8A87CFF };
        bmf_tex_gen_gradient(&sky, &gradient);
        bmf_tex_noise_desc clouds = { .kind = BMF_TEX_NOISE_GRADIENT, .seed = 11, .frequency = 4.0f, .octaves = 4, .lacunarity = 2.0f, .gain = 0.5f,
                                      .tile = 0, .low = 0xFFFFFF00u, .high = 0xFFFFFF40u };
        bmf_tex_gen_noise(&sky, &clouds);
        bmf_tex_gen_atlas_add(MW_TEX_SKY, &sky);
    }
    {
        bmf_tex_image ball = bmf_tex_gen_image(cx->frame, 64, 64, 0);
        bmf_tex_shape_desc disc = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32, 32 }, .radius = 31, .fill = 0x1F6FD1FFu };
        bmf_tex_gen_shape(&ball, &disc);
        bmf_tex_shape_desc band = { .kind = BMF_TEX_SHAPE_RECT, .center = { 32, 32 }, .size = { 64, 12 }, .fill = 0xF2F5FAFFu };
        bmf_tex_gen_shape(&ball, &band);
        bmf_tex_gen_clip(&ball, &disc);   // the band ends at the disc's edge
        bmf_tex_shape_desc rim = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32, 32 }, .radius = 31, .outline = 0x0B2A5AFFu, .outline_width = 2.5f };
        bmf_tex_gen_shape(&ball, &rim);
        bmf_tex_shape_desc shine = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 22, 21 }, .radius = 8, .fill = 0xFFFFFF90u, .softness = 6 };
        bmf_tex_gen_shape(&ball, &shine);
        bmf_tex_gen_atlas_add(MW_TEX_BALL, &ball);
    }
    {
        bmf_tex_image star = bmf_tex_gen_image(cx->frame, 64, 64, 0);
        bmf_tex_shape_desc shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 32, 33 }, .radius = 30, .inner_radius = 13, .points = 5,
                                     .fill = 0xFFD447FFu, .outline = 0xB8860BFFu, .outline_width = 2.5f };
        bmf_tex_gen_shape(&star, &shape);
        bmf_tex_gen_atlas_add(MW_TEX_STAR, &star);
    }
    {
        bmf_tex_image bumper = bmf_tex_gen_image(cx->frame, 64, 64, 0);
        bmf_tex_gradient_desc glow = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 24, 22 }, .to = { 56, 56 }, .from_color = 0xFF8A8AFFu, .to_color = 0xB3122EFFu };
        bmf_tex_gen_gradient(&bumper, &glow);
        bmf_tex_shape_desc disc = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32, 32 }, .radius = 31 };
        bmf_tex_gen_clip(&bumper, &disc);   // a gradient-filled disc
        bmf_tex_shape_desc ring = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 32, 32 }, .radius = 31, .outline = 0xFFE3E3FFu, .outline_width = 4 };
        bmf_tex_gen_shape(&bumper, &ring);
        bmf_tex_gen_atlas_add(MW_TEX_BUMPER, &bumper);
    }
}

static void mw_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    mw_state* s = (mw_state*)state;
    bmf_phys_world* world = &s->phys.world;
    f32 dt = cx->dt;
    s->screen_time += dt;
    if (s->deny_time > 0.0f) s->deny_time -= dt;

    if (s->request_level > 0) {
        i32 level = bmf_clamp_i32(s->request_level - 1, 0, MW_LEVEL_COUNT - 1);
        s->request_level = 0;
        mw_load_level(s, level);
    }

    // Pointer presses this tick (world meters), and mouse hover for the cursor.
    bmf_v2 tap[BMF_INPUT_MAX_POINTERS];
    i32 tap_count = 0;
    for (i32 p = 0; p < BMF_INPUT_MAX_POINTERS; p++) {
        const bmf_pointer* pointer = &in->pointer[p];
        if (pointer->id == 0) continue;
        if (pointer->pressed) tap[tap_count++] = pointer->world;
        if (p == 0 && !bmf_v2_equal(pointer->world, s->last_pointer)) {
            s->last_pointer = pointer->world;
            if (pointer->world.y > MW_TOOLBAR_H) s->cursor = pointer->world;
        }
        if (pointer->pressed && pointer->world.y > MW_TOOLBAR_H) s->cursor = pointer->world;
    }

    if (s->screen == MW_SCREEN_MENU) {
        if (bmf_input_pressed(in, MW_BUTTON_LEFT)) s->menu_cursor = (s->menu_cursor + MW_LEVEL_COUNT - 1) % MW_LEVEL_COUNT;
        if (bmf_input_pressed(in, MW_BUTTON_RIGHT)) s->menu_cursor = (s->menu_cursor + 1) % MW_LEVEL_COUNT;
        if (bmf_input_pressed(in, MW_BUTTON_UP) || bmf_input_pressed(in, MW_BUTTON_DOWN)) s->menu_cursor = (s->menu_cursor + 4) % MW_LEVEL_COUNT;
        i32 open = -1;
        if (bmf_input_pressed(in, MW_BUTTON_CONFIRM) || bmf_input_pressed(in, MW_BUTTON_GO)) open = s->menu_cursor;
        for (i32 t = 0; t < tap_count; t++)
            for (i32 i = 0; i < MW_LEVEL_COUNT; i++)
                if (mw_button_hit(mw_menu_tile(i), tap[t])) open = i;
        for (i32 key = 0; key < 3; key++)
            if (bmf_input_pressed(in, MW_BUTTON_TOOL1 + key)) open = key;
        if (open >= 0) {
            s->menu_cursor = open;
            mw_load_level(s, open);
            bmf_sfx_play(cx, MW_SND_CLICK, 0.6f, 0.0f);
        }
        return;
    }

    if (s->screen == MW_SCREEN_WIN) {
        i32 choice = -1;
        if (s->screen_time > 0.4f) {
            if (bmf_input_pressed(in, MW_BUTTON_NEXT) || bmf_input_pressed(in, MW_BUTTON_CONFIRM) || bmf_input_pressed(in, MW_BUTTON_GO)) choice = MW_WB_NEXT;
            if (bmf_input_pressed(in, MW_BUTTON_RESTART)) choice = MW_WB_RETRY;
            if (bmf_input_pressed(in, MW_BUTTON_MENU)) choice = MW_WB_LEVELS;
            for (i32 t = 0; t < tap_count; t++)
                for (i32 i = 0; i < MW_WB_COUNT; i++)
                    if (mw_button_hit(mw_win_button(i), tap[t])) choice = i;
        }
        if (choice == MW_WB_NEXT) {
            if (s->level + 1 < MW_LEVEL_COUNT) {
                mw_load_level(s, s->level + 1);
            } else {
                s->screen = MW_SCREEN_MENU;
                s->screen_time = 0.0f;
            }
            bmf_sfx_play(cx, MW_SND_CLICK, 0.6f, 0.0f);
        } else if (choice == MW_WB_RETRY) {
            mw_restart(cx, s);
        } else if (choice == MW_WB_LEVELS) {
            s->screen = MW_SCREEN_MENU;
            s->screen_time = 0.0f;
            s->menu_cursor = s->level;
            bmf_sfx_play(cx, MW_SND_CLICK, 0.6f, 0.0f);
        }
        if (s->screen != MW_SCREEN_WIN) return;
        // The machine keeps running under the overlay.
    } else {
        // Play screen: keys first, then taps.
        if (bmf_input_pressed(in, MW_BUTTON_MENU)) {
            s->screen = MW_SCREEN_MENU;
            s->screen_time = 0.0f;
            s->menu_cursor = s->level;
            bmf_sfx_play(cx, MW_SND_CLICK, 0.6f, 0.0f);
            return;
        }
        if (bmf_input_pressed(in, MW_BUTTON_RESTART)) mw_restart(cx, s);
        if (bmf_input_pressed(in, MW_BUTTON_GO)) mw_go(cx, s);
        for (i32 key = 0; key < MW_TOOL_COUNT; key++)
            if (bmf_input_pressed(in, MW_BUTTON_TOOL1 + key)) mw_select_tool(cx, s, key);
        if (bmf_input_pressed(in, MW_BUTTON_ROTATE_LEFT)) mw_rotate(cx, s, 1);
        if (bmf_input_pressed(in, MW_BUTTON_ROTATE_RIGHT)) mw_rotate(cx, s, -1);
        bmf_v2 move = bmf_v2_make(0.0f, 0.0f);
        if (bmf_input_down(in, MW_BUTTON_LEFT)) move.x -= 1.0f;
        if (bmf_input_down(in, MW_BUTTON_RIGHT)) move.x += 1.0f;
        if (bmf_input_down(in, MW_BUTTON_UP)) move.y += 1.0f;
        if (bmf_input_down(in, MW_BUTTON_DOWN)) move.y -= 1.0f;
        s->cursor = bmf_v2_add_scaled(s->cursor, move, MW_CURSOR_SPEED * dt);
        s->cursor = bmf_v2_clamp(s->cursor, bmf_v2_make(0.5f, MW_TOOLBAR_H + 0.5f), bmf_v2_make(MW_FIELD_W - 0.5f, MW_FIELD_H - 0.5f));
        if (bmf_input_pressed(in, MW_BUTTON_CONFIRM)) mw_board_action(cx, s, s->cursor);
        for (i32 t = 0; t < tap_count; t++) {
            bmf_v2 p = tap[t];
            if (p.y > MW_TOOLBAR_H) {
                mw_board_action(cx, s, p);
                continue;
            }
            i32 hit = -1;
            for (i32 i = 0; i < MW_TB_COUNT; i++)
                if (mw_button_hit(mw_toolbar_button(i), p)) hit = i;
            if (hit >= MW_TB_LONG && hit <= MW_TB_BUMPER) mw_select_tool(cx, s, hit);
            if (hit == MW_TB_ROT_LEFT) mw_rotate(cx, s, 1);
            if (hit == MW_TB_ROT_RIGHT) mw_rotate(cx, s, -1);
            if (hit == MW_TB_GO) mw_go(cx, s);
            if (hit == MW_TB_RETRY) mw_restart(cx, s);
            if (hit == MW_TB_MENU) {
                s->screen = MW_SCREEN_MENU;
                s->screen_time = 0.0f;
                s->menu_cursor = s->level;
                bmf_sfx_play(cx, MW_SND_CLICK, 0.6f, 0.0f);
                return;
            }
        }
    }

    // The machine.
    if (s->mode != MW_MODE_RUN) return;
    s->ball_previous = bmf_phys_body_position(world, s->ball_body);
    s->ball_previous_angle = bmf_phys_body_angle(world, s->ball_body);
    bmf_phys_step(world, dt);
    s->run_time += dt;

    i32 sounds = 0;
    for (i32 i = 0; i < bmf_phys_event_count(world); i++) {
        bmf_phys_event e = bmf_phys_event_at(world, i);
        b32 ball_a = e.shape_a == s->ball_shape, ball_b = e.shape_b == s->ball_shape;
        if (e.type == BMF_PHYS_EVENT_SENSOR_BEGIN && e.shape_a == s->goal_shape && ball_b) {
            s->ball_in_goal = 1;
            bmf_sfx_play(cx, MW_SND_CHIME, 0.5f, 0.0f);
        } else if (e.type == BMF_PHYS_EVENT_SENSOR_END && e.shape_a == s->goal_shape && ball_b) {
            s->ball_in_goal = 0;
            s->goal_time = 0.0f;
        } else if (e.type == BMF_PHYS_EVENT_HIT && sounds < 4) {
            bmf_handle other = ball_a ? e.shape_b : ball_b ? e.shape_a : e.shape_a;
            i32 o = (i32)bmf_phys_shape_get(world, other).user_data - 1;
            b32 springy = o >= 0 && o < s->object_count &&
                          (s->object_kind[o] == MW_E_BOUNCE || (s->object_kind[o] == MW_E_PIECE && s->object_size[o].y == 0.0f));
            f32 volume = bmf_clampf(e.approach_speed / 10.0f, 0.1f, 1.0f);
            f32 pan = bmf_clampf((e.point.x - 16.0f) / 16.0f, -1.0f, 1.0f);
            f32 pitch = ball_a || ball_b ? 1.0f : 0.6f;
            bmf_sfx_play_ex(cx, springy ? MW_SND_BOING : MW_SND_TOCK, volume, pan, pitch, BMF_SFX_BUS_SFX);
            sounds++;
        }
    }

    if (s->ball_in_goal && !s->won) {
        s->goal_time += dt;
        if (s->goal_time >= MW_WIN_SECONDS) {
            s->won = 1;
            s->wins++;
            s->screen = MW_SCREEN_WIN;
            s->screen_time = 0.0f;
            u32 bit = 1u << (u32)s->level;
            if (!(s->completed & bit)) {
                s->completed |= bit;
                mw_save(cx, s);
            }
            bmf_sfx_play(cx, MW_SND_WIN, 0.9f, 0.0f);
        }
    }
    bmf_v2 ball = bmf_phys_body_position(world, s->ball_body);
    if (!s->lost && !s->won && (ball.y < -1.0f || ball.x < -1.0f || ball.x > MW_FIELD_W + 1.0f)) {
        s->lost = 1;
        bmf_sfx_play(cx, MW_SND_LOST, 0.7f, 0.0f);
    }
}

// ---------------------------------------------------------------- presentation
static void mw_present_update(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    (void)in;
    const mw_state* s = (const mw_state*)state;
    mw_present* p = (mw_present*)present;
    f32 dt = cx->dt;
    if (p->rng.inc == 0) bmf_rng_seed(&p->rng, 99, 3);
    if (s->wins < p->seen_wins) p->seen_wins = s->wins;   // a reset
    if (s->wins > p->seen_wins) {
        p->seen_wins = s->wins;
        const mw_level* level = &MW_LEVELS[s->level];
        static const bmf_color colors[] = { 0xFF5964FFu, 0xFFE74CFFu, 0x6BF178FFu, 0x35A7FFFFu, 0xC27CF2FFu, 0xFFFFFFFFu };
        p->confetti_count = MW_CONFETTI;
        for (i32 i = 0; i < MW_CONFETTI; i++) {
            f32 angle = bmf_rng_range_f32(&p->rng, 0.35f, 2.8f);
            f32 speed = bmf_rng_range_f32(&p->rng, 5.0f, 13.0f);
            f32 spin = bmf_rng_range_f32(&p->rng, -12.0f, 12.0f);
            f32 life = bmf_rng_range_f32(&p->rng, 1.6f, 3.0f);
            i32 color = bmf_rng_range_i32(&p->rng, 0, 5);
            p->confetti_pos[i] = bmf_v2_make(level->goal.x, level->goal.y + 0.8f);
            p->confetti_vel[i] = bmf_v2_make(bmf_cosf(angle) * speed, bmf_sinf(angle) * speed);
            p->confetti_angle[i] = angle;
            p->confetti_spin[i] = spin;
            p->confetti_life[i] = life;
            p->confetti_color[i] = colors[color];
        }
    }
    if (s->screen != MW_SCREEN_WIN) p->confetti_count = 0;
    // The marble's trail: its last MW_TRAIL positions while the machine runs.
    if (s->mode == MW_MODE_RUN && s->screen != MW_SCREEN_MENU && s->ball_body) {
        p->trail_head = (p->trail_head + 1) % MW_TRAIL;
        p->trail[p->trail_head] = bmf_phys_body_position(&s->phys.world, s->ball_body);
        if (p->trail_count < MW_TRAIL) p->trail_count++;
    } else {
        p->trail_count = 0;
    }
    for (i32 i = 0; i < p->confetti_count; i++) {
        p->confetti_vel[i].y -= 9.0f * dt;
        p->confetti_vel[i] = bmf_v2_scale(p->confetti_vel[i], 1.0f - 0.8f * dt);
        p->confetti_pos[i] = bmf_v2_add_scaled(p->confetti_pos[i], p->confetti_vel[i], dt);
        p->confetti_angle[i] += p->confetti_spin[i] * dt;
        p->confetti_life[i] -= dt;
    }
}

enum {
    MW_L_BACK = 0, MW_L_SKY, MW_L_DECOR, MW_L_STATIC, MW_L_DYNAMIC, MW_L_BUMPERS, MW_L_BALL, MW_L_ROPES, MW_L_GHOST,
    MW_L_TOOLBAR, MW_L_TOOLBAR_ICONS, MW_L_TOOLBAR_SPRITES, MW_L_TEXT, MW_L_OVERLAY, MW_L_OVERLAY_SPRITES, MW_L_OVERLAY_TEXT,
    MW_L_CONFETTI, MW_L_COUNT,
};

static void mw_text(i32 layer, f32 x, f32 y_center, f32 size, bmf_color color, bmf_text_align align, const char* text) {
    // y_center: where the middle of the capitals goes (caps span 0.0625..0.75 of the size below the top).
    bmf_draw_text(layer, bmf_v2_make(x, y_center + 0.40625f * size), size, 0.0f, color, align, bmf_str_from_cstr(text));
}

static bmf_color mw_alpha(bmf_color c, f32 a) {
    f32 base = (f32)bmf_color_a(c);
    return (c & 0xFFFFFF00u) | (u32)bmf_f32_to_i32(bmf_clampf(base * a, 0.0f, 255.0f) + 0.5f);
}

static void mw_draw_plank(i32 layer, bmf_v2 center, bmf_v2 size, f32 angle, bmf_color body, bmf_color edge) {
    bmf_draw_rect_rounded(layer, center, size, angle, 0.12f, edge);
    bmf_draw_rect_rounded(layer, center, bmf_v2_make(size.x - 0.12f, size.y - 0.12f), angle, 0.08f, body);
}

static void mw_draw_piece_shape(i32 layer, i32 sprite_layer, i32 tool, bmf_v2 at, f32 angle, f32 alpha, b32 valid) {
    if (tool == MW_TOOL_BUMPER) {
        if (valid) {
            bmf_draw_sprite(sprite_layer, MW_TEX_BUMPER, at, bmf_v2_make(2.0f * MW_BUMPER_RADIUS, 2.0f * MW_BUMPER_RADIUS), 0.0f, mw_alpha(0xFFFFFFFFu, alpha));
        } else {
            bmf_draw_circle(layer, at, MW_BUMPER_RADIUS, mw_alpha(0xE04040FFu, alpha));
        }
        return;
    }
    f32 half_w = tool == MW_TOOL_LONG ? MW_LONG_HALF_W : MW_SHORT_HALF_W;
    bmf_v2 size = bmf_v2_make(2.0f * half_w, 2.0f * MW_PLANK_HALF_H);
    if (valid)
        mw_draw_plank(layer, at, size, angle, mw_alpha(0xE9B872FFu, alpha), mw_alpha(0x7A4A1EFFu, alpha));
    else
        mw_draw_plank(layer, at, size, angle, mw_alpha(0xE06060FFu, alpha), mw_alpha(0x802020FFu, alpha));
}

static void mw_draw_button(mw_button b, bmf_color fill, bmf_color edge, b32 selected) {
    if (selected) bmf_draw_rect_rounded(MW_L_TOOLBAR, b.center, bmf_v2_add(b.size, bmf_v2_make(0.24f, 0.24f)), 0.0f, 0.38f, 0xFFE066FFu);
    bmf_draw_rect_rounded(MW_L_TOOLBAR, b.center, b.size, 0.0f, 0.3f, edge);
    bmf_draw_rect_rounded(MW_L_TOOLBAR, bmf_v2_make(b.center.x, b.center.y + 0.04f), bmf_v2_make(b.size.x - 0.16f, b.size.y - 0.2f), 0.0f, 0.24f, fill);
}

static void mw_draw_board(const mw_state* s, f32 alpha, f32 time) {
    const bmf_phys_world* world = &s->phys.world;
    const mw_level* level = &MW_LEVELS[s->level];
    // Objects.
    for (i32 o = 0; o < s->object_count; o++) {
        if (s->object_removed[o]) continue;
        i32 kind = s->object_kind[o];
        bmf_handle body = s->object_body[o];
        bmf_v2 at = bmf_phys_body_position(world, body);
        f32 angle = bmf_phys_body_angle(world, body);
        bmf_v2 size = s->object_size[o];
        if (kind == MW_E_WALL) {
            bmf_draw_rect_rounded(MW_L_STATIC, at, size, angle, 0.12f, 0x2E3440FFu);
            bmf_draw_rect_rounded(MW_L_STATIC, bmf_v2_add(at, bmf_rot_apply(bmf_rot_from_angle(angle), bmf_v2_make(0.0f, 0.04f))),
                                  bmf_v2_make(size.x - 0.14f, size.y - 0.14f), angle, 0.08f, 0x4C566AFFu);
        } else if (kind == MW_E_BOUNCE) {
            bmf_draw_rect_rounded(MW_L_STATIC, at, size, angle, 0.18f, 0x8C1C4EFFu);
            bmf_draw_rect_rounded(MW_L_STATIC, at, bmf_v2_make(size.x - 0.14f, size.y - 0.14f), angle, 0.12f, 0xF25C9AFFu);
            for (i32 k = 0; k < 5; k++) {
                f32 x = -size.x * 0.4f + size.x * 0.2f * (f32)k;
                bmf_v2 a = bmf_v2_add(at, bmf_rot_apply(bmf_rot_from_angle(angle), bmf_v2_make(x, -size.y * 0.5f)));
                bmf_v2 b = bmf_v2_add(at, bmf_rot_apply(bmf_rot_from_angle(angle), bmf_v2_make(x + 0.15f, -size.y * 0.5f - 0.5f)));
                bmf_draw_line(MW_L_DECOR, a, b, 0.08f, 0x8C1C4EFFu);
            }
        } else if (kind == MW_E_PEG) {
            bmf_draw_circle(MW_L_STATIC, at, size.x, 0x2E3440FFu);
            bmf_draw_circle(MW_L_STATIC, at, size.x - 0.08f, 0x88C0D0FFu);
            bmf_draw_circle(MW_L_STATIC, bmf_v2_make(at.x - size.x * 0.3f, at.y + size.x * 0.3f), size.x * 0.25f, 0xD8EEF5FFu);
        } else if (kind == MW_E_GLASS) {
            bmf_draw_rect(MW_L_DYNAMIC, at, size, angle, 0x9EE6FF70u);
            bmf_draw_rect(MW_L_DYNAMIC, at, bmf_v2_make(size.x - 0.1f, size.y - 0.1f), angle, 0xCFF4FF50u);
            bmf_v2 corner = bmf_v2_scale(size, 0.3f);
            bmf_rot r = bmf_rot_from_angle(angle);
            bmf_draw_line(MW_L_DYNAMIC, bmf_v2_add(at, bmf_rot_apply(r, bmf_v2_make(-corner.x, corner.y * 0.2f))),
                          bmf_v2_add(at, bmf_rot_apply(r, bmf_v2_make(corner.x * 0.2f, corner.y))), 0.06f, 0xFFFFFFC0u);
        } else if (kind == MW_E_CRATE || kind == MW_E_HANG) {
            bmf_draw_rect_rounded(MW_L_DYNAMIC, at, size, angle, 0.1f, 0x6B3E1AFFu);
            bmf_draw_rect_rounded(MW_L_DYNAMIC, at, bmf_v2_make(size.x - 0.2f, size.y - 0.2f), angle, 0.06f, 0xC98A4BFFu);
            bmf_rot r = bmf_rot_from_angle(angle);
            bmf_v2 h = bmf_v2_scale(size, 0.38f);
            bmf_draw_line(MW_L_DYNAMIC, bmf_v2_add(at, bmf_rot_apply(r, bmf_v2_make(-h.x, -h.y))), bmf_v2_add(at, bmf_rot_apply(r, h)), 0.12f, 0x8A5A2BFFu);
            bmf_draw_line(MW_L_DYNAMIC, bmf_v2_add(at, bmf_rot_apply(r, bmf_v2_make(-h.x, h.y))), bmf_v2_add(at, bmf_rot_apply(r, bmf_v2_make(h.x, -h.y))), 0.12f,
                          0x8A5A2BFFu);
        } else if (kind == MW_E_SEESAW) {
            bmf_v2 base = bmf_v2_make(at.x, at.y - 0.2f);
            bmf_draw_triangle(MW_L_DECOR, at, bmf_v2_make(base.x - 0.7f, base.y - 1.2f), bmf_v2_make(base.x + 0.7f, base.y - 1.2f), 0x3B4252FFu);
            mw_draw_plank(MW_L_DYNAMIC, at, size, angle, 0xF0A04BFFu, 0x8A4B12FFu);
            bmf_draw_circle(MW_L_ROPES, at, 0.16f, 0x2E3440FFu);
        } else if (kind == MW_E_SPINNER) {
            mw_draw_plank(MW_L_DYNAMIC, at, size, angle, 0xB48EADFFu, 0x5E3D6BFFu);
            bmf_draw_circle(MW_L_ROPES, at, 0.32f, 0x5E3D6BFFu);
            bmf_draw_circle(MW_L_ROPES, at, 0.16f, 0xEBCBF4FFu);
        } else if (kind == MW_E_PIECE) {
            i32 tool = size.y == 0.0f ? MW_TOOL_BUMPER : size.x > 3.0f ? MW_TOOL_LONG : MW_TOOL_SHORT;
            mw_draw_piece_shape(MW_L_DYNAMIC, MW_L_BUMPERS, tool, at, angle, 1.0f, 1);
        } else if (kind == MW_E_GOAL) {
            f32 half = size.x * 0.5f, t = MW_GOAL_WALL;
            f32 glow = s->ball_in_goal ? 1.0f : 0.55f + 0.25f * bmf_sinf(time * 3.0f);
            bmf_draw_rect(MW_L_DECOR, bmf_v2_make(at.x, at.y + 0.6f), bmf_v2_make(size.x, 1.2f), 0.0f, mw_alpha(0x7CFC9A60u, glow));
            bmf_color gold = 0xF2C14EFFu, dark = 0x9C6B12FFu;
            bmf_draw_rect_rounded(MW_L_STATIC, bmf_v2_make(at.x, at.y - t * 0.5f), bmf_v2_make(size.x + 2.0f * t, t), 0.0f, 0.1f, dark);
            bmf_draw_rect_rounded(MW_L_STATIC, bmf_v2_make(at.x - half - t * 0.5f, at.y + level->goal_left * 0.5f - t * 0.5f),
                                  bmf_v2_make(t, level->goal_left + t), 0.0f, 0.1f, gold);
            bmf_draw_rect_rounded(MW_L_STATIC, bmf_v2_make(at.x + half + t * 0.5f, at.y + level->goal_right * 0.5f - t * 0.5f),
                                  bmf_v2_make(t, level->goal_right + t), 0.0f, 0.1f, gold);
            bmf_draw_rect(MW_L_STATIC, bmf_v2_make(at.x, at.y - t * 0.5f + 0.04f), bmf_v2_make(size.x + 2.0f * t - 0.1f, t - 0.14f), 0.0f, gold);
            // A flag on the taller wall.
            f32 fx = at.x + half + t * 0.5f, fy = at.y + level->goal_right;
            bmf_draw_line(MW_L_DECOR, bmf_v2_make(fx, fy), bmf_v2_make(fx, fy + 1.6f), 0.08f, 0xECEFF4FFu);
            f32 wave = 0.12f * bmf_sinf(time * 4.0f);
            bmf_draw_triangle(MW_L_DECOR, bmf_v2_make(fx, fy + 1.6f), bmf_v2_make(fx, fy + 0.9f), bmf_v2_make(fx + 1.0f, fy + 1.25f + wave), 0x7CFC9AFFu);
        }
    }
    // Ropes.
    for (i32 o = 0; o < s->object_count; o++) {
        if (s->object_removed[o] || !s->object_joint[o]) continue;
        if (s->object_kind[o] != MW_E_HANG && s->object_kind[o] != MW_E_BALL) continue;
        bmf_v2 a, b;
        bmf_phys_joint_world_anchors(world, s->object_joint[o], &a, &b);
        bmf_draw_line(MW_L_ROPES, a, b, 0.09f, 0xD8C3A5FFu);
        bmf_draw_circle(MW_L_ROPES, a, 0.2f, 0x3B4252FFu);
    }
    // The marble, between the previous and the current tick while the machine runs.
    {
        bmf_v2 b = bmf_phys_body_position(world, s->ball_body);
        f32 angle = bmf_phys_body_angle(world, s->ball_body);
        bmf_v2 at = b;
        if (s->mode == MW_MODE_RUN) at = bmf_v2_lerp(s->ball_previous, b, alpha);
        if (s->mode == MW_MODE_EDIT && !level->ball_rope) {
            // The holder the marble waits in.
            bmf_draw_rect_rounded(MW_L_DECOR, bmf_v2_make(at.x, at.y + 0.75f), bmf_v2_make(1.4f, 0.3f), 0.0f, 0.1f, 0x3B4252FFu);
            bmf_draw_line(MW_L_DECOR, bmf_v2_make(at.x - 0.6f, at.y + 0.7f), bmf_v2_make(at.x - 0.55f, at.y + 0.1f), 0.12f, 0x3B4252FFu);
            bmf_draw_line(MW_L_DECOR, bmf_v2_make(at.x + 0.6f, at.y + 0.7f), bmf_v2_make(at.x + 0.55f, at.y + 0.1f), 0.12f, 0x3B4252FFu);
        }
        bmf_draw_circle(MW_L_DECOR, bmf_v2_make(at.x + 0.08f, at.y - 0.1f), MW_BALL_RADIUS, 0x00000040u);
        bmf_draw_sprite(MW_L_BALL, MW_TEX_BALL, at, bmf_v2_make(2.0f * MW_BALL_RADIUS, 2.0f * MW_BALL_RADIUS), angle, 0xFFFFFFFFu);
    }
}

static void mw_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const mw_state* s = (const mw_state*)state;
    const mw_present* p = (const mw_present*)cx->present;
    bmf_camera camera = bmf_camera_world_default();
    camera.position = bmf_v2_make(MW_FIELD_W * 0.5f, MW_FIELD_H * 0.5f);
    camera.pixels_per_unit = bmf_fminf(cx->view_size.x / MW_FIELD_W, cx->view_size.y / MW_FIELD_H);
    if (camera.pixels_per_unit <= 0.0f) camera.pixels_per_unit = BMF_DRAW_WORLD_PIXELS_PER_METER;
    for (i32 layer = 0; layer < MW_L_COUNT; layer++) bmf_draw_camera_push(layer, &camera);
    bmf_input_set_pointer_camera(&camera);
    f32 time = (f32)cx->tick * cx->dt;
    const mw_level* level = &MW_LEVELS[s->level];

    // Letterbox and sky.
    bmf_draw_rect(MW_L_BACK, camera.position, bmf_v2_make(400.0f, 400.0f), 0.0f, 0x1B2236FFu);
    bmf_draw_sprite(MW_L_SKY, MW_TEX_SKY, camera.position, bmf_v2_make(MW_FIELD_W, MW_FIELD_H), 0.0f, 0xFFFFFFFFu);
    // A faint blueprint grid.
    for (i32 i = 1; i < 32; i++)
        bmf_draw_line(MW_L_DECOR, bmf_v2_make((f32)i, MW_TOOLBAR_H), bmf_v2_make((f32)i, MW_FIELD_H), 0.025f, 0xFFFFFF14u);
    for (i32 i = 3; i < 18; i++) bmf_draw_line(MW_L_DECOR, bmf_v2_make(0.0f, (f32)i), bmf_v2_make(MW_FIELD_W, (f32)i), 0.025f, 0xFFFFFF14u);

    mw_draw_board(s, alpha, time);
    char text[128];

    if (s->screen == MW_SCREEN_MENU) {
        bmf_draw_rect(MW_L_OVERLAY, camera.position, bmf_v2_make(MW_FIELD_W, MW_FIELD_H), 0.0f, 0x141A2CD8u);
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 15.6f, 1.9f, 0xFFE066FFu, BMF_TEXT_ALIGN_CENTER, "MARBLEWRIGHT");
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 13.9f, 0.6f, 0xC9D3E6FFu, BMF_TEXT_ALIGN_CENTER, "build a path - drop the marble - fill the cup");
        i32 done = 0;
        for (i32 i = 0; i < MW_LEVEL_COUNT; i++) done += (s->completed >> (u32)i) & 1u;
        for (i32 i = 0; i < MW_LEVEL_COUNT; i++) {
            mw_button b = mw_menu_tile(i);
            b32 cleared = (s->completed >> (u32)i) & 1u;
            b32 selected = i == s->menu_cursor;
            if (selected) bmf_draw_rect_rounded(MW_L_OVERLAY, b.center, bmf_v2_add(b.size, bmf_v2_make(0.3f, 0.3f)), 0.0f, 0.55f, 0xFFE066FFu);
            bmf_draw_rect_rounded(MW_L_OVERLAY, b.center, b.size, 0.0f, 0.45f, cleared ? 0x2F6B4FFFu : 0x2B3550FFu);
            bmf_draw_rect_rounded(MW_L_OVERLAY, bmf_v2_make(b.center.x, b.center.y + 0.08f), bmf_v2_make(b.size.x - 0.2f, b.size.y - 0.25f), 0.0f, 0.4f,
                                  cleared ? 0x3E8E66FFu : 0x3A4668FFu);
            bmf_fmt_buf(text, (i32)sizeof text, "%i", i + 1);
            mw_text(MW_L_OVERLAY_TEXT, b.center.x, b.center.y + 0.7f, 1.6f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, text);
            mw_text(MW_L_OVERLAY_TEXT, b.center.x, b.center.y - 1.2f, 0.55f, 0xDDE6F5FFu, BMF_TEXT_ALIGN_CENTER, MW_LEVELS[i].name);
            if (cleared) bmf_draw_sprite(MW_L_OVERLAY_SPRITES, MW_TEX_STAR, bmf_v2_make(b.center.x + 2.3f, b.center.y + 1.4f), bmf_v2_make(1.2f, 1.2f), 0.0f, 0xFFFFFFFFu);
        }
        bmf_fmt_buf(text, (i32)sizeof text, "%i of %i cleared", done, MW_LEVEL_COUNT);
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 2.5f, 0.6f, 0xFFE066FFu, BMF_TEXT_ALIGN_CENTER, text);
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 1.3f, 0.5f, 0x9AA5BDFFu, BMF_TEXT_ALIGN_CENTER, "click a level, or arrows and Enter");
        return;
    }

    // Ghost piece under the cursor while editing.
    if (s->mode == MW_MODE_EDIT && s->screen == MW_SCREEN_PLAY && s->inventory[s->tool] > 0) {
        i32 angle_step = s->tool == MW_TOOL_BUMPER ? 0 : s->angle_step;
        b32 valid = mw_can_place(s, s->tool, s->cursor, angle_step);
        mw_draw_piece_shape(MW_L_GHOST, MW_L_GHOST, s->tool, s->cursor, (f32)angle_step * MW_ANGLE_STEP, 0.5f, valid);
    }
    if (s->mode == MW_MODE_EDIT) bmf_draw_ring(MW_L_GHOST, s->cursor, 0.22f, 0.06f, 0xFFFFFFB0u);
    // The marble's trail (presentation block), oldest faintest.
    if (p) {
        for (i32 k = 1; k < p->trail_count; k++) {
            i32 index = (p->trail_head - k + MW_TRAIL) % MW_TRAIL;
            f32 fade = 1.0f - (f32)k / (f32)MW_TRAIL;
            bmf_draw_circle(MW_L_DECOR, p->trail[index], MW_BALL_RADIUS * (0.35f + 0.55f * fade), mw_alpha(0xBFE3FF70u, fade));
        }
    }
    if (s->deny_time > 0.0f) bmf_draw_ring(MW_L_GHOST, s->deny_pos, 0.6f + (0.4f - s->deny_time), 0.1f, mw_alpha(0xFF4040FFu, s->deny_time / 0.4f));

    // HUD: level name and hint.
    bmf_fmt_buf(text, (i32)sizeof text, "%i  %s", s->level + 1, level->name);
    mw_text(MW_L_TEXT, 0.6f, 17.25f, 0.75f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, text);
    mw_text(MW_L_TEXT, 31.4f, 17.25f, 0.5f, 0xFFF1C9FFu, BMF_TEXT_ALIGN_RIGHT, level->hint);
    if (s->lost) mw_text(MW_L_TEXT, 16.0f, 12.0f, 0.9f, 0xFFB4A2FFu, BMF_TEXT_ALIGN_CENTER, "marble lost - press STOP");
    else if (s->mode == MW_MODE_RUN && s->run_time > 6.0f && !s->won && bmf_phys_awake_body_count(&s->phys.world) == 0)
        mw_text(MW_L_TEXT, 16.0f, 12.0f, 0.9f, 0xFFF1C9FFu, BMF_TEXT_ALIGN_CENTER, "stuck? press STOP and try again");

    // Toolbar.
    bmf_draw_rect(MW_L_TOOLBAR, bmf_v2_make(16.0f, 1.0f), bmf_v2_make(MW_FIELD_W, 2.0f), 0.0f, 0x1B2236FFu);
    bmf_draw_rect(MW_L_TOOLBAR, bmf_v2_make(16.0f, 1.98f), bmf_v2_make(MW_FIELD_W, 0.08f), 0.0f, 0xFFE06680u);
    static const char* const tool_keys[MW_TOOL_COUNT] = { "1", "2", "3" };
    for (i32 t = 0; t < MW_TOOL_COUNT; t++) {
        mw_button b = mw_toolbar_button(t);
        b32 stock = s->inventory[t] > 0;
        mw_draw_button(b, stock ? 0x3A4668FFu : 0x262D40FFu, 0x10141FFFu, t == s->tool && s->mode == MW_MODE_EDIT);
        bmf_v2 icon = bmf_v2_make(b.center.x - 0.55f, b.center.y);
        f32 icon_angle = (f32)s->angle_step * MW_ANGLE_STEP;
        f32 fade = stock ? 1.0f : 0.35f;
        if (t == MW_TOOL_BUMPER)
            bmf_draw_sprite(MW_L_TOOLBAR_SPRITES, MW_TEX_BUMPER, icon, bmf_v2_make(0.9f, 0.9f), 0.0f, mw_alpha(0xFFFFFFFFu, fade));
        else
            mw_draw_plank(MW_L_TOOLBAR_ICONS, icon, bmf_v2_make(t == MW_TOOL_LONG ? 1.9f : 1.1f, 0.24f), icon_angle, mw_alpha(0xE9B872FFu, fade), mw_alpha(0x7A4A1EFFu, fade));
        bmf_fmt_buf(text, (i32)sizeof text, "x%i", s->inventory[t]);
        mw_text(MW_L_TEXT, b.center.x + 1.05f, b.center.y, 0.6f, stock ? 0xFFFFFFFFu : 0x7A8399FFu, BMF_TEXT_ALIGN_CENTER, text);
        mw_text(MW_L_TEXT, b.center.x - b.size.x * 0.5f + 0.25f, b.center.y + 0.45f, 0.32f, 0x9AA5BDFFu, BMF_TEXT_ALIGN_LEFT, tool_keys[t]);
    }
    for (i32 r = 0; r < 2; r++) {
        mw_button b = mw_toolbar_button(MW_TB_ROT_LEFT + r);
        mw_draw_button(b, 0x3A4668FFu, 0x10141FFFu, 0);
        // A curved arrow: three segments and a head.
        f32 dir = r == 0 ? 1.0f : -1.0f;
        bmf_v2 c = b.center;
        bmf_v2 pts[4];
        for (i32 k = 0; k < 4; k++) {
            f32 a = 0.5f * BMF_PI + dir * (-0.9f + 0.75f * (f32)k);
            pts[k] = bmf_v2_make(c.x + 0.42f * bmf_cosf(a), c.y - 0.05f + 0.42f * bmf_sinf(a));
        }
        for (i32 k = 0; k < 3; k++) bmf_draw_line(MW_L_TOOLBAR_ICONS, pts[k], pts[k + 1], 0.1f, 0xFFFFFFFFu);
        bmf_v2 tip = pts[3];
        bmf_v2 tangent = bmf_v2_normalize_or_zero(bmf_v2_sub(pts[3], pts[2]));
        bmf_v2 normal = bmf_v2_perp(tangent);
        bmf_draw_triangle(MW_L_TOOLBAR_ICONS, bmf_v2_add_scaled(tip, tangent, 0.22f), bmf_v2_add_scaled(tip, normal, 0.16f), bmf_v2_add_scaled(tip, normal, -0.16f),
                          0xFFFFFFFFu);
        mw_text(MW_L_TEXT, b.center.x - b.size.x * 0.5f + 0.2f, b.center.y + 0.45f, 0.32f, 0x9AA5BDFFu, BMF_TEXT_ALIGN_LEFT, r == 0 ? "Q" : "E");
    }
    mw_draw_button(mw_toolbar_button(MW_TB_MENU), 0x3A4668FFu, 0x10141FFFu, 0);
    mw_text(MW_L_TEXT, mw_toolbar_button(MW_TB_MENU).center.x, 1.0f, 0.5f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, "LEVELS");
    mw_draw_button(mw_toolbar_button(MW_TB_RETRY), 0x3A4668FFu, 0x10141FFFu, 0);
    mw_text(MW_L_TEXT, mw_toolbar_button(MW_TB_RETRY).center.x, 1.0f, 0.5f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, "RETRY");
    b32 running = s->mode == MW_MODE_RUN;
    mw_draw_button(mw_toolbar_button(MW_TB_GO), running ? 0xC8434EFFu : 0x3FA34DFFu, running ? 0x6B1A22FFu : 0x1E5A27FFu, 0);
    mw_text(MW_L_TEXT, mw_toolbar_button(MW_TB_GO).center.x, 1.0f, 0.75f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, running ? "STOP" : "GO");

    // Win overlay.
    if (s->screen == MW_SCREEN_WIN) {
        f32 fade = bmf_saturatef(s->screen_time / 0.35f);
        bmf_draw_rect(MW_L_OVERLAY, camera.position, bmf_v2_make(MW_FIELD_W, MW_FIELD_H), 0.0f, mw_alpha(0x0B0F1A90u, fade));
        bmf_draw_rect_rounded(MW_L_OVERLAY, bmf_v2_make(16.0f, 10.0f), bmf_v2_make(15.0f, 8.4f), 0.0f, 0.6f, mw_alpha(0xFFE066FFu, fade));
        bmf_draw_rect_rounded(MW_L_OVERLAY, bmf_v2_make(16.0f, 10.0f), bmf_v2_make(14.6f, 8.0f), 0.0f, 0.5f, mw_alpha(0x222B45F8u, fade));
        for (i32 k = 0; k < 3; k++)
            bmf_draw_sprite(MW_L_OVERLAY_SPRITES, MW_TEX_STAR, bmf_v2_make(14.0f + 2.0f * (f32)k, 13.2f + (k == 1 ? 0.35f : 0.0f)), bmf_v2_make(1.7f, 1.7f),
                            0.15f * (f32)(1 - k), mw_alpha(0xFFFFFFFFu, fade));
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 11.3f, 1.2f, mw_alpha(0xFFE066FFu, fade), BMF_TEXT_ALIGN_CENTER, "LEVEL CLEARED!");
        bmf_fmt_buf(text, (i32)sizeof text, "%s with %i piece%s", level->name, s->piece_count, s->piece_count == 1 ? "" : "s");
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 9.6f, 0.6f, mw_alpha(0xDDE6F5FFu, fade), BMF_TEXT_ALIGN_CENTER, text);
        static const char* const labels[MW_WB_COUNT] = { "LEVELS", "RETRY", "NEXT" };
        for (i32 i = 0; i < MW_WB_COUNT; i++) {
            mw_button b = mw_win_button(i);
            bmf_color fill = i == MW_WB_NEXT ? 0x3FA34DFFu : 0x3A4668FFu;
            bmf_draw_rect_rounded(MW_L_OVERLAY, b.center, b.size, 0.0f, 0.3f, mw_alpha(0x10141FFFu, fade));
            bmf_draw_rect_rounded(MW_L_OVERLAY, bmf_v2_make(b.center.x, b.center.y + 0.04f), bmf_v2_make(b.size.x - 0.16f, b.size.y - 0.2f), 0.0f, 0.24f,
                                  mw_alpha(fill, fade));
            mw_text(MW_L_OVERLAY_TEXT, b.center.x, b.center.y, 0.6f, mw_alpha(0xFFFFFFFFu, fade), BMF_TEXT_ALIGN_CENTER, labels[i]);
        }
        mw_text(MW_L_OVERLAY_TEXT, 16.0f, 6.4f, 0.42f, mw_alpha(0x9AA5BDFFu, fade), BMF_TEXT_ALIGN_CENTER, "Esc  levels     R  retry     Enter  next");
    }
    if (p) {
        for (i32 i = 0; i < p->confetti_count; i++) {
            if (p->confetti_life[i] <= 0.0f) continue;
            f32 fade = bmf_saturatef(p->confetti_life[i] / 0.5f);
            bmf_draw_rect(MW_L_CONFETTI, p->confetti_pos[i], bmf_v2_make(0.28f, 0.16f), p->confetti_angle[i], mw_alpha(p->confetti_color[i], fade));
        }
    }
}

// ---------------------------------------------------------------- the game
static const bmf_game_desc mw_game = {
    .api_version = BMF_API_VERSION,
    .name = "marblewright",
    .state_size = (i32)sizeof(mw_state),
    .state_layout_hash = 0x7a24c1b376c8cc81ull,
    .tick_rate = 60,
    .fields = mw_fields,
    .field_count = (i32)(sizeof mw_fields / sizeof mw_fields[0]),
    .actions = mw_actions,
    .action_count = (i32)(sizeof mw_actions / sizeof mw_actions[0]),
    .init = mw_init,
    .tick = mw_tick,
    .draw = mw_draw,
    .present_size = (i32)sizeof(mw_present),
    .present = mw_present_update,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &mw_game; }
