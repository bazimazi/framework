// Tests for the window/event/gamepad part of platform.h on win32 (task 1A-12): scan code table,
// key names, UTF-16 text decoding, gamepad dead zones, the event queue, and a real (hidden)
// window driven by posted messages.

// Everything but the event queue is win32's here; the Linux tests (X11 task 3-24, Wayland 3-25) are at the end.
#if BMF_OS_WINDOWS
static void test_platform_scancode_table(bmf_test* t) {
    // Every key is reachable, and only the documented aliases map two scan codes to one key.
    i32 sources[BMF_KEY_COUNT];
    bmf_memset(sources, 0, sizeof sources);
    for (u32 scancode = 0; scancode < 512; scancode++) sources[bmf_win32_key_from_scancode(scancode, 0)]++;
    i32 unreachable = 0, aliased = 0;
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        if (sources[k] == 0) unreachable++;
        if (sources[k] > 1) aliased++;
    }
    bmf_check_eq_i64(t, unreachable, 0, __FILE__, __LINE__, "keys without a scan code");
    // PAUSE (0x45, 0x146), PRINT_SCREEN (0x137, 0x54), RIGHT_SHIFT (0x36, 0x136).
    bmf_check_eq_i64(t, aliased, 3, __FILE__, __LINE__, "keys with two scan codes");
    bmf_check_eq_i64(t, sources[BMF_KEY_PAUSE] + sources[BMF_KEY_PRINT_SCREEN] + sources[BMF_KEY_RIGHT_SHIFT], 6, __FILE__, __LINE__, "the aliases");

    static const struct { u32 scancode; u32 virtual_key; bmf_key key; } cases[] = {
        { 0x1E, 'A', BMF_KEY_A },
        { 0x10, 'A', BMF_KEY_Q },             // AZERTY: the key left of W prints A but is still Q
        { 0x11, 'Z', BMF_KEY_W },
        { 0x02, '1', BMF_KEY_1 }, { 0x0B, '0', BMF_KEY_0 },
        { 0x1C, 0x0D, BMF_KEY_ENTER }, { 0x11C, 0x0D, BMF_KEY_KP_ENTER },
        { 0x1D, 0x11, BMF_KEY_LEFT_CTRL }, { 0x11D, 0x11, BMF_KEY_RIGHT_CTRL },
        { 0x38, 0x12, BMF_KEY_LEFT_ALT }, { 0x138, 0x12, BMF_KEY_RIGHT_ALT },
        { 0x48, 0x68, BMF_KEY_KP_8 }, { 0x148, 0x26, BMF_KEY_UP },
        { 0x53, 0x6E, BMF_KEY_KP_DECIMAL }, { 0x153, 0x2E, BMF_KEY_DELETE },
        { 0x35, 0xBF, BMF_KEY_SLASH }, { 0x135, 0x6F, BMF_KEY_KP_DIVIDE },
        { 0x45, WIN32_VK_PAUSE, BMF_KEY_PAUSE }, { 0x145, WIN32_VK_NUMLOCK, BMF_KEY_NUM_LOCK },
        { 0x45, WIN32_VK_NUMLOCK, BMF_KEY_NUM_LOCK },   // the virtual key decides the overlapping codes
        { 0x146, 0x03, BMF_KEY_PAUSE },                 // Ctrl+Pause sends VK_CANCEL
        { 0x137, WIN32_VK_SNAPSHOT, BMF_KEY_PRINT_SCREEN }, { 0x54, WIN32_VK_SNAPSHOT, BMF_KEY_PRINT_SCREEN },
        { 0x56, 0xE2, BMF_KEY_INTL_BACKSLASH },
        { 0x57, 0x7A, BMF_KEY_F11 }, { 0x76, 0x87, BMF_KEY_F24 },
        { 0x15B, 0x5B, BMF_KEY_LEFT_SUPER }, { 0x15D, 0x5D, BMF_KEY_MENU },
        { 0x12A, 0x10, BMF_KEY_NONE },                 // fake Shift around navigation keys
        { 0x00, 0, BMF_KEY_NONE }, { 0x1FF, 0, BMF_KEY_NONE }, { 600, 0, BMF_KEY_NONE },
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        char message[128];
        bmf_fmt_buf(message, (i32)sizeof message, "scan code 0x%x vk 0x%x", cases[c].scancode, cases[c].virtual_key);
        bmf_check_eq_i64(t, bmf_win32_key_from_scancode(cases[c].scancode, cases[c].virtual_key), cases[c].key, __FILE__, __LINE__, message);
    }

    // Names: present, unique, lowercase, and round-trip through bmf_key_from_name.
    b32 names_ok = 1;
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        const char* name = bmf_key_name((bmf_key)k);
        if (!name || bmf_cstr_eq(name, "none") || bmf_key_from_name(bmf_str_from_cstr(name)) != (bmf_key)k) names_ok = 0;
        for (const char* c = name; c && *c; c++) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) names_ok = 0;
    }
    bmf_check(t, names_ok, __FILE__, __LINE__, "every key has a unique lowercase name");
    bmf_check(t, bmf_cstr_eq(bmf_key_name(BMF_KEY_NONE), "none") && bmf_cstr_eq(bmf_key_name((bmf_key)999), "none"), __FILE__, __LINE__, "none name");
    bmf_check_eq_i64(t, bmf_key_from_name(bmf_str_from_cstr("no_such_key")), BMF_KEY_NONE, __FILE__, __LINE__, "unknown name");
    bmf_check_eq_i64(t, bmf_key_from_name(bmf_str_from_cstr("kp_enter")), BMF_KEY_KP_ENTER, __FILE__, __LINE__, "kp_enter by name");
}

static void test_platform_utf16_text(bmf_test* t) {
    static const struct { u16 units[4]; i32 unit_count; u32 expected[4]; i32 expected_count; } cases[] = {
        { { 'a' }, 1, { 'a' }, 1 },
        { { 0x00E9 }, 1, { 0x00E9 }, 1 },
        { { 0xD83D, 0xDE00 }, 2, { 0x1F600 }, 1 },           // surrogate pair
        { { 0xDBFF, 0xDFFF }, 2, { 0x10FFFF }, 1 },          // highest code point
        { { 0xD800, 0xDC00 }, 2, { 0x10000 }, 1 },           // lowest supplementary code point
        { { 0xD83D, 'b' }, 2, { 0xFFFD, 'b' }, 2 },          // high surrogate then a BMP unit
        { { 0xDE00 }, 1, { 0xFFFD }, 1 },                    // lone low surrogate
        { { 0xD83D, 0xD83D, 0xDE00 }, 3, { 0xFFFD, 0x1F600 }, 2 },   // two highs, then a low
        { { 0xD83D }, 1, { 0 }, 0 },                         // waiting for the low surrogate
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        bmf_win32_utf16_decoder decoder = { 0 };
        u32 got[8];
        i32 got_count = 0;
        for (i32 u = 0; u < cases[c].unit_count; u++) got_count += bmf_win32_utf16_feed(&decoder, cases[c].units[u], got + got_count);
        char message[64];
        bmf_fmt_buf(message, (i32)sizeof message, "case %i count", c);
        bmf_check_eq_i64(t, got_count, cases[c].expected_count, __FILE__, __LINE__, message);
        bmf_fmt_buf(message, (i32)sizeof message, "case %i code points", c);
        bmf_check_eq_mem(t, got, cases[c].expected, (i64)cases[c].expected_count * 4, __FILE__, __LINE__, message);
    }
}

static void test_platform_gamepad_dead_zone(bmf_test* t) {
    f32 x = 0.0f, y = 0.0f;
    i32 zone = WIN32_XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    bmf_win32_stick(0, 0, zone, &x, &y);
    bmf_check(t, x == 0.0f && y == 0.0f, __FILE__, __LINE__, "center");
    bmf_win32_stick((i16)(zone - 1), 0, zone, &x, &y);
    bmf_check(t, x == 0.0f && y == 0.0f, __FILE__, __LINE__, "inside the dead zone");
    bmf_win32_stick(5000, 5000, zone, &x, &y);   // |v| = 7071 < 7849: radial, not per axis
    bmf_check(t, x == 0.0f && y == 0.0f, __FILE__, __LINE__, "diagonal inside the radial zone");
    bmf_win32_stick((i16)(zone + 100), 0, zone, &x, &y);
    bmf_check(t, x > 0.0f && x < 0.01f && y == 0.0f, __FILE__, __LINE__, "just outside starts near 0");
    bmf_win32_stick(32767, 0, zone, &x, &y);
    bmf_check(t, x == 1.0f && y == 0.0f, __FILE__, __LINE__, "full right");
    bmf_win32_stick(0, -32768, zone, &x, &y);
    bmf_check(t, x == 0.0f && y == -1.0f, __FILE__, __LINE__, "full down clamps to -1");
    bmf_win32_stick(32767, 32767, zone, &x, &y);
    f32 magnitude = bmf_sqrtf(x * x + y * y);
    bmf_check(t, x == y && magnitude > 0.999f && magnitude < 1.001f, __FILE__, __LINE__, "full diagonal keeps direction, magnitude 1");
    bmf_win32_stick(20000, -10000, zone, &x, &y);
    bmf_check(t, x > 0.0f && y < 0.0f && bmf_fabsf(x + 2.0f * y) < 1e-6f, __FILE__, __LINE__, "direction preserved");
    bmf_check(t, win32_trigger(0) == 0.0f && win32_trigger(WIN32_XINPUT_GAMEPAD_TRIGGER_THRESHOLD) == 0.0f, __FILE__, __LINE__, "trigger threshold");
    bmf_check(t, win32_trigger(255) == 1.0f && win32_trigger(WIN32_XINPUT_GAMEPAD_TRIGGER_THRESHOLD + 1) > 0.0f, __FILE__, __LINE__, "trigger range");
    bmf_gamepad pad;
    bmf_check(t, !bmf_platform_gamepad_get(0, &pad), __FILE__, __LINE__, "no gamepad without a window");
}
#endif

static void platform_drain_events(void) {
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {}
}

static void test_platform_event_queue(bmf_test* t) {
    platform_drain_events();
    i32 dropped_before = bmf_platform_events_dropped();
    for (i32 i = 0; i < BMF_EVENT_QUEUE_CAPACITY + 6; i++) {
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_TEXT;
        event.text.codepoint = (u32)i;
        platform_event_push(&event);
    }
    bmf_check_eq_i64(t, bmf_platform_events_dropped() - dropped_before, 6, __FILE__, __LINE__, "overflow drops the newest");
    i32 popped = 0;
    b32 in_order = 1;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        if (event.type != BMF_EVENT_TEXT || event.text.codepoint != (u32)popped) in_order = 0;
        popped++;
    }
    bmf_check_eq_i64(t, popped, BMF_EVENT_QUEUE_CAPACITY, __FILE__, __LINE__, "queue capacity");
    bmf_check(t, in_order, __FILE__, __LINE__, "FIFO order");
    // Wrap-around: interleaved push/pop keeps order across the ring boundary.
    b32 wrap_ok = 1;
    for (i32 i = 0; i < 3000; i++) {
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_TEXT;
        event.text.codepoint = (u32)i;
        platform_event_push(&event);
        if (!bmf_platform_event_pop(&event) || event.text.codepoint != (u32)i) wrap_ok = 0;
    }
    bmf_check(t, wrap_ok, __FILE__, __LINE__, "ring wrap-around");
}

#if BMF_OS_WINDOWS
// Collects queued events except window bookkeeping (RESIZED, FOCUS_GAINED) into `out`.
static i32 platform_collect_events(bmf_event* out, i32 capacity) {
    i32 count = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        if (event.type == BMF_EVENT_RESIZED || event.type == BMF_EVENT_FOCUS_GAINED) continue;
        // TrackMouseEvent (task B-07) posts WM_MOUSELEAVE by itself when the real cursor is not
        // over the window: leaves are checked on their own (test_platform_window_messages).
        if (event.type == BMF_EVENT_MOUSE_LEAVE) continue;
        if (count < capacity) out[count++] = event;
    }
    return count;
}

static void test_platform_window_messages(bmf_test* t) {
    platform_drain_events();
    bmf_window_desc desc = { "bmf test window", 320, 200, 1, BMF_WINDOW_SYSTEM_DEFAULT };
    bmf_check(t, bmf_platform_window_open(&desc), __FILE__, __LINE__, "open hidden window");
    HWND hwnd = (HWND)bmf_platform_window_native();
    bmf_window_size size = bmf_platform_window_size();
    bmf_check(t, hwnd != 0 && size.dpi_scale > 0.0f, __FILE__, __LINE__, "native handle and DPI scale");
    bmf_check_eq_i64(t, size.width, (i64)(320 * size.dpi_scale + 0.5f), __FILE__, __LINE__, "client width is logical size times DPI scale");
    bmf_check_eq_i64(t, size.height, (i64)(200 * size.dpi_scale + 0.5f), __FILE__, __LINE__, "client height");
    bmf_platform_poll_events();
    platform_drain_events();

    // Keyboard lParam: repeat count 1 | scan code << 16 | extended << 24 | (key up: bits 30, 31).
    LPARAM f5_down = 1 | (0x3F << 16);
    LPARAM up_down = 1 | (0x48 << 16) | (1 << 24);
    LPARAM f5_up = (LPARAM)(1 | (0x3F << 16) | (1u << 30) | (1u << 31));
    PostMessageW(hwnd, WIN32_WM_KEYDOWN, 0x74, f5_down);
    PostMessageW(hwnd, WIN32_WM_KEYDOWN, 0x74, f5_down | (1 << 30));   // auto-repeat
    PostMessageW(hwnd, WIN32_WM_KEYDOWN, 0x26, up_down);
    PostMessageW(hwnd, WIN32_WM_CHAR, 0xD83D, 1);
    PostMessageW(hwnd, WIN32_WM_CHAR, 0xDE00, 1);
    PostMessageW(hwnd, WIN32_WM_CHAR, 0x0D, 1);                       // Enter: a key, not text
    PostMessageW(hwnd, WIN32_WM_KEYUP, 0x74, f5_up);
    PostMessageW(hwnd, WIN32_WM_KEYUP, 0x74, f5_up);                  // second release: ignored
    PostMessageW(hwnd, WIN32_WM_LBUTTONDOWN, 1, 10 | (20 << 16));
    PostMessageW(hwnd, WIN32_WM_MOUSEMOVE, 1, 30 | (40 << 16));
    PostMessageW(hwnd, WIN32_WM_MOUSEWHEEL, (WPARAM)(u32)(-240 << 16), 0);
    PostMessageW(hwnd, WIN32_WM_KILLFOCUS, 0, 0);                     // releases UP and the left button
    PostMessageW(hwnd, WIN32_WM_CLOSE, 0, 0);
    bmf_platform_poll_events();

    bmf_event events[32];
    i32 count = platform_collect_events(events, 32);
    static const struct { bmf_event_type type; i32 value; } expected[] = {
        { BMF_EVENT_KEY_DOWN, BMF_KEY_F5 }, { BMF_EVENT_KEY_DOWN, BMF_KEY_F5 }, { BMF_EVENT_KEY_DOWN, BMF_KEY_UP },
        { BMF_EVENT_TEXT, 0x1F600 }, { BMF_EVENT_KEY_UP, BMF_KEY_F5 },
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_LEFT }, { BMF_EVENT_MOUSE_MOVE, 30 }, { BMF_EVENT_MOUSE_WHEEL, -2 },
        { BMF_EVENT_KEY_UP, BMF_KEY_UP }, { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_LEFT }, { BMF_EVENT_FOCUS_LOST, 0 },
        { BMF_EVENT_CLOSE_REQUESTED, 0 },
    };
    i32 expected_count = (i32)(sizeof expected / sizeof expected[0]);
    bmf_check_eq_i64(t, count, expected_count, __FILE__, __LINE__, "event count");
    for (i32 i = 0; i < count && i < expected_count; i++) {
        const bmf_event* e = &events[i];
        i32 value = 0;
        switch (e->type) {
        case BMF_EVENT_KEY_DOWN: case BMF_EVENT_KEY_UP: value = (i32)e->key.key; break;
        case BMF_EVENT_TEXT: value = (i32)e->text.codepoint; break;
        case BMF_EVENT_MOUSE_BUTTON_DOWN: case BMF_EVENT_MOUSE_BUTTON_UP: value = (i32)e->mouse.button; break;
        case BMF_EVENT_MOUSE_MOVE: value = (i32)e->position.x; break;
        case BMF_EVENT_MOUSE_WHEEL: value = (i32)e->delta.y; break;
        default: break;
        }
        char message[96];
        bmf_fmt_buf(message, (i32)sizeof message, "event %i: type %i value %i", i, (i32)e->type, value);
        bmf_check(t, e->type == expected[i].type && value == expected[i].value, __FILE__, __LINE__, message);
    }
    bmf_check(t, count > 1 && !events[0].key.repeat && events[1].key.repeat, __FILE__, __LINE__, "repeat flag");
    bmf_check(t, count > 6 && events[6].position.y == 40.0f, __FILE__, __LINE__, "mouse y");

    // WM_MOUSELEAVE (armed by TrackMouseEvent on a move): one MOUSE_LEAVE and nothing else.
    platform_drain_events();
    PostMessageW(hwnd, WIN32_WM_MOUSELEAVE, 0, 0);
    bmf_platform_poll_events();
    i32 leaves = 0, others = 0;
    bmf_event popped;
    while (bmf_platform_event_pop(&popped)) {
        if (popped.type == BMF_EVENT_MOUSE_LEAVE) leaves++;
        else if (popped.type != BMF_EVENT_RESIZED && popped.type != BMF_EVENT_FOCUS_GAINED) others++;
    }
    bmf_check(t, leaves == 1 && others == 0, __FILE__, __LINE__, "WM_MOUSELEAVE is one MOUSE_LEAVE");

    // DPI change: the scale follows wParam, the window takes the suggested rectangle.
    RECT window_rect;
    GetWindowRect(hwnd, &window_rect);
    RECT suggested = { window_rect.left, window_rect.top, window_rect.left + 900, window_rect.top + 700 };
    // Sent, not posted: Windows refuses to post system messages whose lParam is a pointer.
    SendMessageW(hwnd, WIN32_WM_DPICHANGED, 144 | (144 << 16), (LPARAM)&suggested);
    bmf_event event;
    b32 saw_resize = 0;
    while (bmf_platform_event_pop(&event)) if (event.type == BMF_EVENT_RESIZED && event.size.dpi_scale == 1.5f) saw_resize = 1;
    bmf_check(t, saw_resize, __FILE__, __LINE__, "RESIZED with dpi_scale 1.5");
    GetWindowRect(hwnd, &window_rect);
    bmf_check_eq_i64(t, window_rect.right - window_rect.left, 900, __FILE__, __LINE__, "suggested width applied");

    // Borderless fullscreen covers the monitor and restores the window; a hidden window stays hidden.
    bmf_window_size before = bmf_platform_window_size();
    bmf_platform_window_set_fullscreen(1);
    MONITORINFO monitor;
    bmf_memset(&monitor, 0, sizeof monitor);
    monitor.cbSize = sizeof monitor;
    GetMonitorInfoW(MonitorFromWindow(hwnd, WIN32_MONITOR_DEFAULTTONEAREST), &monitor);
    bmf_window_size full = bmf_platform_window_size();
    bmf_check(t, bmf_platform_window_is_fullscreen(), __FILE__, __LINE__, "is fullscreen");
    bmf_check_eq_i64(t, full.width, monitor.rcMonitor.right - monitor.rcMonitor.left, __FILE__, __LINE__, "fullscreen width = monitor");
    bmf_check_eq_i64(t, full.height, monitor.rcMonitor.bottom - monitor.rcMonitor.top, __FILE__, __LINE__, "fullscreen height = monitor");
    bmf_platform_window_set_fullscreen(0);
    bmf_window_size after = bmf_platform_window_size();
    bmf_check(t, !bmf_platform_window_is_fullscreen(), __FILE__, __LINE__, "back to windowed");
    bmf_check(t, after.width == before.width && after.height == before.height, __FILE__, __LINE__, "windowed size restored");
    bmf_check(t, (GetWindowLongPtrW(hwnd, WIN32_GWL_STYLE) & WIN32_WS_VISIBLE) == 0, __FILE__, __LINE__, "still hidden");

    // Minimize and restore: SUSPENDED then RESUMED. Sent synchronously, so no window has to be shown.
    SendMessageW(hwnd, WIN32_WM_SIZE, WIN32_SIZE_MINIMIZED, 0);
    SendMessageW(hwnd, WIN32_WM_SIZE, WIN32_SIZE_MINIMIZED, 0);
    SendMessageW(hwnd, WIN32_WM_SIZE, WIN32_SIZE_RESTORED, (LPARAM)(after.width | (after.height << 16)));
    count = platform_collect_events(events, 32);
    bmf_check(t, count == 2 && events[0].type == BMF_EVENT_SUSPENDED && events[1].type == BMF_EVENT_RESUMED, __FILE__, __LINE__, "suspend/resume once each");

    bmf_platform_window_close();
    bmf_check(t, bmf_platform_window_native() == 0 && bmf_platform_window_size().width == 0, __FILE__, __LINE__, "closed");
    platform_drain_events();
    // A second window after closing the first (the class is registered once).
    bmf_check(t, bmf_platform_window_open(&desc), __FILE__, __LINE__, "reopen");
    bmf_platform_window_close();
    platform_drain_events();
}
#endif

