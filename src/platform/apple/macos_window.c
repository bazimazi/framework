// macos_window.c: the window, events and gamepads on macOS (task 3-42), through AppKit and
// GameController from C (apple_objc.h's call shapes; no nib, no Objective-C source). The pure
// rules (key table, modifiers, text, mouse pixels, scrolling, gamepad shaping) are in
// macos_input.c, tested on every OS; this file reads AppKit and moves their events into the queue.
//
// The application: NSApplication with the regular activation policy (a Dock icon and key focus
// also for a bare executable run from Terminal), our BmfAppDelegate, finishLaunching once; there
// is no [NSApp run]: bmf_platform_poll_events pumps the events itself (nextEventMatchingMask with
// distantPast in the default run-loop mode, which also services the main dispatch queue that
// GameController's notifications use), inside an autorelease pool per poll.
//
// The window: an NSWindow (titled, closable, miniaturizable, resizable; buffered) whose content
// view is our BmfView, layer-backed by a CAMetalLayer (makeBackingLayer); the Metal backend (3-43)
// presents into that layer (bmf_platform_window_native: bmf_apple_native_window). Sizes: the view's
// bounds in points times the window's backingScaleFactor are the client pixels; dpi_scale is the
// backing scale (2.0 on Retina); the layer's contentsScale follows it. Fullscreen is AppKit's own
// (toggleFullScreen:, a space of its own, animated: the state changes when the animation ends).
//
// Events: keys are read in the pump (keyDown/keyUp/flagsChanged are not forwarded to AppKit: no
// beep for unhandled keys, and AppKit drops keyUp while Command is held); Command+Q is
// CLOSE_REQUESTED (there is no menu bar). Mouse buttons, motion and scrolling reach BmfView's
// methods through sendEvent: (the window keeps its title bar, resizing and focus clicks). The
// window delegate turns close into CLOSE_REQUESTED (the window stays; the engine decides),
// resize and backing changes into RESIZED, key status into FOCUS_GAINED / FOCUS_LOST (everything
// held released first), miniaturize into SUSPENDED / RESUMED. Known limit: while the user drags the
// window's edge AppKit runs its own loop inside sendEvent:, so ticks wait until the drag ends.
//
// Mouse capture (task B-21a): CGAssociateMouseAndMouseCursorPosition(0) holds the cursor still
// while the mouse moves (mouseMoved: events keep their deltaX/deltaY: MOUSE_DELTA) and [NSCursor
// hide] hides it, both undone at a release and when the window stops being key (FOCUS_LOST). The
// cursor of bmf_platform_mouse_show_cursor(0) is hidden while the window is key. Compile-checked
// here (no Mac, O-9).
//
// Gamepads (only while a window is open, as on every platform): GameController's controllers with
// an extended gamepad profile, the first four in GCController's order, read every poll by
// apple_gamepad.c (shared with iOS since task 3-45a).

enum {
    MACOS_STYLE_TITLED = 1, MACOS_STYLE_CLOSABLE = 2, MACOS_STYLE_MINIATURIZABLE = 4, MACOS_STYLE_RESIZABLE = 8,
    MACOS_STYLE_FULLSCREEN = 1 << 14,
    MACOS_BACKING_BUFFERED = 2,
    MACOS_ACTIVATION_REGULAR = 0,
    MACOS_TERMINATE_CANCEL = 0,
    MACOS_EVENT_KEY_DOWN = 10, MACOS_EVENT_KEY_UP = 11, MACOS_EVENT_FLAGS_CHANGED = 12,
};

static struct {
    b32 app_ready;             // NSApplication set up and our classes made (once per process)
    apple_class app_delegate_class, window_delegate_class, view_class;
    apple_id app, app_delegate, run_loop_mode;
    b32 open;
    apple_id window, window_delegate, view, layer;
    bmf_apple_native_window native;
    f64 view_width, view_height;   // points
    f64 scale;                     // backing scale factor
    bmf_window_size size;
    b32 fullscreen, minimized;
    const char* failure;
    bmf_macos_input input;
    bmf_gamepad pads[BMF_GAMEPAD_MAX];
    b32 key;                       // the window is key (FOCUS_GAINED sent, FOCUS_LOST not yet)
    b32 captured;                  // the mouse capture is held (task B-21a)
    b32 cursor_hidden;             // bmf_platform_mouse_show_cursor(0)
    b32 cursor_is_hidden;          // [NSCursor hide] in effect (AppKit counts hides: kept balanced)
} macos_window;

