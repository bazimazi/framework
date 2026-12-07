// ios_input.c: the pure part of the iOS platform layer (task 3-45): what UIKit's callbacks and
// touches mean as bmf events. No Objective-C and no system calls: the functions take the values
// ios_main.c read from UIKit (the application delegate's lifecycle calls, the view's bounds,
// contentScaleFactor and safeAreaInsets, each UITouch's identity, location, force and type) and
// append bmf events to the state's own list, which ios_main.c then moves into the event queue. So
// the rules run, and are unit-tested from recorded sequences, in every test runner (win64,
// linux64, Android, macOS; tests/test_apple.c "apple.ios_*"), not only on an iPhone.
//
// Lifecycle. The delegate's calls become commands (bmf_ios_command). The engine runs (ticks,
// renders and plays sound) only while the app is active (applicationDidBecomeActive: came, no
// applicationWillResignActive: since), not in the background and with a view of a size: `running`
// below. Each change of it is one event: SUSPENDED when it stops (resign active: a call, the app
// switcher, Control Center, the lock button; then the background), RESUMED when it runs again;
// the engine starts suspended (bmf_ios_state_init queues SUSPENDED: nothing ticks before the app
// is active with a laid-out view). An inactive app must not keep the GPU busy: iOS refuses (and
// may end) an app that submits GPU work in the background, and SUSPENDED arrives already at
// resign active, before the background. Focus follows activity: FOCUS_LOST (after releasing every
// touch) at resign active, FOCUS_GAINED at become active. applicationWillTerminate: is one
// CLOSE_REQUESTED. A view of a new size or scale is RESIZED first, so the view is right before
// the first frame; the safe area (safeAreaInsets: the notch, the rounded corners, the home
// indicator) is kept in pixels (bmf_ios_safe_area) and logged by ios_main.c when it changes.
//
// Touches. UIKit hands each touch phase a set of UITouch objects; a touch keeps its object for its
// whole life, so the object's address is the contact's identity (never its index in the set, which
// has no order and changes as fingers come and go): slots 0..9 in order of arrival, more are
// ignored (Android's and win32's rule). Positions are view points times the scale, the client
// pixels bmf uses everywhere. The Apple Pencil (UITouchTypePencil, 2) is a PEN contact, fingers
// and the iPad's indirect pointer are TOUCH contacts; pressure is force / maximumPossibleForce
// where the device measures force, else 1. A cancelled touch (the system took the gesture: a
// swipe from the edge, an alert) ends where it last was.
//
// Also pure: the vibration style for a duration (bmf_vibrate: UIImpactFeedbackGenerator has
// styles, not durations) and the run's arguments, whose relative --replay and --save paths are
// resolved against the app bundle and its Documents folder (an iOS app's working folder is "/").

typedef enum bmf_ios_command_type {
    BMF_IOS_CMD_NONE = 0,
    BMF_IOS_CMD_BECOME_ACTIVE,        // applicationDidBecomeActive:
    BMF_IOS_CMD_RESIGN_ACTIVE,        // applicationWillResignActive:
    BMF_IOS_CMD_ENTER_BACKGROUND,     // applicationDidEnterBackground:
    BMF_IOS_CMD_ENTER_FOREGROUND,     // applicationWillEnterForeground:
    BMF_IOS_CMD_TERMINATE,            // applicationWillTerminate:
    BMF_IOS_CMD_LAYOUT,               // layoutSubviews, safeAreaInsetsDidChange: the view's size, scale and safe area
    BMF_IOS_CMD_MEMORY_WARNING,       // applicationDidReceiveMemoryWarning:
    BMF_IOS_CMD_COUNT
} bmf_ios_command_type;

typedef struct bmf_ios_command {
    bmf_ios_command_type type;
    f64 width, height, scale;                          // LAYOUT: bounds in points, contentScaleFactor
    f64 safe_top, safe_left, safe_bottom, safe_right;  // LAYOUT: safeAreaInsets in points
} bmf_ios_command;

