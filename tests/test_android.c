// Tests for the pure part of the Android platform layer (src/platform/android/android_input.c,
// task 3-32): the activity's lifecycle callbacks (3-32a) as bmf events, from recorded callback
// sequences, and their input (3-32b) from recorded AInputEvent fields; the AAudio backend's rules
// (src/platform/android/android_audio.c, task 3-34) against a fake stream. No Android here: these
// run in every test runner (win64, linux64, the Android one).

// The bmf event names the expectations use ("suspended resumed").
static const char* android_test_event_name(bmf_event_type type) {
    switch (type) {
    case BMF_EVENT_KEY_DOWN: return "key_down";
    case BMF_EVENT_KEY_UP: return "key_up";
    case BMF_EVENT_TEXT: return "text";
    case BMF_EVENT_POINTER_DOWN: return "pointer_down";
    case BMF_EVENT_POINTER_MOVE: return "pointer_move";
    case BMF_EVENT_POINTER_UP: return "pointer_up";
    case BMF_EVENT_GAMEPAD_CONNECTED: return "gamepad_connected";
    case BMF_EVENT_GAMEPAD_DISCONNECTED: return "gamepad_disconnected";
    case BMF_EVENT_FOCUS_GAINED: return "focus_gained";
    case BMF_EVENT_FOCUS_LOST: return "focus_lost";
    case BMF_EVENT_RESIZED: return "resized";
    case BMF_EVENT_SUSPENDED: return "suspended";
    case BMF_EVENT_RESUMED: return "resumed";
    case BMF_EVENT_CLOSE_REQUESTED: return "close_requested";
    default: return "other";
    }
}

// The state's queued events as names separated by spaces, then the queue emptied (as the
// platform layer does after moving them).
static void android_test_take(bmf_android_state* s, char* out, i32 capacity) {
    i32 n = 0;
    out[0] = 0;
    for (i32 i = 0; i < s->event_count; i++) n += bmf_fmt_buf(out + n, capacity - n, "%s%s", i ? " " : "", android_test_event_name(s->events[i].type));
    s->event_count = 0;
}

// Applies one recorded callback and checks the events it produced and whether the engine runs.
static void android_test_step(bmf_test* t, bmf_android_state* s, bmf_android_command_type type, i32 width, i32 height, i32 density,
                              const char* expected, b32 running, i32 line) {
    bmf_android_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = type;
    c.width = width;
    c.height = height;
    c.density = density;
    bmf_android_lifecycle(s, &c);
    char got[512], message[1024];
    android_test_take(s, got, (i32)sizeof got);
    bmf_fmt_buf(message, (i32)sizeof message, "after %s: events \"%s\" (expected \"%s\"), running %i (expected %i)",
                bmf_android_command_name(type), got, expected, bmf_android_running(s), running);
    bmf_check(t, bmf_cstr_eq(got, expected) && bmf_android_running(s) == running, __FILE__, line, message);
}

// ---------------------------------------------------------------- android.lifecycle
// Recorded NativeActivity sequences (the callback orders Android documents and native_app_glue
// handles): a cold start, home and back, rotation (configChanges: the window is resized, the
// activity stays), the lock screen (paused and stopped with the window kept), a process restart
// after a kill in the background (a fresh state: the same cold start), a window of size 0, a
// density change, and the destroy. The engine ticks exactly while `running` (SUSPENDED/RESUMED).
static void test_android_lifecycle(bmf_test* t) {
    static bmf_android_state s;
    char got[256];
    bmf_android_state_init(&s);
    android_test_take(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "suspended") && !bmf_android_running(&s), __FILE__, __LINE__, "a new engine is suspended until the activity runs");

    // Cold start: onCreate (the engine starts), onStart, onResume, the input queue, the window, focus.
    android_test_step(t, &s, BMF_ANDROID_CMD_START, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_RESUME, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_INPUT_QUEUE_CREATED, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_CREATED, 1080, 2400, 0, "resized resumed", 1, __LINE__);
    bmf_check(t, s.width == 1080 && s.height == 2400 && s.dpi_scale == 1.0f, __FILE__, __LINE__, "the window's size");
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, "focus_gained", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, "", 1, __LINE__);   // repeated: nothing

    // Home: focus lost, paused (the engine stops here), the window destroyed, stopped.
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_LOST, 0, 0, 0, "focus_lost", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_PAUSE, 0, 0, 0, "suspended", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_DESTROYED, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_STOP, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_LOW_MEMORY, 0, 0, 0, "", 0, __LINE__);
    bmf_check_eq_i64(t, s.low_memory_count, 1, __FILE__, __LINE__, "low memory counted");
    // Back to the app: started and resumed without a window does not run; the new window does.
    android_test_step(t, &s, BMF_ANDROID_CMD_START, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_RESUME, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_CREATED, 1080, 2400, 0, "resized resumed", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, "focus_gained", 1, __LINE__);

    // Rotation: the same window, resized; the configuration change with the same density is quiet.
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_RESIZED, 2400, 1080, 0, "resized", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_CONFIG_CHANGED, 0, 0, 160, "", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_RESIZED, 2400, 1080, 0, "", 1, __LINE__);   // redraw-needed with the same size
    // A density change (another display, display size setting): the scale is part of the size.
    android_test_step(t, &s, BMF_ANDROID_CMD_CONFIG_CHANGED, 0, 0, 420, "resized", 1, __LINE__);
    bmf_check(t, s.dpi_scale == 420.0f / 160.0f, __FILE__, __LINE__, "dpi scale = density / 160");

    // Lock screen: paused, focus lost, stopped; the window stays; unlocked: started, resumed (runs).
    android_test_step(t, &s, BMF_ANDROID_CMD_PAUSE, 0, 0, 0, "suspended", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_LOST, 0, 0, 0, "focus_lost", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_STOP, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_START, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_RESUME, 0, 0, 0, "resumed", 1, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, "focus_gained", 1, __LINE__);

    // A window of size 0 (before the first layout) does not run until it has a size.
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_DESTROYED, 0, 0, 0, "suspended", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_CREATED, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_RESIZED, 1080, 2400, 0, "resized resumed", 1, __LINE__);

    // Destroy (back pressed with the game finishing the activity, or the system): focus released
    // first, then one CLOSE_REQUESTED; nothing runs or focuses afterwards.
    android_test_step(t, &s, BMF_ANDROID_CMD_PAUSE, 0, 0, 0, "suspended", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_STOP, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_INPUT_QUEUE_DESTROYED, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_DESTROY, 0, 0, 0, "focus_lost close_requested", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_DESTROY, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_START, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_RESUME, 0, 0, 0, "", 0, __LINE__);

    // The process killed in the background and started again: a new engine, a fresh state, the
    // same cold start (nothing carries over; games keep what matters with bmf_save_*).
    bmf_android_state_init(&s);
    android_test_take(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "suspended"), __FILE__, __LINE__, "restart: suspended first");
    android_test_step(t, &s, BMF_ANDROID_CMD_START, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_RESUME, 0, 0, 0, "", 0, __LINE__);
    android_test_step(t, &s, BMF_ANDROID_CMD_WINDOW_CREATED, 2400, 1080, 0, "resized resumed", 1, __LINE__);
}

