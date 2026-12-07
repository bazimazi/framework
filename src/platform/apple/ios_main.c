// ios_main.c: the iOS platform layer's UIKit part (task 3-45): the entry, the application
// delegate, the view with its CAMetalLayer, the view controller, touches, the lifecycle, the safe
// area and bmf_vibrate, through apple_objc.h's call shapes (no storyboard, no nib, no Objective-C
// source). The pure rules (lifecycle, touch slots, pixels, the vibration style, the argument
// paths) are in ios_input.c, tested on every OS; this file reads UIKit and moves their events into
// the queue. Files, threads, time, crashes and the folders (A-20: saves and crash dumps in the
// app's Documents folder) are apple_core.c's, the audio device apple_audio.c's, the GPU Metal's.
//
// The run (the SDL model): bmf_apple_entry (LC_MAIN, the main thread) initializes the platform,
// parses the arguments (relative --replay and --save paths resolved against the bundle and
// Documents: an iOS app starts in "/"), makes our classes and calls UIApplicationMain, which never
// returns. application:didFinishLaunchingWithOptions: makes the UIWindow (the screen's bounds),
// our BmfViewController (status bar and home indicator hidden, the screen edges' first swipe to
// the game) and our BmfView (layerClass CAMetalLayer, multi-touch, contentScaleFactor = the
// screen's scale) as its view, makes the window key and visible, subscribes to AVAudioSession's
// interruption and route-change notifications, and schedules bmfRun: with performSelector:
// withObject:afterDelay:0, so launching finishes first. bmfRun: runs bmf_core_run on the main
// thread and ends the process with its exit code; every bmf_platform_poll_events pumps the main
// run loop (CFRunLoopRunInMode in the default mode with a zero timeout, while it handles sources,
// at most IOS_PUMP_MAX times), which delivers UIKit's lifecycle calls, touches and layouts to the
// methods below. Metal's nextDrawable paces the loop to the display.
//
// The lifecycle (ios_input.c): SUSPENDED at resign active, before the background, so no GPU work
// is submitted while inactive (iOS refuses it in the background); the engine then pumps and
// sleeps (core.c). The audio stream pauses with it (apple_audio_set_paused) and during an
// AVAudioSession interruption (apple_audio_set_interrupted); a route change that adds or removes
// an output (headphones, Bluetooth) reopens the stream (bmf_platform_audio_reopen).
// applicationWillTerminate: is CLOSE_REQUESTED. Headless runs (--headless: replays, the protocol)
// still pump the run loop but take no lifecycle events, as Android's adb runner: keep the app in
// the foreground while one runs.
//
// Output: every complete stdout and stderr line also goes to the device log through NSLog
// (apple_core.c, iOS only), as Android's go to logcat: Console.app or `log stream` on the Mac
// shows the start line, errors, the replay verdicts and the quit line. Crash lines (written from
// a signal handler) go to stderr only.
//
// Gamepads and hardware keyboards (task 3-45a): the pads are apple_gamepad.c's GameController
// reader, shared with macOS, read every poll while the window is open; keyboard presses reach
// BmfViewController (made the first responder after launch: canBecomeFirstResponder) as
// pressesBegan:/pressesEnded:/pressesCancelled:, and ios_input.c's rules turn each UIKey's HID
// usage into a positional key and its characters into text. `--control socket` (apple_control.c)
// serves the protocol on a loopback port for the Mac's bridge (tools/test/ios_bridge.c).
// Not here yet: a public safe-area query (the area is logged: `log` in a control session).

enum {
    IOS_ARG_MAX = 64,
    IOS_PUMP_MAX = 64,            // run-loop sources handled per poll at most
    IOS_TOUCH_BATCH = 16,         // touches read from one UIKit call at most (BMF_POINTER_MAX are kept)
    IOS_PRESS_BATCH = 16,         // presses read from one UIKit call at most (task 3-45a)
    IOS_CF_RUN_HANDLED_SOURCE = 4,   // kCFRunLoopRunHandledSource
    IOS_RECT_EDGE_ALL = 15,       // UIRectEdgeAll
    IOS_ROUTE_NEW_DEVICE = 1, IOS_ROUTE_OLD_DEVICE_GONE = 2,   // AVAudioSessionRouteChangeReason
};

// UIKit and CoreFoundation (apple_imports.txt, iOS).
extern i32 UIApplicationMain(i32 argc, char** argv, apple_id principal_class_name, apple_id delegate_class_name);
extern i32 CFRunLoopRunInMode(apple_id mode, f64 seconds, u8 return_after_source_handled);