// One UITouch as ios_main.c read it: its object's address (the identity), locationInView: in
// points, force and maximumPossibleForce, and its type (UITouchType: 0 direct, 1 indirect, 2
// pencil, 3 indirect pointer).
typedef struct bmf_ios_touch {
    u64 id;
    f64 x, y;
    f64 force, max_force;
    i64 type;
} bmf_ios_touch;

typedef enum bmf_ios_touch_phase { BMF_IOS_TOUCH_BEGAN = 0, BMF_IOS_TOUCH_MOVED, BMF_IOS_TOUCH_ENDED, BMF_IOS_TOUCH_CANCELLED } bmf_ios_touch_phase;

typedef struct bmf_ios_safe_area { i32 top, left, bottom, right; } bmf_ios_safe_area;   // pixels inside the view's edges

enum { BMF_IOS_EVENT_MAX = 128, BMF_IOS_TOUCH_TYPE_PENCIL = 2 };

typedef struct bmf_ios_state {
    b32 active, background, terminated;
    i32 width, height;            // the view's size in pixels (0 before the first layout)
    f32 dpi_scale;                // contentScaleFactor (1 until a layout)
    bmf_ios_safe_area safe_area;
    b32 safe_area_changed;        // set by a layout that changed it; ios_main.c logs and clears it
    b32 running_reported;         // RESUMED (1) or SUSPENDED (0) was the last running event
    b32 focus_reported;           // FOCUS_GAINED sent, FOCUS_LOST not yet
    b32 close_reported;           // CLOSE_REQUESTED sent
    i32 memory_warnings;
    struct { b32 active; u64 id; bmf_pointer_kind kind; f32 x, y; } touches[BMF_POINTER_MAX];   // by UITouch identity; x, y: last position (pixels)
    u64 keys_down[(BMF_KEY_COUNT + 63) / 64];   // hardware keyboard keys held (task 3-45a)
    bmf_event events[BMF_IOS_EVENT_MAX];
    i32 event_count;
    i32 events_dropped;           // more than BMF_IOS_EVENT_MAX at once (the newest are dropped)
} bmf_ios_state;

static void ios_push(bmf_ios_state* s, const bmf_event* event) {
    if (s->event_count >= BMF_IOS_EVENT_MAX) { s->events_dropped++; return; }
    s->events[s->event_count++] = *event;
}

static void ios_push_simple(bmf_ios_state* s, bmf_event_type type) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    ios_push(s, &event);
}

// Resets the state for a run and queues the first SUSPENDED (nothing runs before the app is
// active with a laid-out view). O(1).
void bmf_ios_state_init(bmf_ios_state* s) {
    bmf_memset(s, 0, sizeof *s);
    s->dpi_scale = 1.0f;
    ios_push_simple(s, BMF_EVENT_SUSPENDED);
}

// Whether the engine may tick, render and play sound now: active, not in the background, not
// terminating, a view with a size. O(1).
b32 bmf_ios_running(const bmf_ios_state* s) {
    return s->active && !s->background && !s->terminated && s->width > 0 && s->height > 0;
}

static void ios_keys_release_all(bmf_ios_state* s);

// Ends every contact where it last was: POINTER_UP per active slot. O(slots).
static void ios_touch_end_all(bmf_ios_state* s) {
    for (i32 k = 0; k < BMF_POINTER_MAX; k++) {
        if (!s->touches[k].active) continue;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_POINTER_UP;
        event.pointer.slot = k;
        event.pointer.kind = s->touches[k].kind;
        event.pointer.x = s->touches[k].x;
        event.pointer.y = s->touches[k].y;
        ios_push(s, &event);
        s->touches[k].active = 0;
    }
}

// Points to pixels, rounded to the nearest pixel (sizes and insets; presentation only).
static i32 ios_pixels(f64 points, f64 scale) {
    f64 v = points * scale + 0.5;
    return v <= 0.0 ? 0 : v >= 1.0e9 ? 1000000000 : (i32)v;
}