// The engine ticks only while running: the recorded sequences above, replayed through a stand-in
// of the core's rule (core_pump_events: SUSPENDED stops ticks, RESUMED restarts them), count the
// ticks of 10 frames after each callback. Every pause, stop, lost window and destroy gives 0.
static void test_android_lifecycle_ticks(bmf_test* t) {
    static bmf_android_state s;
    bmf_android_state_init(&s);
    struct { bmf_android_command_type type; i32 width, height; i32 ticks; } steps[] = {
        { BMF_ANDROID_CMD_START, 0, 0, 0 },           { BMF_ANDROID_CMD_RESUME, 0, 0, 0 },
        { BMF_ANDROID_CMD_WINDOW_CREATED, 720, 1280, 10 }, { BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 10 },
        { BMF_ANDROID_CMD_PAUSE, 0, 0, 0 },           { BMF_ANDROID_CMD_FOCUS_LOST, 0, 0, 0 },
        { BMF_ANDROID_CMD_WINDOW_DESTROYED, 0, 0, 0 }, { BMF_ANDROID_CMD_STOP, 0, 0, 0 },
        { BMF_ANDROID_CMD_START, 0, 0, 0 },           { BMF_ANDROID_CMD_RESUME, 0, 0, 0 },
        { BMF_ANDROID_CMD_WINDOW_CREATED, 720, 1280, 10 }, { BMF_ANDROID_CMD_WINDOW_RESIZED, 1280, 720, 10 },
        { BMF_ANDROID_CMD_PAUSE, 0, 0, 0 },           { BMF_ANDROID_CMD_RESUME, 0, 0, 10 },
        { BMF_ANDROID_CMD_STOP, 0, 0, 0 },            { BMF_ANDROID_CMD_DESTROY, 0, 0, 0 },
    };
    b32 suspended = 0, quit = 0;
    for (i32 i = 0; i < (i32)(sizeof steps / sizeof steps[0]); i++) {
        bmf_android_command c;
        bmf_memset(&c, 0, sizeof c);
        c.type = steps[i].type;
        c.width = steps[i].width;
        c.height = steps[i].height;
        bmf_android_lifecycle(&s, &c);
        for (i32 e = 0; e < s.event_count; e++) {
            if (s.events[e].type == BMF_EVENT_SUSPENDED) suspended = 1;
            if (s.events[e].type == BMF_EVENT_RESUMED) suspended = 0;
            if (s.events[e].type == BMF_EVENT_CLOSE_REQUESTED) quit = 1;
        }
        s.event_count = 0;
        i32 ticks = 0;
        for (i32 frame = 0; frame < 10; frame++) if (!suspended && !quit) ticks++;
        char message[160];
        bmf_fmt_buf(message, (i32)sizeof message, "step %i (%s): ticks in 10 frames", i, bmf_android_command_name(steps[i].type));
        bmf_check_eq_i64(t, ticks, steps[i].ticks, __FILE__, __LINE__, message);
    }
    bmf_check(t, quit, __FILE__, __LINE__, "destroy quits the run");
}

// ---------------------------------------------------------------- android.input (task 3-32b)
// A recorded AMotionEvent: `action` with the pointer index in bits 8..15, then per pointer index
// its id and position (window pixels).
static bmf_android_motion android_test_touch(i32 action, i32 index, i32 count, const i32* ids, const f32* xy) {
    bmf_android_motion m;
    bmf_memset(&m, 0, sizeof m);
    m.source = BMF_ANDROID_SOURCE_TOUCHSCREEN;
    m.device_id = 3;
    m.action = action | index << BMF_ANDROID_ACTION_INDEX_SHIFT;
    m.pointer_count = count;
    for (i32 i = 0; i < count; i++) {
        m.pointer_id[i] = ids[i];
        m.tool_type[i] = 1;   // finger
        m.x[i] = xy[2 * i];
        m.y[i] = xy[2 * i + 1];
        m.pressure[i] = 0.5f;
    }
    return m;
}

// The state's queued pointer events as "down 0 (10,20)" items separated by "; ", then emptied.
static void android_test_take_pointers(bmf_android_state* s, char* out, i32 capacity) {
    i32 n = 0;
    out[0] = 0;
    for (i32 i = 0; i < s->event_count; i++) {
        const bmf_event* e = &s->events[i];
        const char* kind = e->type == BMF_EVENT_POINTER_DOWN ? "down" : e->type == BMF_EVENT_POINTER_MOVE ? "move" : e->type == BMF_EVENT_POINTER_UP ? "up" : android_test_event_name(e->type);
        n += bmf_fmt_buf(out + n, capacity - n, "%s%s %i (%f,%f)", i ? "; " : "", kind, e->pointer.slot, (f64)e->pointer.x, (f64)e->pointer.y);
    }
    s->event_count = 0;
}

static void android_test_motion(bmf_test* t, bmf_android_state* s, bmf_android_motion m, const char* expected, i32 line) {
    b32 handled = bmf_android_motion_event(s, &m);
    char got[512], message[1200];
    android_test_take_pointers(s, got, (i32)sizeof got);
    bmf_fmt_buf(message, (i32)sizeof message, "action %i: \"%s\" (expected \"%s\")", m.action, got, expected);
    bmf_check(t, handled && bmf_cstr_eq(got, expected), __FILE__, line, message);
}

