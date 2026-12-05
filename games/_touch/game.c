// games/_touch: a test game for touch input on phones (tasks 1B-44, 2-03). It is not a template;
// new games start from games/hello. A virtual stick (bottom-left corner) moves a ball, a button
// (bottom-right corner) changes its color, and a small button (top-right corner) asks for
// fullscreen. The controls are anchored to the window corners at a fixed size in logical pixels:
// tick lays them out from the recorded view size (in->view_width/height, D-37 rule 8), and the
// pointer camera is the screen camera, so replays at another window size read the same pointers
// on the same controls. Pointer ownership (bmf_touch_owners): a finger that went down on the
// button stays the button's while it slides over the stick, and the stick reads only its own.
// The ball lives in a fixed 16 x 9 m field fitted to the window. Used by the manual Android
// checklist in PLAN 1B-44; `build test` runs its replays.
// bmf-lint: sim

#include "bmf.h"

enum { TOUCH_COLORS = 4 };
enum { TOUCH_CONTROL_STICK = 1, TOUCH_CONTROL_BUTTON = 2, TOUCH_CONTROL_FULLSCREEN = 3 };
static const f32 TOUCH_HALF_WIDTH = 8.0f, TOUCH_HALF_HEIGHT = 4.5f;
static const f32 TOUCH_SPEED = 6.0f;   // m/s at full stick
// Controls in logical pixels from the window corners.
static const f32 TOUCH_MARGIN = 16.0f;
static const f32 TOUCH_STICK_RADIUS = 48.0f, TOUCH_BUTTON_RADIUS = 36.0f, TOUCH_FULL_RADIUS = 18.0f;

typedef struct touch_state {
    bmf_v2 position, previous_position;
    bmf_v2 stick;            // the stick's value this tick, +y down (screen) (drawn)
    i32 color;               // 0..TOUCH_COLORS-1
    i32 presses;             // button presses so far
    b32 button_down;         // drawn
    bmf_v2 stick_center;     // the controls' layout this tick, logical pixels (drawn)
    bmf_v2 button_center;
    bmf_v2 full_center;
    bmf_touch_owners owners; // which control owns each pointer slot
} touch_state;

static const bmf_field touch_fields[] = {
    { "position", BMF_FIELD_V2, offsetof(touch_state, position), 1, 0 },
    { "stick", BMF_FIELD_V2, offsetof(touch_state, stick), 1, 0 },
    { "color", BMF_FIELD_I32, offsetof(touch_state, color), 1, 0 },
    { "presses", BMF_FIELD_I32, offsetof(touch_state, presses), 1, 0 },
    { "button_down", BMF_FIELD_I32, offsetof(touch_state, button_down), 1, 0 },
    { "stick_center", BMF_FIELD_V2, offsetof(touch_state, stick_center), 1, 0 },
    { "button_center", BMF_FIELD_V2, offsetof(touch_state, button_center), 1, 0 },
    { "owners", BMF_FIELD_I32, offsetof(touch_state, owners.control), BMF_INPUT_MAX_POINTERS, 0 },
};

static const bmf_action touch_actions[] = {
    { "touch", BMF_ACTION_POINTER, { 0 } },   // fills bmf_input.pointer[]
};

// Pointers in logical pixels from the first tick on (draw sets the same camera every frame).
static void touch_init(bmf_ctx* cx, void* state, u64 seed) {
    bmf_camera screen = bmf_camera_screen_default();
    bmf_input_set_pointer_camera(&screen);
}