// Applies one command (see the file comment) and appends its events. O(1) (O(touches) for a
// resign or terminate).
void bmf_ios_lifecycle(bmf_ios_state* s, const bmf_ios_command* c) {
    switch (c->type) {
    case BMF_IOS_CMD_BECOME_ACTIVE:
        s->active = 1;
        s->background = 0;
        if (!s->focus_reported && !s->terminated) { s->focus_reported = 1; ios_push_simple(s, BMF_EVENT_FOCUS_GAINED); }
        break;
    case BMF_IOS_CMD_RESIGN_ACTIVE:
        s->active = 0;
        if (s->focus_reported) { ios_touch_end_all(s); ios_keys_release_all(s); s->focus_reported = 0; ios_push_simple(s, BMF_EVENT_FOCUS_LOST); }
        break;
    case BMF_IOS_CMD_ENTER_BACKGROUND: s->background = 1; s->active = 0; break;
    case BMF_IOS_CMD_ENTER_FOREGROUND: s->background = 0; break;   // still inactive until BECOME_ACTIVE
    case BMF_IOS_CMD_TERMINATE:
        ios_touch_end_all(s);
        ios_keys_release_all(s);
        s->terminated = 1;
        s->active = 0;
        if (!s->close_reported) { s->close_reported = 1; ios_push_simple(s, BMF_EVENT_CLOSE_REQUESTED); }
        break;
    case BMF_IOS_CMD_LAYOUT: {
        f64 scale = c->scale >= 1.0 && c->scale <= 8.0 ? c->scale : 1.0;
        i32 width = ios_pixels(c->width, scale), height = ios_pixels(c->height, scale);
        f32 dpi = (f32)scale;
        if (width != s->width || height != s->height || dpi != s->dpi_scale) {
            s->width = width;
            s->height = height;
            s->dpi_scale = dpi;
            bmf_event event;
            bmf_memset(&event, 0, sizeof event);
            event.type = BMF_EVENT_RESIZED;
            event.size.width = width;
            event.size.height = height;
            event.size.dpi_scale = dpi;
            ios_push(s, &event);
        }
        bmf_ios_safe_area area = { ios_pixels(c->safe_top, scale), ios_pixels(c->safe_left, scale), ios_pixels(c->safe_bottom, scale), ios_pixels(c->safe_right, scale) };
        if (area.top != s->safe_area.top || area.left != s->safe_area.left || area.bottom != s->safe_area.bottom || area.right != s->safe_area.right) {
            s->safe_area = area;
            s->safe_area_changed = 1;
        }
        break;
    }
    case BMF_IOS_CMD_MEMORY_WARNING: s->memory_warnings++; break;
    default: break;
    }
    b32 running = bmf_ios_running(s);
    if (running != s->running_reported) {
        s->running_reported = running;
        ios_push_simple(s, running ? BMF_EVENT_RESUMED : BMF_EVENT_SUSPENDED);
    }
}

