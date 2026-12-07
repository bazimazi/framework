// macos_input.c: the pure part of the macOS window layer (task 3-42): what AppKit's key, mouse and
// scroll events and GameController's values mean as bmf events. No system calls and no Objective-C:
// the functions take the values macos_window.c read from NSEvent (key codes, modifier flags, the
// characters as UTF-8, window points, scrolling deltas) and append bmf events to the state's own
// list, which the window layer moves into the event queue after each AppKit callback. So the rules
// run, and are unit-tested, in every test runner (win64, linux64, android; tests/test_apple.c), not
// only on a Mac.
//
// Keys are positional (D-24): NSEvent's keyCode is the virtual key code of the key's place on an
// ANSI keyboard (kVK_ANSI_A = 0x00 is the key right of Caps Lock on any layout), so the table maps
// places, never characters. Two codes are swapped on ISO keyboards by AppKit itself (0x0A is the
// key left of 1 there, 0x32 the extra key right of left Shift); the table keeps the ANSI meaning
// (0x32 grave, 0x0A the ISO key), as SDL does without its layout query. Modifier keys arrive as
// flagsChanged with the key's own code and the new flags: the key is down when its device-dependent
// bit (left and right apart) is set; Caps Lock reports a toggle, so each flagsChanged of it is one
// press (down, then up). Fn (0x3F) has no bmf key. Key repeat comes from NSEvent's isARepeat.
//
// Text: the characters of a key-down (UTF-8 from NSString), without control characters, without
// the private-use code points U+F700..U+F8FF AppKit uses for function and arrow keys, and none
// while Command or Control is held (shortcuts, not typing).
//
// Mouse: positions are window points with the origin at the bottom left (locationInWindow; the
// content view fills the window's content area), turned into client pixels with the origin at
// the top left: x * scale, (height - y) * scale, where scale is the backing scale factor. Buttons:
// NSEvent's buttonNumber 0 left, 1 right, 2 middle, 3 and 4 the side buttons. Raw motion (deltaX,
// deltaY, in points, also at the screen's edge) is summed into one MOUSE_DELTA per poll.
//
// Scrolling: +y away from the user, +x right, in notches (win32's WHEEL_DELTA units). A wheel
// reports line deltas (one per notch); a trackpad or Magic Mouse reports precise deltas in points,
// 10 points to the notch. AppKit's deltas follow the content (with natural scrolling the device's
// direction is inverted, isDirectionInvertedFromDevice): the physical direction is the deltas
// negated back when inverted; content moving right (deltaX > 0) means scrolling left.
//
// Gamepads: GameController's extended profile (values already in [-1, 1] with +y up, triggers in
// [0, 1]) shaped by XInput's rules like every other platform: the radial dead zones 7849 and 8689
// of 32767 rescaled to [0, 1], the trigger threshold 30 of 255.

enum { BMF_MACOS_EVENT_CAPACITY = 256 };

// NSEventModifierFlags: the device-independent bits, then the device-dependent left/right bits
// (IOKit's NX_DEVICE*KEYMASK) in the low word.
enum {
    BMF_MACOS_FLAG_CAPS_LOCK = 1 << 16, BMF_MACOS_FLAG_SHIFT = 1 << 17, BMF_MACOS_FLAG_CONTROL = 1 << 18,
    BMF_MACOS_FLAG_OPTION = 1 << 19, BMF_MACOS_FLAG_COMMAND = 1 << 20,
    BMF_MACOS_DEVICE_LEFT_CONTROL = 0x0001, BMF_MACOS_DEVICE_LEFT_SHIFT = 0x0002, BMF_MACOS_DEVICE_RIGHT_SHIFT = 0x0004,
    BMF_MACOS_DEVICE_LEFT_COMMAND = 0x0008, BMF_MACOS_DEVICE_RIGHT_COMMAND = 0x0010, BMF_MACOS_DEVICE_LEFT_OPTION = 0x0020,
    BMF_MACOS_DEVICE_RIGHT_OPTION = 0x0040, BMF_MACOS_DEVICE_RIGHT_CONTROL = 0x2000,
};

typedef struct bmf_macos_input {
    u64 keys_down[(BMF_KEY_COUNT + 63) / 64];
    u32 mouse_buttons;          // bits by bmf_mouse_button
    b32 mouse_outside;          // MOUSE_LEAVE sent; the next position inside sends a move (task B-07)
    f64 delta_x, delta_y;       // raw motion since the last poll (points)
    b32 has_delta;
    bmf_event events[BMF_MACOS_EVENT_CAPACITY];
    i32 event_count;
    i32 dropped;                // events past the list's capacity
} bmf_macos_input;