extern i32 CGAssociateMouseAndMouseCursorPosition(u32 connected) __attribute__((weak_import));   // CoreGraphics

// Hides the cursor while the window is key and captured or hidden; shows it otherwise.
static void macos_cursor_apply(void) {
    b32 hide = macos_window.open && macos_window.key && (macos_window.captured || macos_window.cursor_hidden);
    if (hide == macos_window.cursor_is_hidden) return;
    apple_msg_void((apple_id)apple_objc_class(APPLE_CLASS_NSCursor), apple_objc_sel(hide ? APPLE_SEL_hide : APPLE_SEL_unhide));
    macos_window.cursor_is_hidden = hide;
}

// Ends a held capture: the cursor follows the mouse again and shows.
static void macos_capture_end(void) {
    if (!macos_window.captured) return;
    macos_window.captured = 0;
    if (CGAssociateMouseAndMouseCursorPosition) CGAssociateMouseAndMouseCursorPosition(1);
    macos_cursor_apply();
}

// Moves the events the pure rules appended into the platform queue.
static void macos_flush(void) {
    for (i32 i = 0; i < macos_window.input.event_count; i++) platform_event_push(&macos_window.input.events[i]);
    macos_window.input.event_count = 0;
}

static void macos_push_simple(bmf_event_type type) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    platform_event_push(&event);
}

// The view's size and the backing scale, read again; RESIZED when they changed (`announce`).
static void macos_update_size(b32 announce) {
    if (!macos_window.open) return;
    apple_cg_rect bounds = apple_msg_rect(macos_window.view, apple_objc_sel(APPLE_SEL_bounds));
    f64 scale = apple_msg_f64(macos_window.window, apple_objc_sel(APPLE_SEL_backingScaleFactor));
    if (scale < 1.0) scale = 1.0;
    macos_window.view_width = bounds.size.width;
    macos_window.view_height = bounds.size.height;
    if (scale != macos_window.scale && macos_window.layer) apple_msg_void_f64(macos_window.layer, apple_objc_sel(APPLE_SEL_setContentsScale_), scale);
    macos_window.scale = scale;
    bmf_window_size size = { (i32)(bounds.size.width * scale + 0.5), (i32)(bounds.size.height * scale + 0.5), (f32)scale };
    b32 changed = size.width != macos_window.size.width || size.height != macos_window.size.height || size.dpi_scale != macos_window.size.dpi_scale;
    macos_window.size = size;
    if (!changed || !announce) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_RESIZED;
    event.size = size;
    platform_event_push(&event);
}

// ---------------------------------------------------------------- the application delegate
static void macos_app_did_finish_launching(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; }
static u64 macos_app_should_terminate(apple_id self, apple_sel cmd, apple_id sender) {
    (void)self; (void)cmd; (void)sender;
    macos_push_simple(BMF_EVENT_CLOSE_REQUESTED);   // Quit from the Dock: the engine decides
    return MACOS_TERMINATE_CANCEL;
}
static apple_bool macos_app_terminate_after_last_window(apple_id self, apple_sel cmd, apple_id sender) { (void)self; (void)cmd; (void)sender; return 0; }
static void macos_app_did_become_active(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; }
static void macos_app_did_resign_active(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; }

// ---------------------------------------------------------------- the window delegate
static apple_bool macos_window_should_close(apple_id self, apple_sel cmd, apple_id sender) {
    (void)self; (void)cmd; (void)sender;
    macos_push_simple(BMF_EVENT_CLOSE_REQUESTED);
    return 0;
}
static void macos_window_did_resize(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_update_size(1); }
static void macos_window_backing_changed(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_update_size(1); }
static void macos_window_did_become_key(apple_id self, apple_sel cmd, apple_id note) {
    (void)self; (void)cmd; (void)note;
    macos_window.key = 1;
    macos_cursor_apply();
    macos_push_simple(BMF_EVENT_FOCUS_GAINED);
}
static void macos_window_did_resign_key(apple_id self, apple_sel cmd, apple_id note) {
    (void)self; (void)cmd; (void)note;
    macos_window.key = 0;
    macos_capture_end();   // the capture ends with the focus (FOCUS_LOST says so, task B-21a)
    macos_cursor_apply();
    bmf_macos_release_all(&macos_window.input);
    macos_flush();
    macos_push_simple(BMF_EVENT_FOCUS_LOST);
}
static void macos_window_did_enter_fullscreen(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_window.fullscreen = 1; macos_update_size(1); }
static void macos_window_did_exit_fullscreen(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_window.fullscreen = 0; macos_update_size(1); }
static void macos_window_did_miniaturize(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_window.minimized = 1; macos_push_simple(BMF_EVENT_SUSPENDED); }
static void macos_window_did_deminiaturize(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; macos_window.minimized = 0; macos_push_simple(BMF_EVENT_RESUMED); }