// One touch phase with the touches UIKit listed (`count` of them; the set's order is
// meaningless): POINTER_DOWN / MOVE / UP by touch identity, in pixels. Touches arrive only while
// a view is on screen; none are taken while inactive (UIKit cancels them at resign active, and the
// release there has ended them already). O(count * slots).
void bmf_ios_touches(bmf_ios_state* s, bmf_ios_touch_phase phase, const bmf_ios_touch* touches, i32 count) {
    f64 scale = (f64)s->dpi_scale;
    for (i32 i = 0; i < count; i++) {
        const bmf_ios_touch* t = &touches[i];
        i32 slot = -1;
        for (i32 k = 0; k < BMF_POINTER_MAX; k++) if (s->touches[k].active && s->touches[k].id == t->id) slot = k;
        f32 x = (f32)(t->x * scale), y = (f32)(t->y * scale);
        bmf_event_type type = phase == BMF_IOS_TOUCH_BEGAN ? BMF_EVENT_POINTER_DOWN : phase == BMF_IOS_TOUCH_MOVED ? BMF_EVENT_POINTER_MOVE : BMF_EVENT_POINTER_UP;
        if (phase == BMF_IOS_TOUCH_BEGAN) {
            if (slot >= 0 || !s->focus_reported) continue;   // a second begin for a known touch; or none while inactive
            for (i32 k = 0; k < BMF_POINTER_MAX && slot < 0; k++) if (!s->touches[k].active) slot = k;
            if (slot < 0) continue;   // more than BMF_POINTER_MAX contacts
            s->touches[slot].active = 1;
            s->touches[slot].id = t->id;
            s->touches[slot].kind = t->type == BMF_IOS_TOUCH_TYPE_PENCIL ? BMF_POINTER_PEN : BMF_POINTER_TOUCH;
        } else if (slot < 0) {
            continue;   // a touch we do not track
        } else if (phase == BMF_IOS_TOUCH_MOVED && s->touches[slot].x == x && s->touches[slot].y == y) {
            continue;   // UIKit lists touches whose force alone changed: only real moves
        }
        if (phase == BMF_IOS_TOUCH_CANCELLED) { x = s->touches[slot].x; y = s->touches[slot].y; }   // ends where it last was
        s->touches[slot].x = x;
        s->touches[slot].y = y;
        f64 pressure = t->max_force > 0.0 ? t->force / t->max_force : 1.0;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = type;
        event.pointer.slot = slot;
        event.pointer.kind = s->touches[slot].kind;
        event.pointer.x = x;
        event.pointer.y = y;
        event.pointer.pressure = type == BMF_EVENT_POINTER_UP ? 0.0f : pressure < 0.0 ? 0.0f : pressure > 1.0 ? 1.0f : (f32)pressure;
        ios_push(s, &event);
        if (type == BMF_EVENT_POINTER_UP) s->touches[slot].active = 0;
    }
}

// Whether an AVAudioSessionRouteChangeReason reopens the audio stream: a new output device (1:
// headphones plugged, Bluetooth connected) or the old one gone (2), the iOS twin of the macOS
// default-device change. Category changes (3, our own setCategory at each open among them),
// overrides and wakes do not, so the session's own changes never loop. O(1).
b32 bmf_ios_route_change_reopens(i64 reason) { return reason == 1 || reason == 2; }

// bmf_vibrate's duration as a UIImpactFeedbackStyle: light (0) up to 15 ms, medium (1) up to
// 40 ms, heavy (2) above (a tap's strength stands in for its length). O(1).
i32 bmf_ios_vibrate_style(i32 ms) { return ms <= 15 ? 0 : ms <= 40 ? 1 : 2; }

// The run's arguments with relative paths resolved: the value after --replay and --save, when it
// does not start with '/', is joined to `bundle_dir` (--replay: the replays inside the app) or
// `data_dir` (--save: Documents), both ending in '/'. Writes at most `capacity` pointers into
// `out` (pointing into `values` or into `text`, `text_capacity` bytes for the joined paths) and
// returns how many; a joined path that does not fit is passed as it was. O(total length).
i32 bmf_ios_resolve_args(i32 count, const char* const* values, const char* bundle_dir, const char* data_dir, const char** out, i32 capacity, char* text, i32 text_capacity) {
    i32 n = 0, used = 0;
    for (i32 i = 0; i < count && n < capacity; i++) {
        const char* value = values[i];
        b32 replay = i > 0 && bmf_cstr_eq(values[i - 1], "--replay");
        b32 save = i > 0 && bmf_cstr_eq(values[i - 1], "--save");
        if ((replay || save) && value[0] != '/' && value[0] != 0) {
            const char* dir = replay ? bundle_dir : data_dir;
            i32 dir_length = bmf_cstr_len(dir), value_length = bmf_cstr_len(value);
            if (used + dir_length + value_length + 1 <= text_capacity) {
                bmf_memcpy(text + used, dir, dir_length);
                bmf_memcpy(text + used + dir_length, value, value_length + 1);
                value = text + used;
                used += dir_length + value_length + 1;
            }
        }
        out[n++] = value;
    }
    return n;
}

