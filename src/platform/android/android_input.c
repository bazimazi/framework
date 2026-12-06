// android_input.c: the pure part of the Android platform layer (task 3-32): what the activity's
// callbacks and input events mean as bmf events. No system calls and no Android types: the
// functions take the values the platform layer (android_main.c) read from Android (window sizes,
// recorded AInputEvent fields) and append bmf events to the state's own list, which the platform
// layer then moves into the event queue. So the rules run, and are unit-tested from recorded
// sequences, in every test runner (win64, linux64; tests/test_android.c), not only on a phone.
//
// Lifecycle (3-32a). The activity's callbacks become commands (bmf_android_command) that the
// engine thread applies in order. The engine runs (ticks and renders) only while the activity is
// started and resumed and has a window with a size: `running` below. Each change of it is one
// event: SUSPENDED when it stops (pause, stop, the window destroyed, destroy), RESUMED when it
// runs again; the engine starts as told by the first event (bmf_android_state_init queues
// SUSPENDED: nothing runs before the activity is resumed with a window). A window of a new size
// (or a new density) is RESIZED first, so the view is right before the first frame. Focus changes
// are FOCUS_GAINED and FOCUS_LOST (after releasing everything held, as win32); focus does not
// stop the engine (a notification shade over the game is no pause). onDestroy is one
// CLOSE_REQUESTED (the engine quits; the activity is going away). Low memory is counted (the
// platform layer logs it); the input queue commands carry no event.
//
// Input (3-32b). Recorded AInputEvent fields (bmf_android_motion, bmf_android_key) become events:
// touch and pen contacts in 10 slots by Android's pointer id (never its index, which shifts when an
// earlier finger lifts), at the window pixels Android gives (no scaling); hardware keys from
// AKEYCODE to the positional bmf_key (back is BMF_KEY_ESCAPE; unmapped keys stay the system's);
// gamepads per input device in 4 slots (buttons from key events, sticks, triggers and the hat from
// joystick motion, XInput's dead zones like win32 and the web). Each function returns whether the
// event was handled (the platform layer tells Android so).
//
// Arguments (3-35): the intent extra "bmf_args" split into the run's arguments (bmf_android_split_args).

typedef enum bmf_android_command_type {
    BMF_ANDROID_CMD_NONE = 0,
    BMF_ANDROID_CMD_START,                  // onStart
    BMF_ANDROID_CMD_RESUME,                 // onResume
    BMF_ANDROID_CMD_PAUSE,                  // onPause
    BMF_ANDROID_CMD_STOP,                   // onStop
    BMF_ANDROID_CMD_DESTROY,                // onDestroy
    BMF_ANDROID_CMD_WINDOW_CREATED,         // onNativeWindowCreated: width, height, handle (ANativeWindow*)
    BMF_ANDROID_CMD_WINDOW_RESIZED,         // onNativeWindowResized, onNativeWindowRedrawNeeded, onContentRectChanged: width, height
    BMF_ANDROID_CMD_WINDOW_DESTROYED,       // onNativeWindowDestroyed
    BMF_ANDROID_CMD_FOCUS_GAINED,           // onWindowFocusChanged(1)
    BMF_ANDROID_CMD_FOCUS_LOST,             // onWindowFocusChanged(0)
    BMF_ANDROID_CMD_CONFIG_CHANGED,         // onConfigurationChanged: density
    BMF_ANDROID_CMD_LOW_MEMORY,             // onLowMemory
    BMF_ANDROID_CMD_INPUT_QUEUE_CREATED,    // onInputQueueCreated: handle (AInputQueue*)
    BMF_ANDROID_CMD_INPUT_QUEUE_DESTROYED,  // onInputQueueDestroyed: handle
    BMF_ANDROID_CMD_COUNT
} bmf_android_command_type;

typedef struct bmf_android_command {
    bmf_android_command_type type;
    i32 width, height;   // window pixels (WINDOW_CREATED, WINDOW_RESIZED; read on the UI thread)
    i32 density;         // CONFIG_CHANGED: AConfiguration density in dpi (160 = scale 1); 0 = unknown, unchanged
    void* handle;        // the ANativeWindow* or AInputQueue*: the platform layer's, ignored here
} bmf_android_command;