static struct {
    bmf_ios_state state;              // the lifecycle and touch rules (ios_input.c); main thread
    const bmf_game_desc* game;
    bmf_core_options options;
    apple_class delegate_class, view_class, controller_class;
    apple_id window, controller, view, layer, run_loop_mode;
    b32 launched;                     // didFinishLaunching ran: the view exists
    b32 window_open;                  // bmf_platform_window_open succeeded
    bmf_apple_native_window native;
    const char* failure;
    const char* arg_values[IOS_ARG_MAX];
    i32 arg_count;
    char arg_text[4096];              // the joined argument paths (bmf_ios_resolve_args)
    bmf_gamepad pads[BMF_GAMEPAD_MAX];   // apple_gamepad.c (task 3-45a)
} ios;

// ---------------------------------------------------------------- helpers
static apple_id ios_string(const char* text) {
    return apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), text);
}

// The view's size, scale and safe area as a LAYOUT command.
static void ios_layout(apple_id view) {
    if (!view) return;
    bmf_ios_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = BMF_IOS_CMD_LAYOUT;
    apple_cg_rect bounds = apple_msg_rect(view, apple_objc_sel(APPLE_SEL_bounds));
    apple_ui_edge_insets insets = apple_msg_insets(view, apple_objc_sel(APPLE_SEL_safeAreaInsets));
    c.width = bounds.size.width;
    c.height = bounds.size.height;
    c.scale = apple_msg_f64(view, apple_objc_sel(APPLE_SEL_contentScaleFactor));
    c.safe_top = insets.top;
    c.safe_left = insets.left;
    c.safe_bottom = insets.bottom;
    c.safe_right = insets.right;
    bmf_ios_lifecycle(&ios.state, &c);
}

static void ios_command(bmf_ios_command_type type) {
    bmf_ios_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = type;
    bmf_ios_lifecycle(&ios.state, &c);
}

// ---------------------------------------------------------------- the application delegate
static void ios_run(apple_id self, apple_sel cmd, apple_id object);