static void macos_push(bmf_macos_input* s, const bmf_event* event) {
    if (s->event_count < BMF_MACOS_EVENT_CAPACITY) s->events[s->event_count++] = *event;
    else s->dropped++;
}

// kVK_* (the HIToolbox virtual key codes) to bmf keys; 0 for codes without one.
static const u8 BMF_MACOS_KEYS[128] = {
    [0x00] = BMF_KEY_A, [0x01] = BMF_KEY_S, [0x02] = BMF_KEY_D, [0x03] = BMF_KEY_F, [0x04] = BMF_KEY_H, [0x05] = BMF_KEY_G,
    [0x06] = BMF_KEY_Z, [0x07] = BMF_KEY_X, [0x08] = BMF_KEY_C, [0x09] = BMF_KEY_V, [0x0A] = BMF_KEY_INTL_BACKSLASH, [0x0B] = BMF_KEY_B,
    [0x0C] = BMF_KEY_Q, [0x0D] = BMF_KEY_W, [0x0E] = BMF_KEY_E, [0x0F] = BMF_KEY_R, [0x10] = BMF_KEY_Y, [0x11] = BMF_KEY_T,
    [0x12] = BMF_KEY_1, [0x13] = BMF_KEY_2, [0x14] = BMF_KEY_3, [0x15] = BMF_KEY_4, [0x16] = BMF_KEY_6, [0x17] = BMF_KEY_5,
    [0x18] = BMF_KEY_EQUAL, [0x19] = BMF_KEY_9, [0x1A] = BMF_KEY_7, [0x1B] = BMF_KEY_MINUS, [0x1C] = BMF_KEY_8, [0x1D] = BMF_KEY_0,
    [0x1E] = BMF_KEY_RIGHT_BRACKET, [0x1F] = BMF_KEY_O, [0x20] = BMF_KEY_U, [0x21] = BMF_KEY_LEFT_BRACKET, [0x22] = BMF_KEY_I, [0x23] = BMF_KEY_P,
    [0x24] = BMF_KEY_ENTER, [0x25] = BMF_KEY_L, [0x26] = BMF_KEY_J, [0x27] = BMF_KEY_APOSTROPHE, [0x28] = BMF_KEY_K, [0x29] = BMF_KEY_SEMICOLON,
    [0x2A] = BMF_KEY_BACKSLASH, [0x2B] = BMF_KEY_COMMA, [0x2C] = BMF_KEY_SLASH, [0x2D] = BMF_KEY_N, [0x2E] = BMF_KEY_M, [0x2F] = BMF_KEY_PERIOD,
    [0x30] = BMF_KEY_TAB, [0x31] = BMF_KEY_SPACE, [0x32] = BMF_KEY_GRAVE, [0x33] = BMF_KEY_BACKSPACE, [0x35] = BMF_KEY_ESCAPE,
    [0x36] = BMF_KEY_RIGHT_SUPER, [0x37] = BMF_KEY_LEFT_SUPER, [0x38] = BMF_KEY_LEFT_SHIFT, [0x39] = BMF_KEY_CAPS_LOCK,
    [0x3A] = BMF_KEY_LEFT_ALT, [0x3B] = BMF_KEY_LEFT_CTRL, [0x3C] = BMF_KEY_RIGHT_SHIFT, [0x3D] = BMF_KEY_RIGHT_ALT, [0x3E] = BMF_KEY_RIGHT_CTRL,
    [0x40] = BMF_KEY_F17, [0x41] = BMF_KEY_KP_DECIMAL, [0x43] = BMF_KEY_KP_MULTIPLY, [0x45] = BMF_KEY_KP_ADD, [0x47] = BMF_KEY_NUM_LOCK,
    [0x4B] = BMF_KEY_KP_DIVIDE, [0x4C] = BMF_KEY_KP_ENTER, [0x4E] = BMF_KEY_KP_SUBTRACT, [0x4F] = BMF_KEY_F18, [0x50] = BMF_KEY_F19,
    [0x52] = BMF_KEY_KP_0, [0x53] = BMF_KEY_KP_1, [0x54] = BMF_KEY_KP_2, [0x55] = BMF_KEY_KP_3, [0x56] = BMF_KEY_KP_4, [0x57] = BMF_KEY_KP_5,
    [0x58] = BMF_KEY_KP_6, [0x59] = BMF_KEY_KP_7, [0x5A] = BMF_KEY_F20, [0x5B] = BMF_KEY_KP_8, [0x5C] = BMF_KEY_KP_9,
    [0x60] = BMF_KEY_F5, [0x61] = BMF_KEY_F6, [0x62] = BMF_KEY_F7, [0x63] = BMF_KEY_F3, [0x64] = BMF_KEY_F8, [0x65] = BMF_KEY_F9,
    [0x67] = BMF_KEY_F11, [0x69] = BMF_KEY_F13, [0x6A] = BMF_KEY_F16, [0x6B] = BMF_KEY_F14, [0x6D] = BMF_KEY_F10, [0x6E] = BMF_KEY_MENU,
    [0x6F] = BMF_KEY_F12, [0x71] = BMF_KEY_F15, [0x72] = BMF_KEY_INSERT, [0x73] = BMF_KEY_HOME, [0x74] = BMF_KEY_PAGE_UP,
    [0x75] = BMF_KEY_DELETE, [0x76] = BMF_KEY_F4, [0x77] = BMF_KEY_END, [0x78] = BMF_KEY_F2, [0x79] = BMF_KEY_PAGE_DOWN, [0x7A] = BMF_KEY_F1,
    [0x7B] = BMF_KEY_LEFT, [0x7C] = BMF_KEY_RIGHT, [0x7D] = BMF_KEY_DOWN, [0x7E] = BMF_KEY_UP,
};
_Static_assert(BMF_KEY_COUNT < 256, "bmf keys fit the u8 table");