// ---------------------------------------------------------------- input events (task 3-32b)
// Recorded input events: the fields the platform layer reads with AInputEvent_*, AKeyEvent_* and
// AMotionEvent_* (values as Android's public constants; android.view.KeyEvent, MotionEvent and
// InputDevice name them, checked against android.jar by hand: docs/decisions.md 2026-12-06).
enum {
    BMF_ANDROID_SOURCE_CLASS_POINTER = 0x2,      // AINPUT_SOURCE_CLASS_POINTER: touchscreen, mouse, stylus
    BMF_ANDROID_SOURCE_CLASS_JOYSTICK = 0x10,    // AINPUT_SOURCE_CLASS_JOYSTICK: sticks and triggers
    BMF_ANDROID_SOURCE_GAMEPAD = 0x401,          // AINPUT_SOURCE_GAMEPAD: buttons
    BMF_ANDROID_SOURCE_JOYSTICK = 0x1000010,     // AINPUT_SOURCE_JOYSTICK
    BMF_ANDROID_SOURCE_DPAD = 0x201,
    BMF_ANDROID_SOURCE_KEYBOARD = 0x101,
    BMF_ANDROID_SOURCE_TOUCHSCREEN = 0x1002,
    BMF_ANDROID_ACTION_MASK = 0xff, BMF_ANDROID_ACTION_INDEX_SHIFT = 8,
    BMF_ANDROID_ACTION_DOWN = 0, BMF_ANDROID_ACTION_UP = 1, BMF_ANDROID_ACTION_MOVE = 2, BMF_ANDROID_ACTION_CANCEL = 3,
    BMF_ANDROID_ACTION_POINTER_DOWN = 5, BMF_ANDROID_ACTION_POINTER_UP = 6,
    BMF_ANDROID_TOOL_STYLUS = 2, BMF_ANDROID_TOOL_ERASER = 4,
    BMF_ANDROID_KEY_ACTION_DOWN = 0, BMF_ANDROID_KEY_ACTION_UP = 1,
    BMF_ANDROID_MOTION_POINTERS = 16,            // pointers read per motion event (more are ignored)
};

// The joystick axes the platform layer reads (AMotionEvent_getAxisValue of pointer 0), in this order.
typedef enum bmf_android_axis {
    BMF_ANDROID_AXIS_X = 0, BMF_ANDROID_AXIS_Y, BMF_ANDROID_AXIS_Z, BMF_ANDROID_AXIS_RZ,
    BMF_ANDROID_AXIS_HAT_X, BMF_ANDROID_AXIS_HAT_Y, BMF_ANDROID_AXIS_LTRIGGER, BMF_ANDROID_AXIS_RTRIGGER,
    BMF_ANDROID_AXIS_BRAKE, BMF_ANDROID_AXIS_GAS,
    BMF_ANDROID_AXIS_COUNT
} bmf_android_axis;
// Android's axis numbers for them (AMOTION_EVENT_AXIS_*): X 0, Y 1, Z 11, RZ 14, HAT_X 15, HAT_Y 16,
// LTRIGGER 17, RTRIGGER 18, BRAKE 23, GAS 22.
static const i32 BMF_ANDROID_AXIS_IDS[BMF_ANDROID_AXIS_COUNT] = { 0, 1, 11, 14, 15, 16, 17, 18, 23, 22 };

typedef struct bmf_android_motion {
    i32 source;                                   // AInputEvent_getSource
    i32 device_id;                                // AInputEvent_getDeviceId
    i32 action;                                   // AMotionEvent_getAction: the action | pointer index << 8
    i32 pointer_count;                            // AMotionEvent_getPointerCount (at most BMF_ANDROID_MOTION_POINTERS used)
    i32 pointer_id[BMF_ANDROID_MOTION_POINTERS];  // AMotionEvent_getPointerId per index
    i32 tool_type[BMF_ANDROID_MOTION_POINTERS];   // AMotionEvent_getToolType
    f32 x[BMF_ANDROID_MOTION_POINTERS];           // AMotionEvent_getX/Y: window pixels
    f32 y[BMF_ANDROID_MOTION_POINTERS];
    f32 pressure[BMF_ANDROID_MOTION_POINTERS];    // AMotionEvent_getPressure (0..1, may exceed 1)
    f32 axis[BMF_ANDROID_AXIS_COUNT];             // joystick events: the axes above (pointer 0)
} bmf_android_motion;

typedef struct bmf_android_key {
    i32 source, device_id;
    i32 action;          // AKeyEvent_getAction: 0 down, 1 up (2 multiple: ignored)
    i32 key_code;        // AKeyEvent_getKeyCode (AKEYCODE_*)
    i32 repeat_count;    // AKeyEvent_getRepeatCount: > 0 for auto-repeat
} bmf_android_key;