// Recorded multi-touch sequences become pointer slots by Android's pointer id, at the window
// pixels Android reported (no scaling): two fingers where the first lifts first (the second
// moves from index 1 to index 0, and keeps its slot), a third finger reusing the free slot, a
// cancel, and more than BMF_POINTER_MAX fingers.
static void test_android_touch(bmf_test* t) {
    static bmf_android_state s;
    bmf_android_state_init(&s);
    bmf_android_command density = { BMF_ANDROID_CMD_CONFIG_CHANGED, 0, 0, 420, 0 };   // dpi scale 2.625: positions stay window pixels
    bmf_android_lifecycle(&s, &density);
    s.event_count = 0;
    enum { DOWN = 0, UP = 1, MOVE = 2, CANCEL = 3, POINTER_DOWN = 5, POINTER_UP = 6 };
    { i32 ids[1] = { 0 }; f32 xy[2] = { 100.0f, 200.0f };
      android_test_motion(t, &s, android_test_touch(DOWN, 0, 1, ids, xy), "down 0 (100,200)", __LINE__); }
    { i32 ids[2] = { 0, 1 }; f32 xy[4] = { 100.0f, 200.0f, 640.5f, 1180.25f };
      android_test_motion(t, &s, android_test_touch(POINTER_DOWN, 1, 2, ids, xy), "down 1 (640.5,1180.25)", __LINE__); }
    { i32 ids[2] = { 0, 1 }; f32 xy[4] = { 110.0f, 205.0f, 640.5f, 1180.25f };   // only the first moved
      android_test_motion(t, &s, android_test_touch(MOVE, 0, 2, ids, xy), "move 0 (110,205)", __LINE__); }
    { i32 ids[2] = { 0, 1 }; f32 xy[4] = { 110.0f, 205.0f, 650.0f, 1190.0f };   // the first finger lifts (index 0)
      android_test_motion(t, &s, android_test_touch(POINTER_UP, 0, 2, ids, xy), "up 0 (110,205)", __LINE__); }
    { i32 ids[1] = { 1 }; f32 xy[2] = { 660.0f, 1200.0f };   // finger 1 is now at index 0: still slot 1
      android_test_motion(t, &s, android_test_touch(MOVE, 0, 1, ids, xy), "move 1 (660,1200)", __LINE__); }
    { i32 ids[2] = { 2, 1 }; f32 xy[4] = { 30.0f, 40.0f, 660.0f, 1200.0f };   // a new finger (id 2) takes the free slot 0
      android_test_motion(t, &s, android_test_touch(POINTER_DOWN, 0, 2, ids, xy), "down 0 (30,40)", __LINE__); }
    { i32 ids[2] = { 2, 1 }; f32 xy[4] = { 31.0f, 41.0f, 661.0f, 1201.0f };
      android_test_motion(t, &s, android_test_touch(MOVE, 0, 2, ids, xy), "move 0 (31,41); move 1 (661,1201)", __LINE__); }
    { i32 ids[2] = { 2, 1 }; f32 xy[4] = { 31.0f, 41.0f, 661.0f, 1201.0f };   // finger 1 (index 1) lifts
      android_test_motion(t, &s, android_test_touch(POINTER_UP, 1, 2, ids, xy), "up 1 (661,1201)", __LINE__); }
    { i32 ids[1] = { 2 }; f32 xy[2] = { 35.0f, 45.0f };   // the last finger lifts
      android_test_motion(t, &s, android_test_touch(UP, 0, 1, ids, xy), "up 0 (35,45)", __LINE__); }
    // A cancel ends every contact where it last was.
    { i32 ids[1] = { 7 }; f32 xy[2] = { 5.0f, 6.0f };
      android_test_motion(t, &s, android_test_touch(DOWN, 0, 1, ids, xy), "down 0 (5,6)", __LINE__); }
    { i32 ids[2] = { 7, 9 }; f32 xy[4] = { 5.0f, 6.0f, 70.0f, 80.0f };
      android_test_motion(t, &s, android_test_touch(POINTER_DOWN, 1, 2, ids, xy), "down 1 (70,80)", __LINE__); }
    { i32 ids[2] = { 7, 9 }; f32 xy[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
      android_test_motion(t, &s, android_test_touch(CANCEL, 0, 2, ids, xy), "up 0 (5,6); up 1 (70,80)", __LINE__); }
    // Eleven fingers: the eleventh is ignored, its moves and up too.
    i32 ids[11];
    f32 xy[22];
    for (i32 i = 0; i < 11; i++) { ids[i] = 20 + i; xy[2 * i] = (f32)(10 * i); xy[2 * i + 1] = 1.0f; }
    char expected[64];
    for (i32 i = 0; i < 11; i++) {
        bmf_fmt_buf(expected, (i32)sizeof expected, i < 10 ? "down %i (%i,1)" : "", i, 10 * i);
        android_test_motion(t, &s, android_test_touch(i == 0 ? DOWN : POINTER_DOWN, i, i + 1, ids, xy), expected, __LINE__);
    }
    xy[20] = 500.0f;
    android_test_motion(t, &s, android_test_touch(MOVE, 0, 11, ids, xy), "", __LINE__);
    android_test_motion(t, &s, android_test_touch(POINTER_UP, 10, 11, ids, xy), "", __LINE__);
    // Focus loss releases the ten held contacts (at 0, 0, as win32) before FOCUS_LOST.
    bmf_android_command focus = { BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, 0 };
    bmf_android_lifecycle(&s, &focus);
    s.event_count = 0;
    focus.type = BMF_ANDROID_CMD_FOCUS_LOST;
    bmf_android_lifecycle(&s, &focus);
    char got[1024];
    android_test_take_pointers(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "up 0 (0,0); up 1 (0,0); up 2 (0,0); up 3 (0,0); up 4 (0,0); up 5 (0,0); up 6 (0,0); up 7 (0,0); up 8 (0,0); up 9 (0,0); focus_lost 0 (0,0)"),
              __FILE__, __LINE__, got);
    // A pen, a hover (not ours) and a non-pointer source (not ours).
    bmf_android_motion pen = android_test_touch(DOWN, 0, 1, ids, xy);
    pen.tool_type[0] = 2;
    pen.pressure[0] = 1.7f;
    bmf_android_motion_event(&s, &pen);
    bmf_check(t, s.event_count == 1 && s.events[0].pointer.kind == BMF_POINTER_PEN && s.events[0].pointer.pressure == 1.0f, __FILE__, __LINE__, "stylus: a pen contact, pressure clamped to 1");
    s.event_count = 0;
    bmf_android_motion hover = android_test_touch(7, 0, 1, ids, xy);
    bmf_check(t, !bmf_android_motion_event(&s, &hover) && s.event_count == 0, __FILE__, __LINE__, "hover is not handled");
    bmf_android_motion keyboard = android_test_touch(DOWN, 0, 1, ids, xy);
    keyboard.source = BMF_ANDROID_SOURCE_KEYBOARD;
    bmf_check(t, !bmf_android_motion_event(&s, &keyboard) && s.event_count == 0, __FILE__, __LINE__, "a non-pointer source is not handled");
}