bmf_key bmf_macos_key_from_keycode(u16 key_code) {
    return key_code < 128 ? (bmf_key)BMF_MACOS_KEYS[key_code] : BMF_KEY_NONE;
}

void bmf_macos_input_init(bmf_macos_input* s) { bmf_memset(s, 0, sizeof *s); }

static b32 macos_key_is_down(const bmf_macos_input* s, bmf_key key) { return (s->keys_down[key >> 6] >> (key & 63)) & 1; }

static void macos_key_set(bmf_macos_input* s, bmf_key key, b32 down, b32 repeat) {
    if (key == BMF_KEY_NONE) return;
    if (!down && !macos_key_is_down(s, key)) return;   // an up without its down (pressed before the window had focus)
    u64 bit = 1ull << (key & 63);
    if (down) s->keys_down[key >> 6] |= bit;
    else s->keys_down[key >> 6] &= ~bit;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = down ? BMF_EVENT_KEY_DOWN : BMF_EVENT_KEY_UP;
    event.key.key = key;
    event.key.repeat = down && repeat;
    macos_push(s, &event);
}

// keyDown: and keyUp: (not the modifier keys: flagsChanged).
void bmf_macos_key(bmf_macos_input* s, u16 key_code, b32 down, b32 repeat) {
    macos_key_set(s, bmf_macos_key_from_keycode(key_code), down, repeat);
}

// The device-dependent flag of a modifier key code, 0 when the code is not a modifier.
static u64 macos_modifier_bit(u16 key_code) {
    switch (key_code) {
        case 0x38: return BMF_MACOS_DEVICE_LEFT_SHIFT;
        case 0x3C: return BMF_MACOS_DEVICE_RIGHT_SHIFT;
        case 0x3B: return BMF_MACOS_DEVICE_LEFT_CONTROL;
        case 0x3E: return BMF_MACOS_DEVICE_RIGHT_CONTROL;
        case 0x3A: return BMF_MACOS_DEVICE_LEFT_OPTION;
        case 0x3D: return BMF_MACOS_DEVICE_RIGHT_OPTION;
        case 0x37: return BMF_MACOS_DEVICE_LEFT_COMMAND;
        case 0x36: return BMF_MACOS_DEVICE_RIGHT_COMMAND;
        default: return 0;
    }
}

// flagsChanged: the modifier key `key_code` now has the state its bit in `flags` says.
void bmf_macos_flags_changed(bmf_macos_input* s, u16 key_code, u64 flags) {
    bmf_key key = bmf_macos_key_from_keycode(key_code);
    if (key == BMF_KEY_CAPS_LOCK) {   // a toggle: one press per change
        macos_key_set(s, key, 1, 0);
        macos_key_set(s, key, 0, 0);
        return;
    }
    u64 bit = macos_modifier_bit(key_code);
    if (!bit) return;   // Fn and anything else
    b32 down = (flags & bit) != 0;
    if (down != macos_key_is_down(s, key)) macos_key_set(s, key, down, 0);
}