#if BMF_OS_LINUX
// Linux (task 3-24): the evdev key table shared by X11 and Wayland, UTF-8 text, the Xft.dpi
// parser, touch slots, and a real X11 window driven by synthetic events.
static void test_platform_evdev_key_table(bmf_test* t) {
    // Every key is reachable from exactly one evdev code: the same set as win32's scan codes
    // (all keys; win32 has three aliases from its scan code overlaps, evdev has none).
    i32 sources[BMF_KEY_COUNT];
    bmf_memset(sources, 0, sizeof sources);
    for (u32 code = 0; code < 256; code++) sources[bmf_linux_key_from_evdev(code)]++;
    i32 unreachable = 0, aliased = 0;
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        if (sources[k] == 0) unreachable++;
        if (sources[k] > 1) aliased++;
    }
    bmf_check_eq_i64(t, unreachable, 0, __FILE__, __LINE__, "keys without an evdev code");
    bmf_check_eq_i64(t, aliased, 0, __FILE__, __LINE__, "keys with two evdev codes");
    // Codes 1..88 are the AT set-1 scan codes (the kernel's definition): the same key as win32's
    // table at the same number, except 0x54 (win32: Alt+PrintScreen; evdev 84 is unused).
    static const struct { u32 code; bmf_key key; } cases[] = {
        { 30, BMF_KEY_A }, { 16, BMF_KEY_Q }, { 17, BMF_KEY_W },   // positional: AZERTY's A key is still Q
        { 2, BMF_KEY_1 }, { 11, BMF_KEY_0 }, { 1, BMF_KEY_ESCAPE },
        { 28, BMF_KEY_ENTER }, { 96, BMF_KEY_KP_ENTER }, { 29, BMF_KEY_LEFT_CTRL }, { 97, BMF_KEY_RIGHT_CTRL },
        { 56, BMF_KEY_LEFT_ALT }, { 100, BMF_KEY_RIGHT_ALT }, { 72, BMF_KEY_KP_8 }, { 103, BMF_KEY_UP },
        { 83, BMF_KEY_KP_DECIMAL }, { 111, BMF_KEY_DELETE }, { 53, BMF_KEY_SLASH }, { 98, BMF_KEY_KP_DIVIDE },
        { 119, BMF_KEY_PAUSE }, { 69, BMF_KEY_NUM_LOCK }, { 99, BMF_KEY_PRINT_SCREEN }, { 86, BMF_KEY_INTL_BACKSLASH },
        { 87, BMF_KEY_F11 }, { 88, BMF_KEY_F12 }, { 183, BMF_KEY_F13 }, { 194, BMF_KEY_F24 },
        { 125, BMF_KEY_LEFT_SUPER }, { 126, BMF_KEY_RIGHT_SUPER }, { 127, BMF_KEY_MENU }, { 54, BMF_KEY_RIGHT_SHIFT },
        { 0, BMF_KEY_NONE }, { 84, BMF_KEY_NONE }, { 113, BMF_KEY_NONE }, { 117, BMF_KEY_NONE },   // KEY_MUTE, KEY_KPEQUAL
        { 255, BMF_KEY_NONE }, { 256, BMF_KEY_NONE }, { 0xFFFFFFF8u, BMF_KEY_NONE },               // X keycode 0 minus 8 wraps
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        char message[64];
        bmf_fmt_buf(message, (i32)sizeof message, "evdev code %u", cases[c].code);
        bmf_check_eq_i64(t, bmf_linux_key_from_evdev(cases[c].code), cases[c].key, __FILE__, __LINE__, message);
    }

    // UTF-8: valid sequences of every length, and every kind of invalid byte as U+FFFD.
    static const struct { const char* bytes; i32 len; u32 expected[4]; i32 expected_count; } texts[] = {
        { "a", 1, { 'a' }, 1 },
        { "\xC3\xA9", 2, { 0xE9 }, 1 },
        { "\xE2\x82\xAC", 3, { 0x20AC }, 1 },
        { "\xF0\x9F\x98\x80", 4, { 0x1F600 }, 1 },
        { "\xF4\x8F\xBF\xBF", 4, { 0x10FFFF }, 1 },
        { "\xC0\xAF", 2, { 0xFFFD, 0xFFFD }, 2 },                           // overlong lead byte
        { "\xE0\x80\xAF", 3, { 0xFFFD, 0xFFFD, 0xFFFD }, 3 },               // overlong 3-byte form
        { "\xED\xA0\x80", 3, { 0xFFFD, 0xFFFD, 0xFFFD }, 3 },               // a surrogate
        { "\xF4\x90\x80\x80", 4, { 0xFFFD, 0xFFFD, 0xFFFD, 0xFFFD }, 4 },   // above U+10FFFF
        { "\xE2\x82", 2, { 0xFFFD, 0xFFFD }, 2 },                           // truncated
        { "\xC3" "b", 2, { 0xFFFD, 'b' }, 2 },                              // continuation byte missing
    };
    for (i32 c = 0; c < (i32)(sizeof texts / sizeof texts[0]); c++) {
        u32 got[8];
        i32 got_count = 0;
        for (i32 at = 0; at < texts[c].len && got_count < 8;) got[got_count++] = bmf_linux_utf8_next(texts[c].bytes, texts[c].len, &at);
        char message[64];
        bmf_fmt_buf(message, (i32)sizeof message, "UTF-8 case %i", c);
        b32 same = got_count == texts[c].expected_count;
        for (i32 i = 0; same && i < got_count; i++) same = got[i] == texts[c].expected[i];
        bmf_check(t, same, __FILE__, __LINE__, message);
    }

    // Xft.dpi from the resource string.
    bmf_check(t, bmf_linux_x11_dpi(0) == 96.0f && bmf_linux_x11_dpi("") == 96.0f, __FILE__, __LINE__, "no resources: 96");
    bmf_check(t, bmf_linux_x11_dpi("Xft.antialias:\t1\nXft.dpi:\t144\nXft.hinting:\t1\n") == 144.0f, __FILE__, __LINE__, "Xft.dpi 144");
    bmf_check(t, bmf_linux_x11_dpi("Xft.dpi: 120.5") == 120.5f, __FILE__, __LINE__, "Xft.dpi 120.5");
    bmf_check(t, bmf_linux_x11_dpi("Xft.dpi:\tlarge\n") == 96.0f && bmf_linux_x11_dpi("Xft.dpi:\t5\n") == 96.0f, __FILE__, __LINE__, "not a usable number: 96");
    bmf_check(t, bmf_linux_x11_dpi("XXft.dpi:\t144\n") == 96.0f, __FILE__, __LINE__, "only at a line start");

    // Touch slots: ten contacts, the eleventh ignored, an ended slot reused, focus loss releases.
    platform_drain_events();
    for (u32 id = 100; id < 111; id++) linux_input_touch(BMF_EVENT_POINTER_DOWN, id, (f32)id, 2.0f);
    linux_input_touch(BMF_EVENT_POINTER_MOVE, 103, 7.0f, 8.0f);
    linux_input_touch(BMF_EVENT_POINTER_MOVE, 110, 7.0f, 8.0f);   // the ignored eleventh
    linux_input_touch(BMF_EVENT_POINTER_UP, 102, 9.0f, 9.0f);
    linux_input_touch(BMF_EVENT_POINTER_DOWN, 111, 5.0f, 5.0f);   // takes slot 2
    linux_window.focused = 1;
    linux_input_focus(0);
    bmf_event events[32];
    i32 count = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) if (count < 32) events[count++] = event;
    bmf_check_eq_i64(t, count, 10 + 1 + 1 + 1 + 10 + 1, __FILE__, __LINE__, "touch event count");
    b32 downs = 1;
    for (i32 i = 0; i < 10 && i < count; i++) downs &= events[i].type == BMF_EVENT_POINTER_DOWN && events[i].pointer.slot == i && events[i].pointer.x == (f32)(100 + i);
    bmf_check(t, downs, __FILE__, __LINE__, "ten downs in slots 0..9");
    bmf_check(t, count > 12 && events[10].type == BMF_EVENT_POINTER_MOVE && events[10].pointer.slot == 3 && events[10].pointer.y == 8.0f, __FILE__, __LINE__, "move in slot 3");
    bmf_check(t, count > 12 && events[11].type == BMF_EVENT_POINTER_UP && events[11].pointer.slot == 2, __FILE__, __LINE__, "up in slot 2");
    bmf_check(t, count > 12 && events[12].type == BMF_EVENT_POINTER_DOWN && events[12].pointer.slot == 2 && events[12].pointer.kind == BMF_POINTER_TOUCH, __FILE__, __LINE__, "slot 2 reused");
    b32 released = 1;
    for (i32 i = 13; i < 23 && i < count; i++) released &= events[i].type == BMF_EVENT_POINTER_UP;
    bmf_check(t, released && count == 24 && events[23].type == BMF_EVENT_FOCUS_LOST, __FILE__, __LINE__, "focus loss releases all ten, then FOCUS_LOST");
    linux_window_reset();
}

// The X11 window test's own Xlib calls (the runtime does not need them).
typedef struct x11_test_api {
    i32 (*XSetInputFocus)(x11_display* display, x11_xid window, i32 revert_to, x11_xid time);
    i32 (*XResizeWindow)(x11_display* display, x11_xid window, u32 width, u32 height);
    i32 (*XUnmapWindow)(x11_display* display, x11_xid window);
    i32 (*XDisplayKeycodes)(x11_display* display, i32* min, i32* max);
    x11_xid* (*XGetKeyboardMapping)(x11_display* display, u8 first, i32 count, i32* per_keycode);
    i32 (*XChangeKeyboardMapping)(x11_display* display, i32 first, i32 per_keycode, x11_xid* keysyms, i32 count);
    i32 (*XFree)(void* data);
    i32 (*XTestQueryExtension)(x11_display* display, i32* event, i32* error, i32* major, i32* minor);
    i32 (*XTestFakeKeyEvent)(x11_display* display, u32 keycode, i32 is_press, u64 delay);
    i32 (*XTestFakeRelativeMotionEvent)(x11_display* display, i32 dx, i32 dy, u64 delay);
} x11_test_api;

// The window manager answers asynchronously (map, focus, size): poll until the window's state
// reaches the goal or `ms` pass, counting the events popped meanwhile by type. Returns 1 when
// the goal was reached.
typedef enum x11_test_goal {
    X11_TEST_MAPPED, X11_TEST_UNMAPPED, X11_TEST_FOCUSED, X11_TEST_SIZE, X11_TEST_LARGER, X11_TEST_QUIET,
} x11_test_goal;
static i32 x11_test_counts[BMF_EVENT_TYPE_COUNT];

static b32 x11_test_until(x11_test_goal goal, i32 width, i32 height, i32 ms) {
    i64 start = bmf_platform_time_ns(), last_event = start;
    for (;;) {
        bmf_platform_poll_events();
        bmf_event event;
        i64 now = bmf_platform_time_ns();
        while (bmf_platform_event_pop(&event)) { x11_test_counts[event.type]++; last_event = now; }
        b32 reached = 0;
        switch (goal) {
        case X11_TEST_MAPPED: reached = linux_x11.mapped; break;
        case X11_TEST_UNMAPPED: reached = !linux_x11.mapped; break;
        case X11_TEST_FOCUSED: reached = linux_window.focused; break;
        case X11_TEST_SIZE: reached = linux_window.size.width == width && linux_window.size.height == height; break;
        case X11_TEST_LARGER: reached = linux_window.size.width > width && linux_window.size.height > height; break;
        case X11_TEST_QUIET: reached = now - last_event > (i64)width * 1000000; break;   // no event for `width` ms
        }
        if (reached) return 1;
        if (now - start > (i64)ms * 1000000) return 0;
        bmf_platform_sleep_ns(2000000);
    }
}

// Syncs with the server, then polls: every event the requests caused is queued after XSync.
static i32 x11_test_collect(bmf_event* out, i32 capacity) {
    linux_x11.api.XSync(linux_x11.display, 0);
    bmf_platform_poll_events();
    i32 count = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        // Window bookkeeping, and pointer motion the desktop's real pointer may cause meanwhile.
        if (event.type == BMF_EVENT_RESIZED || event.type == BMF_EVENT_FOCUS_GAINED) continue;
        if (event.type == BMF_EVENT_MOUSE_MOVE && !(event.position.x == 30.0f && event.position.y == 40.0f)) continue;
        if (event.type == BMF_EVENT_MOUSE_DELTA) continue;
        if (event.type == BMF_EVENT_MOUSE_LEAVE) continue;   // real pointer crossings; leaves are checked on their own (task B-07)
        if (count < capacity) out[count++] = event;
    }
    return count;
}

static void x11_test_send_button(u32 button, b32 down, i32 x, i32 y) {
    x11_event event;
    bmf_memset(&event, 0, sizeof event);
    event.button.type = down ? X11_BUTTON_PRESS : X11_BUTTON_RELEASE;
    event.button.window = linux_x11.window;
    event.button.root = linux_x11.root;
    event.button.x = x;
    event.button.y = y;
    event.button.keycode = button;
    event.button.same_screen = 1;
    linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, down ? X11_BUTTON_PRESS_MASK : X11_BUTTON_RELEASE_MASK, &event);
}

static void x11_test_send_key(u32 keycode, b32 down) {
    x11_event event;
    bmf_memset(&event, 0, sizeof event);
    event.key.type = down ? X11_KEY_PRESS : X11_KEY_RELEASE;
    event.key.window = linux_x11.window;
    event.key.root = linux_x11.root;
    event.key.keycode = keycode;
    event.key.same_screen = 1;
    linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, down ? X11_KEY_PRESS_MASK : X11_KEY_RELEASE_MASK, &event);
}

// EnterNotify or LeaveNotify at (x, y) with crossing `mode` (task B-07).
static void x11_test_send_crossing(b32 enter, i32 mode, i32 x, i32 y) {
    x11_event event;
    bmf_memset(&event, 0, sizeof event);
    event.crossing.type = enter ? X11_ENTER_NOTIFY : X11_LEAVE_NOTIFY;
    event.crossing.window = linux_x11.window;
    event.crossing.root = linux_x11.root;
    event.crossing.x = x;
    event.crossing.y = y;
    event.crossing.mode = mode;
    event.crossing.same_screen = 1;
    linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, enter ? X11_ENTER_WINDOW_MASK : X11_LEAVE_WINDOW_MASK, &event);
}