// ---------------------------------------------------------------- the view
static apple_bool macos_view_yes(apple_id self, apple_sel cmd) { (void)self; (void)cmd; return 1; }
// The backing layer: a CAMetalLayer (autoreleased; AppKit keeps it as the view's layer).
static apple_id macos_view_make_backing_layer(apple_id self, apple_sel cmd) {
    (void)self; (void)cmd;
    apple_id layer = apple_msg_id(apple_objc_class(APPLE_CLASS_CAMetalLayer), apple_objc_sel(APPLE_SEL_layer));
    macos_window.layer = layer;
    return layer;
}
static void macos_view_backing_changed(apple_id self, apple_sel cmd) { (void)self; (void)cmd; macos_update_size(1); }
// Keys are read in the pump (never forwarded); these only keep AppKit from beeping if one arrives.
static void macos_view_key(apple_id self, apple_sel cmd, apple_id event) { (void)self; (void)cmd; (void)event; }

static void macos_mouse_position(apple_id event) {
    apple_cg_point at = apple_msg_point(event, apple_objc_sel(APPLE_SEL_locationInWindow));
    bmf_macos_mouse_move(&macos_window.input, at.x, at.y, macos_window.view_width, macos_window.view_height, macos_window.scale);
    f64 dx = apple_msg_f64(event, apple_objc_sel(APPLE_SEL_deltaX));
    f64 dy = apple_msg_f64(event, apple_objc_sel(APPLE_SEL_deltaY));
    if (dx != 0.0 || dy != 0.0) bmf_macos_mouse_delta(&macos_window.input, dx, dy);
}
static void macos_view_mouse_button(apple_id event, b32 down) {
    macos_mouse_position(event);
    bmf_macos_mouse_button(&macos_window.input, (i64)apple_msg_u64(event, apple_objc_sel(APPLE_SEL_buttonNumber)), down);
    macos_flush();
}
static void macos_view_mouse_down(apple_id self, apple_sel cmd, apple_id event) { (void)self; (void)cmd; macos_view_mouse_button(event, 1); }
static void macos_view_mouse_up(apple_id self, apple_sel cmd, apple_id event) { (void)self; (void)cmd; macos_view_mouse_button(event, 0); }
static void macos_view_mouse_moved(apple_id self, apple_sel cmd, apple_id event) { (void)self; (void)cmd; macos_mouse_position(event); macos_flush(); }
static void macos_view_scroll_wheel(apple_id self, apple_sel cmd, apple_id event) {
    (void)self; (void)cmd;
    f64 dx = apple_msg_f64(event, apple_objc_sel(APPLE_SEL_scrollingDeltaX));
    f64 dy = apple_msg_f64(event, apple_objc_sel(APPLE_SEL_scrollingDeltaY));
    b32 precise = apple_msg_bool(event, apple_objc_sel(APPLE_SEL_hasPreciseScrollingDeltas)) != 0;
    b32 inverted = apple_msg_bool(event, apple_objc_sel(APPLE_SEL_isDirectionInvertedFromDevice)) != 0;
    bmf_macos_scroll(&macos_window.input, dx, dy, precise, inverted);
    macos_flush();
}