// AKEYCODE to bmf_key (positional, named after the US layout; Android's key layout files map a
// keyboard's scan codes to these codes, so a QWERTZ keyboard's Z key arrives as AKEYCODE_Y like
// its position, unless the user chose a remapping keyboard layout). Back (4) is BMF_KEY_ESCAPE
// (the plan: games decide what back does). Codes absent here (volume, media, power, camera, ...)
// are not handled, so the system acts on them.
static const u8 BMF_ANDROID_KEYCODE_TO_KEY[340] = {
    [4] = BMF_KEY_ESCAPE,   // AKEYCODE_BACK
    [7] = BMF_KEY_0, [8] = BMF_KEY_1, [9] = BMF_KEY_2, [10] = BMF_KEY_3, [11] = BMF_KEY_4,
    [12] = BMF_KEY_5, [13] = BMF_KEY_6, [14] = BMF_KEY_7, [15] = BMF_KEY_8, [16] = BMF_KEY_9,
    [19] = BMF_KEY_UP, [20] = BMF_KEY_DOWN, [21] = BMF_KEY_LEFT, [22] = BMF_KEY_RIGHT, [23] = BMF_KEY_ENTER,   // DPAD_CENTER
    [29] = BMF_KEY_A, [30] = BMF_KEY_B, [31] = BMF_KEY_C, [32] = BMF_KEY_D, [33] = BMF_KEY_E, [34] = BMF_KEY_F,
    [35] = BMF_KEY_G, [36] = BMF_KEY_H, [37] = BMF_KEY_I, [38] = BMF_KEY_J, [39] = BMF_KEY_K, [40] = BMF_KEY_L,
    [41] = BMF_KEY_M, [42] = BMF_KEY_N, [43] = BMF_KEY_O, [44] = BMF_KEY_P, [45] = BMF_KEY_Q, [46] = BMF_KEY_R,
    [47] = BMF_KEY_S, [48] = BMF_KEY_T, [49] = BMF_KEY_U, [50] = BMF_KEY_V, [51] = BMF_KEY_W, [52] = BMF_KEY_X,
    [53] = BMF_KEY_Y, [54] = BMF_KEY_Z,
    [55] = BMF_KEY_COMMA, [56] = BMF_KEY_PERIOD, [57] = BMF_KEY_LEFT_ALT, [58] = BMF_KEY_RIGHT_ALT,
    [59] = BMF_KEY_LEFT_SHIFT, [60] = BMF_KEY_RIGHT_SHIFT, [61] = BMF_KEY_TAB, [62] = BMF_KEY_SPACE,
    [66] = BMF_KEY_ENTER, [67] = BMF_KEY_BACKSPACE,   // DEL is backspace
    [68] = BMF_KEY_GRAVE, [69] = BMF_KEY_MINUS, [70] = BMF_KEY_EQUAL, [71] = BMF_KEY_LEFT_BRACKET,
    [72] = BMF_KEY_RIGHT_BRACKET, [73] = BMF_KEY_BACKSLASH, [74] = BMF_KEY_SEMICOLON, [75] = BMF_KEY_APOSTROPHE,
    [76] = BMF_KEY_SLASH, [82] = BMF_KEY_MENU, [92] = BMF_KEY_PAGE_UP, [93] = BMF_KEY_PAGE_DOWN,
    [111] = BMF_KEY_ESCAPE, [112] = BMF_KEY_DELETE,   // FORWARD_DEL
    [113] = BMF_KEY_LEFT_CTRL, [114] = BMF_KEY_RIGHT_CTRL, [115] = BMF_KEY_CAPS_LOCK, [116] = BMF_KEY_SCROLL_LOCK,
    [117] = BMF_KEY_LEFT_SUPER, [118] = BMF_KEY_RIGHT_SUPER, [120] = BMF_KEY_PRINT_SCREEN, [121] = BMF_KEY_PAUSE,   // META, SYSRQ, BREAK
    [122] = BMF_KEY_HOME, [123] = BMF_KEY_END, [124] = BMF_KEY_INSERT,   // MOVE_HOME, MOVE_END
    [131] = BMF_KEY_F1, [132] = BMF_KEY_F2, [133] = BMF_KEY_F3, [134] = BMF_KEY_F4, [135] = BMF_KEY_F5, [136] = BMF_KEY_F6,
    [137] = BMF_KEY_F7, [138] = BMF_KEY_F8, [139] = BMF_KEY_F9, [140] = BMF_KEY_F10, [141] = BMF_KEY_F11, [142] = BMF_KEY_F12,
    [143] = BMF_KEY_NUM_LOCK,
    [326] = BMF_KEY_F13, [327] = BMF_KEY_F14, [328] = BMF_KEY_F15, [329] = BMF_KEY_F16, [330] = BMF_KEY_F17, [331] = BMF_KEY_F18,
    [332] = BMF_KEY_F19, [333] = BMF_KEY_F20, [334] = BMF_KEY_F21, [335] = BMF_KEY_F22, [336] = BMF_KEY_F23, [337] = BMF_KEY_F24,
    [144] = BMF_KEY_KP_0, [145] = BMF_KEY_KP_1, [146] = BMF_KEY_KP_2, [147] = BMF_KEY_KP_3, [148] = BMF_KEY_KP_4,
    [149] = BMF_KEY_KP_5, [150] = BMF_KEY_KP_6, [151] = BMF_KEY_KP_7, [152] = BMF_KEY_KP_8, [153] = BMF_KEY_KP_9,
    [154] = BMF_KEY_KP_DIVIDE, [155] = BMF_KEY_KP_MULTIPLY, [156] = BMF_KEY_KP_SUBTRACT, [157] = BMF_KEY_KP_ADD,
    [158] = BMF_KEY_KP_DECIMAL, [160] = BMF_KEY_KP_ENTER,
};