// Counts the MOUSE_LEAVE events and the MOUSE_MOVEs to (30, 40) the sent requests caused.
static void x11_test_count_crossings(i32* leaves, i32* enters) {
    linux_x11.api.XSync(linux_x11.display, 0);
    bmf_platform_poll_events();
    *leaves = *enters = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        if (event.type == BMF_EVENT_MOUSE_LEAVE) (*leaves)++;
        if (event.type == BMF_EVENT_MOUSE_MOVE && event.position.x == 30.0f && event.position.y == 40.0f) (*enters)++;
    }
}

static i32 x11_test_event_value(const bmf_event* e) {
    switch (e->type) {
    case BMF_EVENT_KEY_DOWN: case BMF_EVENT_KEY_UP: return (i32)e->key.key;
    case BMF_EVENT_TEXT: return (i32)e->text.codepoint;
    case BMF_EVENT_MOUSE_BUTTON_DOWN: case BMF_EVENT_MOUSE_BUTTON_UP: return (i32)e->mouse.button;
    case BMF_EVENT_MOUSE_MOVE: return (i32)e->position.x;
    case BMF_EVENT_MOUSE_WHEEL: return (i32)(e->delta.x * 10.0f + e->delta.y);
    default: return 0;
    }
}

typedef struct x11_test_expect { bmf_event_type type; i32 value; } x11_test_expect;

static void x11_test_check(bmf_test* t, const char* phase, const bmf_event* events, i32 count, const x11_test_expect* expected, i32 expected_count) {
    char message[512];
    i32 length = bmf_fmt_buf(message, (i32)sizeof message, "%s: %i events, expected %i; got (type:value)", phase, count, expected_count);
    for (i32 i = 0; i < count && length < (i32)sizeof message - 24; i++)
        length += bmf_fmt_buf(message + length, (i32)sizeof message - length, " %i:%i", (i32)events[i].type, x11_test_event_value(&events[i]));
    bmf_check(t, count == expected_count, __FILE__, __LINE__, message);
    for (i32 i = 0; i < count && i < expected_count; i++) {
        i32 value = x11_test_event_value(&events[i]);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: event %i: type %i value %i (expected type %i value %i)", phase, i, (i32)events[i].type, value,
                    (i32)expected[i].type, expected[i].value);
        bmf_check(t, events[i].type == expected[i].type && value == expected[i].value, __FILE__, __LINE__, message);
    }
}

static void test_platform_window_x11(bmf_test* t) {
    platform_drain_events();
    bmf_window_desc desc = { "bmf test window", 320, 200, 0, BMF_WINDOW_SYSTEM_X11 };
    if (!bmf_platform_window_open(&desc)) {
        // No X server (D-04: optional, skipped loudly); WSLg always has one.
        char note[320];
        bmf_fmt_buf(note, (i32)sizeof note, "skipped: %s", bmf_platform_window_failure());
        bmf_test_note(t, note);
        bmf_check(t, bmf_str_starts_with(bmf_str_from_cstr(bmf_platform_window_failure()), bmf_str_from_cstr("no X display")) ||
                     bmf_str_starts_with(bmf_str_from_cstr(bmf_platform_window_failure()), bmf_str_from_cstr("libX11.so.6 could not")),
                  __FILE__, __LINE__, bmf_platform_window_failure());
        return;
    }
    i64 errors_before = linux_x11.protocol_errors;
    const bmf_linux_native_window* native = (const bmf_linux_native_window*)bmf_platform_window_native();
    bmf_check(t, native && native->kind == BMF_LINUX_WINDOW_KIND_X11 && native->display == linux_x11.display && native->x11_window == linux_x11.window,
              __FILE__, __LINE__, "native handle: X11 display and window");
    // Mapped within open's 1 s wait, or soon after when the window manager is busy (the windows
    // of earlier tests closing).
    b32 mapped_at_open = linux_x11.mapped;
    bmf_check(t, bmf_cstr_eq(bmf_platform_window_system(), "x11") && x11_test_until(X11_TEST_MAPPED, 0, 0, 5000), __FILE__, __LINE__, "x11, mapped");
    bmf_window_size size = bmf_platform_window_size();
    bmf_check(t, size.dpi_scale > 0.0f && size.width == (i32)(320.0f * size.dpi_scale + 0.5f) && size.height == (i32)(200.0f * size.dpi_scale + 0.5f),
              __FILE__, __LINE__, "client size is logical size times the DPI scale");

    x11_test_api x;
    bmf_memset(&x, 0, sizeof x);
    bmf_library xtst = bmf_platform_library_load("libXtst.so.6");
    struct { void** slot; bmf_library lib; const char* name; } symbols[] = {
        { (void**)&x.XSetInputFocus, linux_x11.lib_x11, "XSetInputFocus" }, { (void**)&x.XResizeWindow, linux_x11.lib_x11, "XResizeWindow" },
        { (void**)&x.XUnmapWindow, linux_x11.lib_x11, "XUnmapWindow" }, { (void**)&x.XDisplayKeycodes, linux_x11.lib_x11, "XDisplayKeycodes" },
        { (void**)&x.XGetKeyboardMapping, linux_x11.lib_x11, "XGetKeyboardMapping" },
        { (void**)&x.XChangeKeyboardMapping, linux_x11.lib_x11, "XChangeKeyboardMapping" }, { (void**)&x.XFree, linux_x11.lib_x11, "XFree" },
        { (void**)&x.XTestQueryExtension, xtst, "XTestQueryExtension" }, { (void**)&x.XTestFakeKeyEvent, xtst, "XTestFakeKeyEvent" },
        { (void**)&x.XTestFakeRelativeMotionEvent, xtst, "XTestFakeRelativeMotionEvent" },
    };
    for (i32 i = 0; i < (i32)(sizeof symbols / sizeof symbols[0]); i++) *symbols[i].slot = symbols[i].lib ? bmf_platform_library_symbol(symbols[i].lib, symbols[i].name) : 0;
    b32 have_x11 = x.XSetInputFocus && x.XResizeWindow && x.XUnmapWindow && x.XDisplayKeycodes && x.XGetKeyboardMapping && x.XChangeKeyboardMapping && x.XFree;
    bmf_check(t, have_x11, __FILE__, __LINE__, "libX11 test functions");
    if (!have_x11) { bmf_platform_window_close(); return; }
    i32 xtest_event = 0, xtest_error = 0, xtest_major = 0, xtest_minor = 0;
    b32 xtest = x.XTestQueryExtension && x.XTestFakeKeyEvent && x.XTestFakeRelativeMotionEvent &&
                x.XTestQueryExtension(linux_x11.display, &xtest_event, &xtest_error, &xtest_major, &xtest_minor);

    // Keyboard focus: the window manager gives it after the map (and may set it again: wait until
    // no event came for 200 ms); asked for when it did not.
    if (!x11_test_until(X11_TEST_FOCUSED, 0, 0, 2000)) {
        x.XSetInputFocus(linux_x11.display, linux_x11.window, 2 /* RevertToParent */, 0 /* CurrentTime */);
        x11_test_until(X11_TEST_FOCUSED, 0, 0, 1000);
    }
    x11_test_until(X11_TEST_QUIET, 200, 0, 2000);
    bmf_event events[64];
    // The event pump's cost with nothing pending (XPending: a flush and a non-blocking read).
    i64 pump_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 2000; i++) bmf_platform_poll_events();
    i64 pump_ns = (bmf_platform_time_ns() - pump_start) / 2000;
    platform_drain_events();
    b32 focused = linux_window.focused;
    b32 keys_by_xtest = xtest && focused;   // XTest keys reach the focused window; else XSendEvent

    // Two unused keycodes get keysyms for U+1F600 (a Unicode keysym) and U+00E9 (Latin-1), so the
    // text check does not depend on the server's keyboard layout. Restored afterwards.
    i32 min_keycode = 0, max_keycode = 0;
    x.XDisplayKeycodes(linux_x11.display, &min_keycode, &max_keycode);
    i32 spare[2] = { 0, 0 }, spare_count = 0;
    for (i32 keycode = max_keycode; keycode >= min_keycode && spare_count < 2; keycode--) {
        if (bmf_linux_key_from_evdev((u32)(keycode - 8)) != BMF_KEY_NONE) continue;
        i32 per_keycode = 0;
        x11_xid* syms = x.XGetKeyboardMapping(linux_x11.display, (u8)keycode, 1, &per_keycode);
        b32 unused = 1;
        for (i32 s = 0; syms && s < per_keycode; s++) if (syms[s]) unused = 0;
        if (syms) x.XFree(syms);
        if (unused) spare[spare_count++] = keycode;
    }
    bmf_check_eq_i64(t, spare_count, 2, __FILE__, __LINE__, "two unused keycodes for the text check");
    x11_xid emoji = 0x0101F600, e_acute = 0xE9, none_sym = 0;
    if (spare_count == 2) {
        x.XChangeKeyboardMapping(linux_x11.display, spare[0], 1, &emoji, 1);
        x.XChangeKeyboardMapping(linux_x11.display, spare[1], 1, &e_acute, 1);
        linux_x11.api.XSync(linux_x11.display, 0);
        bmf_platform_poll_events();   // MappingNotify: the client's keymap is refreshed
        platform_drain_events();
    }

    // Keys. F5 held: the server's own auto-repeat (XkbSetDetectableAutoRepeat: presses of the held
    // key, no releases between them) within 1.5 s, else a sent second press stands for it.
    u32 f5 = 63 + 8, up = 103 + 8, enter = 28 + 8;
    if (keys_by_xtest) x.XTestFakeKeyEvent(linux_x11.display, f5, 1, 0);
    else x11_test_send_key(f5, 1);
    i32 count = x11_test_collect(events, 64);
    i32 repeats = 0, ups = 0;
    i64 repeat_deadline = bmf_platform_time_ns() + 1500000000ll;
    while (keys_by_xtest && repeats < 2 && bmf_platform_time_ns() < repeat_deadline) {
        bmf_platform_sleep_ns(10000000);
        bmf_event repeat_events[64];
        i32 repeat_count = x11_test_collect(repeat_events, 64);
        for (i32 i = 0; i < repeat_count; i++) {
            repeats += repeat_events[i].type == BMF_EVENT_KEY_DOWN && repeat_events[i].key.key == BMF_KEY_F5 && repeat_events[i].key.repeat;
            ups += repeat_events[i].type != BMF_EVENT_KEY_DOWN;
        }
    }
    b32 server_repeat = repeats >= 2;
    if (!server_repeat) {
        x11_test_send_key(f5, 1);
        bmf_event repeat_events[64];
        i32 repeat_count = x11_test_collect(repeat_events, 64);
        for (i32 i = 0; i < repeat_count; i++) repeats += repeat_events[i].type == BMF_EVENT_KEY_DOWN && repeat_events[i].key.key == BMF_KEY_F5 && repeat_events[i].key.repeat;
    }
    bmf_check(t, count == 1 && events[0].type == BMF_EVENT_KEY_DOWN && events[0].key.key == BMF_KEY_F5 && !events[0].key.repeat, __FILE__, __LINE__, "F5 down, not a repeat");
    bmf_check(t, repeats >= 1 && ups == 0, __FILE__, __LINE__, "F5 repeats: KEY_DOWN with repeat 1, no KEY_UP between");

    // Then Up down, the two text keys, Enter (a key, not text), F5 up, F5 up again (ignored).
    // X keycodes are evdev codes + 8.
    struct { u32 keycode; b32 down; } presses[] = {
        { up, 1 }, { (u32)spare[0], 1 }, { (u32)spare[0], 0 }, { (u32)spare[1], 1 }, { (u32)spare[1], 0 },
        { enter, 1 }, { enter, 0 }, { f5, 0 }, { f5, 0 },
    };
    for (i32 i = 0; i < (i32)(sizeof presses / sizeof presses[0]); i++) {
        if (!presses[i].keycode) continue;
        if (keys_by_xtest) x.XTestFakeKeyEvent(linux_x11.display, presses[i].keycode, presses[i].down, 0);
        else x11_test_send_key(presses[i].keycode, presses[i].down);
    }
    count = x11_test_collect(events, 64);
    static const x11_test_expect keys[] = {
        { BMF_EVENT_KEY_DOWN, BMF_KEY_UP }, { BMF_EVENT_TEXT, 0x1F600 }, { BMF_EVENT_TEXT, 0xE9 },
        { BMF_EVENT_KEY_DOWN, BMF_KEY_ENTER }, { BMF_EVENT_KEY_UP, BMF_KEY_ENTER }, { BMF_EVENT_KEY_UP, BMF_KEY_F5 },
    };
    x11_test_check(t, "keys", events, count, keys, (i32)(sizeof keys / sizeof keys[0]));
    bmf_check(t, count > 0 && !events[0].key.repeat, __FILE__, __LINE__, "Up is not a repeat");

    // Mouse: left down at (10, 20), a move to (30, 40), the wheel's four directions, the side
    // buttons (XSendEvent: X delivers XTest pointer input to the window under the pointer, which
    // on Xwayland is wherever the desktop's real pointer is), then raw motion (XTest).
    x11_test_send_button(1, 1, 10, 20);
    x11_event motion;
    bmf_memset(&motion, 0, sizeof motion);
    motion.motion.type = X11_MOTION_NOTIFY;
    motion.motion.window = linux_x11.window;
    motion.motion.root = linux_x11.root;
    motion.motion.x = 30;
    motion.motion.y = 40;
    motion.motion.same_screen = 1;
    linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, X11_POINTER_MOTION_MASK, &motion);
    x11_test_send_button(5, 1, 30, 40);
    x11_test_send_button(5, 0, 30, 40);   // wheel releases: nothing
    x11_test_send_button(4, 1, 30, 40);
    x11_test_send_button(6, 1, 30, 40);
    x11_test_send_button(7, 1, 30, 40);
    x11_test_send_button(8, 1, 30, 40);
    x11_test_send_button(8, 0, 30, 40);
    x11_test_send_button(9, 1, 30, 40);
    x11_test_send_button(9, 0, 30, 40);
    count = x11_test_collect(events, 64);
    static const x11_test_expect mouse[] = {
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_LEFT }, { BMF_EVENT_MOUSE_MOVE, 30 },
        { BMF_EVENT_MOUSE_WHEEL, -1 }, { BMF_EVENT_MOUSE_WHEEL, 1 }, { BMF_EVENT_MOUSE_WHEEL, -10 }, { BMF_EVENT_MOUSE_WHEEL, 10 },
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_X1 }, { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_X1 },
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_X2 }, { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_X2 },
    };
    x11_test_check(t, "mouse", events, count, mouse, (i32)(sizeof mouse / sizeof mouse[0]));
    bmf_check(t, count > 1 && events[1].position.y == 40.0f, __FILE__, __LINE__, "mouse y");
    // Crossings (task B-07): a normal leave is MOUSE_LEAVE, a normal enter a move to its
    // position; grab crossings (a held button, the window menu) are neither.
    i32 leaves, enters;
    x11_test_send_crossing(0, X11_NOTIFY_GRAB, 30, 40);
    x11_test_send_crossing(1, X11_NOTIFY_UNGRAB, 30, 40);
    x11_test_count_crossings(&leaves, &enters);
    bmf_check(t, leaves == 0 && enters == 0, __FILE__, __LINE__, "grab crossings are ignored");
    x11_test_send_crossing(0, X11_NOTIFY_NORMAL, 30, 40);
    x11_test_send_crossing(1, X11_NOTIFY_NORMAL, 30, 40);
    x11_test_count_crossings(&leaves, &enters);
    bmf_check(t, leaves == 1 && enters == 1, __FILE__, __LINE__, "LeaveNotify is MOUSE_LEAVE, EnterNotify a move");
    b32 raw_ok = 0;
    if (xtest && focused && linux_x11.xi_opcode) {
        x.XTestFakeRelativeMotionEvent(linux_x11.display, 5, 7, 0);
        linux_x11.api.XSync(linux_x11.display, 0);
        bmf_platform_poll_events();
        bmf_event event;
        while (bmf_platform_event_pop(&event)) if (event.type == BMF_EVENT_MOUSE_DELTA && event.delta.x == 5.0f && event.delta.y == 7.0f) raw_ok = 1;
        bmf_check(t, raw_ok, __FILE__, __LINE__, "XI2 raw motion (5, 7) as one MOUSE_DELTA");
    }

    // Mouse capture (task B-21a): with the focus, a grab confined to the window with the hidden
    // cursor (MOUSE_CAPTURED, or MOUSE_RELEASED when the server refuses: noted), a release on request
    // (MOUSE_RELEASED), and a capture held into the focus loss below ends silently (FOCUS_LOST only).
    const char* capture_outcome = "not tried (no focus)";
    if (focused) {
        platform_drain_events();
        bmf_platform_mouse_capture(1);
        linux_x11.api.XSync(linux_x11.display, 0);
        bmf_event event;
        i32 captured_events = 0, released_events = 0;
        while (bmf_platform_event_pop(&event)) { captured_events += event.type == BMF_EVENT_MOUSE_CAPTURED; released_events += event.type == BMF_EVENT_MOUSE_RELEASED; }
        bmf_check(t, captured_events + released_events == 1 && (captured_events == 1) == linux_window.captured, __FILE__, __LINE__, "one answer to the capture request");
        if (captured_events == 1) {
            bmf_platform_mouse_capture(0);
            released_events = 0;
            while (bmf_platform_event_pop(&event)) released_events += event.type == BMF_EVENT_MOUSE_RELEASED;
            bmf_check(t, released_events == 1 && !linux_window.captured, __FILE__, __LINE__, "released on request");
            bmf_platform_mouse_capture(1);
            while (bmf_platform_event_pop(&event)) {}
            bmf_check(t, linux_window.captured, __FILE__, __LINE__, "captured again before the focus loss");
            capture_outcome = "grabbed";
        } else {
            capture_outcome = "refused by the server";
        }
        bmf_platform_mouse_show_cursor(0);
        bmf_platform_mouse_show_cursor(1);
    }

    // Focus loss (the focus moves to the root window): Up and the left button are released
    // first, then FOCUS_LOST. Then the XTest keys still down in the server are released.
    x.XSetInputFocus(linux_x11.display, linux_x11.root, 2, 0);
    if (!focused) {   // the window never had the focus: the window manager's FocusIn/FocusOut, sent
        x11_event out;
        bmf_memset(&out, 0, sizeof out);
        out.focus.type = X11_FOCUS_IN;
        out.focus.window = linux_x11.window;
        out.focus.detail = 3;   // NotifyNonlinear
        linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, X11_FOCUS_CHANGE_MASK, &out);
        out.focus.type = X11_FOCUS_OUT;
        linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, X11_FOCUS_CHANGE_MASK, &out);
    }
    count = x11_test_collect(events, 64);
    static const x11_test_expect focus[] = {
        { BMF_EVENT_KEY_UP, BMF_KEY_UP }, { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_LEFT }, { BMF_EVENT_FOCUS_LOST, 0 },
    };
    x11_test_check(t, "focus loss", events, count, focus, (i32)(sizeof focus / sizeof focus[0]));
    bmf_check(t, !linux_window.captured, __FILE__, __LINE__, "no capture after the focus loss");
    if (keys_by_xtest) x.XTestFakeKeyEvent(linux_x11.display, up, 0, 0);
    if (spare_count == 2) {
        x.XChangeKeyboardMapping(linux_x11.display, spare[0], 1, &none_sym, 1);
        x.XChangeKeyboardMapping(linux_x11.display, spare[1], 1, &none_sym, 1);
    }
    x11_test_collect(events, 64);

    // Close: the window manager's WM_DELETE_WINDOW message.
    x11_event close;
    bmf_memset(&close, 0, sizeof close);
    close.client.type = X11_CLIENT_MESSAGE;
    close.client.window = linux_x11.window;
    close.client.message_type = linux_x11.atoms[X11_ATOM_WM_PROTOCOLS];
    close.client.format = 32;
    close.client.data_l[0] = (i64)linux_x11.atoms[X11_ATOM_WM_DELETE_WINDOW];
    linux_x11.api.XSendEvent(linux_x11.display, linux_x11.window, 0, 0, &close);
    count = x11_test_collect(events, 64);
    static const x11_test_expect closing[] = { { BMF_EVENT_CLOSE_REQUESTED, 0 } };
    x11_test_check(t, "close", events, count, closing, 1);

    // Resize through the window manager: RESIZED with the new size.
    bmf_memset(x11_test_counts, 0, sizeof x11_test_counts);
    x.XResizeWindow(linux_x11.display, linux_x11.window, 400, 300);
    linux_x11.api.XFlush(linux_x11.display);
    bmf_check(t, x11_test_until(X11_TEST_SIZE, 400, 300, 5000) && x11_test_counts[BMF_EVENT_RESIZED] >= 1, __FILE__, __LINE__, "RESIZED to 400x300");

    // Fullscreen and back (asynchronous: the window manager answers with ConfigureNotify).
    bmf_platform_window_set_fullscreen(1);
    b32 went_full = x11_test_until(X11_TEST_LARGER, 400, 300, 5000);
    x11_test_until(X11_TEST_QUIET, 100, 0, 1000);
    bmf_window_size full = bmf_platform_window_size();
    bmf_check(t, went_full && bmf_platform_window_is_fullscreen() && full.width > 400 && full.height > 300, __FILE__, __LINE__, "fullscreen: larger than the window");
    bmf_platform_window_set_fullscreen(0);
    bmf_check(t, x11_test_until(X11_TEST_SIZE, 400, 300, 5000) && !bmf_platform_window_is_fullscreen(), __FILE__, __LINE__, "back to the 400x300 window");

    // Unmapped (minimized) and mapped again: SUSPENDED, then RESUMED.
    x11_test_until(X11_TEST_QUIET, 100, 0, 1000);
    bmf_memset(x11_test_counts, 0, sizeof x11_test_counts);
    x.XUnmapWindow(linux_x11.display, linux_x11.window);
    linux_x11.api.XFlush(linux_x11.display);
    b32 unmapped = x11_test_until(X11_TEST_UNMAPPED, 0, 0, 5000);
    i32 suspended = x11_test_counts[BMF_EVENT_SUSPENDED];
    linux_x11.api.XMapWindow(linux_x11.display, linux_x11.window);
    linux_x11.api.XFlush(linux_x11.display);
    b32 mapped_again = x11_test_until(X11_TEST_MAPPED, 0, 0, 5000);
    bmf_check(t, unmapped && mapped_again && suspended == 1 && x11_test_counts[BMF_EVENT_SUSPENDED] == 1 && x11_test_counts[BMF_EVENT_RESUMED] == 1,
              __FILE__, __LINE__, "SUSPENDED then RESUMED, once each");

    linux_x11.api.XSync(linux_x11.display, 0);
    bmf_check_eq_i64(t, linux_x11.protocol_errors - errors_before, 0, __FILE__, __LINE__, "no X protocol error");
    char note[256];
    bmf_fmt_buf(note, (i32)sizeof note, "capture %s, poll %li ns, mapped at open %s, keys by %s, repeat %s (%i), focus %s, raw motion %s, fullscreen %ix%i, dpi scale %f, XI2.%i, input method %s", capture_outcome,
                pump_ns, mapped_at_open ? "yes" : "later", keys_by_xtest ? "XTest" : "XSendEvent", server_repeat ? "by the server" : "sent", repeats, focused ? "given" : "never given", raw_ok ? "checked" : "not checked",
                full.width, full.height, (f64)size.dpi_scale, linux_x11.xi_minor, linux_x11.ic ? "yes" : "no");
    bmf_test_note(t, note);
    bmf_platform_window_close();
    bmf_check(t, bmf_platform_window_native() == 0 && bmf_platform_window_size().width == 0 && linux_x11.display == 0, __FILE__, __LINE__, "closed");
    platform_drain_events();
    // A second, hidden window after closing the first; fullscreen on it only sets the property.
    desc.hidden = 1;
    bmf_check(t, bmf_platform_window_open(&desc) && !linux_x11.mapped, __FILE__, __LINE__, "reopen hidden");
    bmf_platform_window_set_fullscreen(1);
    bmf_check(t, bmf_platform_window_is_fullscreen(), __FILE__, __LINE__, "hidden fullscreen flag");
    linux_x11.api.XSync(linux_x11.display, 0);
    bmf_check_eq_i64(t, linux_x11.protocol_errors - errors_before, 0, __FILE__, __LINE__, "no X protocol error (hidden window)");
    bmf_platform_window_close();
    platform_drain_events();
}
#endif

