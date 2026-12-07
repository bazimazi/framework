// linux_window.c: the window, events and gamepads of platform.h on Linux (tasks 3-24, 3-25). The
// parts both window systems share live here: the evdev key table (X11 keycodes and Wayland key
// codes are both evdev codes, X11's plus 8), the held-input bookkeeping that turns presses and
// releases into bmf events exactly as win32_window.c does (repeat flags, releases only for held
// keys, everything released before FOCUS_LOST), UTF-8 text, touch slots, and the dispatch of the
// platform.h window functions to the window system in use: Wayland (linux_wayland.c, task 3-25)
// when WAYLAND_DISPLAY is set and libwayland-client loads, else X11 (linux_x11.c, task 3-24);
// bmf_window_desc.system (the --window flag) forces one.
// Gamepads (evdev, task 3-26: linux_gamepad.c) are read in bmf_platform_poll_events while a
// window is open, and forgotten when it closes (as win32).

// ---------------------------------------------------------------- evdev key table
// Index: the evdev key code (linux/input-event-codes.h: KEY_ESC = 1 ...). Positional like win32's
// scan code table: KEY_Q (16) is BMF_KEY_Q on every layout. Codes absent here map to
// BMF_KEY_NONE (media keys, Japanese and Korean keys, KEY_KPEQUAL, ...).
static const u8 LINUX_EVDEV_TO_KEY[256] = {
    [1] = BMF_KEY_ESCAPE,
    [2] = BMF_KEY_1, [3] = BMF_KEY_2, [4] = BMF_KEY_3, [5] = BMF_KEY_4, [6] = BMF_KEY_5,
    [7] = BMF_KEY_6, [8] = BMF_KEY_7, [9] = BMF_KEY_8, [10] = BMF_KEY_9, [11] = BMF_KEY_0,
    [12] = BMF_KEY_MINUS, [13] = BMF_KEY_EQUAL, [14] = BMF_KEY_BACKSPACE, [15] = BMF_KEY_TAB,
    [16] = BMF_KEY_Q, [17] = BMF_KEY_W, [18] = BMF_KEY_E, [19] = BMF_KEY_R, [20] = BMF_KEY_T,
    [21] = BMF_KEY_Y, [22] = BMF_KEY_U, [23] = BMF_KEY_I, [24] = BMF_KEY_O, [25] = BMF_KEY_P,
    [26] = BMF_KEY_LEFT_BRACKET, [27] = BMF_KEY_RIGHT_BRACKET, [28] = BMF_KEY_ENTER,
    [29] = BMF_KEY_LEFT_CTRL,
    [30] = BMF_KEY_A, [31] = BMF_KEY_S, [32] = BMF_KEY_D, [33] = BMF_KEY_F, [34] = BMF_KEY_G,
    [35] = BMF_KEY_H, [36] = BMF_KEY_J, [37] = BMF_KEY_K, [38] = BMF_KEY_L,
    [39] = BMF_KEY_SEMICOLON, [40] = BMF_KEY_APOSTROPHE, [41] = BMF_KEY_GRAVE,
    [42] = BMF_KEY_LEFT_SHIFT, [43] = BMF_KEY_BACKSLASH,
    [44] = BMF_KEY_Z, [45] = BMF_KEY_X, [46] = BMF_KEY_C, [47] = BMF_KEY_V, [48] = BMF_KEY_B,
    [49] = BMF_KEY_N, [50] = BMF_KEY_M, [51] = BMF_KEY_COMMA, [52] = BMF_KEY_PERIOD,
    [53] = BMF_KEY_SLASH, [54] = BMF_KEY_RIGHT_SHIFT, [55] = BMF_KEY_KP_MULTIPLY,
    [56] = BMF_KEY_LEFT_ALT, [57] = BMF_KEY_SPACE, [58] = BMF_KEY_CAPS_LOCK,
    [59] = BMF_KEY_F1, [60] = BMF_KEY_F2, [61] = BMF_KEY_F3, [62] = BMF_KEY_F4, [63] = BMF_KEY_F5,
    [64] = BMF_KEY_F6, [65] = BMF_KEY_F7, [66] = BMF_KEY_F8, [67] = BMF_KEY_F9, [68] = BMF_KEY_F10,
    [69] = BMF_KEY_NUM_LOCK, [70] = BMF_KEY_SCROLL_LOCK,
    [71] = BMF_KEY_KP_7, [72] = BMF_KEY_KP_8, [73] = BMF_KEY_KP_9, [74] = BMF_KEY_KP_SUBTRACT,
    [75] = BMF_KEY_KP_4, [76] = BMF_KEY_KP_5, [77] = BMF_KEY_KP_6, [78] = BMF_KEY_KP_ADD,
    [79] = BMF_KEY_KP_1, [80] = BMF_KEY_KP_2, [81] = BMF_KEY_KP_3, [82] = BMF_KEY_KP_0,
    [83] = BMF_KEY_KP_DECIMAL,
    [86] = BMF_KEY_INTL_BACKSLASH,   // KEY_102ND
    [87] = BMF_KEY_F11, [88] = BMF_KEY_F12,
    [96] = BMF_KEY_KP_ENTER, [97] = BMF_KEY_RIGHT_CTRL, [98] = BMF_KEY_KP_DIVIDE,
    [99] = BMF_KEY_PRINT_SCREEN,     // KEY_SYSRQ
    [100] = BMF_KEY_RIGHT_ALT,
    [102] = BMF_KEY_HOME, [103] = BMF_KEY_UP, [104] = BMF_KEY_PAGE_UP, [105] = BMF_KEY_LEFT,
    [106] = BMF_KEY_RIGHT, [107] = BMF_KEY_END, [108] = BMF_KEY_DOWN, [109] = BMF_KEY_PAGE_DOWN,
    [110] = BMF_KEY_INSERT, [111] = BMF_KEY_DELETE,
    [119] = BMF_KEY_PAUSE,
    [125] = BMF_KEY_LEFT_SUPER, [126] = BMF_KEY_RIGHT_SUPER,   // KEY_LEFTMETA, KEY_RIGHTMETA
    [127] = BMF_KEY_MENU,                                      // KEY_COMPOSE: the context-menu key
    [183] = BMF_KEY_F13, [184] = BMF_KEY_F14, [185] = BMF_KEY_F15, [186] = BMF_KEY_F16,
    [187] = BMF_KEY_F17, [188] = BMF_KEY_F18, [189] = BMF_KEY_F19, [190] = BMF_KEY_F20,
    [191] = BMF_KEY_F21, [192] = BMF_KEY_F22, [193] = BMF_KEY_F23, [194] = BMF_KEY_F24,
};