enum { BMF_ANDROID_EVENT_MAX = 128 };   // events one batch of commands or input may produce before they are moved out

typedef struct bmf_android_state {
    // Lifecycle (3-32a).
    b32 started, resumed, has_window, destroyed;
    i32 width, height;          // the window's size in pixels (0 before the first window)
    f32 dpi_scale;              // density / 160 (1 until a density is known)
    b32 running_reported;       // RESUMED (1) or SUSPENDED (0) was the last running event
    b32 focus_reported;         // FOCUS_GAINED sent, FOCUS_LOST not yet
    b32 close_reported;         // CLOSE_REQUESTED sent
    i32 low_memory_count;
    // Input (3-32b).
    u64 keys_down[2];           // bit per bmf_key held (KEY_UP only for these)
    struct { b32 active; i32 id; bmf_pointer_kind kind; f32 x, y; } touches[BMF_POINTER_MAX];   // by Android pointer id; x, y: last position
    struct {
        i32 device_id;
        bmf_gamepad pad;                   // what bmf_platform_gamepad_get returns
        u32 key_buttons, hat_buttons;      // from key events, from the hat axes
        b32 digital_left, digital_right;   // BUTTON_L2, BUTTON_R2 held
        f32 axis[BMF_ANDROID_AXIS_COUNT];  // the last joystick event
    } pads[BMF_GAMEPAD_MAX];
    // Events produced since the platform layer last took them.
    bmf_event events[BMF_ANDROID_EVENT_MAX];
    i32 event_count;
    i32 events_dropped;         // more than BMF_ANDROID_EVENT_MAX at once (the newest are dropped)
} bmf_android_state;

static void android_push(bmf_android_state* s, const bmf_event* event) {
    if (s->event_count >= BMF_ANDROID_EVENT_MAX) { s->events_dropped++; return; }
    s->events[s->event_count++] = *event;
}

static void android_push_simple(bmf_android_state* s, bmf_event_type type) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    android_push(s, &event);
}

// Resets the state for a new engine run and queues the first SUSPENDED (the engine starts as
// running; nothing runs before the activity is resumed with a window). O(1).
void bmf_android_state_init(bmf_android_state* s) {
    bmf_memset(s, 0, sizeof *s);
    s->dpi_scale = 1.0f;
    android_push_simple(s, BMF_EVENT_SUSPENDED);
}

// Whether the engine may tick and render now: started, resumed, a window with a size, not
// destroyed. O(1).
b32 bmf_android_running(const bmf_android_state* s) {
    return s->started && s->resumed && s->has_window && s->width > 0 && s->height > 0 && !s->destroyed;
}

// Releases everything held (keys, touches, pads; task 3-32b) before FOCUS_LOST or a destroy.
static void android_release_all(bmf_android_state* s);

// A new window size or density: RESIZED when either changed and a window exists.
static void android_resize(bmf_android_state* s, i32 width, i32 height, f32 dpi_scale) {
    if (width == s->width && height == s->height && dpi_scale == s->dpi_scale) return;
    s->width = width;
    s->height = height;
    s->dpi_scale = dpi_scale;
    if (!s->has_window) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_RESIZED;
    event.size.width = width;
    event.size.height = height;
    event.size.dpi_scale = dpi_scale;
    android_push(s, &event);
}