#if BMF_OS_LINUX
// Wayland (task 3-25): event translation from recorded event sequences (the listeners called with
// the arguments a compositor sends, in its order), the interface tables, and a real window under
// WSLg's compositor.

// A keymap as a compositor sends it (xkb text v1), small enough to read: the key left of S
// (evdev 30, xkb keycode 38) types q and Q (an AZERTY-like layout: positional KEY_A, text q),
// Shift, Return, F5, and keycode 252 (evdev 244, no bmf_key) types U+1F600.
static const char WAYLAND_TEST_KEYMAP[] =
    "xkb_keymap {\n"
    "xkb_keycodes \"bmf\" {\n"
    "    minimum = 8;\n"
    "    maximum = 255;\n"
    "    <RTRN> = 36;\n"
    "    <AC01> = 38;\n"
    "    <LFSH> = 50;\n"
    "    <FK05> = 71;\n"
    "    <I252> = 252;\n"
    "};\n"
    "xkb_types \"bmf\" {\n"
    "    type \"ONE_LEVEL\" { modifiers = none; level_name[Level1] = \"Any\"; };\n"
    "    type \"TWO_LEVEL\" { modifiers = Shift; map[Shift] = Level2; level_name[Level1] = \"Base\"; level_name[Level2] = \"Shift\"; };\n"
    "    type \"ALPHABETIC\" { modifiers = Shift+Lock; map[Shift] = Level2; map[Lock] = Level2; level_name[Level1] = \"Base\"; level_name[Level2] = \"Caps\"; };\n"
    "};\n"
    "xkb_compatibility \"bmf\" {\n"
    "    interpret Shift_L { action = SetMods(modifiers = Shift); };\n"
    "};\n"
    "xkb_symbols \"bmf\" {\n"
    "    key <RTRN> { [ Return ] };\n"
    "    key <AC01> { [ q, Q ] };\n"
    "    key <LFSH> { [ Shift_L ] };\n"
    "    key <FK05> { [ F5 ] };\n"
    "    key <I252> { [ U1F600 ] };\n"
    "    modifier_map Shift { <LFSH> };\n"
    "};\n"
    "};\n";

typedef struct wayland_test_expect { bmf_event_type type; i32 value; f32 x, y; } wayland_test_expect;

static void wayland_test_check(bmf_test* t, const char* phase, const wayland_test_expect* expected, i32 expected_count) {
    bmf_event events[64];
    i32 count = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) if (count < 64) events[count++] = event;
    char message[512];
    i32 length = bmf_fmt_buf(message, (i32)sizeof message, "%s: %i events, expected %i; got (type:value)", phase, count, expected_count);
    for (i32 i = 0; i < count && length < (i32)sizeof message - 24; i++)
        length += bmf_fmt_buf(message + length, (i32)sizeof message - length, " %i:%i", (i32)events[i].type, x11_test_event_value(&events[i]));
    bmf_check(t, count == expected_count, __FILE__, __LINE__, message);
    for (i32 i = 0; i < count && i < expected_count; i++) {
        const bmf_event* e = &events[i];
        i32 value = x11_test_event_value(e);
        if (e->type == BMF_EVENT_POINTER_DOWN || e->type == BMF_EVENT_POINTER_MOVE || e->type == BMF_EVENT_POINTER_UP) value = e->pointer.slot;
        if (e->type == BMF_EVENT_KEY_DOWN && e->key.repeat) value += 1000;   // a repeat
        f32 x = 0.0f, y = 0.0f;
        if (e->type == BMF_EVENT_MOUSE_MOVE) { x = e->position.x; y = e->position.y; }
        if (e->type == BMF_EVENT_MOUSE_WHEEL) { x = e->delta.x; y = e->delta.y; }
        if (e->type == BMF_EVENT_POINTER_DOWN || e->type == BMF_EVENT_POINTER_MOVE || e->type == BMF_EVENT_POINTER_UP) { x = e->pointer.x; y = e->pointer.y; }
        bmf_fmt_buf(message, (i32)sizeof message, "%s: event %i: type %i value %i at (%f, %f), expected type %i value %i at (%f, %f)", phase, i,
                    (i32)e->type, value, (f64)x, (f64)y, (i32)expected[i].type, expected[i].value, (f64)expected[i].x, (f64)expected[i].y);
        bmf_check(t, e->type == expected[i].type && value == expected[i].value && x == expected[i].x && y == expected[i].y, __FILE__, __LINE__, message);
    }
}

static void test_platform_wayland_events(bmf_test* t) {
    platform_drain_events();
    linux_window_reset();
    i32 fake_surface = 0, fake_other = 0;   // stand-ins: the listeners only compare surface pointers
    wayland_proxy* surface = (wayland_proxy*)&fake_surface;
    wayland_proxy* other = (wayland_proxy*)&fake_other;
    linux_wayland.surface = surface;
    linux_wayland.scale = 2;                // a HiDPI output: surface units times 2 are client pixels

    // Pointer: enter at (12.5, 20) and a motion, left and side buttons, a wheel notch away from
    // the user (discrete -1 on the vertical axis), a touchpad scroll of 15 units right (no
    // discrete steps: 1.5 notches), a button nobody maps, an enter on another surface (ignored).
    wayland_pointer_enter(0, 0, 10, surface, 12 * 256 + 128, 20 * 256);
    wayland_pointer_motion(0, 0, 1000, 30 * 256, 40 * 256);
    wayland_pointer_frame(0, 0);
    wayland_pointer_button(0, 0, 11, 1001, WAYLAND_BTN_LEFT, 1);
    wayland_pointer_button(0, 0, 12, 1002, WAYLAND_BTN_SIDE, 1);
    wayland_pointer_button(0, 0, 13, 1003, WAYLAND_BTN_SIDE, 0);
    wayland_pointer_axis_source(0, 0, 0);
    wayland_pointer_axis(0, 0, 1004, 0, -10 * 256);
    wayland_pointer_axis_discrete(0, 0, 0, -1);
    wayland_pointer_frame(0, 0);
    wayland_pointer_axis(0, 0, 1005, 1, 15 * 256);
    wayland_pointer_frame(0, 0);
    wayland_pointer_button(0, 0, 14, 1006, 0x115, 1);
    wayland_pointer_button(0, 0, 15, 1007, WAYLAND_BTN_LEFT, 0);
    wayland_pointer_leave(0, 0, 16, surface);   // MOUSE_LEAVE (task B-07)
    wayland_pointer_enter(0, 0, 17, other, 0, 0);
    wayland_pointer_leave(0, 0, 18, other);     // another surface: nothing
    static const wayland_test_expect pointer[] = {
        { BMF_EVENT_MOUSE_MOVE, 25, 25.0f, 40.0f }, { BMF_EVENT_MOUSE_MOVE, 60, 60.0f, 80.0f },
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_LEFT, 0, 0 },
        { BMF_EVENT_MOUSE_BUTTON_DOWN, BMF_MOUSE_BUTTON_X1, 0, 0 }, { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_X1, 0, 0 },
        { BMF_EVENT_MOUSE_WHEEL, 1, 0.0f, 1.0f }, { BMF_EVENT_MOUSE_WHEEL, 15, 1.5f, 0.0f },
        { BMF_EVENT_MOUSE_BUTTON_UP, BMF_MOUSE_BUTTON_LEFT, 0, 0 }, { BMF_EVENT_MOUSE_LEAVE, 0, 0, 0 },
    };
    wayland_test_check(t, "pointer", pointer, (i32)(sizeof pointer / sizeof pointer[0]));

    // Touch: two contacts, a motion, the first lifted (at its last position), then a cancel ends
    // the second; one on another surface is ignored.
    wayland_touch_down(0, 0, 20, 2000, surface, 7, 10 * 256, 5 * 256);
    wayland_touch_down(0, 0, 21, 2001, surface, 9, 100 * 256, 50 * 256);
    wayland_touch_down(0, 0, 22, 2002, other, 11, 0, 0);
    wayland_touch_frame(0, 0);
    wayland_touch_motion(0, 0, 2003, 7, 12 * 256, 6 * 256);
    wayland_touch_frame(0, 0);
    wayland_touch_up(0, 0, 23, 2004, 7);
    wayland_touch_frame(0, 0);
    wayland_touch_cancel(0, 0);
    static const wayland_test_expect touch[] = {
        { BMF_EVENT_POINTER_DOWN, 0, 20.0f, 10.0f }, { BMF_EVENT_POINTER_DOWN, 1, 200.0f, 100.0f },
        { BMF_EVENT_POINTER_MOVE, 0, 24.0f, 12.0f }, { BMF_EVENT_POINTER_UP, 0, 24.0f, 12.0f }, { BMF_EVENT_POINTER_UP, 1, 200.0f, 100.0f },
    };
    wayland_test_check(t, "touch", touch, (i32)(sizeof touch / sizeof touch[0]));

    // Keys with the keymap: focus, the AZERTY key (KEY_A, text q, then Q with Shift), the emoji key
    // (text, no key), Enter (a key, not text), F5 held and repeated from repeat_info, then focus
    // loss releases what is held.
    b32 xkb = linux_wayland_load() && linux_wayland_lib.xkb_complete;
    i64 fd = linux_syscall2(LINUX_SYS_memfd_create, (i64)"bmf-keymap", LINUX_MFD_CLOEXEC);
    i32 keymap_size = (i32)sizeof WAYLAND_TEST_KEYMAP;   // with the NUL, as compositors send it
    bmf_check(t, fd >= 0 && linux_syscall3(LINUX_SYS_write, fd, (i64)WAYLAND_TEST_KEYMAP, keymap_size) == keymap_size, __FILE__, __LINE__, "keymap memfd");
    wayland_keyboard_keymap(0, 0, WAYLAND_KEYMAP_FORMAT_XKB_V1, (i32)fd, (u32)keymap_size);   // closes fd
    bmf_check(t, !xkb || (linux_wayland.keymap && linux_wayland.xkb_state), __FILE__, __LINE__, "keymap compiled");
    wayland_keyboard_repeat_info(0, 0, 100, 20);   // 100 per second after 20 ms
    wayland_array no_keys = { 0, 0, 0 };
    wayland_keyboard_enter(0, 0, 30, surface, &no_keys);
    wayland_keyboard_key(0, 0, 31, 3000, 30, 1);
    wayland_keyboard_key(0, 0, 32, 3001, 30, 0);
    wayland_keyboard_modifiers(0, 0, 33, 1, 0, 0, 0);   // Shift (real modifier 0) down
    wayland_keyboard_key(0, 0, 34, 3002, 30, 1);
    wayland_keyboard_key(0, 0, 35, 3003, 30, 0);
    wayland_keyboard_modifiers(0, 0, 36, 0, 0, 0, 0);
    wayland_keyboard_key(0, 0, 37, 3004, 244, 1);
    wayland_keyboard_key(0, 0, 38, 3005, 244, 0);
    wayland_keyboard_key(0, 0, 39, 3006, 28, 1);
    wayland_keyboard_key(0, 0, 40, 3007, 28, 0);
    i64 before_press = bmf_platform_time_ns();
    wayland_keyboard_key(0, 0, 41, 3008, 63, 1);         // F5 held
    i64 after_press = bmf_platform_time_ns();
    // The first repeat is due repeat_info's delay after the press; then one per 1/rate s. The
    // clock is not waited for: the due time is moved, so exactly two repeats happen.
    b32 delay_ok = !xkb || (linux_wayland.repeat_key == 63 && linux_wayland.repeat_next_ns >= before_press + 20000000 && linux_wayland.repeat_next_ns <= after_press + 20000000);
    linux_wayland_repeat();                               // not due yet: nothing
    linux_wayland.repeat_next_ns = bmf_platform_time_ns();
    linux_wayland_repeat();                               // one, the next due 10 ms later
    linux_wayland_repeat();                               // not due yet
    b32 period_ok = !xkb || linux_wayland.repeat_next_ns - bmf_platform_time_ns() > 5000000;
    linux_wayland.repeat_next_ns = bmf_platform_time_ns();
    linux_wayland_repeat();                               // the second
    bmf_check(t, delay_ok && period_ok, __FILE__, __LINE__, "repeat: first after the 20 ms delay, then every 10 ms");
    wayland_keyboard_leave(0, 0, 42, surface);
    if (xkb) {
        static const wayland_test_expect keys[] = {
            { BMF_EVENT_FOCUS_GAINED, 0, 0, 0 },
            { BMF_EVENT_KEY_DOWN, BMF_KEY_A, 0, 0 }, { BMF_EVENT_TEXT, 'q', 0, 0 }, { BMF_EVENT_KEY_UP, BMF_KEY_A, 0, 0 },
            { BMF_EVENT_KEY_DOWN, BMF_KEY_A, 0, 0 }, { BMF_EVENT_TEXT, 'Q', 0, 0 }, { BMF_EVENT_KEY_UP, BMF_KEY_A, 0, 0 },
            { BMF_EVENT_TEXT, 0x1F600, 0, 0 },
            { BMF_EVENT_KEY_DOWN, BMF_KEY_ENTER, 0, 0 }, { BMF_EVENT_KEY_UP, BMF_KEY_ENTER, 0, 0 },
            { BMF_EVENT_KEY_DOWN, BMF_KEY_F5, 0, 0 }, { BMF_EVENT_KEY_DOWN, BMF_KEY_F5 + 1000, 0, 0 }, { BMF_EVENT_KEY_DOWN, BMF_KEY_F5 + 1000, 0, 0 },
            { BMF_EVENT_KEY_UP, BMF_KEY_F5, 0, 0 }, { BMF_EVENT_FOCUS_LOST, 0, 0, 0 },
        };
        wayland_test_check(t, "keys", keys, (i32)(sizeof keys / sizeof keys[0]));
    } else {
        bmf_test_note(t, "libxkbcommon.so.0 not loaded: the keymap part was not checked");
        platform_drain_events();
    }
    bmf_check(t, linux_wayland.repeat_key == 0, __FILE__, __LINE__, "focus loss stops the repeat");

    // Scale: the compositor's preferred scale wins over the outputs', else the largest entered.
    linux_wayland.preferred_scale = 0;
    linux_wayland.outputs[0].proxy = other;
    linux_wayland.outputs[0].scale = 3;
    linux_wayland.outputs[0].entered = 0;
    linux_wayland.outputs[1].proxy = surface;   // any distinct pointer
    linux_wayland.outputs[1].scale = 2;
    linux_wayland.outputs[1].entered = 1;
    bmf_check_eq_i64(t, linux_wayland_pick_scale(), 2, __FILE__, __LINE__, "the entered output's scale");
    linux_wayland.outputs[1].entered = 0;
    bmf_check_eq_i64(t, linux_wayland_pick_scale(), 3, __FILE__, __LINE__, "no output entered: the largest");
    linux_wayland.preferred_scale = 1;
    bmf_check_eq_i64(t, linux_wayland_pick_scale(), 1, __FILE__, __LINE__, "preferred_buffer_scale wins");
    bmf_memset(&linux_wayland, 0, sizeof linux_wayland);
    linux_window_reset();
    platform_drain_events();
}