// The key table against Android's KeyEvent constants (javap of android.jar, by hand: the values
// below are KEYCODE_* there) and the positional rule; back is Escape; unmapped keys stay the system's.
static void test_android_keys(bmf_test* t) {
    struct { i32 code; bmf_key key; } cases[] = {
        { 4, BMF_KEY_ESCAPE }, { 111, BMF_KEY_ESCAPE }, { 7, BMF_KEY_0 }, { 16, BMF_KEY_9 }, { 29, BMF_KEY_A }, { 54, BMF_KEY_Z },
        { 45, BMF_KEY_Q }, { 51, BMF_KEY_W }, { 62, BMF_KEY_SPACE }, { 66, BMF_KEY_ENTER }, { 67, BMF_KEY_BACKSPACE }, { 112, BMF_KEY_DELETE },
        { 19, BMF_KEY_UP }, { 20, BMF_KEY_DOWN }, { 21, BMF_KEY_LEFT }, { 22, BMF_KEY_RIGHT }, { 59, BMF_KEY_LEFT_SHIFT }, { 60, BMF_KEY_RIGHT_SHIFT },
        { 113, BMF_KEY_LEFT_CTRL }, { 114, BMF_KEY_RIGHT_CTRL }, { 57, BMF_KEY_LEFT_ALT }, { 58, BMF_KEY_RIGHT_ALT }, { 61, BMF_KEY_TAB },
        { 131, BMF_KEY_F1 }, { 142, BMF_KEY_F12 }, { 326, BMF_KEY_F13 }, { 337, BMF_KEY_F24 }, { 144, BMF_KEY_KP_0 }, { 160, BMF_KEY_KP_ENTER },
        { 92, BMF_KEY_PAGE_UP }, { 93, BMF_KEY_PAGE_DOWN }, { 122, BMF_KEY_HOME }, { 123, BMF_KEY_END }, { 124, BMF_KEY_INSERT },
        { 24, BMF_KEY_NONE }, { 25, BMF_KEY_NONE }, { 26, BMF_KEY_NONE }, { 3, BMF_KEY_NONE }, { 0, BMF_KEY_NONE }, { -1, BMF_KEY_NONE }, { 400, BMF_KEY_NONE },
    };
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        char message[96];
        bmf_fmt_buf(message, (i32)sizeof message, "AKEYCODE %i -> %s", cases[i].code, bmf_key_name(cases[i].key));
        bmf_check_eq_i64(t, bmf_android_key_from_keycode(cases[i].code), cases[i].key, __FILE__, __LINE__, message);
    }
    static bmf_android_state s;
    bmf_android_state_init(&s);
    s.event_count = 0;
    bmf_android_key k = { BMF_ANDROID_SOURCE_KEYBOARD, 1, BMF_ANDROID_KEY_ACTION_DOWN, 4, 0 };
    bmf_check(t, bmf_android_key_event(&s, &k) && s.event_count == 1 && s.events[0].type == BMF_EVENT_KEY_DOWN && s.events[0].key.key == BMF_KEY_ESCAPE && !s.events[0].key.repeat,
              __FILE__, __LINE__, "back: Escape down, handled (the activity does not finish)");
    k.repeat_count = 1;
    bmf_android_key_event(&s, &k);
    bmf_check(t, s.event_count == 2 && s.events[1].key.repeat, __FILE__, __LINE__, "auto-repeat");
    k.action = BMF_ANDROID_KEY_ACTION_UP;
    k.repeat_count = 0;
    bmf_android_key_event(&s, &k);
    bmf_android_key_event(&s, &k);   // a second up of a released key: nothing
    bmf_check(t, s.event_count == 3 && s.events[2].type == BMF_EVENT_KEY_UP, __FILE__, __LINE__, "one up");
    s.event_count = 0;
    bmf_android_key volume = { BMF_ANDROID_SOURCE_KEYBOARD, 1, BMF_ANDROID_KEY_ACTION_DOWN, 24, 0 };
    bmf_check(t, !bmf_android_key_event(&s, &volume) && s.event_count == 0, __FILE__, __LINE__, "volume up stays the system's");
    bmf_android_key multiple = { BMF_ANDROID_SOURCE_KEYBOARD, 1, 2, 29, 0 };
    bmf_check(t, !bmf_android_key_event(&s, &multiple), __FILE__, __LINE__, "ACTION_MULTIPLE is not handled");
}

// Recorded gamepad events: buttons as key events from a gamepad source (the D-pad too), sticks,
// triggers and the hat from joystick motion events; a pad per device id, CONNECTED once.
static void test_android_gamepad(bmf_test* t) {
    static bmf_android_state s;
    bmf_android_state_init(&s);
    s.event_count = 0;
    i32 source = BMF_ANDROID_SOURCE_GAMEPAD | BMF_ANDROID_SOURCE_JOYSTICK;
    bmf_android_key a = { source, 11, BMF_ANDROID_KEY_ACTION_DOWN, 96, 0 };
    bmf_check(t, bmf_android_key_event(&s, &a) && s.event_count == 1 && s.events[0].type == BMF_EVENT_GAMEPAD_CONNECTED && s.events[0].gamepad.index == 0,
              __FILE__, __LINE__, "the first event of a device connects pad 0");
    bmf_android_key dpad = { source, 11, BMF_ANDROID_KEY_ACTION_DOWN, 21, 0 };
    bmf_android_key_event(&s, &dpad);
    bmf_android_key start = { source, 11, BMF_ANDROID_KEY_ACTION_DOWN, 108, 0 };
    bmf_android_key_event(&s, &start);
    bmf_check_eq_u64(t, s.pads[0].pad.buttons, BMF_GAMEPAD_A | BMF_GAMEPAD_DPAD_LEFT | BMF_GAMEPAD_START, __FILE__, __LINE__, "A, D-pad left, Start");
    bmf_check_eq_i64(t, s.event_count, 1, __FILE__, __LINE__, "buttons are pad state, not key events");
    a.action = BMF_ANDROID_KEY_ACTION_UP;
    bmf_android_key_event(&s, &a);
    bmf_check_eq_u64(t, s.pads[0].pad.buttons, BMF_GAMEPAD_DPAD_LEFT | BMF_GAMEPAD_START, __FILE__, __LINE__, "A released");
    // Sticks (+y up: Android's axes point down), the dead zone, triggers (analog, and BRAKE/GAS), the hat.
    bmf_android_motion m;
    bmf_memset(&m, 0, sizeof m);
    m.source = BMF_ANDROID_SOURCE_JOYSTICK;
    m.device_id = 11;
    m.action = 2;
    m.pointer_count = 1;
    m.axis[BMF_ANDROID_AXIS_X] = 1.0f;
    m.axis[BMF_ANDROID_AXIS_Y] = -1.0f;
    m.axis[BMF_ANDROID_AXIS_Z] = 0.1f;            // inside the right stick's dead zone (0.265)
    m.axis[BMF_ANDROID_AXIS_RZ] = 0.1f;
    m.axis[BMF_ANDROID_AXIS_LTRIGGER] = 1.0f;
    m.axis[BMF_ANDROID_AXIS_GAS] = 0.05f;         // under the trigger threshold (0.118)
    m.axis[BMF_ANDROID_AXIS_HAT_Y] = 1.0f;        // hat down
    bmf_check(t, bmf_android_motion_event(&s, &m), __FILE__, __LINE__, "joystick handled");
    const bmf_gamepad* pad = &s.pads[0].pad;
    bmf_check(t, pad->left_x > 0.7f && pad->left_y > 0.7f && pad->right_x == 0.0f && pad->right_y == 0.0f, __FILE__, __LINE__, "sticks: left up-right, right in its dead zone");
    bmf_check(t, pad->left_trigger == 1.0f && pad->right_trigger == 0.0f, __FILE__, __LINE__, "triggers");
    bmf_check_eq_u64(t, pad->buttons, BMF_GAMEPAD_DPAD_LEFT | BMF_GAMEPAD_START | BMF_GAMEPAD_DPAD_DOWN, __FILE__, __LINE__, "hat down joins the buttons");
    // A second device is pad 1; focus loss clears both pads (still connected).
    bmf_android_key b = { source, 12, BMF_ANDROID_KEY_ACTION_DOWN, 97, 0 };
    s.event_count = 0;
    bmf_android_key_event(&s, &b);
    bmf_check(t, s.event_count == 1 && s.events[0].gamepad.index == 1 && s.pads[1].pad.buttons == BMF_GAMEPAD_B, __FILE__, __LINE__, "the second device is pad 1");
    bmf_android_command focus = { BMF_ANDROID_CMD_FOCUS_GAINED, 0, 0, 0, 0 };
    bmf_android_lifecycle(&s, &focus);
    focus.type = BMF_ANDROID_CMD_FOCUS_LOST;
    bmf_android_lifecycle(&s, &focus);
    bmf_check(t, s.pads[0].pad.connected && s.pads[0].pad.buttons == 0 && s.pads[0].pad.left_x == 0.0f && s.pads[0].pad.left_trigger == 0.0f &&
                 s.pads[1].pad.connected && s.pads[1].pad.buttons == 0, __FILE__, __LINE__, "focus loss releases the pads");
}