static apple_bool ios_did_finish_launching(apple_id self, apple_sel cmd, apple_id application, apple_id options) {
    (void)cmd; (void)application; (void)options;
    apple_id screen = apple_msg_id(apple_objc_class(APPLE_CLASS_UIScreen), apple_objc_sel(APPLE_SEL_mainScreen));
    apple_cg_rect bounds = apple_msg_rect(screen, apple_objc_sel(APPLE_SEL_bounds));
    f64 scale = apple_msg_f64(screen, apple_objc_sel(APPLE_SEL_scale));
    ios.window = apple_msg_id_rect(apple_msg_id(apple_objc_class(APPLE_CLASS_UIWindow), apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_initWithFrame_), bounds);
    ios.controller = apple_msg_id(apple_msg_id((apple_id)ios.controller_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_init));
    ios.view = apple_msg_id_rect(apple_msg_id((apple_id)ios.view_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_initWithFrame_), bounds);
    if (!ios.window || !ios.controller || !ios.view) { ios.failure = "UIWindow, BmfViewController or BmfView could not be made"; return 1; }
    apple_msg_void_bool(ios.view, apple_objc_sel(APPLE_SEL_setMultipleTouchEnabled_), 1);
    apple_msg_void_f64(ios.view, apple_objc_sel(APPLE_SEL_setContentScaleFactor_), scale >= 1.0 ? scale : 1.0);
    ios.layer = apple_msg_id(ios.view, apple_objc_sel(APPLE_SEL_layer));   // a CAMetalLayer: BmfView's +layerClass
    apple_msg_void_id(ios.controller, apple_objc_sel(APPLE_SEL_setView_), ios.view);
    apple_msg_void_id(ios.window, apple_objc_sel(APPLE_SEL_setRootViewController_), ios.controller);
    apple_msg_void(ios.window, apple_objc_sel(APPLE_SEL_makeKeyAndVisible));
    apple_msg_bool(ios.controller, apple_objc_sel(APPLE_SEL_becomeFirstResponder));   // hardware keyboard presses (task 3-45a)
    ios.native.ns_window = ios.window;
    ios.native.view = ios.view;
    ios.native.metal_layer = ios.layer;
    ios_layout(ios.view);
    // AVAudioSession's notifications (their names' values are their own names, as for every
    // AVAudioSession*Notification constant).
    apple_id center = apple_msg_id(apple_objc_class(APPLE_CLASS_NSNotificationCenter), apple_objc_sel(APPLE_SEL_defaultCenter));
    if (center) {
        apple_msg_void_id_sel_id_id(center, apple_objc_sel(APPLE_SEL_addObserver_selector_name_object_), self, apple_objc_sel(APPLE_SEL_bmfAudioInterruption_),
                                    ios_string("AVAudioSessionInterruptionNotification"), 0);
        apple_msg_void_id_sel_id_id(center, apple_objc_sel(APPLE_SEL_addObserver_selector_name_object_), self, apple_objc_sel(APPLE_SEL_bmfAudioRouteChange_),
                                    ios_string("AVAudioSessionRouteChangeNotification"), 0);
    }
    ios.launched = 1;
    apple_msg_void_sel_id_f64(self, apple_objc_sel(APPLE_SEL_performSelector_withObject_afterDelay_), apple_objc_sel(APPLE_SEL_bmfRun_), 0, 0.0);
    return 1;
}
static void ios_resign_active(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; ios_command(BMF_IOS_CMD_RESIGN_ACTIVE); }
static void ios_become_active(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; ios_command(BMF_IOS_CMD_BECOME_ACTIVE); }
static void ios_enter_background(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; ios_command(BMF_IOS_CMD_ENTER_BACKGROUND); }
static void ios_enter_foreground(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; ios_command(BMF_IOS_CMD_ENTER_FOREGROUND); }
static void ios_will_terminate(apple_id self, apple_sel cmd, apple_id note) { (void)self; (void)cmd; (void)note; ios_command(BMF_IOS_CMD_TERMINATE); }
static void ios_memory_warning(apple_id self, apple_sel cmd, apple_id note) {
    (void)self; (void)cmd; (void)note;
    ios_command(BMF_IOS_CMD_MEMORY_WARNING);
    bmf_log(BMF_LOG_WARN, "ios: memory warning %i", ios.state.memory_warnings);
}
// An unsigned integer of a notification's userInfo (an NSNumber under `key`), 0 when absent.
static u64 ios_note_value(apple_id note, const char* key) {
    apple_id info = note ? apple_msg_id(note, apple_objc_sel(APPLE_SEL_userInfo)) : 0;
    apple_id number = info ? apple_msg_id_id(info, apple_objc_sel(APPLE_SEL_objectForKey_), ios_string(key)) : 0;
    return number ? apple_msg_u64(number, apple_objc_sel(APPLE_SEL_unsignedIntegerValue)) : 0;
}
// AVAudioSessionInterruptionTypeKey: 1 began, 0 ended. Any thread: only atomics follow.
static void ios_audio_interruption(apple_id self, apple_sel cmd, apple_id note) {
    (void)self; (void)cmd;
    apple_audio_set_interrupted(ios_note_value(note, "AVAudioSessionInterruptionTypeKey") == 1);
}
// AVAudioSessionRouteChangeReasonKey: an output came or went: the stream reopens on it.
static void ios_audio_route_change(apple_id self, apple_sel cmd, apple_id note) {
    (void)self; (void)cmd;
    if (bmf_ios_route_change_reopens((i64)ios_note_value(note, "AVAudioSessionRouteChangeReasonKey"))) bmf_platform_audio_reopen();
}
// bmfRun: the engine on the main thread, launched; the process ends with the run.
static void ios_run(apple_id self, apple_sel cmd, apple_id object) {
    (void)self; (void)cmd; (void)object;
    i32 code = bmf_core_run(ios.game, &ios.options);
    bmf_platform_exit(code);
}

// ---------------------------------------------------------------- the view and its controller
static apple_class ios_layer_class(apple_id self, apple_sel cmd) { (void)self; (void)cmd; return (apple_class)apple_objc_class(APPLE_CLASS_CAMetalLayer); }
static void ios_layout_subviews(apple_id self, apple_sel cmd) { (void)cmd; ios_layout(self); }

