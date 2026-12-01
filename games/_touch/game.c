// games/_touch: a test game for touch input on phones (task 1B-44). It is not a template; new games
// start from games/hello. A virtual stick (bottom left) moves a ball, a button (bottom right)
// changes its color, and a small button (top right) asks for fullscreen. The controls live in a
// fixed 16 x 9 m field that the camera fits to any window, so their positions in the pointer
// camera's space never depend on the window size (replays read them the same everywhere).
// Used by the manual Android checklist in PLAN 1B-44; `build test` runs its replays.
// bmf-lint: sim

#include "bmf.h"

enum { TOUCH_COLORS = 4 };
static const f32 TOUCH_HALF_WIDTH = 8.0f, TOUCH_HALF_HEIGHT = 4.5f;
static const f32 TOUCH_SPEED = 6.0f;   // m/s at full stick
static const f32 TOUCH_STICK_X = -6.2f, TOUCH_STICK_Y = -2.6f, TOUCH_STICK_RADIUS = 1.3f;
static const f32 TOUCH_BUTTON_X = 6.4f, TOUCH_BUTTON_Y = -2.8f, TOUCH_BUTTON_RADIUS = 0.9f;
static const f32 TOUCH_FULL_X = 7.3f, TOUCH_FULL_Y = 3.8f, TOUCH_FULL_RADIUS = 0.45f;

typedef struct touch_state {
    bmf_v2 position, previous_position;
    bmf_v2 stick;          // the stick's value this tick (drawn)
    i32 color;             // 0..TOUCH_COLORS-1
    i32 presses;           // button presses so far
    b32 button_down;       // drawn
} touch_state;

static const bmf_field touch_fields[] = {
    { "position", BMF_T_V2, offsetof(touch_state, position), 1, 0 },
    { "stick", BMF_T_V2, offsetof(touch_state, stick), 1, 0 },
    { "color", BMF_T_I32, offsetof(touch_state, color), 1, 0 },
    { "presses", BMF_T_I32, offsetof(touch_state, presses), 1, 0 },
};

static const bmf_action touch_actions[] = {
    { "touch", BMF_ACTION_POINTER, { 0 } },   // fills bmf_input.pointer[]
};

static void touch_init(bmf_ctx* cx, void* state, u64 seed) {}

static void touch_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    touch_state* s = (touch_state*)state;
    s->previous_position = s->position;
    s->stick = bmf_touch_stick(in, bmf_v2_make(TOUCH_STICK_X, TOUCH_STICK_Y), TOUCH_STICK_RADIUS);
    s->position = bmf_v2_add(s->position, bmf_v2_scale(s->stick, TOUCH_SPEED * cx->dt));
    s->position.x = bmf_fmaxf(-TOUCH_HALF_WIDTH + 0.5f, bmf_fminf(TOUCH_HALF_WIDTH - 0.5f, s->position.x));
    s->position.y = bmf_fmaxf(-TOUCH_HALF_HEIGHT + 0.5f, bmf_fminf(TOUCH_HALF_HEIGHT - 0.5f, s->position.y));
    bmf_touch_button_state button = bmf_touch_button(in, bmf_v2_make(TOUCH_BUTTON_X, TOUCH_BUTTON_Y), TOUCH_BUTTON_RADIUS);
    if (button.pressed) {
        s->presses++;
        s->color = (s->color + 1) % TOUCH_COLORS;
    }
    s->button_down = button.down;
    // Presentation request only (nothing in the state depends on it).
    if (bmf_touch_button(in, bmf_v2_make(TOUCH_FULL_X, TOUCH_FULL_Y), TOUCH_FULL_RADIUS).pressed) bmf_request_fullscreen();
}

static const bmf_color TOUCH_BALL_COLORS[TOUCH_COLORS] = { 0x3DA5F4FFu, 0xF4A53DFFu, 0x6BD968FFu, 0xE8506AFFu };

static void touch_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const touch_state* s = (const touch_state*)state;
    bmf_camera camera = bmf_camera_world_default();
    camera.pixels_per_unit = bmf_fminf(cx->view_size.x / (2.0f * TOUCH_HALF_WIDTH), cx->view_size.y / (2.0f * TOUCH_HALF_HEIGHT));
    if (camera.pixels_per_unit <= 0.0f) camera.pixels_per_unit = BMF_DRAW_WORLD_PIXELS_PER_METER;
    for (i32 layer = 0; layer < 3; layer++) bmf_draw_camera_push(layer, &camera);
    bmf_input_set_pointer_camera(&camera);
    bmf_draw_rect(0, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(2.0f * TOUCH_HALF_WIDTH, 2.0f * TOUCH_HALF_HEIGHT), 0.0f, 0x1C2230FFu);
    bmf_v2 at = bmf_v2_add(s->previous_position, bmf_v2_scale(bmf_v2_sub(s->position, s->previous_position), alpha));
    bmf_draw_circle(1, at, 0.5f, TOUCH_BALL_COLORS[s->color]);
    bmf_draw_touch_stick(2, bmf_v2_make(TOUCH_STICK_X, TOUCH_STICK_Y), TOUCH_STICK_RADIUS, s->stick, 0xFFFFFF60u);
    bmf_draw_touch_button(2, bmf_v2_make(TOUCH_BUTTON_X, TOUCH_BUTTON_Y), TOUCH_BUTTON_RADIUS, s->button_down, 0xFFFFFF50u);
    bmf_draw_touch_button(2, bmf_v2_make(TOUCH_FULL_X, TOUCH_FULL_Y), TOUCH_FULL_RADIUS, 0, 0xFFFFFF40u);
    char text[64];
    i32 length = bmf_fmt_buf(text, (i32)sizeof text, "presses %i", s->presses);
    bmf_draw_text(2, bmf_v2_make(-TOUCH_HALF_WIDTH + 0.3f, TOUCH_HALF_HEIGHT - 0.3f), 0.4f, 0.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_make(text, length));
    bmf_draw_text(2, bmf_v2_make(TOUCH_FULL_X - 0.6f, TOUCH_FULL_Y - 0.15f), 0.3f, 0.0f, 0xA0A8B8FFu, BMF_TEXT_ALIGN_RIGHT, bmf_str_from_cstr("fullscreen"));
}

static const bmf_game_desc touch_game = {
    .api_version = BMF_API_VERSION,
    .name = "_touch",
    .state_size = (i32)sizeof(touch_state),
    .state_layout_hash = 0x7addb9b0ad7c0574ull,
    .fields = touch_fields,
    .field_count = (i32)(sizeof touch_fields / sizeof touch_fields[0]),
    .actions = touch_actions,
    .action_count = (i32)(sizeof touch_actions / sizeof touch_actions[0]),
    .init = touch_init,
    .tick = touch_tick,
    .draw = touch_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &touch_game; }