// ---------------------------------------------------------------- application setup (once)
// The IMPs of each class in APPLE_OBJC_METHODS's order (apple_objc_class_make asserts the count).
static b32 macos_app_init(void) {
    if (macos_window.app_ready) return 1;
    if (!apple_objc_class(APPLE_CLASS_NSApplication) || !apple_objc_class(APPLE_CLASS_CAMetalLayer)) { macos_window.failure = "AppKit or QuartzCore classes are missing"; return 0; }
    static const apple_imp app_imps[] = {
        (apple_imp)macos_app_did_finish_launching, (apple_imp)macos_app_should_terminate, (apple_imp)macos_app_terminate_after_last_window,
        (apple_imp)macos_app_did_become_active, (apple_imp)macos_app_did_resign_active,
    };
    static const apple_imp window_imps[] = {
        (apple_imp)macos_window_should_close, (apple_imp)macos_window_did_resize, (apple_imp)macos_window_backing_changed,
        (apple_imp)macos_window_did_become_key, (apple_imp)macos_window_did_resign_key, (apple_imp)macos_window_did_enter_fullscreen,
        (apple_imp)macos_window_did_exit_fullscreen, (apple_imp)macos_window_did_miniaturize, (apple_imp)macos_window_did_deminiaturize,
    };
    static const apple_imp view_imps[] = {
        (apple_imp)macos_view_yes, (apple_imp)macos_view_yes, (apple_imp)macos_view_make_backing_layer, (apple_imp)macos_view_backing_changed,
        (apple_imp)macos_view_key, (apple_imp)macos_view_key, (apple_imp)macos_view_key,
        (apple_imp)macos_view_mouse_down, (apple_imp)macos_view_mouse_up, (apple_imp)macos_view_mouse_moved, (apple_imp)macos_view_mouse_moved,
        (apple_imp)macos_view_mouse_down, (apple_imp)macos_view_mouse_moved, (apple_imp)macos_view_mouse_up,
        (apple_imp)macos_view_mouse_down, (apple_imp)macos_view_mouse_up, (apple_imp)macos_view_mouse_moved,
        (apple_imp)macos_view_scroll_wheel,
    };
    macos_window.app_delegate_class = apple_objc_class_make(APPLE_OWN_MAC_APP_DELEGATE, app_imps, (i32)(sizeof app_imps / sizeof app_imps[0]));
    macos_window.window_delegate_class = apple_objc_class_make(APPLE_OWN_MAC_WINDOW_DELEGATE, window_imps, (i32)(sizeof window_imps / sizeof window_imps[0]));
    macos_window.view_class = apple_objc_class_make(APPLE_OWN_MAC_VIEW, view_imps, (i32)(sizeof view_imps / sizeof view_imps[0]));
    if (!macos_window.app_delegate_class || !macos_window.window_delegate_class || !macos_window.view_class) { macos_window.failure = "objc_allocateClassPair failed for our classes"; return 0; }
    apple_id app = apple_msg_id(apple_objc_class(APPLE_CLASS_NSApplication), apple_objc_sel(APPLE_SEL_sharedApplication));
    if (!app) { macos_window.failure = "NSApplication sharedApplication returned nil"; return 0; }
    apple_msg_bool_i64(app, apple_objc_sel(APPLE_SEL_setActivationPolicy_), MACOS_ACTIVATION_REGULAR);
    apple_id delegate = apple_msg_id(apple_msg_id((apple_id)macos_window.app_delegate_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_init));
    apple_msg_void_id(app, apple_objc_sel(APPLE_SEL_setDelegate_), delegate);
    apple_msg_void(app, apple_objc_sel(APPLE_SEL_finishLaunching));
    // NSDefaultRunLoopMode's value (kCFRunLoopDefaultMode), made once and kept (modes compare by value).
    apple_id mode = apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), "kCFRunLoopDefaultMode");
    macos_window.run_loop_mode = apple_msg_id(mode, apple_objc_sel(APPLE_SEL_retain));
    macos_window.app = app;
    macos_window.app_delegate = delegate;
    macos_window.app_ready = 1;
    return 1;
}