// One touch call: up to IOS_TOUCH_BATCH of the set's touches, read, then the rules.
static void ios_touch_phase(apple_id self, apple_id touches, bmf_ios_touch_phase phase) {
    apple_id list = touches ? apple_msg_id(touches, apple_objc_sel(APPLE_SEL_allObjects)) : 0;
    u64 count = list ? apple_msg_u64(list, apple_objc_sel(APPLE_SEL_count)) : 0;
    bmf_ios_touch batch[IOS_TOUCH_BATCH];
    i32 n = 0;
    for (u64 i = 0; i < count && n < IOS_TOUCH_BATCH; i++) {
        apple_id touch = apple_msg_id_u64(list, apple_objc_sel(APPLE_SEL_objectAtIndex_), i);
        if (!touch) continue;
        apple_cg_point at = apple_msg_point_id(touch, apple_objc_sel(APPLE_SEL_locationInView_), self);
        batch[n].id = (u64)touch;
        batch[n].x = at.x;
        batch[n].y = at.y;
        batch[n].force = apple_msg_f64(touch, apple_objc_sel(APPLE_SEL_force));
        batch[n].max_force = apple_msg_f64(touch, apple_objc_sel(APPLE_SEL_maximumPossibleForce));
        batch[n].type = (i64)apple_msg_u64(touch, apple_objc_sel(APPLE_SEL_type));
        n++;
    }
    bmf_ios_touches(&ios.state, phase, batch, n);
}
static void ios_touches_began(apple_id self, apple_sel cmd, apple_id touches, apple_id event) { (void)cmd; (void)event; ios_touch_phase(self, touches, BMF_IOS_TOUCH_BEGAN); }
static void ios_touches_moved(apple_id self, apple_sel cmd, apple_id touches, apple_id event) { (void)cmd; (void)event; ios_touch_phase(self, touches, BMF_IOS_TOUCH_MOVED); }
static void ios_touches_ended(apple_id self, apple_sel cmd, apple_id touches, apple_id event) { (void)cmd; (void)event; ios_touch_phase(self, touches, BMF_IOS_TOUCH_ENDED); }
static void ios_touches_cancelled(apple_id self, apple_sel cmd, apple_id touches, apple_id event) { (void)cmd; (void)event; ios_touch_phase(self, touches, BMF_IOS_TOUCH_CANCELLED); }
static void ios_safe_area_changed(apple_id self, apple_sel cmd) { (void)cmd; ios_layout(self); }

static apple_bool ios_controller_yes(apple_id self, apple_sel cmd) { (void)self; (void)cmd; return 1; }
static u64 ios_controller_edges(apple_id self, apple_sel cmd) { (void)self; (void)cmd; return IOS_RECT_EDGE_ALL; }

// One press call (task 3-45a): up to IOS_PRESS_BATCH of the set's presses, each UIPress's UIKey
// (nil for a press without a key) read, then the rules.
static void ios_press_phase(apple_id presses, bmf_ios_press_phase phase) {
    apple_id list = presses ? apple_msg_id(presses, apple_objc_sel(APPLE_SEL_allObjects)) : 0;
    u64 count = list ? apple_msg_u64(list, apple_objc_sel(APPLE_SEL_count)) : 0;
    bmf_ios_press batch[IOS_PRESS_BATCH];
    i32 n = 0;
    for (u64 i = 0; i < count && n < IOS_PRESS_BATCH; i++) {
        apple_id press = apple_msg_id_u64(list, apple_objc_sel(APPLE_SEL_objectAtIndex_), i);
        apple_id key = press ? apple_msg_id(press, apple_objc_sel(APPLE_SEL_key)) : 0;
        if (!key) continue;
        apple_id characters = phase == BMF_IOS_PRESS_BEGAN ? apple_msg_id(key, apple_objc_sel(APPLE_SEL_characters)) : 0;
        batch[n].usage = (i64)apple_msg_u64(key, apple_objc_sel(APPLE_SEL_keyCode));   // UIKeyboardHIDUsage (CFIndex)
        batch[n].flags = apple_msg_u64(key, apple_objc_sel(APPLE_SEL_modifierFlags));
        batch[n].characters = characters ? (const char*)apple_msg_id(characters, apple_objc_sel(APPLE_SEL_UTF8String)) : 0;
        n++;
    }
    bmf_ios_presses(&ios.state, phase, batch, n);
}
static void ios_presses_began(apple_id self, apple_sel cmd, apple_id presses, apple_id event) { (void)self; (void)cmd; (void)event; ios_press_phase(presses, BMF_IOS_PRESS_BEGAN); }
static void ios_presses_ended(apple_id self, apple_sel cmd, apple_id presses, apple_id event) { (void)self; (void)cmd; (void)event; ios_press_phase(presses, BMF_IOS_PRESS_ENDED); }
static void ios_presses_cancelled(apple_id self, apple_sel cmd, apple_id presses, apple_id event) { (void)self; (void)cmd; (void)event; ios_press_phase(presses, BMF_IOS_PRESS_CANCELLED); }