// ---------------------------------------------------------------- android.audio (task 3-34)
// src/platform/android/android_audio.c against a fake AAudio: the data callback (FPU control kept,
// chunking, the hand-over, conversion) and our thread's rounds (android_audio_step with a fake
// clock: open, hand-over, underruns from getXRunCount, the error callback, stalls, retries, pause).
// The state is the platform's own (on Android the real stream's): saved and put back.
typedef struct android_test_stream {
    i32 xruns, rate, channels, format, burst, capacity, buffer_size;
    i32 starts, stops, closes;
} android_test_stream;

static struct {
    android_test_stream streams[16];
    i32 stream_count;
    i32 open_result, start_result;         // what the next openStream / requestStart returns
    i32 next_rate, next_channels, next_format, next_xruns;
    i32 direction, sample_rate, channel_count, format, sharing, performance, usage;
    android_aaudio_data_fn data;
    android_aaudio_error_fn error;
    i32 builders, builder_deletes;
} android_test_aaudio;

static android_test_stream* android_test_stream_of(android_aaudio_stream* s) { return (android_test_stream*)(void*)s; }

static i32 android_test_create_builder(android_aaudio_builder** builder) { android_test_aaudio.builders++; *builder = (android_aaudio_builder*)(void*)&android_test_aaudio; return 0; }
static void android_test_set_direction(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.direction = v; }
static void android_test_set_sample_rate(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.sample_rate = v; }
static void android_test_set_channel_count(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.channel_count = v; }
static void android_test_set_format(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.format = v; }
static void android_test_set_sharing(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.sharing = v; }
static void android_test_set_performance(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.performance = v; }
static void android_test_set_usage(android_aaudio_builder* b, i32 v) { (void)b; android_test_aaudio.usage = v; }
static void android_test_set_data(android_aaudio_builder* b, android_aaudio_data_fn f, void* u) { (void)b; (void)u; android_test_aaudio.data = f; }
static void android_test_set_error(android_aaudio_builder* b, android_aaudio_error_fn f, void* u) { (void)b; (void)u; android_test_aaudio.error = f; }
static i32 android_test_open_stream(android_aaudio_builder* b, android_aaudio_stream** out) {
    (void)b;
    if (android_test_aaudio.open_result != 0 || android_test_aaudio.stream_count == 16) { *out = 0; return android_test_aaudio.open_result; }
    android_test_stream* s = &android_test_aaudio.streams[android_test_aaudio.stream_count++];
    bmf_memset(s, 0, sizeof *s);
    s->rate = android_test_aaudio.next_rate;
    s->channels = android_test_aaudio.next_channels;
    s->format = android_test_aaudio.next_format;
    s->xruns = android_test_aaudio.next_xruns;   // a stream's own counter (not always 0 at open)
    s->burst = 192;
    s->capacity = 3072;
    s->buffer_size = 3072;
    *out = (android_aaudio_stream*)(void*)s;
    return 0;
}
static i32 android_test_builder_delete(android_aaudio_builder* b) { (void)b; android_test_aaudio.builder_deletes++; return 0; }
static i32 android_test_request_start(android_aaudio_stream* s) { android_test_stream_of(s)->starts++; return android_test_aaudio.start_result; }
static i32 android_test_request_stop(android_aaudio_stream* s) { android_test_stream_of(s)->stops++; return 0; }
static i32 android_test_close(android_aaudio_stream* s) { android_test_stream_of(s)->closes++; return 0; }
static i32 android_test_get_rate(android_aaudio_stream* s) { return android_test_stream_of(s)->rate; }
static i32 android_test_get_channels(android_aaudio_stream* s) { return android_test_stream_of(s)->channels; }
static i32 android_test_get_format(android_aaudio_stream* s) { return android_test_stream_of(s)->format; }
static i32 android_test_get_burst(android_aaudio_stream* s) { return android_test_stream_of(s)->burst; }
static i32 android_test_get_capacity(android_aaudio_stream* s) { return android_test_stream_of(s)->capacity; }
static i32 android_test_set_buffer(android_aaudio_stream* s, i32 frames) { android_test_stream_of(s)->buffer_size = frames; return frames; }
static i32 android_test_get_buffer(android_aaudio_stream* s) { return android_test_stream_of(s)->buffer_size; }
static i32 android_test_get_xruns(android_aaudio_stream* s) { return android_test_stream_of(s)->xruns; }
static i32 android_test_get_performance(android_aaudio_stream* s) { (void)s; return ANDROID_AAUDIO_PERFORMANCE_MODE_LOW_LATENCY; }
static const char* android_test_result_text(i32 result) { return result == ANDROID_AAUDIO_ERROR_DISCONNECTED ? "AAUDIO_ERROR_DISCONNECTED" : "AAUDIO_ERROR_x"; }

// Renders frame numbers (as floats) so a test sees which frames went where, and whether the FPU
// control was bmf's while rendering.
static struct { i64 frames; i32 calls, max_frames, bad_frames; b32 fpu_ok; i64 callback_ns_seen; } android_test_render_log;
static void android_test_render(void* user, f32* out, i32 frame_count) {
    (void)user;
    if (frame_count < 1 || frame_count > BMF_AUDIO_MAX_CALLBACK_FRAMES) android_test_render_log.bad_frames++;
    if (frame_count > android_test_render_log.max_frames) android_test_render_log.max_frames = frame_count;
    android_test_render_log.callback_ns_seen = bmf_atomic_load_i64(&android_audio.last_callback_ns);
    if (!bmf_fpu_check()) android_test_render_log.fpu_ok = 0;
    for (i32 i = 0; i < frame_count; i++) {
        out[2 * i] = (f32)(android_test_render_log.frames + i);
        out[2 * i + 1] = 0.5f;
    }
    android_test_render_log.frames += frame_count;
    android_test_render_log.calls++;
}