// The interface tables: every message's signature only has known argument types, and its types
// array has an interface exactly for its object and new_id arguments (untyped new_id: none); a
// listener table exists for every interface with events, as long as the event list.
static i32 wayland_signature_arguments(const char* signature, b32* ok) {
    i32 count = 0;
    for (const char* c = signature; *c; c++) {
        if (*c >= '0' && *c <= '9') continue;
        if (*c == '?') continue;
        if (*c == 'i' || *c == 'u' || *c == 'f' || *c == 's' || *c == 'o' || *c == 'n' || *c == 'a' || *c == 'h') count++;
        else *ok = 0;
    }
    return count;
}

static void test_platform_wayland_tables(bmf_test* t) {
    i32 messages = 0;
    for (i32 i = 0; i < (i32)(sizeof WAYLAND_INTERFACES / sizeof WAYLAND_INTERFACES[0]); i++) {
        const wayland_interface* interface = WAYLAND_INTERFACES[i];
        for (i32 direction = 0; direction < 2; direction++) {
            const wayland_message* list = direction ? interface->events : interface->methods;
            i32 count = direction ? interface->event_count : interface->method_count;
            for (i32 m = 0; m < count; m++) {
                const wayland_message* message = &list[m];
                b32 ok = 1;
                i32 arguments = wayland_signature_arguments(message->signature, &ok);
                i32 argument = 0;
                b32 untyped_bind = bmf_cstr_eq(message->signature, "usun");
                for (const char* c = message->signature; *c && ok; c++) {
                    if ((*c >= '0' && *c <= '9') || *c == '?') continue;
                    b32 needs = (*c == 'o' || *c == 'n') && !untyped_bind;
                    if (needs != (message->types[argument] != 0)) ok = 0;
                    argument++;
                }
                char text[160];
                bmf_fmt_buf(text, (i32)sizeof text, "%s.%s \"%s\" (%i arguments)", interface->name, message->name, message->signature, arguments);
                bmf_check(t, ok && arguments <= 8, __FILE__, __LINE__, text);
                messages++;
            }
        }
    }
    struct { const wayland_interface* interface; i32 listener_count; } listeners[] = {
        { &WL_REGISTRY, 2 }, { &WL_SURFACE, 4 }, { &WL_SEAT, 2 }, { &WL_POINTER, 11 }, { &WL_KEYBOARD, 6 }, { &WL_TOUCH, 7 },
        { &WL_OUTPUT, 6 }, { &XDG_WM_BASE, 1 }, { &XDG_SURFACE, 1 }, { &XDG_TOPLEVEL, 4 }, { &ZXDG_TOPLEVEL_DECORATION_V1, 1 },
        { &ZWP_RELATIVE_POINTER_V1, (i32)(sizeof WAYLAND_RELATIVE_POINTER_LISTENER / sizeof WAYLAND_RELATIVE_POINTER_LISTENER[0]) },
        { &ZWP_LOCKED_POINTER_V1, (i32)(sizeof WAYLAND_LOCKED_POINTER_LISTENER / sizeof WAYLAND_LOCKED_POINTER_LISTENER[0]) },
    };
    for (i32 i = 0; i < (i32)(sizeof listeners / sizeof listeners[0]); i++)
        bmf_check_eq_i64(t, listeners[i].listener_count, listeners[i].interface->event_count, __FILE__, __LINE__, listeners[i].interface->name);
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_POINTER_LISTENER / sizeof WAYLAND_POINTER_LISTENER[0]), WL_POINTER.event_count, __FILE__, __LINE__, "pointer listener");
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_KEYBOARD_LISTENER / sizeof WAYLAND_KEYBOARD_LISTENER[0]), WL_KEYBOARD.event_count, __FILE__, __LINE__, "keyboard listener");
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_TOUCH_LISTENER / sizeof WAYLAND_TOUCH_LISTENER[0]), WL_TOUCH.event_count, __FILE__, __LINE__, "touch listener");
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_SURFACE_LISTENER / sizeof WAYLAND_SURFACE_LISTENER[0]), WL_SURFACE.event_count, __FILE__, __LINE__, "surface listener");
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_OUTPUT_LISTENER / sizeof WAYLAND_OUTPUT_LISTENER[0]), WL_OUTPUT.event_count, __FILE__, __LINE__, "output listener");
    bmf_check_eq_i64(t, (i64)(sizeof WAYLAND_TOPLEVEL_LISTENER / sizeof WAYLAND_TOPLEVEL_LISTENER[0]), XDG_TOPLEVEL.event_count, __FILE__, __LINE__, "toplevel listener");
    // The opcodes the code sends are the tables' names at those positions.
    struct { const wayland_interface* interface; i32 opcode; const char* name; } opcodes[] = {
        { &WL_REGISTRY, WL_REGISTRY_BIND, "bind" }, { &WL_COMPOSITOR, WL_COMPOSITOR_CREATE_SURFACE, "create_surface" },
        { &WL_SURFACE, WL_SURFACE_DESTROY, "destroy" }, { &WL_SURFACE, WL_SURFACE_ATTACH, "attach" }, { &WL_SURFACE, WL_SURFACE_DAMAGE, "damage" },
        { &WL_SURFACE, WL_SURFACE_COMMIT, "commit" }, { &WL_SURFACE, WL_SURFACE_SET_BUFFER_SCALE, "set_buffer_scale" },
        { &WL_SHM, WL_SHM_CREATE_POOL, "create_pool" }, { &WL_SHM_POOL, WL_SHM_POOL_CREATE_BUFFER, "create_buffer" },
        { &WL_SHM_POOL, WL_SHM_POOL_DESTROY, "destroy" }, { &WL_BUFFER, WL_BUFFER_DESTROY, "destroy" },
        { &WL_SEAT, WL_SEAT_GET_POINTER, "get_pointer" }, { &WL_SEAT, WL_SEAT_GET_KEYBOARD, "get_keyboard" }, { &WL_SEAT, WL_SEAT_GET_TOUCH, "get_touch" },
        { &WL_SEAT, WL_SEAT_RELEASE, "release" }, { &WL_POINTER, WL_POINTER_RELEASE, "release" }, { &WL_KEYBOARD, WL_KEYBOARD_RELEASE, "release" },
        { &WL_TOUCH, WL_TOUCH_RELEASE, "release" }, { &WL_OUTPUT, WL_OUTPUT_RELEASE, "release" },
        { &XDG_WM_BASE, XDG_WM_BASE_DESTROY, "destroy" }, { &XDG_WM_BASE, XDG_WM_BASE_GET_XDG_SURFACE, "get_xdg_surface" }, { &XDG_WM_BASE, XDG_WM_BASE_PONG, "pong" },
        { &XDG_SURFACE, XDG_SURFACE_DESTROY, "destroy" }, { &XDG_SURFACE, XDG_SURFACE_GET_TOPLEVEL, "get_toplevel" }, { &XDG_SURFACE, XDG_SURFACE_ACK_CONFIGURE, "ack_configure" },
        { &XDG_TOPLEVEL, XDG_TOPLEVEL_DESTROY, "destroy" }, { &XDG_TOPLEVEL, XDG_TOPLEVEL_SET_TITLE, "set_title" }, { &XDG_TOPLEVEL, XDG_TOPLEVEL_SET_APP_ID, "set_app_id" },
        { &XDG_TOPLEVEL, XDG_TOPLEVEL_SET_MAXIMIZED, "set_maximized" }, { &XDG_TOPLEVEL, XDG_TOPLEVEL_UNSET_MAXIMIZED, "unset_maximized" },
        { &XDG_TOPLEVEL, XDG_TOPLEVEL_SET_FULLSCREEN, "set_fullscreen" }, { &XDG_TOPLEVEL, XDG_TOPLEVEL_UNSET_FULLSCREEN, "unset_fullscreen" },
        { &ZXDG_DECORATION_MANAGER_V1, ZXDG_DECORATION_MANAGER_V1_DESTROY, "destroy" },
        { &ZXDG_DECORATION_MANAGER_V1, ZXDG_DECORATION_MANAGER_V1_GET_TOPLEVEL_DECORATION, "get_toplevel_decoration" },
        { &ZXDG_TOPLEVEL_DECORATION_V1, ZXDG_TOPLEVEL_DECORATION_V1_DESTROY, "destroy" }, { &ZXDG_TOPLEVEL_DECORATION_V1, ZXDG_TOPLEVEL_DECORATION_V1_SET_MODE, "set_mode" },
        { &WL_POINTER, WL_POINTER_SET_CURSOR, "set_cursor" },
        { &ZWP_RELATIVE_POINTER_MANAGER_V1, ZWP_RELATIVE_POINTER_MANAGER_V1_DESTROY, "destroy" },
        { &ZWP_RELATIVE_POINTER_MANAGER_V1, ZWP_RELATIVE_POINTER_MANAGER_V1_GET_RELATIVE_POINTER, "get_relative_pointer" },
        { &ZWP_RELATIVE_POINTER_V1, ZWP_RELATIVE_POINTER_V1_DESTROY, "destroy" },
        { &ZWP_POINTER_CONSTRAINTS_V1, ZWP_POINTER_CONSTRAINTS_V1_DESTROY, "destroy" },
        { &ZWP_POINTER_CONSTRAINTS_V1, ZWP_POINTER_CONSTRAINTS_V1_LOCK_POINTER, "lock_pointer" },
        { &ZWP_LOCKED_POINTER_V1, ZWP_LOCKED_POINTER_V1_DESTROY, "destroy" },
    };
    for (i32 i = 0; i < (i32)(sizeof opcodes / sizeof opcodes[0]); i++) {
        char text[128];
        bmf_fmt_buf(text, (i32)sizeof text, "%s opcode %i is %s", opcodes[i].interface->name, opcodes[i].opcode, opcodes[i].name);
        bmf_check(t, opcodes[i].opcode < opcodes[i].interface->method_count && bmf_cstr_eq(opcodes[i].interface->methods[opcodes[i].opcode].name, opcodes[i].name),
                  __FILE__, __LINE__, text);
    }
    char note[64];
    bmf_fmt_buf(note, (i32)sizeof note, "%i interfaces, %i messages", (i32)(sizeof WAYLAND_INTERFACES / sizeof WAYLAND_INTERFACES[0]), messages);
    bmf_test_note(t, note);
}

// Polls until the window's size matches (`larger` 0: equals w x h; 1: larger in both) or `ms`
// pass.
static b32 wayland_test_until_size(i32 width, i32 height, b32 larger, i32 ms) {
    i64 start = bmf_platform_time_ns();
    for (;;) {
        bmf_platform_poll_events();
        platform_drain_events();
        bmf_window_size size = bmf_platform_window_size();
        b32 reached = larger ? size.width > width && size.height > height : size.width == width && size.height == height;
        if (reached) return 1;
        if (bmf_platform_time_ns() - start > (i64)ms * 1000000 || linux_wayland.error) return 0;
        bmf_platform_sleep_ns(2000000);
    }
}

static i32 linux_wayland_output_count(void) {
    i32 count = 0;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) count += linux_wayland.outputs[i].proxy != 0;
    return count;
}