// Applies one command (see the file comment) and appends its events. O(1) (O(held input) for a
// focus loss or destroy).
void bmf_android_lifecycle(bmf_android_state* s, const bmf_android_command* c) {
    switch (c->type) {
    case BMF_ANDROID_CMD_START: s->started = 1; break;
    case BMF_ANDROID_CMD_RESUME: s->resumed = 1; break;
    case BMF_ANDROID_CMD_PAUSE: s->resumed = 0; break;
    case BMF_ANDROID_CMD_STOP: s->started = 0; s->resumed = 0; break;
    case BMF_ANDROID_CMD_WINDOW_CREATED:
        s->has_window = 1;
        s->width = s->height = 0;   // a new window always reports its size
        android_resize(s, c->width, c->height, s->dpi_scale);
        break;
    case BMF_ANDROID_CMD_WINDOW_RESIZED:
        if (s->has_window) android_resize(s, c->width, c->height, s->dpi_scale);
        break;
    case BMF_ANDROID_CMD_WINDOW_DESTROYED: s->has_window = 0; break;
    case BMF_ANDROID_CMD_FOCUS_GAINED:
        if (!s->focus_reported && !s->destroyed) { s->focus_reported = 1; android_push_simple(s, BMF_EVENT_FOCUS_GAINED); }
        break;
    case BMF_ANDROID_CMD_FOCUS_LOST:
        if (s->focus_reported) { android_release_all(s); s->focus_reported = 0; android_push_simple(s, BMF_EVENT_FOCUS_LOST); }
        break;
    case BMF_ANDROID_CMD_CONFIG_CHANGED:
        if (c->density > 0) android_resize(s, s->width, s->height, (f32)c->density / 160.0f);
        break;
    case BMF_ANDROID_CMD_LOW_MEMORY: s->low_memory_count++; break;
    case BMF_ANDROID_CMD_DESTROY:
        if (s->focus_reported) { android_release_all(s); s->focus_reported = 0; android_push_simple(s, BMF_EVENT_FOCUS_LOST); }
        s->destroyed = 1;
        break;
    case BMF_ANDROID_CMD_INPUT_QUEUE_CREATED: case BMF_ANDROID_CMD_INPUT_QUEUE_DESTROYED:
    case BMF_ANDROID_CMD_NONE: case BMF_ANDROID_CMD_COUNT: break;
    }
    b32 running = bmf_android_running(s);
    if (running != s->running_reported) {
        s->running_reported = running;
        android_push_simple(s, running ? BMF_EVENT_RESUMED : BMF_EVENT_SUSPENDED);
    }
    if (s->destroyed && !s->close_reported) {
        s->close_reported = 1;
        android_push_simple(s, BMF_EVENT_CLOSE_REQUESTED);
    }
}

// The command's name for logs and test messages ("pause", "window_created", ...). O(1).
const char* bmf_android_command_name(bmf_android_command_type type) {
    static const char* const names[BMF_ANDROID_CMD_COUNT] = {
        "none", "start", "resume", "pause", "stop", "destroy", "window_created", "window_resized", "window_destroyed",
        "focus_gained", "focus_lost", "config_changed", "low_memory", "input_queue_created", "input_queue_destroyed",
    };
    return type >= 0 && type < BMF_ANDROID_CMD_COUNT ? names[type] : "?";
}


// Maps an AKEYCODE to a bmf_key (BMF_KEY_NONE for codes without one). Exposed for tests. O(1).
bmf_key bmf_android_key_from_keycode(i32 key_code) {
    if (key_code < 0 || key_code >= (i32)sizeof BMF_ANDROID_KEYCODE_TO_KEY) return BMF_KEY_NONE;
    return (bmf_key)BMF_ANDROID_KEYCODE_TO_KEY[key_code];
}

// A gamepad button for a key code from a gamepad or joystick source (its D-pad keys too), else 0.
// BUTTON_L2 and BUTTON_R2 (digital triggers) are full triggers instead (bmf_android_key_event).
static u32 android_pad_button(i32 key_code) {
    switch (key_code) {
    case 96: return BMF_GAMEPAD_A;                case 97: return BMF_GAMEPAD_B;                 // BUTTON_A, BUTTON_B
    case 99: return BMF_GAMEPAD_X;                case 100: return BMF_GAMEPAD_Y;                // BUTTON_X, BUTTON_Y
    case 102: return BMF_GAMEPAD_LEFT_SHOULDER;   case 103: return BMF_GAMEPAD_RIGHT_SHOULDER;   // BUTTON_L1, BUTTON_R1
    case 106: return BMF_GAMEPAD_LEFT_STICK;      case 107: return BMF_GAMEPAD_RIGHT_STICK;      // BUTTON_THUMBL, BUTTON_THUMBR
    case 108: return BMF_GAMEPAD_START;           case 109: return BMF_GAMEPAD_BACK;             // BUTTON_START, BUTTON_SELECT
    case 19: return BMF_GAMEPAD_DPAD_UP;          case 20: return BMF_GAMEPAD_DPAD_DOWN;         // DPAD_UP, DPAD_DOWN
    case 21: return BMF_GAMEPAD_DPAD_LEFT;        case 22: return BMF_GAMEPAD_DPAD_RIGHT;        // DPAD_LEFT, DPAD_RIGHT
    default: return 0;
    }
}