static void touch_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    touch_state* s = (touch_state*)state;
    // Layout from the recorded view (a 640 x 360 view when the input has none).
    f32 width = in->view_width ? (f32)in->view_width : 640.0f;
    f32 height = in->view_height ? (f32)in->view_height : 360.0f;
    s->stick_center = bmf_v2_make(TOUCH_MARGIN + TOUCH_STICK_RADIUS, height - TOUCH_MARGIN - TOUCH_STICK_RADIUS);
    s->button_center = bmf_v2_make(width - TOUCH_MARGIN - TOUCH_BUTTON_RADIUS, height - TOUCH_MARGIN - TOUCH_BUTTON_RADIUS);
    s->full_center = bmf_v2_make(width - TOUCH_MARGIN - TOUCH_FULL_RADIUS, TOUCH_MARGIN + TOUCH_FULL_RADIUS);

    bmf_touch_owners_update(&s->owners, in);
    bmf_touch_claim(&s->owners, in, TOUCH_CONTROL_BUTTON, s->button_center, TOUCH_BUTTON_RADIUS);
    bmf_touch_claim(&s->owners, in, TOUCH_CONTROL_FULLSCREEN, s->full_center, TOUCH_FULL_RADIUS);
    bmf_touch_claim(&s->owners, in, TOUCH_CONTROL_STICK, s->stick_center, 1.5f * TOUCH_STICK_RADIUS);

    s->previous_position = s->position;
    s->stick = bmf_touch_stick_owned(&s->owners, in, TOUCH_CONTROL_STICK, s->stick_center, TOUCH_STICK_RADIUS);
    bmf_v2 velocity = bmf_v2_make(s->stick.x * TOUCH_SPEED, -s->stick.y * TOUCH_SPEED);   // screen y down, field y up
    s->position = bmf_v2_add(s->position, bmf_v2_scale(velocity, cx->dt));
    s->position.x = bmf_fmaxf(-TOUCH_HALF_WIDTH + 0.5f, bmf_fminf(TOUCH_HALF_WIDTH - 0.5f, s->position.x));
    s->position.y = bmf_fmaxf(-TOUCH_HALF_HEIGHT + 0.5f, bmf_fminf(TOUCH_HALF_HEIGHT - 0.5f, s->position.y));
    bmf_touch_button_state button = bmf_touch_button_owned(&s->owners, in, TOUCH_CONTROL_BUTTON);
    if (button.pressed) {
        s->presses++;
        s->color = (s->color + 1) % TOUCH_COLORS;
    }
    s->button_down = button.down;
    // Presentation request only (nothing in the state depends on it).
    if (bmf_touch_button_owned(&s->owners, in, TOUCH_CONTROL_FULLSCREEN).pressed) bmf_request_fullscreen();
}

static const bmf_color TOUCH_BALL_COLORS[TOUCH_COLORS] = { 0x3DA5F4FFu, 0xF4A53DFFu, 0x6BD968FFu, 0xE8506AFFu };

static void touch_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const touch_state* s = (const touch_state*)state;
    bmf_camera field = bmf_camera_world_default();
    field.pixels_per_unit = bmf_fminf(cx->view_size.x / (2.0f * TOUCH_HALF_WIDTH), cx->view_size.y / (2.0f * TOUCH_HALF_HEIGHT));
    if (field.pixels_per_unit <= 0.0f) field.pixels_per_unit = BMF_DRAW_WORLD_PIXELS_PER_METER;
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &field);
    bmf_draw_camera_push(1, &field);
    bmf_draw_camera_push(2, &screen);
    bmf_input_set_pointer_camera(&screen);   // pointers in logical pixels, like the controls
    bmf_draw_rect(0, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(2.0f * TOUCH_HALF_WIDTH, 2.0f * TOUCH_HALF_HEIGHT), 0.0f, 0x1C2230FFu);
    bmf_v2 at = bmf_v2_add(s->previous_position, bmf_v2_scale(bmf_v2_sub(s->position, s->previous_position), alpha));
    bmf_draw_circle(1, at, 0.5f, TOUCH_BALL_COLORS[s->color]);
    if (s->stick_center.x > 0.0f) {   // laid out by the first tick
        bmf_draw_touch_stick(2, s->stick_center, TOUCH_STICK_RADIUS, s->stick, 0xFFFFFF60u);
        bmf_draw_touch_button(2, s->button_center, TOUCH_BUTTON_RADIUS, s->button_down, 0xFFFFFF50u);
        bmf_draw_touch_button(2, s->full_center, TOUCH_FULL_RADIUS, 0, 0xFFFFFF40u);
        bmf_draw_text(2, bmf_v2_make(s->full_center.x - TOUCH_FULL_RADIUS - 6.0f, s->full_center.y - 7.0f), 14.0f, 0.0f, 0xA0A8B8FFu,
                      BMF_TEXT_ALIGN_RIGHT, bmf_str_from_cstr("fullscreen"));
    }
    char text[64];
    i32 length = bmf_fmt_buf(text, (i32)sizeof text, "presses %i", s->presses);
    bmf_draw_text(2, bmf_v2_make(12.0f, 10.0f), 18.0f, 0.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_make(text, length));
}

static const bmf_game_desc touch_game = {
    .api_version = BMF_API_VERSION,
    .name = "_touch",
    .state_size = (i32)sizeof(touch_state),
    .state_layout_hash = 0x81bf48fe0208e655ull,
    .fields = touch_fields,
    .field_count = (i32)(sizeof touch_fields / sizeof touch_fields[0]),
    .actions = touch_actions,
    .action_count = (i32)(sizeof touch_actions / sizeof touch_actions[0]),
    .init = touch_init,
    .tick = touch_tick,
    .draw = touch_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &touch_game; }