static __typeof__(android_audio) android_test_saved_audio;

// Puts the fake AAudio in place of the platform's (the state is saved for android_test_audio_end).
static void android_test_audio_begin(void) {
    BMF_ASSERT(!android_audio.thread.handle && "the Android audio tests need the platform stream closed");
    bmf_memcpy(&android_test_saved_audio, &android_audio, sizeof android_audio);
    bmf_memset(&android_test_aaudio, 0, sizeof android_test_aaudio);
    bmf_memset(&android_test_render_log, 0, sizeof android_test_render_log);
    android_test_render_log.fpu_ok = 1;
    android_test_aaudio.next_rate = 48000;
    android_test_aaudio.next_channels = 2;
    android_test_aaudio.next_format = ANDROID_AAUDIO_FORMAT_PCM_FLOAT;
    android_aaudio_api* api = &android_audio.api;
    api->create_builder = android_test_create_builder;
    api->builder_set_direction = android_test_set_direction;
    api->builder_set_sample_rate = android_test_set_sample_rate;
    api->builder_set_channel_count = android_test_set_channel_count;
    api->builder_set_format = android_test_set_format;
    api->builder_set_sharing_mode = android_test_set_sharing;
    api->builder_set_performance_mode = android_test_set_performance;
    api->builder_set_usage = android_test_set_usage;
    api->builder_set_data_callback = android_test_set_data;
    api->builder_set_error_callback = android_test_set_error;
    api->builder_open_stream = android_test_open_stream;
    api->builder_delete = android_test_builder_delete;
    api->stream_request_start = android_test_request_start;
    api->stream_request_stop = android_test_request_stop;
    api->stream_close = android_test_close;
    api->stream_get_sample_rate = android_test_get_rate;
    api->stream_get_channel_count = android_test_get_channels;
    api->stream_get_format = android_test_get_format;
    api->stream_get_frames_per_burst = android_test_get_burst;
    api->stream_get_buffer_capacity = android_test_get_capacity;
    api->stream_set_buffer_size = android_test_set_buffer;
    api->stream_get_buffer_size = android_test_get_buffer;
    api->stream_get_xrun_count = android_test_get_xruns;
    api->stream_get_performance_mode = android_test_get_performance;
    api->result_text = android_test_result_text;
    android_audio.loaded = 1;
    bmf_atomic_store_i32(&android_audio.paused_requested, 0);
}

static void android_test_audio_end(void) {
    bmf_memcpy(&android_audio, &android_test_saved_audio, sizeof android_audio);
    bmf_fpu_setup();
}

// A foreign FPU control word (as AAudio's thread might run with): flush-to-zero, default NaN and
// round toward zero on arm64; FTZ and DAZ on x86_64.
static u64 android_test_foreign_fpu(void) { return BMF_ARCH_ARM64 ? ((1ull << 24) | (1ull << 25) | (3ull << 22)) : 0x9FC0; }

static void test_android_audio_callback(bmf_test* t) {
    android_test_audio_begin();
    bmf_audio_desc desc = { android_test_render, 0, 0 };
    android_audio_reset(&desc, 0);
    android_audio.stream_channels = 2;
    android_audio.stream_format = ANDROID_AAUDIO_FORMAT_PCM_FLOAT;
    android_audio.stream_direct = 1;
    static f32 buffer[2 * 4096 + 8];
    // AAudio's thread runs with its own FPU control: the callback renders with bmf's and puts the caller's back.
    bmf_fpu_restore(android_test_foreign_fpu());
    i32 result = android_audio_on_data(0, 0, buffer, 480);
    u64 after = bmf_fpu_save();
    bmf_fpu_setup();
    u64 mask = BMF_ARCH_ARM64 ? (u64)BMF_FPCR_CONTROL_MASK : (0xFFFFu & ~(u64)BMF_MXCSR_STATUS_FLAGS);
    bmf_check(t, (after & mask) == (android_test_foreign_fpu() & mask) && android_test_render_log.fpu_ok, __FILE__, __LINE__,
              "the FPU control is bmf's while rendering and the caller's again after the callback");
    bmf_check(t, result == ANDROID_AAUDIO_CALLBACK_RESULT_CONTINUE && android_test_render_log.frames == 480 && android_audio.started &&
                 !android_audio.render_lock && buffer[2 * 479] == 479.0f && buffer[2 * 479 + 1] == 0.5f,
              __FILE__, __LINE__, "480 frames straight into AAudio's buffer, started, the lock free, continue");
    bmf_check(t, android_audio_stats().wakes == 0 && android_audio_stats().frames_rendered == 480, __FILE__, __LINE__, "the first callback is no wake");
    bmf_check(t, android_test_render_log.callback_ns_seen != 0 && android_test_render_log.callback_ns_seen == bmf_atomic_load_i64(&android_audio.last_callback_ns),
              __FILE__, __LINE__, "the callback's time is stored before it renders (a long first render is no stall)");
    // A burst larger than the render callback takes: chunks of at most 1024 frames, in order.
    android_audio_on_data(0, 0, buffer, 2500);
    bmf_check(t, android_test_render_log.frames == 480 + 2500 && android_test_render_log.max_frames == 1024 && android_test_render_log.bad_frames == 0 &&
                 buffer[2 * 2499] == (f32)(480 + 2499) && buffer[2 * 1024] == (f32)(480 + 1024),
              __FILE__, __LINE__, "2500 frames: 1024 + 1024 + 452, contiguous");
    bmf_check(t, android_audio_stats().wakes == 1, __FILE__, __LINE__, "the second callback is a wake");
    // The hand-over: while our thread holds the render lock, the callback plays silence and does not take over.
    android_audio.started = 0;
    android_audio.render_lock = 1;
    buffer[0] = 7.0f;
    i64 frames_before = android_test_render_log.frames;
    android_audio_on_data(0, 0, buffer, 256);
    bmf_check(t, buffer[0] == 0.0f && buffer[2 * 255 + 1] == 0.0f && android_test_render_log.frames == frames_before && !android_audio.started,
              __FILE__, __LINE__, "lock held by the null pace: silence, no take-over");
    android_audio.render_lock = 0;
    // A 16-bit mono stream: rendered through scratch, the mean of both channels, clamped and scaled.
    static i16 mono[2048];
    android_audio.stream_channels = 1;
    android_audio.stream_format = ANDROID_AAUDIO_FORMAT_PCM_I16;
    android_audio.stream_direct = 0;
    android_test_render_log.frames = 0;
    android_audio_on_data(0, 0, mono, 1500);
    bmf_check(t, mono[0] == (i16)(0.25f * 32767.0f) && mono[1] == (i16)(0.75f * 32767.0f) && mono[2] == 32767 && mono[1499] == 32767 && android_test_render_log.max_frames <= 1024,
              __FILE__, __LINE__, "16-bit mono: (L + R) / 2, clamped to [-1, 1], times 32767");
    // A float stream with 4 channels: left and right in the first two, silence in the rest.
    android_audio.stream_channels = 4;
    android_audio.stream_format = ANDROID_AAUDIO_FORMAT_PCM_FLOAT;
    android_test_render_log.frames = 10;
    android_audio_on_data(0, 0, buffer, 3);
    bmf_check(t, buffer[0] == 10.0f && buffer[1] == 0.5f && buffer[2] == 0.0f && buffer[3] == 0.0f && buffer[8] == 12.0f && buffer[11] == 0.0f,
              __FILE__, __LINE__, "4 channels: L R 0 0 per frame");
    android_test_audio_end();
}