// The pad slot of an input device: its slot, else the first free one (GAMEPAD_CONNECTED); -1 when
// all BMF_GAMEPAD_MAX are taken. The NDK has no device-removed callback: a pad stays connected
// until the engine run ends (its buttons and axes are released with everything else on focus loss).
static i32 android_pad_slot(bmf_android_state* s, i32 device_id) {
    for (i32 p = 0; p < BMF_GAMEPAD_MAX; p++) if (s->pads[p].pad.connected && s->pads[p].device_id == device_id) return p;
    for (i32 p = 0; p < BMF_GAMEPAD_MAX; p++) {
        if (s->pads[p].pad.connected) continue;
        bmf_memset(&s->pads[p], 0, sizeof s->pads[p]);
        s->pads[p].device_id = device_id;
        s->pads[p].pad.connected = 1;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_GAMEPAD_CONNECTED;
        event.gamepad.index = p;
        android_push(s, &event);
        return p;
    }
    return -1;
}

// Radial dead zone like win32 and the web (XInput's 7849 and 8689 of 32767): inside it 0, outside
// the magnitude rescaled to 0..1 keeping the direction.
static void android_stick(f32 x, f32 y, f32 dead_zone, f32* out_x, f32* out_y) {
    f32 magnitude = bmf_sqrtf(x * x + y * y);
    *out_x = 0.0f;
    *out_y = 0.0f;
    if (magnitude <= dead_zone) return;
    f32 clamped = magnitude > 1.0f ? 1.0f : magnitude;
    f32 scale = (clamped - dead_zone) / (1.0f - dead_zone) / magnitude;
    *out_x = x * scale;
    *out_y = y * scale;
}

// A trigger past XInput's threshold (30 of 255), rescaled to 0..1.
static f32 android_trigger(f32 value) {
    f32 threshold = 30.0f / 255.0f;
    return value <= threshold ? 0.0f : value >= 1.0f ? 1.0f : (value - threshold) / (1.0f - threshold);
}

// The pad's state from its parts: buttons from keys and the hat, sticks and triggers from the
// last joystick event (+y up: Android's Y axes point down), BUTTON_L2/R2 as full triggers.
static void android_pad_update(bmf_android_state* s, i32 p) {
    bmf_gamepad* pad = &s->pads[p].pad;
    pad->buttons = s->pads[p].key_buttons | s->pads[p].hat_buttons;
    const f32* a = s->pads[p].axis;
    android_stick(a[BMF_ANDROID_AXIS_X], -a[BMF_ANDROID_AXIS_Y], 7849.0f / 32767.0f, &pad->left_x, &pad->left_y);
    android_stick(a[BMF_ANDROID_AXIS_Z], -a[BMF_ANDROID_AXIS_RZ], 8689.0f / 32767.0f, &pad->right_x, &pad->right_y);
    f32 left = a[BMF_ANDROID_AXIS_LTRIGGER] > a[BMF_ANDROID_AXIS_BRAKE] ? a[BMF_ANDROID_AXIS_LTRIGGER] : a[BMF_ANDROID_AXIS_BRAKE];
    f32 right = a[BMF_ANDROID_AXIS_RTRIGGER] > a[BMF_ANDROID_AXIS_GAS] ? a[BMF_ANDROID_AXIS_RTRIGGER] : a[BMF_ANDROID_AXIS_GAS];
    pad->left_trigger = s->pads[p].digital_left ? 1.0f : android_trigger(left);
    pad->right_trigger = s->pads[p].digital_right ? 1.0f : android_trigger(right);
}

// Touch and pen contacts by Android's pointer id (never its index in the event: indices shift
// when an earlier finger lifts): slots 0..9 in order of arrival, more are ignored (win32's rule).
// Positions are window pixels, as Android gives them: the events' client pixels, not scaled.
static void android_touch(bmf_android_state* s, bmf_event_type type, i32 id, f32 x, f32 y, f32 pressure, bmf_pointer_kind kind) {
    i32 slot = -1;
    for (i32 k = 0; k < BMF_POINTER_MAX; k++) if (s->touches[k].active && s->touches[k].id == id) slot = k;
    if (type == BMF_EVENT_POINTER_DOWN) {
        if (slot >= 0) return;   // a second down for a known contact: ignored
        for (i32 k = 0; k < BMF_POINTER_MAX && slot < 0; k++) if (!s->touches[k].active) slot = k;
        if (slot < 0) return;    // more than BMF_POINTER_MAX contacts
        s->touches[slot].active = 1;
        s->touches[slot].id = id;
        s->touches[slot].kind = kind;
    } else if (slot < 0) {
        return;                  // a contact we do not track
    } else if (type == BMF_EVENT_POINTER_MOVE && s->touches[slot].x == x && s->touches[slot].y == y) {
        return;                  // a move event lists every pointer: only the ones that moved
    }
    s->touches[slot].x = x;
    s->touches[slot].y = y;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    event.pointer.slot = slot;
    event.pointer.kind = s->touches[slot].kind;
    event.pointer.x = x;
    event.pointer.y = y;
    event.pointer.pressure = type == BMF_EVENT_POINTER_UP ? 0.0f : pressure < 0.0f ? 0.0f : pressure > 1.0f ? 1.0f : pressure;
    android_push(s, &event);
    if (type == BMF_EVENT_POINTER_UP) s->touches[slot].active = 0;
}