// ---------------------------------------------------------------- hardware keyboards (task 3-45a)
// UIKit hands the first responder (our BmfViewController) pressesBegan:/pressesEnded:/
// pressesCancelled: with a set of UIPress objects; a keyboard press has a UIKey (iOS 13.4) with
// keyCode, a UIKeyboardHIDUsage: the USB HID keyboard page's usage of the key's place, so keys are
// positional (D-24) as on every platform (macOS reads its kVK_ codes, macos_input.c). Modifier keys
// are presses of their own (usages 0xE0..0xE7, left and right apart). UIKit sends no repeats. A
// cancelled press is a release. Keys are taken only while the app is active (FOCUS_GAINED sent);
// every held key is released before FOCUS_LOST and at terminate (win32's rule). Text: a began
// press's characters (UTF-8), one TEXT event per code point bmf_apple_text_kept keeps, only for keys
// that type (not Escape, Enter, Tab, Backspace, the function, navigation, lock or modifier keys:
// UIKit names some of those with words, not characters) and none while Command or Control is held
// (UIKeyModifierFlags has NSEventModifierFlags' bit values: Control 1 << 18, Command 1 << 20).

typedef enum bmf_ios_press_phase { BMF_IOS_PRESS_BEGAN = 0, BMF_IOS_PRESS_ENDED, BMF_IOS_PRESS_CANCELLED } bmf_ios_press_phase;

// One UIPress as ios_main.c read it: its UIKey's keyCode (-1: no key, e.g. a remote's button),
// modifierFlags and characters (UTF-8, NUL-terminated, or 0).
typedef struct bmf_ios_press {
    i64 usage;
    u64 flags;
    const char* characters;
} bmf_ios_press;