// ---------------------------------------------------------------- the window
b32 bmf_platform_window_open(const bmf_window_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && !macos_window.open && desc && desc->width > 0 && desc->height > 0);
    macos_window.failure = "";
    void* pool = apple_objc_pool_push();
    b32 ok = macos_app_init();
    if (ok) {
        apple_cg_rect rect = { { 0.0, 0.0 }, { (f64)desc->width, (f64)desc->height } };
        u64 style = MACOS_STYLE_TITLED | MACOS_STYLE_CLOSABLE | MACOS_STYLE_MINIATURIZABLE | MACOS_STYLE_RESIZABLE;
        apple_id window = apple_msg_id(apple_objc_class(APPLE_CLASS_NSWindow), apple_objc_sel(APPLE_SEL_alloc));
        window = apple_msg_id_rect_u64_u64_bool(window, apple_objc_sel(APPLE_SEL_initWithContentRect_styleMask_backing_defer_), rect, style, MACOS_BACKING_BUFFERED, 0);
        if (!window) { macos_window.failure = "NSWindow initWithContentRect returned nil"; ok = 0; }
        if (ok) {
            apple_msg_void_bool(window, apple_objc_sel(APPLE_SEL_setReleasedWhenClosed_), 0);
            apple_id title = apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), desc->title ? desc->title : "bmf");
            if (title) apple_msg_void_id(window, apple_objc_sel(APPLE_SEL_setTitle_), title);
            macos_window.layer = 0;
            apple_id view = apple_msg_id_rect(apple_msg_id((apple_id)macos_window.view_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_initWithFrame_), rect);
            apple_msg_void_bool(view, apple_objc_sel(APPLE_SEL_setWantsLayer_), 1);   // makeBackingLayer: the CAMetalLayer
            apple_msg_void_id(window, apple_objc_sel(APPLE_SEL_setContentView_), view);
            apple_msg_bool_id(window, apple_objc_sel(APPLE_SEL_makeFirstResponder_), view);
            apple_id delegate = apple_msg_id(apple_msg_id((apple_id)macos_window.window_delegate_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_init));
            apple_msg_void_id(window, apple_objc_sel(APPLE_SEL_setDelegate_), delegate);
            apple_msg_void_bool(window, apple_objc_sel(APPLE_SEL_setAcceptsMouseMovedEvents_), 1);
            apple_msg_void(window, apple_objc_sel(APPLE_SEL_center));
            if (!macos_window.layer) macos_window.layer = apple_msg_id(view, apple_objc_sel(APPLE_SEL_layer));
            macos_window.window = window;
            macos_window.view = view;
            macos_window.window_delegate = delegate;
            macos_window.native.ns_window = window;
            macos_window.native.view = view;
            macos_window.native.metal_layer = macos_window.layer;
            macos_window.open = 1;
            macos_window.fullscreen = macos_window.minimized = 0;
            macos_window.scale = 0.0;
            bmf_macos_input_init(&macos_window.input);
            bmf_memset(macos_window.pads, 0, sizeof macos_window.pads);
            macos_update_size(0);
            if (!desc->hidden) {
                apple_msg_void_id(window, apple_objc_sel(APPLE_SEL_makeKeyAndOrderFront_), 0);
                apple_msg_void_bool(macos_window.app, apple_objc_sel(APPLE_SEL_activateIgnoringOtherApps_), 1);
            }
        }
    }
    apple_objc_pool_pop(pool);
    return ok;
}

void bmf_platform_window_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!macos_window.open) return;
    macos_capture_end();   // the cursor follows the mouse and shows again
    macos_window.key = 0;
    macos_cursor_apply();
    void* pool = apple_objc_pool_push();
    apple_msg_void_id(macos_window.window, apple_objc_sel(APPLE_SEL_setDelegate_), 0);
    apple_msg_void_id(macos_window.window, apple_objc_sel(APPLE_SEL_orderOut_), 0);
    apple_msg_void(macos_window.window, apple_objc_sel(APPLE_SEL_close));
    apple_msg_void(macos_window.window, apple_objc_sel(APPLE_SEL_release));
    apple_msg_void(macos_window.view, apple_objc_sel(APPLE_SEL_release));
    apple_msg_void(macos_window.window_delegate, apple_objc_sel(APPLE_SEL_release));
    apple_objc_pool_pop(pool);
    macos_window.open = 0;
    macos_window.window = macos_window.view = macos_window.window_delegate = macos_window.layer = 0;
    bmf_memset(&macos_window.native, 0, sizeof macos_window.native);
    bmf_memset(&macos_window.size, 0, sizeof macos_window.size);
    bmf_memset(macos_window.pads, 0, sizeof macos_window.pads);
}

bmf_window_size bmf_platform_window_size(void) {
    if (!macos_window.open) { bmf_window_size none = { 0, 0, 0.0f }; return none; }
    return macos_window.size;
}

b32 bmf_platform_window_is_fullscreen(void) {
    if (!macos_window.open) return 0;
    return (apple_msg_u64(macos_window.window, apple_objc_sel(APPLE_SEL_styleMask)) & MACOS_STYLE_FULLSCREEN) != 0;
}

void bmf_platform_window_set_fullscreen(b32 fullscreen) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!macos_window.open || (fullscreen != 0) == bmf_platform_window_is_fullscreen()) return;
    apple_msg_void_id(macos_window.window, apple_objc_sel(APPLE_SEL_toggleFullScreen_), 0);   // animated; RESIZED when it ends
}