// Ends every contact where it last was (CANCEL, or an UP that left one down).
static void android_touch_end_all(bmf_android_state* s) {
    for (i32 k = 0; k < BMF_POINTER_MAX; k++)
        if (s->touches[k].active) android_touch(s, BMF_EVENT_POINTER_UP, s->touches[k].id, s->touches[k].x, s->touches[k].y, 0.0f, s->touches[k].kind);
}

// One AInputEvent of type motion (see bmf_android_motion). Joystick events update the device's
// pad; pointer events (touchscreen, stylus, mouse) become POINTER_* by pointer id. Returns whether
// it was handled (an unhandled event goes on to the system). O(pointers).
b32 bmf_android_motion_event(bmf_android_state* s, const bmf_android_motion* m) {
    if ((m->source & BMF_ANDROID_SOURCE_CLASS_JOYSTICK) == BMF_ANDROID_SOURCE_CLASS_JOYSTICK) {
        i32 p = android_pad_slot(s, m->device_id);
        if (p < 0) return 0;
        for (i32 a = 0; a < BMF_ANDROID_AXIS_COUNT; a++) s->pads[p].axis[a] = m->axis[a];
        f32 hat_x = m->axis[BMF_ANDROID_AXIS_HAT_X], hat_y = m->axis[BMF_ANDROID_AXIS_HAT_Y];
        s->pads[p].hat_buttons = (hat_x < -0.5f ? (u32)BMF_GAMEPAD_DPAD_LEFT : 0u) | (hat_x > 0.5f ? (u32)BMF_GAMEPAD_DPAD_RIGHT : 0u) |
                                 (hat_y < -0.5f ? (u32)BMF_GAMEPAD_DPAD_UP : 0u) | (hat_y > 0.5f ? (u32)BMF_GAMEPAD_DPAD_DOWN : 0u);
        android_pad_update(s, p);
        return 1;
    }
    if ((m->source & BMF_ANDROID_SOURCE_CLASS_POINTER) != BMF_ANDROID_SOURCE_CLASS_POINTER) return 0;
    i32 action = m->action & BMF_ANDROID_ACTION_MASK;
    i32 index = (m->action >> BMF_ANDROID_ACTION_INDEX_SHIFT) & 0xff;
    i32 count = m->pointer_count < BMF_ANDROID_MOTION_POINTERS ? m->pointer_count : BMF_ANDROID_MOTION_POINTERS;
    switch (action) {
    case BMF_ANDROID_ACTION_DOWN: case BMF_ANDROID_ACTION_POINTER_DOWN:
        if (index < count) {
            b32 pen = m->tool_type[index] == BMF_ANDROID_TOOL_STYLUS || m->tool_type[index] == BMF_ANDROID_TOOL_ERASER;
            android_touch(s, BMF_EVENT_POINTER_DOWN, m->pointer_id[index], m->x[index], m->y[index], m->pressure[index], pen ? BMF_POINTER_PEN : BMF_POINTER_TOUCH);
        }
        return 1;
    case BMF_ANDROID_ACTION_MOVE:
        for (i32 i = 0; i < count; i++) android_touch(s, BMF_EVENT_POINTER_MOVE, m->pointer_id[i], m->x[i], m->y[i], m->pressure[i], BMF_POINTER_TOUCH);
        return 1;
    case BMF_ANDROID_ACTION_POINTER_UP: case BMF_ANDROID_ACTION_UP:
        if (index < count) android_touch(s, BMF_EVENT_POINTER_UP, m->pointer_id[index], m->x[index], m->y[index], 0.0f, BMF_POINTER_TOUCH);
        if (action == BMF_ANDROID_ACTION_UP) android_touch_end_all(s);   // the last contact: none may stay down
        return 1;
    case BMF_ANDROID_ACTION_CANCEL:   // the gesture went to the system: every contact ends where it was
        android_touch_end_all(s);
        return 1;
    default:
        return 0;   // hover, scroll, outside, button press and release: not ours
    }
}