// Maps an evdev key code to a bmf_key (BMF_KEY_NONE for codes without one). X11 passes its
// keycode minus 8, Wayland its wl_keyboard key as is. Exposed for tests. O(1).
bmf_key bmf_linux_key_from_evdev(u32 code) {
    if (code >= 256) return BMF_KEY_NONE;
    return (bmf_key)LINUX_EVDEV_TO_KEY[code];
}

// ---------------------------------------------------------------- UTF-8 text
// Decodes the UTF-8 code point at text[*at] (len bytes in all) and advances *at past it. Invalid
// or truncated sequences, overlong forms, surrogates and values above U+10FFFF give U+FFFD and
// advance by one byte. Exposed for tests. O(1).
u32 bmf_linux_utf8_next(const char* text, i32 len, i32* at) {
    const u8* s = (const u8*)text;
    i32 i = *at;
    u32 c = s[i];
    *at = i + 1;
    if (c < 0x80) return c;
    i32 extra = c >= 0xF0 && c <= 0xF4 ? 3 : c >= 0xE0 && c <= 0xEF ? 2 : c >= 0xC2 && c <= 0xDF ? 1 : -1;
    if (extra < 0 || i + extra >= len) return 0xFFFD;   // not a lead byte, or truncated
    u32 value = c & (0x3Fu >> extra);
    for (i32 k = 1; k <= extra; k++) {
        u32 next = s[i + k];
        if ((next & 0xC0) != 0x80) return 0xFFFD;
        value = (value << 6) | (next & 0x3F);
    }
    static const u32 minimum[4] = { 0, 0x80, 0x800, 0x10000 };
    if (value < minimum[extra] || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return 0xFFFD;
    *at = i + 1 + extra;
    return value;
}

// ---------------------------------------------------------------- shared state
typedef enum linux_window_system {
    LINUX_WINDOW_NONE = 0,
    LINUX_WINDOW_X11 = 1,
    LINUX_WINDOW_WAYLAND = 2,
} linux_window_system;

static struct {
    linux_window_system system;     // the open window's system; NONE without a window
    bmf_window_size size;
    b32 fullscreen;
    b32 suspended;                  // SUSPENDED sent (minimized), RESUMED not yet
    b32 focused;                    // FOCUS_GAINED sent, FOCUS_LOST not yet
    u64 keys_down[2];               // bit per bmf_key
    u32 mouse_buttons_down;         // bit per bmf_mouse_button
    f64 raw_dx, raw_dy;             // relative mouse motion summed during one poll
    b32 captured;                   // the window system holds the mouse capture (task B-21a; X11 grab, Wayland lock)
    b32 cursor_hidden;              // bmf_platform_mouse_show_cursor(0)
    struct { u32 id; b32 active; f32 x, y; } touches[BMF_POINTER_MAX];   // x, y: the last position
    bmf_linux_native_window native; // what bmf_platform_window_native returns
    b32 gpu_presents;               // the GPU presents into the surface (bmf_linux_window_gpu_presents, 3-27)
    char failure[256];              // why the last bmf_platform_window_open failed
} linux_window;

static void linux_window_fail(const char* reason) {
    bmf_fmt_buf(linux_window.failure, (i32)sizeof linux_window.failure, "%s", reason);
}

static void linux_push_simple(bmf_event_type type) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    platform_event_push(&event);
}