// UIKeyboardHIDUsage (the USB HID keyboard page) to bmf keys; 0 for usages without one.
static const u8 BMF_IOS_HID_KEYS[232] = {
    [0x04] = BMF_KEY_A, [0x05] = BMF_KEY_B, [0x06] = BMF_KEY_C, [0x07] = BMF_KEY_D, [0x08] = BMF_KEY_E, [0x09] = BMF_KEY_F,
    [0x0A] = BMF_KEY_G, [0x0B] = BMF_KEY_H, [0x0C] = BMF_KEY_I, [0x0D] = BMF_KEY_J, [0x0E] = BMF_KEY_K, [0x0F] = BMF_KEY_L,
    [0x10] = BMF_KEY_M, [0x11] = BMF_KEY_N, [0x12] = BMF_KEY_O, [0x13] = BMF_KEY_P, [0x14] = BMF_KEY_Q, [0x15] = BMF_KEY_R,
    [0x16] = BMF_KEY_S, [0x17] = BMF_KEY_T, [0x18] = BMF_KEY_U, [0x19] = BMF_KEY_V, [0x1A] = BMF_KEY_W, [0x1B] = BMF_KEY_X,
    [0x1C] = BMF_KEY_Y, [0x1D] = BMF_KEY_Z,
    [0x1E] = BMF_KEY_1, [0x1F] = BMF_KEY_2, [0x20] = BMF_KEY_3, [0x21] = BMF_KEY_4, [0x22] = BMF_KEY_5, [0x23] = BMF_KEY_6,
    [0x24] = BMF_KEY_7, [0x25] = BMF_KEY_8, [0x26] = BMF_KEY_9, [0x27] = BMF_KEY_0,
    [0x28] = BMF_KEY_ENTER, [0x29] = BMF_KEY_ESCAPE, [0x2A] = BMF_KEY_BACKSPACE, [0x2B] = BMF_KEY_TAB, [0x2C] = BMF_KEY_SPACE,
    [0x2D] = BMF_KEY_MINUS, [0x2E] = BMF_KEY_EQUAL, [0x2F] = BMF_KEY_LEFT_BRACKET, [0x30] = BMF_KEY_RIGHT_BRACKET, [0x31] = BMF_KEY_BACKSLASH,
    [0x32] = BMF_KEY_BACKSLASH,   // Non-US # (ISO, left of Enter): the web's "Backslash" too
    [0x33] = BMF_KEY_SEMICOLON, [0x34] = BMF_KEY_APOSTROPHE, [0x35] = BMF_KEY_GRAVE, [0x36] = BMF_KEY_COMMA, [0x37] = BMF_KEY_PERIOD,
    [0x38] = BMF_KEY_SLASH, [0x39] = BMF_KEY_CAPS_LOCK,
    [0x3A] = BMF_KEY_F1, [0x3B] = BMF_KEY_F2, [0x3C] = BMF_KEY_F3, [0x3D] = BMF_KEY_F4, [0x3E] = BMF_KEY_F5, [0x3F] = BMF_KEY_F6,
    [0x40] = BMF_KEY_F7, [0x41] = BMF_KEY_F8, [0x42] = BMF_KEY_F9, [0x43] = BMF_KEY_F10, [0x44] = BMF_KEY_F11, [0x45] = BMF_KEY_F12,
    [0x46] = BMF_KEY_PRINT_SCREEN, [0x47] = BMF_KEY_SCROLL_LOCK, [0x48] = BMF_KEY_PAUSE, [0x49] = BMF_KEY_INSERT, [0x4A] = BMF_KEY_HOME,
    [0x4B] = BMF_KEY_PAGE_UP, [0x4C] = BMF_KEY_DELETE, [0x4D] = BMF_KEY_END, [0x4E] = BMF_KEY_PAGE_DOWN,
    [0x4F] = BMF_KEY_RIGHT, [0x50] = BMF_KEY_LEFT, [0x51] = BMF_KEY_DOWN, [0x52] = BMF_KEY_UP,
    [0x53] = BMF_KEY_NUM_LOCK, [0x54] = BMF_KEY_KP_DIVIDE, [0x55] = BMF_KEY_KP_MULTIPLY, [0x56] = BMF_KEY_KP_SUBTRACT, [0x57] = BMF_KEY_KP_ADD,
    [0x58] = BMF_KEY_KP_ENTER, [0x59] = BMF_KEY_KP_1, [0x5A] = BMF_KEY_KP_2, [0x5B] = BMF_KEY_KP_3, [0x5C] = BMF_KEY_KP_4, [0x5D] = BMF_KEY_KP_5,
    [0x5E] = BMF_KEY_KP_6, [0x5F] = BMF_KEY_KP_7, [0x60] = BMF_KEY_KP_8, [0x61] = BMF_KEY_KP_9, [0x62] = BMF_KEY_KP_0, [0x63] = BMF_KEY_KP_DECIMAL,
    [0x64] = BMF_KEY_INTL_BACKSLASH,   // Non-US \ (ISO, right of left Shift)
    [0x65] = BMF_KEY_MENU,             // Application
    [0x68] = BMF_KEY_F13, [0x69] = BMF_KEY_F14, [0x6A] = BMF_KEY_F15, [0x6B] = BMF_KEY_F16, [0x6C] = BMF_KEY_F17, [0x6D] = BMF_KEY_F18,
    [0x6E] = BMF_KEY_F19, [0x6F] = BMF_KEY_F20, [0x70] = BMF_KEY_F21, [0x71] = BMF_KEY_F22, [0x72] = BMF_KEY_F23, [0x73] = BMF_KEY_F24,
    [0xE0] = BMF_KEY_LEFT_CTRL, [0xE1] = BMF_KEY_LEFT_SHIFT, [0xE2] = BMF_KEY_LEFT_ALT, [0xE3] = BMF_KEY_LEFT_SUPER,
    [0xE4] = BMF_KEY_RIGHT_CTRL, [0xE5] = BMF_KEY_RIGHT_SHIFT, [0xE6] = BMF_KEY_RIGHT_ALT, [0xE7] = BMF_KEY_RIGHT_SUPER,
};

bmf_key bmf_ios_key_from_hid(i64 usage) {
    return usage >= 0 && usage < (i64)sizeof BMF_IOS_HID_KEYS ? (bmf_key)BMF_IOS_HID_KEYS[usage] : BMF_KEY_NONE;
}