// A data callback at the fake clock's `now` (the callback itself reads the real clock).
static void android_test_callback(f32* buffer, i32 frames, i64 now) {
    android_audio_on_data(0, 0, buffer, frames);
    bmf_atomic_store_i64(&android_audio.last_callback_ns, now);
}

static void test_android_audio_reopen(bmf_test* t) {
    android_test_audio_begin();
    bmf_audio_desc desc = { android_test_render, 0, 0 };
    const i64 ms = 1000000;
    i64 now = 1000 * ms;
    android_audio_reset(&desc, now);
    bmf_check(t, android_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__, "starts as the null pace");
    // The first round opens and starts a stream: float stereo 48 kHz, low latency, shared, usage GAME.
    android_audio_step(now);
    android_test_stream* s0 = &android_test_aaudio.streams[0];
    bmf_check(t, android_test_aaudio.stream_count == 1 && s0->starts == 1 && android_audio.device == ANDROID_AUDIO_PENDING &&
                 android_test_aaudio.builders == 1 && android_test_aaudio.builder_deletes == 1, __FILE__, __LINE__, "the first round opens and starts a stream (pending)");
    bmf_check(t, android_test_aaudio.direction == ANDROID_AAUDIO_DIRECTION_OUTPUT && android_test_aaudio.sample_rate == 48000 && android_test_aaudio.channel_count == 2 &&
                 android_test_aaudio.format == ANDROID_AAUDIO_FORMAT_PCM_FLOAT && android_test_aaudio.sharing == ANDROID_AAUDIO_SHARING_MODE_SHARED &&
                 android_test_aaudio.performance == ANDROID_AAUDIO_PERFORMANCE_MODE_LOW_LATENCY && android_test_aaudio.usage == ANDROID_AAUDIO_USAGE_GAME &&
                 android_test_aaudio.data == android_audio_on_data && android_test_aaudio.error == android_audio_on_error && s0->buffer_size == 2 * 192,
              __FILE__, __LINE__, "the stream's settings; the buffer is two bursts");
    // Pending: the null pace goes on until the first data callback.
    now += 10 * ms;
    android_audio_step(now);
    bmf_check(t, android_test_render_log.frames == 480 && android_audio_stats().mode == BMF_AUDIO_MODE_NULL && android_audio_stats().opens == 0,
              __FILE__, __LINE__, "pending: 10 ms of null pace (480 frames), not open yet");
    static f32 buffer[2 * 1024];
    android_test_callback(buffer, 192, now);
    now += 4 * ms;
    android_audio_step(now);
    bmf_audio_stats stats = android_audio_stats();
    bmf_check(t, android_audio.device == ANDROID_AUDIO_OPEN && stats.mode == BMF_AUDIO_MODE_AAUDIO && stats.opens == 1 && stats.device_rate == 48000 &&
                 stats.device_channels == 2 && stats.period_frames == 192 && stats.buffer_frames == 384 && stats.last_open_ns == now,
              __FILE__, __LINE__, "the first data callback: open, mode aaudio, burst 192, buffer 384");
    bmf_check(t, android_test_render_log.frames == 480 + 192, __FILE__, __LINE__, "after the hand-over only the callback renders");
    // Underruns are AAudio's count since the stream's open.
    s0->xruns = 3;
    android_test_callback(buffer, 192, now);
    android_audio_step(now);
    bmf_check_eq_i64(t, android_audio_stats().underruns, 3, __FILE__, __LINE__, "3 xruns on the first stream");
    // Headphones unplugged: the error callback (another thread) only records it; our next round closes and reopens.
    android_audio_on_error(0, 0, ANDROID_AAUDIO_ERROR_DISCONNECTED);
    bmf_check(t, s0->closes == 0, __FILE__, __LINE__, "the error callback does not close the stream itself");
    android_test_aaudio.next_xruns = 7;   // the new stream's counter does not start at 0
    now += 1 * ms;
    android_audio_step(now);
    android_test_stream* s1 = &android_test_aaudio.streams[1];
    bmf_check(t, s0->stops == 1 && s0->closes == 1 && android_test_aaudio.stream_count == 2 && s1->starts == 1 && android_audio.device == ANDROID_AUDIO_PENDING &&
                 android_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__, "disconnect: stopped, closed, a new stream started at once (null meanwhile)");
    android_test_callback(buffer, 192, now);
    android_audio_step(now);
    s1->xruns = 9;
    android_audio_step(now);
    bmf_check(t, android_audio_stats().opens == 2, __FILE__, __LINE__, "the reopened stream counts as an open");
    bmf_check_eq_i64(t, android_audio_stats().underruns, 3 + (9 - 7), __FILE__, __LINE__, "underruns: the first stream's 3 plus the new one's 2 since its open (base 7)");
    // A stall: no data callback for longer than BMF_AUDIO_STALL_MS: reopened at once.
    android_test_aaudio.next_xruns = 0;
    now = bmf_atomic_load_i64(&android_audio.last_callback_ns) + (BMF_AUDIO_STALL_MS + 1) * ms;
    i64 wait = android_audio_step(now);
    bmf_check(t, s1->closes == 1 && wait == 0 && android_audio.device == ANDROID_AUDIO_NONE, __FILE__, __LINE__, "a stall closes the stream; the next round comes at once");
    android_audio_step(now);
    android_test_stream* s2 = &android_test_aaudio.streams[2];
    bmf_check(t, android_test_aaudio.stream_count == 3 && s2->starts == 1, __FILE__, __LINE__, "... and opens a new one");
    bmf_check_eq_i64(t, android_audio_stats().underruns, 5, __FILE__, __LINE__, "the closed streams' underruns stay counted");
    // A started stream that never calls back: after ANDROID_AUDIO_START_MS a failure, retried after BMF_AUDIO_RETRY_MS.
    now += (ANDROID_AUDIO_START_MS + 1) * ms;
    android_audio_step(now);
    bmf_check(t, s2->closes == 1 && android_audio_stats().open_failures == 1 && android_audio.device == ANDROID_AUDIO_NONE, __FILE__, __LINE__,
              "no data callback within 500 ms: closed, one open failure");
    now += (BMF_AUDIO_RETRY_MS - 1) * ms;
    android_audio_step(now);
    bmf_check(t, android_test_aaudio.stream_count == 3, __FILE__, __LINE__, "no attempt before the retry interval");
    now += 2 * ms;
    android_test_aaudio.open_result = -889;   // AAUDIO_ERROR_UNAVAILABLE
    android_audio_step(now);
    bmf_check(t, android_test_aaudio.stream_count == 3 && android_audio_stats().open_failures == 2 && android_audio_stats().mode == BMF_AUDIO_MODE_NULL,
              __FILE__, __LINE__, "openStream refused: another failure, still the null pace");
    android_test_aaudio.open_result = 0;
    i64 frames = android_test_render_log.frames;
    now += 50 * ms;
    android_audio_step(now);
    bmf_check(t, android_test_render_log.frames > frames, __FILE__, __LINE__, "the null pace renders meanwhile");
    // An explicit reopen (bmf_platform_audio_reopen) from the null pace: an attempt at once.
    bmf_atomic_store_i32(&android_audio.reopen_requested, 1);
    now += 1 * ms;
    android_audio_step(now);
    android_test_stream* s3 = &android_test_aaudio.streams[3];
    bmf_check(t, android_test_aaudio.stream_count == 4 && s3->starts == 1, __FILE__, __LINE__, "a reopen request tries at once");
    android_test_callback(buffer, 192, now);
    android_audio_step(now);
    bmf_check(t, android_audio.device == ANDROID_AUDIO_OPEN && android_audio_stats().opens == 3, __FILE__, __LINE__, "open again");
    // The activity pauses: the stream closes and nothing renders; it resumes: a new stream at once.
    android_audio_set_paused(1);
    android_audio_step(now);
    frames = android_test_render_log.frames;
    now += 300 * ms;
    i64 paused_wait = android_audio_step(now);
    bmf_check(t, s3->stops == 1 && s3->closes == 1 && android_audio.device == ANDROID_AUDIO_PAUSED && android_test_render_log.frames == frames &&
                 android_test_aaudio.stream_count == 4 && paused_wait == (i64)ANDROID_AUDIO_PAUSED_WAIT_MS * ms,
              __FILE__, __LINE__, "paused: the stream is closed, nothing renders, no attempts");
    android_audio_set_paused(0);
    android_audio_step(now);
    bmf_check(t, android_test_aaudio.stream_count == 5 && android_test_aaudio.streams[4].starts == 1, __FILE__, __LINE__, "resumed: a new stream at once");
    // A stream AAudio gives at another rate is refused (the mixer is 48 kHz); a null-device stream never opens one.
    android_audio_device_close();
    android_test_aaudio.next_rate = 44100;
    now += 1000 * ms;
    android_audio.next_attempt_ns = 0;
    android_audio_step(now);
    bmf_check(t, android_test_aaudio.streams[5].closes == 1 && android_audio.device == ANDROID_AUDIO_NONE, __FILE__, __LINE__, "44.1 kHz: closed, the null pace");
    bmf_audio_desc null_desc = { android_test_render, 0, 1 };
    android_audio_reset(&null_desc, now);
    android_test_aaudio.next_rate = 48000;
    i32 count = android_test_aaudio.stream_count;
    for (i32 i = 0; i < 5; i++) { now += 300 * ms; android_audio_step(now); }
    bmf_check(t, android_test_aaudio.stream_count == count && android_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__, "null_device: never an attempt");
    android_test_audio_end();
}