static void linux_push_size(void) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_RESIZED;
    event.size = linux_window.size;
    platform_event_push(&event);
}

static void linux_push_mouse_button(bmf_event_type type, bmf_mouse_button button) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    event.mouse.button = button;
    platform_event_push(&event);
}

static void linux_push_pointer(bmf_event_type type, i32 slot, f32 x, f32 y, f32 pressure) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    event.pointer.slot = slot;
    event.pointer.kind = BMF_POINTER_TOUCH;
    event.pointer.x = x;
    event.pointer.y = y;
    event.pointer.pressure = pressure;
    platform_event_push(&event);
}

// A key press or release from the window system. A press of a held key is a repeat; a release of
// a key that is not held sends nothing (as win32). BMF_KEY_NONE sends nothing.
static void linux_input_key(bmf_key key, b32 down) {
    if (key == BMF_KEY_NONE) return;
    u64 bit = 1ull << (key & 63);
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.key.key = key;
    if (down) {
        event.type = BMF_EVENT_KEY_DOWN;
        event.key.repeat = (linux_window.keys_down[key >> 6] & bit) != 0;
        linux_window.keys_down[key >> 6] |= bit;
    } else {
        if (!(linux_window.keys_down[key >> 6] & bit)) return;
        linux_window.keys_down[key >> 6] &= ~bit;
        event.type = BMF_EVENT_KEY_UP;
    }
    platform_event_push(&event);
}

// Text as UTF-8 bytes: one TEXT event per code point, control characters (< 0x20, 0x7F) dropped
// (Enter, Tab, Backspace and Ctrl+letters are keys, not text), as win32.
static void linux_input_text_utf8(const char* text, i32 len) {
    for (i32 at = 0; at < len;) {
        u32 codepoint = bmf_linux_utf8_next(text, len, &at);
        if (codepoint < 0x20 || codepoint == 0x7F) continue;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_TEXT;
        event.text.codepoint = codepoint;
        platform_event_push(&event);
    }
}

static void linux_input_mouse_button(bmf_mouse_button button, b32 down) {
    u32 bit = 1u << button;
    if (down) {
        linux_window.mouse_buttons_down |= bit;
        linux_push_mouse_button(BMF_EVENT_MOUSE_BUTTON_DOWN, button);
    } else {
        if (!(linux_window.mouse_buttons_down & bit)) return;
        linux_window.mouse_buttons_down &= ~bit;
        linux_push_mouse_button(BMF_EVENT_MOUSE_BUTTON_UP, button);
    }
}

static void linux_input_mouse_move(f32 x, f32 y) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_MOVE;
    event.position.x = x;
    event.position.y = y;
    platform_event_push(&event);
}