// Whether a key's characters are text (see the section comment). O(1).
static b32 ios_key_types(bmf_key key) {
    if (key >= BMF_KEY_F1 && key <= BMF_KEY_F24) return 0;
    switch (key) {
    case BMF_KEY_NONE: case BMF_KEY_ESCAPE: case BMF_KEY_ENTER: case BMF_KEY_TAB: case BMF_KEY_BACKSPACE: case BMF_KEY_CAPS_LOCK:
    case BMF_KEY_SCROLL_LOCK: case BMF_KEY_NUM_LOCK: case BMF_KEY_PRINT_SCREEN: case BMF_KEY_PAUSE: case BMF_KEY_INSERT: case BMF_KEY_DELETE:
    case BMF_KEY_HOME: case BMF_KEY_END: case BMF_KEY_PAGE_UP: case BMF_KEY_PAGE_DOWN: case BMF_KEY_LEFT: case BMF_KEY_RIGHT: case BMF_KEY_UP:
    case BMF_KEY_DOWN: case BMF_KEY_KP_ENTER: case BMF_KEY_LEFT_SHIFT: case BMF_KEY_RIGHT_SHIFT: case BMF_KEY_LEFT_CTRL: case BMF_KEY_RIGHT_CTRL:
    case BMF_KEY_LEFT_ALT: case BMF_KEY_RIGHT_ALT: case BMF_KEY_LEFT_SUPER: case BMF_KEY_RIGHT_SUPER: case BMF_KEY_MENU:
        return 0;
    default: return 1;
    }
}

static b32 ios_key_is_down(const bmf_ios_state* s, bmf_key key) { return (s->keys_down[key >> 6] >> (key & 63)) & 1; }

static void ios_key_set(bmf_ios_state* s, bmf_key key, b32 down) {
    u64 bit = 1ull << (key & 63);
    if (down) s->keys_down[key >> 6] |= bit;
    else s->keys_down[key >> 6] &= ~bit;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = down ? BMF_EVENT_KEY_DOWN : BMF_EVENT_KEY_UP;
    event.key.key = key;
    ios_push(s, &event);
}

// KEY_UP for every held key. O(keys).
static void ios_keys_release_all(bmf_ios_state* s) {
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) if (ios_key_is_down(s, (bmf_key)k)) ios_key_set(s, (bmf_key)k, 0);
}

// One press phase with the presses UIKit listed (`count` of them): KEY_DOWN (and TEXT) or KEY_UP
// by HID usage. O(count * text length).
void bmf_ios_presses(bmf_ios_state* s, bmf_ios_press_phase phase, const bmf_ios_press* presses, i32 count) {
    for (i32 i = 0; i < count; i++) {
        const bmf_ios_press* p = &presses[i];
        bmf_key key = bmf_ios_key_from_hid(p->usage);
        if (key == BMF_KEY_NONE) continue;
        if (phase != BMF_IOS_PRESS_BEGAN) {
            if (ios_key_is_down(s, key)) ios_key_set(s, key, 0);   // an up without its down (pressed before the app was active): nothing
            continue;
        }
        if (!s->focus_reported || ios_key_is_down(s, key)) continue;   // none while inactive; a second begin of a held key
        ios_key_set(s, key, 1);
        if (!p->characters || !ios_key_types(key) || (p->flags & (BMF_MACOS_FLAG_COMMAND | BMF_MACOS_FLAG_CONTROL))) continue;
        bmf_str text = bmf_str_from_cstr(p->characters);
        for (i32 at = 0; at < text.len;) {
            u32 code = 0;
            i32 used = bmf_utf8_decode(text, at, &code);
            if (used <= 0) break;
            at += used;
            if (!bmf_apple_text_kept(code)) continue;
            bmf_event event;
            bmf_memset(&event, 0, sizeof event);
            event.type = BMF_EVENT_TEXT;
            event.text.codepoint = code;
            ios_push(s, &event);
        }
    }
}