// Our three classes, the IMPs in APPLE_OBJC_METHODS's order (apple_objc_class_make asserts it).
static b32 ios_classes_make(void) {
    if (!apple_objc_class(APPLE_CLASS_UIApplication) || !apple_objc_class(APPLE_CLASS_CAMetalLayer)) { ios.failure = "UIKit or QuartzCore classes are missing"; return 0; }
    static const apple_imp delegate_imps[] = {
        (apple_imp)ios_did_finish_launching, (apple_imp)ios_resign_active, (apple_imp)ios_become_active, (apple_imp)ios_enter_background,
        (apple_imp)ios_enter_foreground, (apple_imp)ios_will_terminate, (apple_imp)ios_memory_warning, (apple_imp)ios_run,
        (apple_imp)ios_audio_interruption, (apple_imp)ios_audio_route_change,
    };
    static const apple_imp view_imps[] = {
        (apple_imp)ios_layer_class, (apple_imp)ios_layout_subviews, (apple_imp)ios_touches_began, (apple_imp)ios_touches_moved,
        (apple_imp)ios_touches_ended, (apple_imp)ios_touches_cancelled, (apple_imp)ios_safe_area_changed,
    };
    static const apple_imp controller_imps[] = {
        (apple_imp)ios_controller_yes, (apple_imp)ios_controller_yes, (apple_imp)ios_controller_edges,
        (apple_imp)ios_controller_yes, (apple_imp)ios_presses_began, (apple_imp)ios_presses_ended, (apple_imp)ios_presses_cancelled,   // task 3-45a
    };
    ios.delegate_class = apple_objc_class_make(APPLE_OWN_IOS_APP_DELEGATE, delegate_imps, (i32)(sizeof delegate_imps / sizeof delegate_imps[0]));
    ios.view_class = apple_objc_class_make(APPLE_OWN_IOS_VIEW, view_imps, (i32)(sizeof view_imps / sizeof view_imps[0]));
    ios.controller_class = apple_objc_class_make(APPLE_OWN_IOS_VIEW_CONTROLLER, controller_imps, (i32)(sizeof controller_imps / sizeof controller_imps[0]));
    if (!ios.delegate_class || !ios.view_class || !ios.controller_class) { ios.failure = "objc_allocateClassPair failed for our classes"; return 0; }
    return 1;
}

// ---------------------------------------------------------------- platform.h: window, events
b32 bmf_platform_window_open(const bmf_window_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && desc && !ios.window_open);
    (void)desc;   // the size and title are the screen's: an iOS app has one full-screen window
    if (!ios.launched || !ios.view || !ios.layer) {
        if (!ios.failure) ios.failure = "no UIKit view (the run starts after application:didFinishLaunchingWithOptions:)";
        return 0;
    }
    ios.window_open = 1;
    return 1;
}

void bmf_platform_window_close(void) { ios.window_open = 0; bmf_memset(ios.pads, 0, sizeof ios.pads); }   // the UIWindow lives as long as the app

bmf_window_size bmf_platform_window_size(void) {
    bmf_window_size size = { 0, 0, 0.0f };
    if (!ios.window_open) return size;
    size.width = ios.state.width;
    size.height = ios.state.height;
    size.dpi_scale = ios.state.dpi_scale;
    return size;
}

void bmf_platform_window_set_fullscreen(b32 fullscreen) { (void)fullscreen; }
b32 bmf_platform_window_is_fullscreen(void) { return ios.window_open; }
void* bmf_platform_window_native(void) { return ios.window_open ? &ios.native : 0; }
const char* bmf_platform_window_system(void) { return ios.window_open ? "uikit" : "none"; }
const char* bmf_platform_window_failure(void) { return ios.failure ? ios.failure : ""; }

// Pumps the main run loop (UIKit's calls arrive inside), then moves the rules' events into the
// queue while the window is open (headless runs drop them), and pauses or resumes the audio
// stream with the engine.
void bmf_platform_poll_events(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!ios.launched) return;
    void* pool = apple_objc_pool_push();
    for (i32 i = 0; i < IOS_PUMP_MAX; i++)
        if (CFRunLoopRunInMode(ios.run_loop_mode, 0.0, 1) != IOS_CF_RUN_HANDLED_SOURCE) break;
    apple_objc_pool_pop(pool);
    if (ios.window_open) {
        for (i32 i = 0; i < ios.state.event_count; i++) platform_event_push(&ios.state.events[i]);
        void* pads_pool = apple_objc_pool_push();
        apple_gamepad_poll(ios.pads);   // after the lifecycle's and keyboard's events (task 3-45a)
        apple_objc_pool_pop(pads_pool);
        apple_audio_set_paused(!bmf_ios_running(&ios.state));
    }
    ios.state.event_count = 0;
    if (ios.state.safe_area_changed) {
        ios.state.safe_area_changed = 0;
        bmf_log(BMF_LOG_INFO, "ios: view %ix%i px, scale %.0f, safe area top %i left %i bottom %i right %i px", ios.state.width, ios.state.height, (f64)ios.state.dpi_scale,
                ios.state.safe_area.top, ios.state.safe_area.left, ios.state.safe_area.bottom, ios.state.safe_area.right);
    }
}