// Wheel notches: +y away from the user, +x right.
static void linux_input_wheel(f32 dx, f32 dy) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_WHEEL;
    event.delta.x = dx;
    event.delta.y = dy;
    platform_event_push(&event);
}

// Touch contacts by the window system's id: slots 0..9 in order of arrival, more are ignored
// (win32's rule). Exposed to the window systems and to the tests (recorded sequences).
static void linux_input_touch(bmf_event_type type, u32 id, f32 x, f32 y) {
    i32 slot = -1;
    for (i32 s = 0; s < BMF_POINTER_MAX; s++)
        if (linux_window.touches[s].active && linux_window.touches[s].id == id) slot = s;
    if (type == BMF_EVENT_POINTER_DOWN) {
        if (slot >= 0) return;   // a second begin for a known contact: ignored
        for (i32 s = 0; s < BMF_POINTER_MAX && slot < 0; s++) if (!linux_window.touches[s].active) slot = s;
        if (slot < 0) return;    // more than BMF_POINTER_MAX contacts: ignored
        linux_window.touches[slot].id = id;
        linux_window.touches[slot].active = 1;
        linux_window.touches[slot].x = x;
        linux_window.touches[slot].y = y;
        linux_push_pointer(BMF_EVENT_POINTER_DOWN, slot, x, y, 1.0f);
        return;
    }
    if (slot < 0) return;        // a contact we do not track
    linux_window.touches[slot].x = x;
    linux_window.touches[slot].y = y;
    if (type == BMF_EVENT_POINTER_MOVE) {
        linux_push_pointer(BMF_EVENT_POINTER_MOVE, slot, x, y, 1.0f);
    } else {
        linux_push_pointer(BMF_EVENT_POINTER_UP, slot, x, y, 0.0f);
        linux_window.touches[slot].active = 0;
    }
}

// A contact ends where it last was (Wayland's touch up carries no position).
static void linux_input_touch_end(u32 id) {
    for (i32 s = 0; s < BMF_POINTER_MAX; s++)
        if (linux_window.touches[s].active && linux_window.touches[s].id == id)
            linux_input_touch(BMF_EVENT_POINTER_UP, id, linux_window.touches[s].x, linux_window.touches[s].y);
}

// Releases everything held: KEY_UP, MOUSE_BUTTON_UP and POINTER_UP (at 0, 0, as win32), in that
// order. Focus loss (before FOCUS_LOST) and a canceled touch sequence.
static void linux_input_release_all(void) {
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        u64 bit = 1ull << (k & 63);
        if (!(linux_window.keys_down[k >> 6] & bit)) continue;
        linux_window.keys_down[k >> 6] &= ~bit;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_KEY_UP;
        event.key.key = (bmf_key)k;
        platform_event_push(&event);
    }
    for (i32 b = 0; b < BMF_MOUSE_BUTTON_COUNT; b++)
        if (linux_window.mouse_buttons_down & (1u << b)) linux_push_mouse_button(BMF_EVENT_MOUSE_BUTTON_UP, (bmf_mouse_button)b);
    linux_window.mouse_buttons_down = 0;
    for (i32 s = 0; s < BMF_POINTER_MAX; s++) {
        if (!linux_window.touches[s].active) continue;
        linux_push_pointer(BMF_EVENT_POINTER_UP, s, 0.0f, 0.0f, 0.0f);
        linux_window.touches[s].active = 0;
    }
}

// Keyboard focus from the window system: FOCUS_GAINED once, or everything released then
// FOCUS_LOST once. Repeated notifications of the same state send nothing.
static void linux_capture_end_silently(void);
static void linux_input_focus(b32 focused) {
    focused = focused != 0;
    if (focused == linux_window.focused) return;
    linux_window.focused = focused;
    if (focused) {
        linux_push_simple(BMF_EVENT_FOCUS_GAINED);
    } else {
        linux_capture_end_silently();   // the capture ends with the focus (FOCUS_LOST says so, task B-21a)
        linux_input_release_all();
        linux_window.raw_dx = 0.0;
        linux_window.raw_dy = 0.0;
        linux_push_simple(BMF_EVENT_FOCUS_LOST);
    }
}