void* bmf_platform_window_native(void) { return macos_window.open ? &macos_window.native : 0; }
const char* bmf_platform_window_system(void) { return macos_window.open ? "cocoa" : "none"; }
const char* bmf_platform_window_failure(void) { return macos_window.failure ? macos_window.failure : ""; }

// ---------------------------------------------------------------- events and gamepads
// A key event from the pump: keyDown/keyUp with their text and repeat, flagsChanged for modifiers.
static void macos_key_event(apple_id event, u64 type) {
    u16 key_code = apple_msg_u16(event, apple_objc_sel(APPLE_SEL_keyCode));
    u64 flags = apple_msg_u64(event, apple_objc_sel(APPLE_SEL_modifierFlags));
    if (type == MACOS_EVENT_FLAGS_CHANGED) {
        bmf_macos_flags_changed(&macos_window.input, key_code, flags);
    } else {
        b32 down = type == MACOS_EVENT_KEY_DOWN;
        b32 repeat = down && apple_msg_bool(event, apple_objc_sel(APPLE_SEL_isARepeat)) != 0;
        bmf_macos_key(&macos_window.input, key_code, down, repeat);
        if (down && (flags & BMF_MACOS_FLAG_COMMAND) && key_code == 0x0C) macos_push_simple(BMF_EVENT_CLOSE_REQUESTED);   // Command+Q
        if (down) {
            apple_id characters = apple_msg_id(event, apple_objc_sel(APPLE_SEL_characters));
            const char* text = characters ? (const char*)apple_msg_id(characters, apple_objc_sel(APPLE_SEL_UTF8String)) : 0;
            bmf_macos_text(&macos_window.input, text, flags);
        }
    }
    macos_flush();
}

// Gamepads: apple_gamepad.c's reader, shared with iOS (task 3-45a).
static void macos_poll_gamepads(void) { apple_gamepad_poll(macos_window.pads); }

void bmf_platform_poll_events(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!macos_window.open) return;   // headless: no events, no gamepads
    void* pool = apple_objc_pool_push();
    apple_id past = apple_msg_id(apple_objc_class(APPLE_CLASS_NSDate), apple_objc_sel(APPLE_SEL_distantPast));
    for (;;) {
        apple_id event = apple_msg_id_u64_id_id_bool(macos_window.app, apple_objc_sel(APPLE_SEL_nextEventMatchingMask_untilDate_inMode_dequeue_), ~0ull, past, macos_window.run_loop_mode, 1);
        if (!event) break;
        u64 type = apple_msg_u64(event, apple_objc_sel(APPLE_SEL_type));
        if (type == MACOS_EVENT_KEY_DOWN || type == MACOS_EVENT_KEY_UP || type == MACOS_EVENT_FLAGS_CHANGED) macos_key_event(event, type);
        else apple_msg_void_id(macos_window.app, apple_objc_sel(APPLE_SEL_sendEvent_), event);
        if (!macos_window.open) break;   // a callback closed the window
    }
    bmf_macos_mouse_delta_flush(&macos_window.input);
    macos_flush();
    if (macos_window.open) macos_poll_gamepads();
    apple_objc_pool_pop(pool);
}

b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) {
    BMF_ASSERT(index >= 0 && index < BMF_GAMEPAD_MAX);
    *out = macos_window.pads[index];
    return out->connected;
}

void bmf_platform_mouse_capture(b32 capture) {
    if (!macos_window.open) return;
    if (!capture) {
        if (!macos_window.captured) return;
        macos_capture_end();
        macos_push_simple(BMF_EVENT_MOUSE_RELEASED);
        return;
    }
    if (macos_window.captured) return;
    if (!macos_window.key || !CGAssociateMouseAndMouseCursorPosition || CGAssociateMouseAndMouseCursorPosition(0) != 0) {
        macos_push_simple(BMF_EVENT_MOUSE_RELEASED);   // refused: not key, or no CoreGraphics call
        return;
    }
    macos_window.captured = 1;
    macos_cursor_apply();
    macos_push_simple(BMF_EVENT_MOUSE_CAPTURED);
}

void bmf_platform_mouse_show_cursor(b32 show) {
    macos_window.cursor_hidden = show == 0;
    macos_cursor_apply();
}

// bmf.h: fullscreen requests from a tap are the web's (a desktop window has its own button);
// vibration is a phone's.
void bmf_request_fullscreen(void) {}
void bmf_vibrate(i32 ms) { BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms"); (void)ms; }