// One AInputEvent of type key (see bmf_android_key). Gamepad buttons (and a gamepad's D-pad) go
// to its pad; mapped keys become KEY_DOWN (repeat when Android repeats it or it is held) and
// KEY_UP (only for a held key, as win32); unmapped keys are not handled, so the system keeps
// volume, media, power and the like. Returns whether it was handled. O(1).
b32 bmf_android_key_event(bmf_android_state* s, const bmf_android_key* k) {
    if (k->action != BMF_ANDROID_KEY_ACTION_DOWN && k->action != BMF_ANDROID_KEY_ACTION_UP) return 0;
    b32 down = k->action == BMF_ANDROID_KEY_ACTION_DOWN;
    b32 pad_source = (k->source & BMF_ANDROID_SOURCE_GAMEPAD) == BMF_ANDROID_SOURCE_GAMEPAD ||
                     (k->source & BMF_ANDROID_SOURCE_JOYSTICK) == BMF_ANDROID_SOURCE_JOYSTICK;
    b32 pad_key = k->key_code >= 96 && k->key_code <= 110;   // KEYCODE_BUTTON_*: pad buttons from any source
    u32 button = pad_source || pad_key ? android_pad_button(k->key_code) : 0;
    b32 digital_trigger = k->key_code == 104 || k->key_code == 105;   // BUTTON_L2, BUTTON_R2
    if (button || digital_trigger) {
        i32 p = android_pad_slot(s, k->device_id);
        if (p < 0) return 1;
        if (button) s->pads[p].key_buttons = down ? s->pads[p].key_buttons | button : s->pads[p].key_buttons & ~button;
        if (k->key_code == 104) s->pads[p].digital_left = down;
        if (k->key_code == 105) s->pads[p].digital_right = down;
        android_pad_update(s, p);
        return 1;
    }
    bmf_key key = bmf_android_key_from_keycode(k->key_code);
    if (key == BMF_KEY_NONE) return 0;
    u64 bit = 1ull << (key & 63);
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.key.key = key;
    if (down) {
        event.type = BMF_EVENT_KEY_DOWN;
        event.key.repeat = k->repeat_count > 0 || (s->keys_down[key >> 6] & bit) != 0;
        s->keys_down[key >> 6] |= bit;
    } else {
        if (!(s->keys_down[key >> 6] & bit)) return 1;
        s->keys_down[key >> 6] &= ~bit;
        event.type = BMF_EVENT_KEY_UP;
    }
    android_push(s, &event);
    return 1;
}

// Releases everything held before FOCUS_LOST or a destroy: KEY_UP for held keys, POINTER_UP (at 0,
// 0, as win32) for every contact, and the pads' buttons, sticks and triggers (still connected).
static void android_release_all(bmf_android_state* s) {
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        u64 bit = 1ull << (k & 63);
        if (!(s->keys_down[k >> 6] & bit)) continue;
        s->keys_down[k >> 6] &= ~bit;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_KEY_UP;
        event.key.key = (bmf_key)k;
        android_push(s, &event);
    }
    for (i32 k = 0; k < BMF_POINTER_MAX; k++) {
        if (!s->touches[k].active) continue;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_POINTER_UP;
        event.pointer.slot = k;
        event.pointer.kind = s->touches[k].kind;
        android_push(s, &event);
        s->touches[k].active = 0;
    }
    for (i32 p = 0; p < BMF_GAMEPAD_MAX; p++) {
        if (!s->pads[p].pad.connected) continue;
        bmf_memset(s->pads[p].axis, 0, sizeof s->pads[p].axis);
        s->pads[p].key_buttons = s->pads[p].hat_buttons = 0;
        s->pads[p].digital_left = s->pads[p].digital_right = 0;
        android_pad_update(s, p);
    }
}

// ---------------------------------------------------------------- arguments (task 3-35)
// The APK's arguments come as one string, the launching intent's extra "bmf_args" (`adb shell am
// start ... --es bmf_args '--control socket --seed 3'`; build android-control writes it). Splits
// `text` in place at spaces and tabs; double or single quotes keep spaces inside an argument and
// are removed ("a b" and 'a b' are one argument a b; no escapes). Writes at most `capacity`
// pointers into `out` (the rest is dropped) and returns how many. O(length).
i32 bmf_android_split_args(char* text, const char** out, i32 capacity) {
    i32 count = 0, read = 0, write = 0;
    for (;;) {
        while (text[read] == ' ' || text[read] == '\t') read++;
        if (!text[read]) break;
        i32 start = write;
        char quote = 0;
        while (text[read] && (quote || (text[read] != ' ' && text[read] != '\t'))) {
            char c = text[read++];
            if (!quote && (c == '"' || c == '\'')) quote = c;
            else if (quote && c == quote) quote = 0;
            else text[write++] = c;
        }
        b32 end = !text[read];
        text[write++] = 0;   // write <= read here: the terminator lands on a byte already read
        if (!end) read++;
        if (count < capacity) out[count++] = text + start;
        if (end) break;
    }
    return count;
}