// A new client size (physical pixels) or scale: RESIZED when either changed.
static void linux_input_resize(i32 width, i32 height, f32 dpi_scale) {
    if (width == linux_window.size.width && height == linux_window.size.height && dpi_scale == linux_window.size.dpi_scale) return;
    linux_window.size.width = width;
    linux_window.size.height = height;
    linux_window.size.dpi_scale = dpi_scale;
    linux_push_size();
}

static void linux_input_suspend(b32 suspended) {
    suspended = suspended != 0;
    if (suspended == linux_window.suspended) return;
    linux_window.suspended = suspended;
    linux_push_simple(suspended ? BMF_EVENT_SUSPENDED : BMF_EVENT_RESUMED);
}

// Clears the shared state when a window opens or closes (held input is forgotten, not released:
// a closed window sends no more events, as win32).
static void linux_window_reset(void) {
    linux_window.system = LINUX_WINDOW_NONE;
    bmf_memset(&linux_window.size, 0, sizeof linux_window.size);
    linux_window.fullscreen = 0;
    linux_window.suspended = 0;
    linux_window.focused = 0;
    linux_window.keys_down[0] = linux_window.keys_down[1] = 0;
    linux_window.mouse_buttons_down = 0;
    linux_window.raw_dx = linux_window.raw_dy = 0.0;
    linux_window.captured = 0;
    linux_window.cursor_hidden = 0;
    bmf_memset(linux_window.touches, 0, sizeof linux_window.touches);
    bmf_memset(&linux_window.native, 0, sizeof linux_window.native);
    linux_window.gpu_presents = 0;
}

// The window systems (each defines its static functions; included after this file).
static b32 linux_x11_open(const bmf_window_desc* desc);
static void linux_x11_close(void);
static void linux_x11_poll(void);
static void linux_x11_set_fullscreen(b32 fullscreen);
static b32 linux_wayland_open(const bmf_window_desc* desc);
static void linux_wayland_close(void);
static void linux_wayland_poll(void);
static void linux_wayland_set_fullscreen(b32 fullscreen);
static void linux_x11_capture(b32 capture);
static void linux_x11_show_cursor(void);
static void linux_wayland_capture(b32 capture);
static void linux_wayland_show_cursor(void);
static b32 linux_wayland_capture_pending(void);

// A capture held, or asked for and not answered yet (Wayland's lock waits for the compositor).
static b32 linux_capture_held(void) {
    return linux_window.captured || (linux_window.system == LINUX_WINDOW_WAYLAND && linux_wayland_capture_pending());
}

// Ends a capture without MOUSE_RELEASED (focus loss: FOCUS_LOST follows and says it).
static void linux_capture_end_silently(void) {
    if (!linux_capture_held()) return;
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_capture(0);
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_capture(0);
    linux_window.captured = 0;
}

// The value of environment variable `name`, 0 when it is not set. O(environment).
static const char* linux_env(const char* name) {
    for (const char* const* entry = linux_core.environment; entry && *entry; entry++) {
        const char* e = *entry;
        i32 k = 0;
        while (name[k] && e[k] == name[k]) k++;
        if (!name[k] && e[k] == '=') return e + k + 1;
    }
    return 0;
}

// ---------------------------------------------------------------- platform.h
b32 bmf_platform_window_open(const bmf_window_desc* desc) {
    BMF_ASSERT(desc && desc->width > 0 && desc->height > 0);
    BMF_ASSERT(linux_window.system == LINUX_WINDOW_NONE && "bmf_platform_window_open: one window at a time");
    linux_window_reset();
    linux_window.failure[0] = 0;
    // Wayland when asked for, or by default when WAYLAND_DISPLAY is set (and then X11 if Wayland
    // fails: XWayland usually runs next to the compositor); X11 when asked for or without it.
    const char* wayland_display = linux_env("WAYLAND_DISPLAY");
    b32 try_wayland = desc->system == BMF_WINDOW_SYSTEM_WAYLAND || (desc->system == BMF_WINDOW_SYSTEM_DEFAULT && wayland_display && wayland_display[0]);
    if (try_wayland) {
        if (linux_wayland_open(desc)) {
            linux_window.system = LINUX_WINDOW_WAYLAND;
            return 1;
        }
        linux_window_reset();
        if (desc->system == BMF_WINDOW_SYSTEM_WAYLAND) return 0;
    }
    char wayland_failure[256];
    bmf_fmt_buf(wayland_failure, (i32)sizeof wayland_failure, "%s", linux_window.failure);
    if (!linux_x11_open(desc)) {
        linux_window_reset();
        if (wayland_failure[0]) {   // both failed: name both reasons
            char x11_failure[256];
            bmf_fmt_buf(x11_failure, (i32)sizeof x11_failure, "%s", linux_window.failure);
            bmf_fmt_buf(linux_window.failure, (i32)sizeof linux_window.failure, "Wayland: %s; X11: %s", wayland_failure, x11_failure);
        }
        return 0;
    }
    linux_window.system = LINUX_WINDOW_X11;
    return 1;
}