// Whether a typed code point is text: not a control character, not one of the private-use code
// points U+F700..U+F8FF AppKit (and UIKit) use for function and arrow keys. Shared with iOS's
// hardware keyboards (task 3-45a). O(1).
b32 bmf_apple_text_kept(u32 code) {
    return !(code < 0x20 || code == 0x7F || (code >= 0x80 && code < 0xA0) || (code >= 0xF700 && code <= 0xF8FF));
}

// The characters of a key-down as UTF-8 (NUL-terminated): one TEXT event per code point kept.
void bmf_macos_text(bmf_macos_input* s, const char* utf8, u64 flags) {
    if (!utf8 || (flags & (BMF_MACOS_FLAG_COMMAND | BMF_MACOS_FLAG_CONTROL))) return;
    bmf_str text = bmf_str_from_cstr(utf8);
    i32 at = 0;
    while (at < text.len) {
        u32 code = 0;
        i32 used = bmf_utf8_decode(text, at, &code);
        if (used <= 0) break;
        at += used;
        if (!bmf_apple_text_kept(code)) continue;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_TEXT;
        event.text.codepoint = code;
        macos_push(s, &event);
    }
}

// A mouse position: window points (origin bottom left) to client pixels (origin top left). Outside
// the view with no button held it is a MOUSE_LEAVE instead (once; task B-07): the key window gets
// mouse-moved events also outside its frame, and a held button keeps reporting a drag.
void bmf_macos_mouse_move(bmf_macos_input* s, f64 x, f64 y, f64 view_width, f64 view_height, f64 scale) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    b32 inside = x >= 0.0 && y >= 0.0 && x < view_width && y < view_height;
    if (!inside && s->mouse_buttons == 0) {
        if (!s->mouse_outside) {
            s->mouse_outside = 1;
            event.type = BMF_EVENT_MOUSE_LEAVE;
            macos_push(s, &event);
        }
        return;
    }
    s->mouse_outside = 0;
    event.type = BMF_EVENT_MOUSE_MOVE;
    event.position.x = (f32)(x * scale);
    event.position.y = (f32)((view_height - y) * scale);
    macos_push(s, &event);
}

// Raw motion of one mouse event (points), summed until bmf_macos_mouse_delta_flush.
void bmf_macos_mouse_delta(bmf_macos_input* s, f64 dx, f64 dy) {
    s->delta_x += dx;
    s->delta_y += dy;
    s->has_delta = 1;
}

void bmf_macos_mouse_delta_flush(bmf_macos_input* s) {
    if (!s->has_delta) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_DELTA;
    event.delta.x = (f32)s->delta_x;
    event.delta.y = (f32)s->delta_y;
    macos_push(s, &event);
    s->delta_x = s->delta_y = 0.0;
    s->has_delta = 0;
}

// NSEvent's buttonNumber: 0 left, 1 right, 2 middle, 3 and 4 the side buttons; others ignored.
void bmf_macos_mouse_button(bmf_macos_input* s, i64 button_number, b32 down) {
    static const bmf_mouse_button buttons[5] = { BMF_MOUSE_BUTTON_LEFT, BMF_MOUSE_BUTTON_RIGHT, BMF_MOUSE_BUTTON_MIDDLE, BMF_MOUSE_BUTTON_X1, BMF_MOUSE_BUTTON_X2 };
    if (button_number < 0 || button_number > 4) return;
    bmf_mouse_button button = buttons[button_number];
    u32 bit = 1u << button;
    if (down == ((s->mouse_buttons & bit) != 0)) return;
    if (down) s->mouse_buttons |= bit;
    else s->mouse_buttons &= ~bit;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = down ? BMF_EVENT_MOUSE_BUTTON_DOWN : BMF_EVENT_MOUSE_BUTTON_UP;
    event.mouse.button = button;
    macos_push(s, &event);
}

// scrollWheel: (scrollingDeltaX/Y, hasPreciseScrollingDeltas, isDirectionInvertedFromDevice).
void bmf_macos_scroll(bmf_macos_input* s, f64 dx, f64 dy, b32 precise, b32 inverted) {
    f64 per_notch = precise ? 10.0 : 1.0;
    f64 y = (inverted ? -dy : dy) / per_notch;
    f64 x = (inverted ? dx : -dx) / per_notch;
    if (x == 0.0 && y == 0.0) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_WHEEL;
    event.delta.x = (f32)x;
    event.delta.y = (f32)y;
    macos_push(s, &event);
}