static void test_platform_window_wayland(bmf_test* t) {
    platform_drain_events();
    linux_wayland_lib.keep_running_on_error = 1;   // a protocol error fails the test instead of ending the runner
    bmf_window_desc desc = { "bmf wayland test window", 320, 200, 0, BMF_WINDOW_SYSTEM_WAYLAND };
    if (!bmf_platform_window_open(&desc)) {
        char note[320];
        bmf_fmt_buf(note, (i32)sizeof note, "skipped: %s", bmf_platform_window_failure());
        bmf_test_note(t, note);
        bmf_check(t, bmf_str_starts_with(bmf_str_from_cstr(bmf_platform_window_failure()), bmf_str_from_cstr("no Wayland display")) ||
                     bmf_str_starts_with(bmf_str_from_cstr(bmf_platform_window_failure()), bmf_str_from_cstr("libwayland-client.so.0 could not")),
                  __FILE__, __LINE__, bmf_platform_window_failure());
        linux_wayland_lib.keep_running_on_error = 0;
        return;
    }
    const bmf_linux_native_window* native = (const bmf_linux_native_window*)bmf_platform_window_native();
    bmf_check(t, native && native->kind == BMF_LINUX_WINDOW_KIND_WAYLAND && native->display == (void*)linux_wayland.display &&
                 native->wayland_surface == (void*)linux_wayland.surface, __FILE__, __LINE__, "native handle: wl_display and wl_surface");
    bmf_check(t, bmf_cstr_eq(bmf_platform_window_system(), "wayland") && linux_wayland.configured && linux_wayland.buffer, __FILE__, __LINE__,
              "wayland, configured, a buffer attached (mapped)");
    // Mapped: the compositor says the surface entered an output.
    b32 entered = 0;
    for (i64 start = bmf_platform_time_ns(); !entered && bmf_platform_time_ns() - start < 2000000000ll; bmf_platform_sleep_ns(2000000)) {
        bmf_platform_poll_events();
        for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) entered |= linux_wayland.outputs[i].proxy && linux_wayland.outputs[i].entered;
    }
    bmf_check(t, entered, __FILE__, __LINE__, "mapped: wl_surface.enter for an output");
    bmf_window_size size = bmf_platform_window_size();
    bmf_check(t, size.dpi_scale >= 1.0f && size.width == 320 * (i32)size.dpi_scale && size.height == 200 * (i32)size.dpi_scale, __FILE__, __LINE__,
              "client size is logical size times the buffer scale");
    i32 scale = (i32)size.dpi_scale;
    // The event pump's cost with nothing pending (prepare_read, flush, a zero-timeout ppoll, cancel_read).
    platform_drain_events();
    i64 pump_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 2000; i++) bmf_platform_poll_events();
    i64 pump_ns = (bmf_platform_time_ns() - pump_start) / 2000;
    platform_drain_events();

    // Fullscreen and back, maximized and back (the test's own request): each a configure from the
    // compositor with a new size, a new buffer, RESIZED.
    bmf_platform_window_set_fullscreen(1);
    b32 went_full = wayland_test_until_size(320 * scale, 200 * scale, 1, 5000);
    bmf_window_size full = bmf_platform_window_size();
    bmf_check(t, went_full && bmf_platform_window_is_fullscreen() && linux_wayland.buffer_width == full.width, __FILE__, __LINE__, "fullscreen: larger, buffer resized");
    bmf_platform_window_set_fullscreen(0);
    bmf_check(t, wayland_test_until_size(320 * scale, 200 * scale, 0, 5000) && !bmf_platform_window_is_fullscreen(), __FILE__, __LINE__, "back to 320x200");
    wayland_send_simple(linux_wayland.toplevel, XDG_TOPLEVEL_SET_MAXIMIZED, 0);
    b32 maximized = wayland_test_until_size(320 * scale, 200 * scale, 1, 5000);
    bmf_window_size max = bmf_platform_window_size();
    bmf_check(t, maximized, __FILE__, __LINE__, "maximized: resized by the compositor");
    wayland_send_simple(linux_wayland.toplevel, XDG_TOPLEVEL_UNSET_MAXIMIZED, 0);
    bmf_check(t, wayland_test_until_size(320 * scale, 200 * scale, 0, 5000), __FILE__, __LINE__, "unmaximized: back to 320x200");

    // Mouse capture (task B-21a): relative-pointer and pointer-constraints when the compositor has
    // them (noted). Unfocused, or without the lock protocol, a request is refused at once; with the
    // focus a lock is asked for (it waits for the pointer over the surface) and a release withdraws it.
    platform_drain_events();
    bmf_platform_mouse_capture(1);
    bmf_event capture_event;
    i32 refused = 0, granted = 0;
    for (i64 start = bmf_platform_time_ns(); bmf_platform_time_ns() - start < 300000000ll && !refused && !granted; bmf_platform_sleep_ns(2000000)) {
        bmf_platform_poll_events();
        while (bmf_platform_event_pop(&capture_event)) { refused += capture_event.type == BMF_EVENT_MOUSE_RELEASED; granted += capture_event.type == BMF_EVENT_MOUSE_CAPTURED; }
    }
    b32 lock_possible = linux_window.focused && linux_wayland.constraints && linux_wayland.pointer;
    if (!lock_possible) bmf_check(t, refused == 1 && !granted && !linux_wayland.locked_pointer, __FILE__, __LINE__, "no focus or no lock protocol: refused at once");
    else bmf_check(t, refused == 0 && (granted == 1 || linux_wayland.locked_pointer), __FILE__, __LINE__, "a lock asked for (granted or waiting for the pointer)");
    bmf_platform_mouse_capture(0);
    bmf_platform_poll_events();
    i32 released = 0;
    while (bmf_platform_event_pop(&capture_event)) released += capture_event.type == BMF_EVENT_MOUSE_RELEASED;
    bmf_check(t, !linux_wayland.locked_pointer && !linux_window.captured && released == (lock_possible ? 1 : 0), __FILE__, __LINE__, "released: the lock withdrawn");
    bmf_platform_mouse_show_cursor(0);
    bmf_platform_mouse_show_cursor(1);
    char capture_note[200];
    bmf_fmt_buf(capture_note, (i32)sizeof capture_note, "relative pointer %s, pointer constraints %s, focused %s, capture %s",
                linux_wayland.relative_manager ? "offered" : "not offered", linux_wayland.constraints ? "offered" : "not offered",
                linux_window.focused ? "yes" : "no", !lock_possible ? "refused" : granted ? "locked" : "waiting for the pointer");

    // No protocol error before or at the close (the close ends with a round trip).
    bmf_check(t, linux_wayland.error == 0, __FILE__, __LINE__, "no protocol error while open");
    char note[520];
    bmf_fmt_buf(note, (i32)sizeof note, "%s; poll %li ns, scale %i, fullscreen %ix%i, maximized %ix%i, decorations %s, seat:%s%s%s, outputs %i, xkb %s",
                capture_note, pump_ns, scale, full.width, full.height, max.width, max.height, linux_wayland.decoration ? "server" : "none",
                linux_wayland.pointer ? " pointer" : "", linux_wayland.keyboard ? " keyboard" : "", linux_wayland.touch ? " touch" : "",
                linux_wayland_output_count(), linux_wayland_lib.xkb_complete ? "yes" : "no");
    bmf_platform_window_close();
    bmf_check_eq_i64(t, linux_wayland_lib.last_close_error, 0, __FILE__, __LINE__, "no protocol error at the close");
    bmf_test_note(t, note);
    if (linux_wayland_lib.last_close_error == 71) {
        char error[160];
        bmf_fmt_buf(error, (i32)sizeof error, "protocol error %u on %s@%u", linux_wayland_lib.last_protocol_error_code,
                    linux_wayland_lib.last_protocol_error_interface, linux_wayland_lib.last_protocol_error_id);
        bmf_check(t, 0, __FILE__, __LINE__, error);
    }
    bmf_check(t, bmf_platform_window_native() == 0 && linux_wayland.display == 0, __FILE__, __LINE__, "closed");
    platform_drain_events();
    // Hidden: configured without a buffer (not mapped), fullscreen asked for anyway, closed clean.
    desc.hidden = 1;
    bmf_check(t, bmf_platform_window_open(&desc) && linux_wayland.configured && !linux_wayland.buffer, __FILE__, __LINE__, "hidden: configured, no buffer");
    bmf_platform_window_set_fullscreen(1);
    wayland_test_until_size(0, 0, 0, 200);
    b32 hidden_entered = 0;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) hidden_entered |= linux_wayland.outputs[i].proxy && linux_wayland.outputs[i].entered;
    bmf_check(t, !hidden_entered && !linux_wayland.buffer, __FILE__, __LINE__, "hidden: never mapped (no output entered, no buffer)");
    bmf_platform_window_close();
    bmf_check_eq_i64(t, linux_wayland_lib.last_close_error, 0, __FILE__, __LINE__, "no protocol error (hidden window)");
    linux_wayland_lib.keep_running_on_error = 0;
    platform_drain_events();
}
#endif

#if BMF_OS_LINUX
// The interface tables against the protocol XML files (task 3-25): wayland.xml (libwayland-dev),
// xdg-shell.xml and xdg-decoration-unstable-v1.xml (wayland-protocols). For every interface of
// ours an XML file defines: the version (ours at most the XML's), every request and event in
// order with its name, signature (since-version prefix, '?' for allow-null, untyped new_id as
// "sun") and the interface of each object and new_id argument. Messages the XML has beyond ours
// are newer versions than ours (allowed while our version is below the XML's).
typedef struct wayland_xml_check {
    char problems[1024];
    i32 problem_count;
    i32 interfaces, messages;
} wayland_xml_check;

static void wayland_xml_problem(wayland_xml_check* check, const char* text) {
    i32 used = 0;
    while (check->problems[used]) used++;
    if (check->problem_count < 6) bmf_fmt_buf(check->problems + used, (i32)sizeof check->problems - used, "%s; ", text);
    check->problem_count++;
}