void bmf_platform_window_close(void) {
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_close();
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_close();
    linux_gamepad_close_all();
    linux_window_reset();
}

bmf_window_size bmf_platform_window_size(void) { return linux_window.size; }

b32 bmf_platform_window_is_fullscreen(void) { return linux_window.fullscreen; }

void bmf_platform_window_set_fullscreen(b32 fullscreen) {
    fullscreen = fullscreen != 0;
    if (linux_window.system == LINUX_WINDOW_NONE || fullscreen == linux_window.fullscreen) return;
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_set_fullscreen(fullscreen);
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_set_fullscreen(fullscreen);
    linux_window.fullscreen = fullscreen;
}

void* bmf_platform_window_native(void) {
    return linux_window.system == LINUX_WINDOW_NONE ? 0 : (void*)&linux_window.native;
}

const char* bmf_platform_window_system(void) {
    switch (linux_window.system) {
    case LINUX_WINDOW_X11: return "x11";
    case LINUX_WINDOW_WAYLAND: return "wayland";
    case LINUX_WINDOW_NONE: break;
    }
    return "none";
}

const char* bmf_platform_window_failure(void) { return linux_window.failure; }

void bmf_linux_window_gpu_presents(b32 presents) { linux_window.gpu_presents = presents != 0; }

void bmf_platform_poll_events(void) {
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_poll();
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_poll();
    if (linux_window.raw_dx != 0.0 || linux_window.raw_dy != 0.0) {
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_MOUSE_DELTA;
        event.delta.x = (f32)linux_window.raw_dx;
        event.delta.y = (f32)linux_window.raw_dy;
        platform_event_push(&event);
        linux_window.raw_dx = 0.0;
        linux_window.raw_dy = 0.0;
    }
    if (linux_window.system != LINUX_WINDOW_NONE) linux_gamepad_poll(bmf_platform_time_ns());
}

// Mouse capture (task B-21a): X11 grabs the pointer confined to the window with an invisible
// cursor (linux_x11.c), Wayland locks it (zwp_pointer_constraints_v1, linux_wayland.c); both keep
// MOUSE_DELTA coming (XI2 raw motion, zwp_relative_pointer_v1) and answer with MOUSE_CAPTURED or
// MOUSE_RELEASED (refused: unfocused, a grab of another client, no lock protocol).
void bmf_platform_mouse_capture(b32 capture) {
    if (linux_window.system == LINUX_WINDOW_NONE) return;
    capture = capture != 0;
    if (!capture) {
        if (!linux_capture_held()) return;
        if (linux_window.system == LINUX_WINDOW_X11) linux_x11_capture(0);
        if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_capture(0);
        linux_window.captured = 0;
        linux_push_simple(BMF_EVENT_MOUSE_RELEASED);
        return;
    }
    if (linux_capture_held()) return;
    if (!linux_window.focused) { linux_push_simple(BMF_EVENT_MOUSE_RELEASED); return; }
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_capture(1);      // pushes the answer
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_capture(1);
}

void bmf_platform_mouse_show_cursor(b32 show) {
    linux_window.cursor_hidden = show == 0;
    if (linux_window.system == LINUX_WINDOW_X11) linux_x11_show_cursor();
    if (linux_window.system == LINUX_WINDOW_WAYLAND) linux_wayland_show_cursor();
}

// bmf.h (task 1B-44, 1B-51): fullscreen is a web request (native windows are resized by the
// player), and there is no vibration on desktop Linux.
void bmf_request_fullscreen(void) {}
void bmf_vibrate(i32 ms) { BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms"); (void)ms; }