// Before FOCUS_LOST: KEY_UP for every held key and MOUSE_BUTTON_UP for every held button (win32's rule).
void bmf_macos_release_all(bmf_macos_input* s) {
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) if (macos_key_is_down(s, (bmf_key)k)) macos_key_set(s, (bmf_key)k, 0, 0);
    for (i32 b = 0; b < BMF_MOUSE_BUTTON_COUNT; b++) {
        if (!(s->mouse_buttons & (1u << b))) continue;
        s->mouse_buttons &= ~(1u << b);
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_MOUSE_BUTTON_UP;
        event.mouse.button = (bmf_mouse_button)b;
        macos_push(s, &event);
    }
}

// ---------------------------------------------------------------- gamepads
// GameController's extended profile, read by macos_window.c.
typedef struct bmf_macos_pad_values {
    b32 a, b, x, y, left_shoulder, right_shoulder, options, menu, left_thumb, right_thumb;
    b32 dpad_up, dpad_down, dpad_left, dpad_right;
    f32 left_x, left_y, right_x, right_y, left_trigger, right_trigger;
} bmf_macos_pad_values;

// Radial dead zone (XInput's rule): inside it 0, outside the magnitude rescaled to 0..1.
static void macos_stick(f32 x, f32 y, f32 dead_zone, f32* out_x, f32* out_y) {
    f32 magnitude = bmf_sqrtf(x * x + y * y);
    *out_x = 0.0f;
    *out_y = 0.0f;
    if (magnitude <= dead_zone) return;
    f32 clamped = magnitude > 1.0f ? 1.0f : magnitude;
    f32 scale = (clamped - dead_zone) / (1.0f - dead_zone) / magnitude;
    *out_x = x * scale;
    *out_y = y * scale;
}

static f32 macos_trigger(f32 value) {
    f32 threshold = 30.0f / 255.0f;
    return value <= threshold ? 0.0f : value >= 1.0f ? 1.0f : (value - threshold) / (1.0f - threshold);
}

bmf_gamepad bmf_macos_pad(const bmf_macos_pad_values* v) {
    bmf_gamepad pad;
    bmf_memset(&pad, 0, sizeof pad);
    pad.connected = 1;
    pad.buttons = (v->a ? BMF_GAMEPAD_A : 0u) | (v->b ? BMF_GAMEPAD_B : 0u) | (v->x ? BMF_GAMEPAD_X : 0u) | (v->y ? BMF_GAMEPAD_Y : 0u) |
                  (v->left_shoulder ? BMF_GAMEPAD_LEFT_SHOULDER : 0u) | (v->right_shoulder ? BMF_GAMEPAD_RIGHT_SHOULDER : 0u) |
                  (v->options ? BMF_GAMEPAD_BACK : 0u) | (v->menu ? BMF_GAMEPAD_START : 0u) |
                  (v->left_thumb ? BMF_GAMEPAD_LEFT_STICK : 0u) | (v->right_thumb ? BMF_GAMEPAD_RIGHT_STICK : 0u) |
                  (v->dpad_up ? BMF_GAMEPAD_DPAD_UP : 0u) | (v->dpad_down ? BMF_GAMEPAD_DPAD_DOWN : 0u) |
                  (v->dpad_left ? BMF_GAMEPAD_DPAD_LEFT : 0u) | (v->dpad_right ? BMF_GAMEPAD_DPAD_RIGHT : 0u);
    macos_stick(v->left_x, v->left_y, 7849.0f / 32767.0f, &pad.left_x, &pad.left_y);
    macos_stick(v->right_x, v->right_y, 8689.0f / 32767.0f, &pad.right_x, &pad.right_y);
    pad.left_trigger = macos_trigger(v->left_trigger);
    pad.right_trigger = macos_trigger(v->right_trigger);
    return pad;
}

// One GAMEPAD_CONNECTED or GAMEPAD_DISCONNECTED event per slot whose connection changed from
// `current` to `next` (apple_gamepad.c, macOS and iOS; task 3-45a), into out (BMF_GAMEPAD_MAX
// room). Returns how many. O(BMF_GAMEPAD_MAX).
i32 bmf_apple_pads_changes(const bmf_gamepad* current, const bmf_gamepad* next, bmf_event* out) {
    i32 count = 0;
    for (i32 p = 0; p < BMF_GAMEPAD_MAX; p++) {
        if (next[p].connected == current[p].connected) continue;
        bmf_memset(&out[count], 0, sizeof out[count]);
        out[count].type = next[p].connected ? BMF_EVENT_GAMEPAD_CONNECTED : BMF_EVENT_GAMEPAD_DISCONNECTED;
        out[count].gamepad.index = p;
        count++;
    }
    return count;
}