b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) {
    BMF_ASSERT(index >= 0 && index < BMF_GAMEPAD_MAX);
    *out = ios.pads[index];   // cleared while no window is open (apple_gamepad.c, task 3-45a)
    return out->connected;
}

// bmf.h: an iOS app is always full screen; a tap's strength stands for its length.
// Mouse capture (task B-21a): phones and tablets have no cursor to capture. A request is refused
// at once (MOUSE_RELEASED), and there is no relative mouse motion (touch and gamepads only).
void bmf_platform_mouse_capture(b32 capture) {
    if (!capture) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_RELEASED;
    platform_event_push(&event);
}
void bmf_platform_mouse_show_cursor(b32 show) { (void)show; }

void bmf_request_fullscreen(void) {}
void bmf_vibrate(i32 ms) {
    BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms");
    apple_id generator_class = apple_objc_class(APPLE_CLASS_UIImpactFeedbackGenerator);
    if (!generator_class || !bmf_platform_is_main_thread()) return;
    void* pool = apple_objc_pool_push();
    apple_id generator = apple_msg_id_u64(apple_msg_id(generator_class, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_initWithStyle_), (u64)bmf_ios_vibrate_style(ms));
    if (generator) {
        apple_msg_void(generator, apple_objc_sel(APPLE_SEL_impactOccurred));
        apple_msg_void(generator, apple_objc_sel(APPLE_SEL_release));
    }
    apple_objc_pool_pop(pool);
}

// ---------------------------------------------------------------- the entry (runtime exe)
#if defined(BMF_BUILD_RUNTIME_EXE)
// LC_MAIN calls bmf_apple_main (apple_core.c), which calls this. The linux_main.c flow up to the
// game; then UIKit (UIApplicationMain never returns; bmfRun: runs the engine and exits).
void bmf_apple_entry(void) {
    bmf_platform_init();
    bmf_ios_state_init(&ios.state);
    apple_audio_set_paused(1);   // no sound before the app is active
    bmf_platform_args args = bmf_platform_get_args();
    char bundle_dir[BMF_PLATFORM_PATH_MAX], data_dir[BMF_PLATFORM_PATH_MAX];
    if (bmf_apple_resource_dir(bundle_dir, (i32)sizeof bundle_dir) <= 0) bundle_dir[0] = 0;
    if (bmf_platform_exe_dir(data_dir, (i32)sizeof data_dir) <= 0) data_dir[0] = 0;
    ios.arg_count = bmf_ios_resolve_args(args.count, args.values, bundle_dir, data_dir, ios.arg_values, IOS_ARG_MAX, ios.arg_text, (i32)sizeof ios.arg_text);
    char error[BMF_CORE_ERROR_MAX];
    if (bmf_core_parse_args(ios.arg_count, ios.arg_values, &ios.options, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("bad_args", error);
        bmf_platform_exit(1);
    }
    if (ios.options.help) {
        bmf_core_print_help();
        bmf_platform_flush(BMF_STREAM_STDOUT);
        bmf_platform_exit(0);
    }
    ios.game = bmf_game();
    if (!ios.game) {
        bmf_core_print_error("game_missing", "bmf_game() returned 0");
        bmf_platform_exit(1);
    }
    if (!ios_classes_make()) {
        bmf_core_print_error("window_failed", ios.failure);
        bmf_platform_exit(1);
    }
    void* pool = apple_objc_pool_push();   // never popped: UIApplicationMain does not return
    ios.run_loop_mode = apple_msg_id(ios_string("kCFRunLoopDefaultMode"), apple_objc_sel(APPLE_SEL_retain));   // kCFRunLoopDefaultMode's value (modes compare by value)
    UIApplicationMain(args.count, (char**)(void*)args.values, 0, ios_string("BmfAppDelegate"));
    (void)pool;
    bmf_core_print_error("window_failed", "UIApplicationMain returned");
    bmf_platform_exit(1);
}
#endif