// The value of attribute `name` in the tag text [tag, end), copied to out; 0 when absent.
static b32 wayland_xml_attribute(const char* tag, const char* end, const char* name, char* out, i32 capacity) {
    i32 name_len = 0;
    while (name[name_len]) name_len++;
    for (const char* c = tag; c + name_len + 2 < end; c++) {
        if (c[-1] != ' ' && c[-1] != '\t' && c[-1] != '\n') continue;
        b32 match = 1;
        for (i32 k = 0; k < name_len; k++) if (c[k] != name[k]) { match = 0; break; }
        if (!match || c[name_len] != '=' || c[name_len + 1] != '"') continue;
        const char* v = c + name_len + 2;
        i32 n = 0;
        while (v + n < end && v[n] != '"' && n < capacity - 1) { out[n] = v[n]; n++; }
        out[n] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

static void wayland_xml_compare(const char* xml, i64 len, wayland_xml_check* check) {
    const char* end = xml + len;
    const wayland_interface* interface = 0;
    i32 xml_version = 0, request_index = 0, event_index = 0;
    b32 in_message = 0, message_is_event = 0;
    char message_name[64] = { 0 }, signature[64] = { 0 };
    const char* arg_types[16];
    i32 sig_len = 0, arg_count = 0;
    for (const char* c = xml; c < end; c++) {
        if (*c != '<') continue;
        if (c + 4 < end && c[1] == '!' && c[2] == '-' && c[3] == '-') {   // a comment
            while (c + 3 < end && !(c[0] == '-' && c[1] == '-' && c[2] == '>')) c++;
            continue;
        }
        const char* tag = c + 1;
        const char* tag_end = tag;
        while (tag_end < end && *tag_end != '>') tag_end++;
        b32 closing = *tag == '/';
        b32 self_closing = tag_end > tag && tag_end[-1] == '/';
        const char* name = closing ? tag + 1 : tag;
        i32 name_len = 0;
        while (name + name_len < tag_end && name[name_len] != ' ' && name[name_len] != '/' && name[name_len] != '\n' && name[name_len] != '>') name_len++;
        b32 is_interface = name_len == 9 && bmf_memcmp(name, "interface", 9) == 0;
        b32 is_message = (name_len == 7 && bmf_memcmp(name, "request", 7) == 0) || (name_len == 5 && bmf_memcmp(name, "event", 5) == 0);
        b32 is_arg = name_len == 3 && bmf_memcmp(name, "arg", 3) == 0;
        char value[128];
        if (is_interface && !closing) {
            wayland_xml_attribute(tag, tag_end, "name", value, (i32)sizeof value);
            interface = 0;
            for (i32 i = 0; i < (i32)(sizeof WAYLAND_INTERFACES / sizeof WAYLAND_INTERFACES[0]); i++)
                if (bmf_cstr_eq(WAYLAND_INTERFACES[i]->name, value)) interface = WAYLAND_INTERFACES[i];
            wayland_xml_attribute(tag, tag_end, "version", value, (i32)sizeof value);
            xml_version = 0;
            for (const char* v = value; *v >= '0' && *v <= '9'; v++) xml_version = xml_version * 10 + (*v - '0');
            request_index = event_index = 0;
            if (interface) {
                check->interfaces++;
                if (interface->version > xml_version) {
                    char text[160];
                    bmf_fmt_buf(text, (i32)sizeof text, "%s: our version %i is above the XML's %i", interface->name, interface->version, xml_version);
                    wayland_xml_problem(check, text);
                }
            }
        } else if (is_interface && closing) {
            if (interface && interface->version >= xml_version && (request_index != interface->method_count || event_index != interface->event_count)) {
                char text[160];
                bmf_fmt_buf(text, (i32)sizeof text, "%s: %i requests and %i events in the XML, %i and %i in ours", interface->name, request_index, event_index,
                            interface->method_count, interface->event_count);
                wayland_xml_problem(check, text);
            }
            interface = 0;
        } else if (is_message && !closing && interface) {
            in_message = 1;
            message_is_event = name_len == 5;
            wayland_xml_attribute(tag, tag_end, "name", message_name, (i32)sizeof message_name);
            sig_len = 0;
            arg_count = 0;
            if (wayland_xml_attribute(tag, tag_end, "since", value, (i32)sizeof value) && !(value[0] == '1' && value[1] == 0))
                for (const char* v = value; *v && sig_len < 60; v++) signature[sig_len++] = *v;
            signature[sig_len] = 0;
        } else if (is_arg && in_message) {
            char type[32], arg_interface[64], nullable[16];
            wayland_xml_attribute(tag, tag_end, "type", type, (i32)sizeof type);
            b32 typed = wayland_xml_attribute(tag, tag_end, "interface", arg_interface, (i32)sizeof arg_interface);
            wayland_xml_attribute(tag, tag_end, "allow-null", nullable, (i32)sizeof nullable);
            if (bmf_cstr_eq(nullable, "true") && sig_len < 60) signature[sig_len++] = '?';
            static const struct { const char* name; char code; } codes[] = {
                { "int", 'i' }, { "uint", 'u' }, { "fixed", 'f' }, { "string", 's' }, { "object", 'o' }, { "new_id", 'n' }, { "array", 'a' }, { "fd", 'h' },
            };
            char code = '!';
            for (i32 k = 0; k < 8; k++) if (bmf_cstr_eq(type, codes[k].name)) code = codes[k].code;
            if (code == 'n' && !typed) {   // an untyped new_id goes on the wire as interface name, version, id
                if (sig_len < 58) { signature[sig_len++] = 's'; signature[sig_len++] = 'u'; }
                if (arg_count < 14) { arg_types[arg_count++] = 0; arg_types[arg_count++] = 0; }
            }
            if (sig_len < 60) signature[sig_len++] = code;
            signature[sig_len] = 0;
            static char names[16][64];
            if (arg_count < 16) {
                if (typed) { bmf_fmt_buf(names[arg_count], 64, "%s", arg_interface); arg_types[arg_count] = names[arg_count]; }
                else arg_types[arg_count] = 0;
                arg_count++;
            }
        }
        b32 message_ends = in_message && ((is_message && closing) || (is_message && self_closing));
        if (message_ends && interface) {
            i32 index = message_is_event ? event_index++ : request_index++;
            i32 ours_count = message_is_event ? interface->event_count : interface->method_count;
            const wayland_message* ours = index < ours_count ? &(message_is_event ? interface->events : interface->methods)[index] : 0;
            check->messages++;
            char text[200];
            if (!ours) {
                if (interface->version >= xml_version) {
                    bmf_fmt_buf(text, (i32)sizeof text, "%s.%s: missing in ours", interface->name, message_name);
                    wayland_xml_problem(check, text);
                }
            } else if (!bmf_cstr_eq(ours->name, message_name) || !bmf_cstr_eq(ours->signature, signature)) {
                bmf_fmt_buf(text, (i32)sizeof text, "%s %s %i: XML %s \"%s\", ours %s \"%s\"", interface->name, message_is_event ? "event" : "request", index,
                            message_name, signature, ours->name, ours->signature);
                wayland_xml_problem(check, text);
            } else {
                for (i32 a = 0; a < arg_count; a++) {
                    const char* mine = ours->types[a] ? ours->types[a]->name : 0;
                    b32 same = (!mine && !arg_types[a]) || (mine && arg_types[a] && bmf_cstr_eq(mine, arg_types[a]));
                    if (same) continue;
                    bmf_fmt_buf(text, (i32)sizeof text, "%s.%s argument %i: XML %s, ours %s", interface->name, message_name, a,
                                arg_types[a] ? arg_types[a] : "-", mine ? mine : "-");
                    wayland_xml_problem(check, text);
                }
            }
            in_message = 0;
        }
        c = tag_end;
    }
}

// A fragment written from the specification, so the comparison itself runs where the XML files
// are not installed; and the same with one argument type changed, which must be found.
static const char WAYLAND_TEST_XML[] =
    "<protocol name=\"fragment\">\n"
    "  <!-- comments <are> skipped -->\n"
    "  <interface name=\"wl_keyboard\" version=\"9\">\n"
    "    <enum name=\"keymap_format\"><entry name=\"no_keymap\" value=\"0\"/></enum>\n"
    "    <event name=\"keymap\"><arg name=\"format\" type=\"uint\" enum=\"keymap_format\"/><arg name=\"fd\" type=\"fd\"/><arg name=\"size\" type=\"uint\"/></event>\n"
    "    <event name=\"enter\"><arg name=\"serial\" type=\"uint\"/><arg name=\"surface\" type=\"object\" interface=\"wl_surface\"/><arg name=\"keys\" type=\"array\"/></event>\n"
    "    <event name=\"leave\"><arg name=\"serial\" type=\"uint\"/><arg name=\"surface\" type=\"object\" interface=\"wl_surface\"/></event>\n"
    "    <event name=\"key\"><arg name=\"serial\" type=\"uint\"/><arg name=\"time\" type=\"uint\"/><arg name=\"key\" type=\"uint\"/><arg name=\"state\" type=\"uint\"/></event>\n"
    "    <event name=\"modifiers\"><arg name=\"serial\" type=\"uint\"/><arg name=\"mods_depressed\" type=\"uint\"/><arg name=\"mods_latched\" type=\"uint\"/><arg name=\"mods_locked\" type=\"uint\"/><arg name=\"group\" type=\"uint\"/></event>\n"
    "    <request name=\"release\" type=\"destructor\" since=\"3\">\n      <description summary=\"release the keyboard object\"/>\n    </request>\n"
    "    <event name=\"repeat_info\" since=\"4\"><arg name=\"rate\" type=\"int\"/><arg name=\"delay\" type=\"int\"/></event>\n"
    "  </interface>\n"
    "  <interface name=\"wl_registry\" version=\"1\">\n"
    "    <request name=\"bind\"><arg name=\"name\" type=\"uint\"/><arg name=\"id\" type=\"new_id\"/></request>\n"
    "    <event name=\"global\"><arg name=\"name\" type=\"uint\"/><arg name=\"interface\" type=\"string\"/><arg name=\"version\" type=\"uint\"/></event>\n"
    "    <event name=\"global_remove\"><arg name=\"name\" type=\"uint\"/></event>\n"
    "  </interface>\n"
    "  <interface name=\"xdg_surface\" version=\"6\">\n"
    "    <request name=\"destroy\" type=\"destructor\"/>\n"
    "    <request name=\"get_toplevel\"><arg name=\"id\" type=\"new_id\" interface=\"xdg_toplevel\"/></request>\n"
    "    <request name=\"get_popup\"><arg name=\"id\" type=\"new_id\" interface=\"xdg_popup\"/><arg name=\"parent\" type=\"object\" interface=\"xdg_surface\" allow-null=\"true\"/><arg name=\"positioner\" type=\"object\" interface=\"xdg_positioner\"/></request>\n"
    "    <request name=\"set_window_geometry\"><arg name=\"x\" type=\"int\"/><arg name=\"y\" type=\"int\"/><arg name=\"width\" type=\"int\"/><arg name=\"height\" type=\"int\"/></request>\n"
    "    <request name=\"ack_configure\"><arg name=\"serial\" type=\"uint\"/></request>\n"
    "    <event name=\"configure\"><arg name=\"serial\" type=\"uint\"/></event>\n"
    "  </interface>\n"
    "  <interface name=\"not_ours\" version=\"1\"><request name=\"x\"><arg name=\"y\" type=\"int\"/></request></interface>\n"
    "</protocol>\n";

static void test_platform_wayland_xml(bmf_test* t) {
    // The comparison on the fragment: 3 interfaces, 16 messages, no problem; a changed type and
    // a lost nullable mark are found.
    wayland_xml_check check;
    bmf_memset(&check, 0, sizeof check);
    wayland_xml_compare(WAYLAND_TEST_XML, (i64)sizeof WAYLAND_TEST_XML - 1, &check);
    bmf_check(t, check.problem_count == 0 && check.interfaces == 3 && check.messages == 16, __FILE__, __LINE__, check.problems[0] ? check.problems : "fragment matches");
    static char mutated[sizeof WAYLAND_TEST_XML];
    bmf_memcpy(mutated, WAYLAND_TEST_XML, sizeof WAYLAND_TEST_XML);
    i32 changes = 0;
    for (i32 i = 0; mutated[i] && changes < 2; i++) {
        if (bmf_memcmp(mutated + i, "name=\"rate\" type=\"int\"", 22) == 0) { mutated[i + 18] = 'u'; changes++; }   // "int" -> "unt": not a type
        if (bmf_memcmp(mutated + i, "allow-null=\"true\"", 17) == 0) { mutated[i + 12] = 'f'; changes++; }      // "true" -> "frue"
    }
    bmf_memset(&check, 0, sizeof check);
    wayland_xml_compare(mutated, (i64)sizeof WAYLAND_TEST_XML - 1, &check);
    bmf_check(t, changes == 2 && check.problem_count == 2, __FILE__, __LINE__, "the comparison finds a changed type and a lost allow-null");

    // The installed protocol files (O-7: libwayland-dev and wayland-protocols in WSL).
    static const char* const files[] = {
        "/usr/share/wayland/wayland.xml",
        "/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml",
        "/usr/share/wayland-protocols/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml",
        "/usr/share/wayland-protocols/unstable/relative-pointer/relative-pointer-unstable-v1.xml",          // task B-21a
        "/usr/share/wayland-protocols/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml",
    };
    enum { XML_FILES = (i32)(sizeof files / sizeof files[0]) };
    bmf_memset(&check, 0, sizeof check);
    i32 found = 0;
    for (i32 f = 0; f < XML_FILES; f++) {
        bmf_file_map map;
        if (bmf_platform_file_map(files[f], &map) != BMF_OK) continue;
        found++;
        wayland_xml_compare((const char*)map.data, map.size, &check);
        bmf_platform_file_unmap(&map);
    }
    char note[256];
    if (found == 0) {
        bmf_fmt_buf(note, (i32)sizeof note, "protocol XML not installed (O-7: libwayland-dev, wayland-protocols): only the fragment compared");
    } else {
        bmf_fmt_buf(note, (i32)sizeof note, "%i of %i XML files: %i interfaces, %i messages compared", found, (i32)XML_FILES, check.interfaces, check.messages);
        bmf_check(t, check.problem_count == 0, __FILE__, __LINE__, check.problems[0] ? check.problems : "tables match the XML");
    }
    bmf_test_note(t, note);
}
#endif

#if BMF_OS_LINUX
// The since-version of a message (its signature's leading number), 1 without one.
static i32 wayland_message_since(const wayland_message* message) {
    i32 since = 0;
    for (const char* c = message->signature; *c >= '0' && *c <= '9'; c++) since = since * 10 + (*c - '0');
    return since > 0 ? since : 1;
}

// Compares one of our interface tables with libwayland's table of the same interface: the
// messages both versions have must agree in name, signature and argument interfaces; a message
// only one side has must be newer than the other side's version.
static i32 wayland_compare_tables(const wayland_interface* ours, const wayland_interface* theirs, char* problems, i32 capacity) {
    i32 found = 0;
    i32 used = 0;
    while (problems[used]) used++;
    for (i32 direction = 0; direction < 2; direction++) {
        const wayland_message* a = direction ? ours->events : ours->methods;
        const wayland_message* b = direction ? theirs->events : theirs->methods;
        i32 a_count = direction ? ours->event_count : ours->method_count;
        i32 b_count = direction ? theirs->event_count : theirs->method_count;
        i32 common = a_count < b_count ? a_count : b_count;
        for (i32 m = 0; m < common; m++) {
            b32 same = bmf_cstr_eq(a[m].name, b[m].name) && bmf_cstr_eq(a[m].signature, b[m].signature);
            b32 untyped_bind = bmf_cstr_eq(a[m].signature, "usun");
            i32 arguments = 0;
            for (const char* c = a[m].signature; *c; c++) if (!(*c >= '0' && *c <= '9') && *c != '?') arguments++;
            for (i32 k = 0; same && k < arguments && !untyped_bind; k++) {
                const wayland_interface* x = a[m].types[k];
                const wayland_interface* y = b[m].types ? b[m].types[k] : 0;
                same = (!x && !y) || (x && y && bmf_cstr_eq(x->name, y->name));
            }
            if (same) continue;
            found++;
            used += bmf_fmt_buf(problems + used, capacity - used, "%s %s %i: ours %s \"%s\", libwayland %s \"%s\"; ", ours->name,
                                direction ? "event" : "request", m, a[m].name, a[m].signature, b[m].name, b[m].signature);
        }
        for (i32 m = common; m < a_count; m++)
            if (wayland_message_since(&a[m]) <= theirs->version) { found++; used += bmf_fmt_buf(problems + used, capacity - used, "%s.%s: not in libwayland's v%i; ", ours->name, a[m].name, theirs->version); }
        for (i32 m = common; m < b_count; m++)
            if (wayland_message_since(&b[m]) <= ours->version) { found++; used += bmf_fmt_buf(problems + used, capacity - used, "%s.%s: missing in ours (v%i); ", ours->name, b[m].name, ours->version); }
    }
    return found;
}

// Our core-protocol tables (wayland.xml) against the ones libwayland-client exports (generated
// from the wayland.xml of the installed libwayland: 1.22 in WSL's Ubuntu 24.04).
static void test_platform_wayland_core_tables(bmf_test* t) {
    if (!linux_wayland_load()) {
        bmf_test_note(t, "skipped: libwayland-client.so.0 not loaded");
        return;
    }
    static const struct { const wayland_interface* ours; const char* symbol; } core_tables[] = {
        { &WL_REGISTRY, "wl_registry_interface" }, { &WL_CALLBACK, "wl_callback_interface" }, { &WL_COMPOSITOR, "wl_compositor_interface" },
        { &WL_REGION, "wl_region_interface" }, { &WL_SURFACE, "wl_surface_interface" }, { &WL_SHM, "wl_shm_interface" },
        { &WL_SHM_POOL, "wl_shm_pool_interface" }, { &WL_BUFFER, "wl_buffer_interface" }, { &WL_SEAT, "wl_seat_interface" },
        { &WL_POINTER, "wl_pointer_interface" }, { &WL_KEYBOARD, "wl_keyboard_interface" }, { &WL_TOUCH, "wl_touch_interface" },
        { &WL_OUTPUT, "wl_output_interface" },
    };
    char problems[1024] = { 0 };
    i32 found = 0, compared = 0;
    char versions[256];
    i32 versions_len = 0;
    for (i32 i = 0; i < (i32)(sizeof core_tables / sizeof core_tables[0]); i++) {
        const wayland_interface* theirs = (const wayland_interface*)bmf_platform_library_symbol(linux_wayland_lib.lib_wayland, core_tables[i].symbol);
        if (!theirs) { found++; continue; }
        compared++;
        found += wayland_compare_tables(core_tables[i].ours, theirs, problems, (i32)sizeof problems);
        if (theirs->version != core_tables[i].ours->version && versions_len < 200)
            versions_len += bmf_fmt_buf(versions + versions_len, (i32)sizeof versions - versions_len, " %s v%i (ours v%i)", theirs->name, theirs->version, core_tables[i].ours->version);
    }
    bmf_check(t, found == 0 && compared == 13, __FILE__, __LINE__, problems[0] ? problems : "13 core tables found in libwayland-client");
    char note[320];
    bmf_fmt_buf(note, (i32)sizeof note, "%i core interfaces compared with libwayland-client's; other versions:%s", compared, versions_len ? versions : " none");
    bmf_test_note(t, note);
}
#endif

#if BMF_OS_LINUX
// Linux gamepads (task 3-26): recorded evdev event streams of three pad layouts through the
// layout and frame logic of linux_gamepad.c, the ioctl numbers, devices that are not pads, and
// the slot, read and unplug path with a pipe standing in for /dev/input/eventN.
static void gamepad_caps_key(linux_pad_caps* caps, u32 code) { caps->keys[code >> 6] |= 1ull << (code & 63); }
static void gamepad_caps_axis(linux_pad_caps* caps, u32 axis, i32 minimum, i32 maximum, i32 value) {
    caps->axes |= 1ull << axis;
    caps->abs[axis].minimum = minimum;
    caps->abs[axis].maximum = maximum;
    caps->abs[axis].value = value;
}
static linux_input_event gamepad_event(u32 type, u32 code, i32 value) {
    linux_input_event e;
    bmf_memset(&e, 0, sizeof e);
    e.type = (u16)type;
    e.code = (u16)code;
    e.value = value;
    return e;
}
static linux_input_event gamepad_key(u32 code, i32 value) { return gamepad_event(LINUX_EV_KEY, code, value); }
static linux_input_event gamepad_abs(u32 code, i32 value) { return gamepad_event(LINUX_EV_ABS, code, value); }
static linux_input_event gamepad_syn(void) { return gamepad_event(LINUX_EV_SYN, LINUX_SYN_REPORT, 0); }
static b32 gamepad_near(f32 a, f32 b) { return bmf_fabsf(a - b) < 1e-5f; }

static void test_platform_evdev_gamepads(bmf_test* t) {
    // ioctl numbers against the values of linux/input.h's macros.
    bmf_check(t, linux_eviocgbit(LINUX_EV_KEY, 96) == 0x80604521u && linux_eviocgbit(LINUX_EV_ABS, 8) == 0x80084523u, __FILE__, __LINE__, "EVIOCGBIT");
    bmf_check(t, linux_eviocgabs(LINUX_ABS_X) == 0x80184540u && linux_eviocgabs(LINUX_ABS_HAT0Y) == 0x80184551u, __FILE__, __LINE__, "EVIOCGABS");
    bmf_check(t, linux_eviocgkey(96) == 0x80604518u && linux_eviocgid() == 0x80084502u, __FILE__, __LINE__, "EVIOCGKEY, EVIOCGID");

    static const u32 face[] = { LINUX_BTN_SOUTH, LINUX_BTN_EAST, LINUX_BTN_NORTH, LINUX_BTN_WEST, LINUX_BTN_TL, LINUX_BTN_TR,
                                LINUX_BTN_SELECT, LINUX_BTN_START, LINUX_BTN_THUMBL, LINUX_BTN_THUMBR };
    bmf_gamepad pad_state;
    linux_pad pad;

    // Layout 1, an Xbox pad on xpad: sticks -32768..32767, triggers 0..1023 (Xbox One), the D-pad
    // as a hat, Xbox labels (BTN_NORTH = BTN_X is the left button), START held when opened.
    linux_pad_caps xbox;
    bmf_memset(&xbox, 0, sizeof xbox);
    for (i32 k = 0; k < 10; k++) gamepad_caps_key(&xbox, face[k]);
    gamepad_caps_key(&xbox, 0x13c);   // BTN_MODE: no bmf button
    xbox.keys_down[LINUX_BTN_START >> 6] |= 1ull << (LINUX_BTN_START & 63);
    gamepad_caps_axis(&xbox, LINUX_ABS_X, -32768, 32767, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_Y, -32768, 32767, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_RX, -32768, 32767, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_RY, -32768, 32767, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_Z, 0, 1023, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_RZ, 0, 1023, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_HAT0X, -1, 1, 0);
    gamepad_caps_axis(&xbox, LINUX_ABS_HAT0Y, -1, 1, 0);
    xbox.xbox_labels = 1;
    bmf_check(t, linux_pad_layout(&xbox, &pad), __FILE__, __LINE__, "xbox: a gamepad");
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, pad_state.connected && pad_state.buttons == BMF_GAMEPAD_START && pad_state.left_x == 0.0f && pad_state.left_trigger == 0.0f,
              __FILE__, __LINE__, "xbox: the state at open (START held, centered)");
    const linux_input_event xbox_1[] = {
        gamepad_abs(LINUX_ABS_X, 32767), gamepad_abs(LINUX_ABS_Y, -32768), gamepad_key(LINUX_BTN_SOUTH, 1),
        gamepad_key(LINUX_BTN_NORTH, 1), gamepad_abs(LINUX_ABS_RZ, 1023), gamepad_abs(LINUX_ABS_HAT0Y, -1), gamepad_syn(),
        gamepad_key(LINUX_BTN_SOUTH, 0), gamepad_abs(LINUX_ABS_Z, 1023),   // a frame without its SYN_REPORT yet
    };
    linux_pad_feed(&pad, xbox_1, (i32)(sizeof xbox_1 / sizeof xbox_1[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check_eq_i64(t, pad_state.buttons, BMF_GAMEPAD_A | BMF_GAMEPAD_X | BMF_GAMEPAD_START | BMF_GAMEPAD_DPAD_UP, __FILE__, __LINE__, "xbox: A, X (BTN_NORTH on xpad), START, hat up");
    bmf_check(t, pad_state.left_x == pad_state.left_y && gamepad_near(pad_state.left_x, 0.70710678f), __FILE__, __LINE__, "xbox: left stick up-right, radial, +y up");
    bmf_check(t, pad_state.right_trigger == 1.0f && pad_state.left_trigger == 0.0f && pad_state.right_x == 0.0f, __FILE__, __LINE__, "xbox: right trigger full, the unfinished frame not applied");
    const linux_input_event xbox_2[] = { gamepad_syn() };   // ends the frame above
    linux_pad_feed(&pad, xbox_2, 1);
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, !(pad_state.buttons & BMF_GAMEPAD_A) && pad_state.left_trigger == 1.0f, __FILE__, __LINE__, "xbox: the frame applied at SYN_REPORT");
    const linux_input_event xbox_3[] = {
        gamepad_abs(LINUX_ABS_Z, 120), gamepad_abs(LINUX_ABS_RY, 32767), gamepad_key(LINUX_BTN_WEST, 1),
        gamepad_key(LINUX_BTN_START, 0), gamepad_abs(LINUX_ABS_HAT0Y, 0), gamepad_abs(LINUX_ABS_HAT0X, 1),
        gamepad_abs(LINUX_ABS_X, 0), gamepad_abs(LINUX_ABS_Y, 7000), gamepad_syn(),
    };
    linux_pad_feed(&pad, xbox_3, (i32)(sizeof xbox_3 / sizeof xbox_3[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check_eq_i64(t, pad_state.buttons, BMF_GAMEPAD_X | BMF_GAMEPAD_Y | BMF_GAMEPAD_DPAD_RIGHT, __FILE__, __LINE__, "xbox: Y (BTN_WEST on xpad), hat right");
    bmf_check(t, pad_state.left_trigger == 0.0f, __FILE__, __LINE__, "xbox: trigger 120 of 1023 = 29 of 255: under the threshold");
    bmf_check(t, pad_state.right_x == 0.0f && gamepad_near(pad_state.right_y, -1.0f), __FILE__, __LINE__, "xbox: right stick full down");
    bmf_check(t, pad_state.left_x == 0.0f && pad_state.left_y == 0.0f, __FILE__, __LINE__, "xbox: 7000 down is inside the dead zone (7849)");

    // Layout 2, a DualSense on hid-playstation: sticks 0..255 centered at 128, analog triggers
    // 0..255 plus the digital BTN_TL2/TR2, the hat, positional labels (BTN_NORTH = triangle = Y).
    linux_pad_caps sense;
    bmf_memset(&sense, 0, sizeof sense);
    for (i32 k = 0; k < 10; k++) gamepad_caps_key(&sense, face[k]);
    gamepad_caps_key(&sense, LINUX_BTN_TL2);
    gamepad_caps_key(&sense, LINUX_BTN_TR2);
    gamepad_caps_axis(&sense, LINUX_ABS_X, 0, 255, 128);
    gamepad_caps_axis(&sense, LINUX_ABS_Y, 0, 255, 128);
    gamepad_caps_axis(&sense, LINUX_ABS_Z, 0, 255, 0);
    gamepad_caps_axis(&sense, LINUX_ABS_RX, 0, 255, 128);
    gamepad_caps_axis(&sense, LINUX_ABS_RY, 0, 255, 128);
    gamepad_caps_axis(&sense, LINUX_ABS_RZ, 0, 255, 0);
    gamepad_caps_axis(&sense, LINUX_ABS_HAT0X, -1, 1, 0);
    gamepad_caps_axis(&sense, LINUX_ABS_HAT0Y, -1, 1, 0);
    bmf_check(t, linux_pad_layout(&sense, &pad), __FILE__, __LINE__, "dualsense: a gamepad");
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, pad_state.buttons == 0 && pad_state.left_x == 0.0f && pad_state.left_y == 0.0f && pad_state.right_x == 0.0f, __FILE__, __LINE__, "dualsense: 128 of 0..255 is centered");
    const linux_input_event sense_1[] = {
        gamepad_abs(LINUX_ABS_RX, 255), gamepad_abs(LINUX_ABS_RY, 0), gamepad_key(LINUX_BTN_NORTH, 1), gamepad_key(LINUX_BTN_WEST, 1),
        gamepad_abs(LINUX_ABS_Z, 255), gamepad_key(LINUX_BTN_TL2, 1), gamepad_abs(LINUX_ABS_HAT0X, -1), gamepad_syn(),
    };
    linux_pad_feed(&pad, sense_1, (i32)(sizeof sense_1 / sizeof sense_1[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check_eq_i64(t, pad_state.buttons, BMF_GAMEPAD_Y | BMF_GAMEPAD_X | BMF_GAMEPAD_DPAD_LEFT, __FILE__, __LINE__, "dualsense: triangle Y, square X, hat left");
    bmf_check(t, pad_state.right_x == pad_state.right_y && gamepad_near(pad_state.right_x, 0.70710678f), __FILE__, __LINE__, "dualsense: right stick up-right");
    bmf_check(t, pad_state.left_trigger == 1.0f, __FILE__, __LINE__, "dualsense: left trigger full");
    const linux_input_event sense_2[] = {
        gamepad_abs(LINUX_ABS_Z, 0), gamepad_abs(LINUX_ABS_RZ, 30), gamepad_abs(LINUX_ABS_HAT0X, 1), gamepad_abs(LINUX_ABS_X, 140),
        gamepad_abs(LINUX_ABS_HAT0Y, 1), gamepad_syn(),
    };
    linux_pad_feed(&pad, sense_2, (i32)(sizeof sense_2 / sizeof sense_2[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, pad_state.left_trigger == 0.0f, __FILE__, __LINE__, "dualsense: the analog axis wins over a held BTN_TL2");
    bmf_check(t, pad_state.right_trigger == 0.0f && pad_state.left_x == 0.0f, __FILE__, __LINE__, "dualsense: trigger 30 (the threshold) and stick 140 (raw 3212) read 0");
    bmf_check_eq_i64(t, pad_state.buttons, BMF_GAMEPAD_Y | BMF_GAMEPAD_X | BMF_GAMEPAD_DPAD_RIGHT | BMF_GAMEPAD_DPAD_DOWN, __FILE__, __LINE__, "dualsense: hat right and down");
    const linux_input_event sense_3[] = { gamepad_abs(LINUX_ABS_RZ, 31), gamepad_syn() };
    linux_pad_feed(&pad, sense_3, 2);
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, gamepad_near(pad_state.right_trigger, 1.0f / 225.0f), __FILE__, __LINE__, "dualsense: trigger 31 just over the threshold");

    // Layout 3, a generic HID pad (DirectInput style): the right stick on ABS_Z/ABS_RZ, digital
    // triggers only, the D-pad as BTN_DPAD_* buttons, no hat.
    linux_pad_caps generic;
    bmf_memset(&generic, 0, sizeof generic);
    for (i32 k = 0; k < 10; k++) gamepad_caps_key(&generic, face[k]);
    gamepad_caps_key(&generic, LINUX_BTN_TL2);
    gamepad_caps_key(&generic, LINUX_BTN_TR2);
    for (u32 code = LINUX_BTN_DPAD_UP; code <= LINUX_BTN_DPAD_RIGHT; code++) gamepad_caps_key(&generic, code);
    gamepad_caps_axis(&generic, LINUX_ABS_X, 0, 255, 128);
    gamepad_caps_axis(&generic, LINUX_ABS_Y, 0, 255, 128);
    gamepad_caps_axis(&generic, LINUX_ABS_Z, 0, 255, 128);
    gamepad_caps_axis(&generic, LINUX_ABS_RZ, 0, 255, 128);
    bmf_check(t, linux_pad_layout(&generic, &pad), __FILE__, __LINE__, "generic: a gamepad");
    bmf_check(t, pad.axis_code[LINUX_PAD_RIGHT_X] == LINUX_ABS_Z && pad.axis_code[LINUX_PAD_RIGHT_Y] == LINUX_ABS_RZ &&
                 pad.axis_code[LINUX_PAD_LEFT_TRIGGER] < 0 && pad.axis_code[LINUX_PAD_HAT_X] < 0, __FILE__, __LINE__, "generic: right stick on Z/RZ, no trigger axes, no hat");
    const linux_input_event generic_1[] = {
        gamepad_abs(LINUX_ABS_Z, 0), gamepad_key(LINUX_BTN_TL2, 1), gamepad_key(LINUX_BTN_DPAD_DOWN, 1), gamepad_key(LINUX_BTN_SOUTH, 1),
        gamepad_key(LINUX_BTN_SOUTH, 2), gamepad_syn(),   // 2: the kernel's autorepeat, still held
    };
    linux_pad_feed(&pad, generic_1, (i32)(sizeof generic_1 / sizeof generic_1[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check_eq_i64(t, pad_state.buttons, BMF_GAMEPAD_A | BMF_GAMEPAD_DPAD_DOWN, __FILE__, __LINE__, "generic: A, D-pad down button");
    bmf_check(t, pad_state.left_trigger == 1.0f && pad_state.right_trigger == 0.0f, __FILE__, __LINE__, "generic: digital left trigger");
    bmf_check(t, pad_state.right_x < -0.99f && bmf_fabsf(pad_state.right_y) < 0.01f, __FILE__, __LINE__, "generic: right stick (Z) full left");
    // SYN_DROPPED: the rest of the frame is skipped and the state read again at SYN_REPORT (a pad
    // without a device keeps its state).
    const linux_input_event generic_2[] = {
        gamepad_key(LINUX_BTN_EAST, 1), gamepad_event(LINUX_EV_SYN, LINUX_SYN_DROPPED, 0), gamepad_key(LINUX_BTN_SOUTH, 0), gamepad_syn(),
    };
    linux_pad_feed(&pad, generic_2, (i32)(sizeof generic_2 / sizeof generic_2[0]));
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, pad.resyncs == 1 && pad_state.buttons == (BMF_GAMEPAD_A | BMF_GAMEPAD_DPAD_DOWN), __FILE__, __LINE__, "generic: SYN_DROPPED skips to the next report and resyncs");
    const linux_input_event generic_3[] = { gamepad_key(LINUX_BTN_EAST, 1), gamepad_syn() };
    linux_pad_feed(&pad, generic_3, 2);
    linux_pad_state(&pad, &pad_state);
    bmf_check(t, (pad_state.buttons & BMF_GAMEPAD_B) != 0, __FILE__, __LINE__, "generic: events after the resync apply");

    // Not gamepads: a keyboard, a pad's motion sensors (axes, no keys), a touchpad, a device with
    // BTN_SOUTH but no stick.
    linux_pad_caps other;
    bmf_memset(&other, 0, sizeof other);
    gamepad_caps_key(&other, 30);   // KEY_A
    gamepad_caps_key(&other, 28);   // KEY_ENTER
    bmf_check(t, !linux_pad_layout(&other, &pad), __FILE__, __LINE__, "keyboard: not a gamepad");
    bmf_memset(&other, 0, sizeof other);
    for (u32 axis = LINUX_ABS_X; axis <= LINUX_ABS_RZ; axis++) gamepad_caps_axis(&other, axis, -32768, 32767, 0);
    bmf_check(t, !linux_pad_layout(&other, &pad), __FILE__, __LINE__, "motion sensors: not a gamepad");
    bmf_memset(&other, 0, sizeof other);
    gamepad_caps_key(&other, 0x14a);   // BTN_TOUCH
    gamepad_caps_key(&other, 0x110);   // BTN_LEFT
    gamepad_caps_axis(&other, LINUX_ABS_X, 0, 1920, 0);
    gamepad_caps_axis(&other, LINUX_ABS_Y, 0, 1080, 0);
    bmf_check(t, !linux_pad_layout(&other, &pad), __FILE__, __LINE__, "touchpad: not a gamepad");
    bmf_memset(&other, 0, sizeof other);
    gamepad_caps_key(&other, LINUX_BTN_SOUTH);
    bmf_check(t, !linux_pad_layout(&other, &pad), __FILE__, __LINE__, "buttons without a stick: not a gamepad");

    // Slots, reads and unplug: a pipe stands in for the device (whole input_event records,
    // non-blocking). No rescans during this part.
    linux_gamepad_close_all();
    platform_drain_events();
    bmf_check(t, !bmf_platform_gamepad_get(0, &pad_state), __FILE__, __LINE__, "no pad before one is attached");
    linux_gamepad.started = 1;
    linux_gamepad.notify_fd = -1;
    linux_gamepad.next_scan_ns = (i64)1 << 62;
    i32 fds[2] = { -1, -1 };
    bmf_check(t, linux_syscall2(LINUX_SYS_pipe2, (i64)fds, LINUX_O_NONBLOCK | LINUX_O_CLOEXEC) == 0, __FILE__, __LINE__, "pipe");
    linux_pad_layout(&sense, &pad);
    pad.fd = fds[0];
    pad.device = 1000;
    i32 slot = linux_gamepad_attach(&pad);
    bmf_event event;
    bmf_check(t, slot >= 0 && bmf_platform_event_pop(&event) && event.type == BMF_EVENT_GAMEPAD_CONNECTED && event.gamepad.index == slot,
              __FILE__, __LINE__, "attached: GAMEPAD_CONNECTED");
    linux_input_event stream[150];   // 75 frames: more than one 64-event read
    for (i32 i = 0; i < 75; i++) {
        stream[2 * i] = gamepad_abs(LINUX_ABS_RX, i);
        stream[2 * i + 1] = gamepad_syn();
    }
    stream[0] = gamepad_key(LINUX_BTN_SOUTH, 1);
    bmf_check(t, linux_syscall3(LINUX_SYS_write, fds[1], (i64)stream, (i64)sizeof stream) == (i64)sizeof stream, __FILE__, __LINE__, "stream written");
    linux_gamepad_poll(0);
    linux_pad expected_pad;
    linux_pad_layout(&sense, &expected_pad);
    linux_pad_feed(&expected_pad, stream, 150);
    bmf_gamepad expected;
    linux_pad_state(&expected_pad, &expected);
    bmf_check(t, bmf_platform_gamepad_get(slot, &pad_state) && bmf_memcmp(&pad_state, &expected, sizeof expected) == 0 &&
                 pad_state.buttons == BMF_GAMEPAD_A && pad_state.right_x < -0.2f, __FILE__, __LINE__, "read through the pipe: the fed state");
    linux_syscall1(LINUX_SYS_close, fds[1]);   // end of file: the device is gone
    linux_gamepad_poll(0);
    bmf_check(t, bmf_platform_event_pop(&event) && event.type == BMF_EVENT_GAMEPAD_DISCONNECTED && event.gamepad.index == slot && !bmf_platform_gamepad_get(slot, &pad_state),
              __FILE__, __LINE__, "unplugged: GAMEPAD_DISCONNECTED, the slot empty");

    // The rescan rule without a watch: at most once a second.
    linux_gamepad.next_scan_ns = 0;
    i32 scans = linux_gamepad.scans;
    linux_gamepad_poll(5000000000ll);
    linux_gamepad_poll(5500000000ll);
    i32 after_half = linux_gamepad.scans;
    linux_gamepad_poll(6000000000ll);
    bmf_check(t, after_half == scans + 1 && linux_gamepad.scans == scans + 2, __FILE__, __LINE__, "rescan at most once a second");
    linux_gamepad_close_all();
    platform_drain_events();
}
#endif

#if BMF_OS_WINDOWS
// The pending events' types as a string of letters: C MOUSE_CAPTURED, R MOUSE_RELEASED,
// L FOCUS_LOST, G FOCUS_GAINED (other events left out).
static void platform_capture_events(char* out, i32 capacity) {
    i32 n = 0;
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        char c = event.type == BMF_EVENT_MOUSE_CAPTURED ? 'C' : event.type == BMF_EVENT_MOUSE_RELEASED ? 'R'
               : event.type == BMF_EVENT_FOCUS_LOST ? 'L' : event.type == BMF_EVENT_FOCUS_GAINED ? 'G' : 0;
        if (c && n < capacity - 1) out[n++] = c;
    }
    out[n] = 0;
}

// platform.window_capture (task B-21a): a window without the focus refuses a capture
// (MOUSE_RELEASED); the cursor hides over the client area (WM_SETCURSOR) during a capture and
// after show_cursor(0). With the keyboard focus (a shown window brought to the front; skipped
// loudly when Windows refuses, e.g. a locked console): the capture clips the cursor to one pixel
// in the client area's middle (MOUSE_CAPTURED), WM_KILLFOCUS ends it with FOCUS_LOST and no
// MOUSE_RELEASED, a release on request puts the cursor back where it was (MOUSE_RELEASED).
static void test_platform_window_capture(bmf_test* t) {
    platform_drain_events();
    bmf_window_desc desc = { "bmf capture test", 320, 200, 1, BMF_WINDOW_SYSTEM_DEFAULT };
    bmf_check(t, bmf_platform_window_open(&desc), __FILE__, __LINE__, "open hidden window");
    HWND hwnd = (HWND)bmf_platform_window_native();
    bmf_platform_poll_events();
    platform_drain_events();
    char events[32];

    bmf_platform_mouse_capture(1);
    platform_capture_events(events, (i32)sizeof events);
    bmf_check(t, bmf_cstr_eq(events, "R") && !win32_window.captured, __FILE__, __LINE__, "a hidden window refuses the capture");
    bmf_platform_mouse_capture(0);
    platform_capture_events(events, (i32)sizeof events);
    bmf_check(t, bmf_cstr_eq(events, ""), __FILE__, __LINE__, "releasing nothing sends nothing");

    // The cursor over the client area: WM_SETCURSOR with HTCLIENT hides it (returns 1) only when asked.
    LRESULT shown = SendMessageW(hwnd, WIN32_WM_SETCURSOR, (WPARAM)hwnd, WIN32_HTCLIENT | (WIN32_WM_MOUSEMOVE << 16));
    bmf_platform_mouse_show_cursor(0);
    LRESULT hidden = SendMessageW(hwnd, WIN32_WM_SETCURSOR, (WPARAM)hwnd, WIN32_HTCLIENT | (WIN32_WM_MOUSEMOVE << 16));
    LRESULT border = SendMessageW(hwnd, WIN32_WM_SETCURSOR, (WPARAM)hwnd, 2 | (WIN32_WM_MOUSEMOVE << 16));   // HTCAPTION: the system's
    bmf_platform_mouse_show_cursor(1);
    bmf_check(t, hidden == 1 && border != 1 && win32_window.cursor_hidden == 0, __FILE__, __LINE__, "show_cursor(0) hides it over the client area only");
    (void)shown;

    // With the focus: shown and brought to the front.
    ShowWindow(hwnd, 5);   // SW_SHOW
    SetForegroundWindow(hwnd);
    for (i32 i = 0; i < 20 && GetFocus() != hwnd; i++) { bmf_platform_poll_events(); bmf_platform_sleep_ns(10000000); }
    bmf_platform_poll_events();
    platform_drain_events();
    if (GetFocus() != hwnd) {
        bmf_test_note(t, "focused part skipped: Windows did not give the test window the keyboard focus (locked console or another foreground app)");
    } else {
        POINT before;
        GetCursorPos(&before);
        bmf_platform_mouse_capture(1);
        platform_capture_events(events, (i32)sizeof events);
        RECT clip, client;
        GetClipCursor(&clip);
        GetClientRect(hwnd, &client);
        POINT middle = { (client.right - client.left) / 2, (client.bottom - client.top) / 2 };
        ClientToScreen(hwnd, &middle);
        bmf_check(t, bmf_cstr_eq(events, "C") && win32_window.captured, __FILE__, __LINE__, "captured with the focus");
        bmf_check(t, clip.left == middle.x && clip.top == middle.y && clip.right == middle.x + 1 && clip.bottom == middle.y + 1, __FILE__, __LINE__, "clipped to the middle pixel");
        hidden = SendMessageW(hwnd, WIN32_WM_SETCURSOR, (WPARAM)hwnd, WIN32_HTCLIENT | (WIN32_WM_MOUSEMOVE << 16));
        bmf_check(t, hidden == 1, __FILE__, __LINE__, "no cursor during the capture");
        bmf_platform_mouse_capture(1);
        platform_capture_events(events, (i32)sizeof events);
        bmf_check(t, bmf_cstr_eq(events, ""), __FILE__, __LINE__, "a second request while captured: nothing");
        SendMessageW(hwnd, WIN32_WM_KILLFOCUS, 0, 0);
        platform_capture_events(events, (i32)sizeof events);
        GetClipCursor(&clip);
        bmf_check(t, bmf_cstr_eq(events, "L") && !win32_window.captured && (clip.right - clip.left) > 1, __FILE__, __LINE__, "focus loss: released, FOCUS_LOST only");
        SetForegroundWindow(hwnd);
        SendMessageW(hwnd, WIN32_WM_SETFOCUS, 0, 0);
        for (i32 i = 0; i < 20 && GetFocus() != hwnd; i++) { bmf_platform_poll_events(); bmf_platform_sleep_ns(10000000); }
        platform_drain_events();
        SetCursorPos(before.x + 3, before.y + 2);   // where the second capture finds it
        GetCursorPos(&before);
        bmf_platform_mouse_capture(1);
        bmf_platform_mouse_capture(0);
        platform_capture_events(events, (i32)sizeof events);
        POINT after;
        GetCursorPos(&after);
        GetClipCursor(&clip);
        bmf_check(t, bmf_cstr_eq(events, "CR") && !win32_window.captured && (clip.right - clip.left) > 1, __FILE__, __LINE__, "captured, then released on request");
        bmf_check(t, after.x == before.x && after.y == before.y, __FILE__, __LINE__, "the cursor is back where the capture found it");
    }
    bmf_platform_window_close();
    platform_drain_events();
}
#endif