// The data callback's own cost (an empty render, so the mixer is not measured): the FPU save,
// set and restore, the clock, the stats and the lock, per call. Printed, never a budget.
static void android_test_render_nothing(void* user, f32* out, i32 frame_count) { (void)user; (void)out; (void)frame_count; }
static void test_android_audio_callback_cost(bmf_test* t) {
    android_test_audio_begin();
    bmf_audio_desc desc = { android_test_render_nothing, 0, 0 };
    android_audio_reset(&desc, 0);
    android_audio.stream_channels = 2;
    android_audio.stream_format = ANDROID_AAUDIO_FORMAT_PCM_FLOAT;
    android_audio.stream_direct = 1;
    static f32 buffer[2 * 192];
    enum { CALLS = 20000 };
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < CALLS; i++) android_audio_on_data(0, 0, buffer, 192);
    i64 took = bmf_platform_time_ns() - start;
    bmf_check(t, android_audio_stats().frames_rendered == (i64)CALLS * 192, __FILE__, __LINE__, "every call rendered");
    char line[160];
    i32 length = bmf_fmt_buf(line, (i32)sizeof line, "{\"bench\":\"android_audio_callback\",\"ns_per_call\":%li,\"calls\":%i}\n", took / CALLS, (i32)CALLS);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    android_test_audio_end();
}

// ---------------------------------------------------------------- android.args (task 3-35)
// The intent extra "bmf_args" split into the APK's arguments (android_input.c).
static void test_android_args(bmf_test* t) {
    const char* out[8];
    char a[] = "--control socket  --seed 3";
    i32 n = bmf_android_split_args(a, out, 8);
    bmf_check(t, n == 4 && bmf_cstr_eq(out[0], "--control") && bmf_cstr_eq(out[1], "socket") && bmf_cstr_eq(out[2], "--seed") && bmf_cstr_eq(out[3], "3"),
              __FILE__, __LINE__, "spaces separate, runs of them too");
    char b[] = "\t'a b' \"c d\"e '' x ";
    n = bmf_android_split_args(b, out, 8);
    bmf_check(t, n == 4 && bmf_cstr_eq(out[0], "a b") && bmf_cstr_eq(out[1], "c de") && bmf_cstr_eq(out[2], "") && bmf_cstr_eq(out[3], "x"),
              __FILE__, __LINE__, "quotes keep spaces and are removed; '' is an empty argument");
    char c[] = "";
    char d[] = "   ";
    bmf_check(t, bmf_android_split_args(c, out, 8) == 0 && bmf_android_split_args(d, out, 8) == 0, __FILE__, __LINE__, "nothing: no arguments");
    char e[] = "a b c";
    n = bmf_android_split_args(e, out, 2);
    bmf_check(t, n == 2 && bmf_cstr_eq(out[0], "a") && bmf_cstr_eq(out[1], "b"), __FILE__, __LINE__, "at most `capacity`");
    char f[] = "--save \"my file.sav";
    n = bmf_android_split_args(f, out, 8);
    bmf_check(t, n == 2 && bmf_cstr_eq(out[1], "my file.sav"), __FILE__, __LINE__, "an open quote runs to the end");
}
