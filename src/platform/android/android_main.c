// android_main.c: the Android platform layer (task 3-32; D-02 and D-03 as amended by A-16 and A-17:
// NativeActivity from a manifest with android:hasCode="false", no NDK, no native_app_glue).
// Compiled into every Android binary: the window, events and gamepads of platform.h. The APK's
// libbmf.so (BMF_ANDROID_ACTIVITY) also gets the entry and the activity's lifecycle below; the
// adb shell runner `game` (and the Android test runner) has no activity: it enters through
// linux_main.c and runs headless (bmf_platform_window_open fails, naming why).
//
// Threads in the APK:
//   UI thread      Android's main thread, which calls ANativeActivity_onCreate and every callback.
//                  The callbacks only post commands (bmf_android_command, android_input.c) to a
//                  locked queue and wake the engine; four wait until the engine took them (below).
//   engine thread  ours (bmf_platform_thread_start: FPCR set, named "bmf engine", 8 MiB of stack):
//                  bmf_platform_init (it is bmf's main thread), the pak, then bmf_core_run. It
//                  takes the queued commands in bmf_platform_poll_events (once per frame; while
//                  the activity does not run it waits there up to 100 ms for one), applies them in
//                  order (android_input.c's rules: SUSPENDED/RESUMED, RESIZED, FOCUS_*,
//                  CLOSE_REQUESTED) and acknowledges them. When the run ends by itself (the game
//                  quit), it finishes the activity (ANativeActivity_finish).
// Handshakes: onNativeWindowDestroyed, onInputQueueCreated and onInputQueueDestroyed return only
// after the engine took the command (the window and the queue are not used after it; task 3-33:
// the GPU's swapchain and surface go away before that acknowledgement, through the window_lost
// hook of bmf_android_window_gpu_presents), at most ANDROID_HANDSHAKE_MS (then a logcat
// warning: the UI thread must not wait into an ANR); onDestroy waits until the engine thread ended
// (CLOSE_REQUESTED quits the run) and joins it. A command posted while no engine runs is dropped.
// The process may create the activity again after onDestroy with the library still loaded: the
// engine then starts again (bmf_platform_init's process-wide parts run once, linux_core.c).
// onSaveInstanceState returns no state: games keep what must survive the process with bmf_save_*
// (under internalDataPath, A-20). The screen stays on while the activity is shown
// (FLAG_KEEP_SCREEN_ON, set in onCreate).
// The pak: assets/game.pak, stored in the APK, opened with AASSET_MODE_BUFFER, which maps a stored
// entry from the APK file (AAsset_isAllocated 0: logged); bmf_android_pak hands the view to the core.
// Output: stdout and stderr lines go to logcat (tag "bmf", linux_core.c), log messages too (the log
// echo is on in the APK); `adb logcat -s bmf` shows the start line, errors and the quit line.

enum {
    ANDROID_COMMAND_CAPACITY = 64,
    ANDROID_HANDSHAKE_MS = 3000,     // longest a callback waits for the engine
    ANDROID_FIRST_WINDOW_MS = 5000,  // bmf_platform_window_open waits this long for the activity's first window
    ANDROID_IDLE_WAIT_MS = 100,      // poll_events waits up to this for a command while the activity does not run
    ANDROID_ENGINE_STACK = 8 << 20,
    ANDROID_ARG_MAX = 64,            // the run's arguments from the intent extra bmf_args (task 3-35)
};

static struct {
    bmf_android_state state;   // the lifecycle and input rules (android_input.c); engine thread
    b32 window_open;           // bmf_platform_window_open succeeded (the activity's window slot)
    b32 fullscreen;
    char failure[160];
#if defined(BMF_ANDROID_ACTIVITY)
    ANativeActivity* activity;
    char data_dir[BMF_PLATFORM_PATH_MAX];   // internalDataPath plus '/'
    // The command queue: UI thread to engine thread.
    i32 lock;                  // 0 free, 1 held, 2 held with waiters (futex)
    bmf_android_command queue[ANDROID_COMMAND_CAPACITY];
    i32 queue_count;
    i32 posted;                // commands posted (under the lock)
    i32 acknowledged;          // atomic: commands the engine applied (futex word for the UI thread)
    i32 wake;                  // atomic: bumped at every post (futex word for the engine)
    i32 engine_running;        // atomic: 1 from onCreate until the engine thread is done
    i32 destroy_requested;     // atomic: onDestroy came
    bmf_thread engine;
    // Engine thread only.
    ANativeWindow* window;     // acquired while the activity has it
    AInputQueue* input_queue;  // attached to `looper` while the activity has it
    ALooper* looper;
    // The placeholder frame (3-32b): Android routes touches only to a window that has shown a
    // buffer, and the null GPU presents none; the Vulkan backend says it presents when it makes its
    // surface, before any CPU lock (3-33).
    b32 gpu_presents;          // bmf_android_window_gpu_presents
    void (*gpu_window_lost)(void);   // the GPU's: releases its swapchain and surface (task 3-33)
    b32 placeholder_needed;    // a new or resized window has not had one
    b32 opening;               // inside bmf_platform_window_open (before the GPU starts): no CPU lock yet
    // The UI thread's request pipe for the JNI work (3-32b): read end on the UI looper.
    ALooper* ui_looper;
    i32 ui_pipe[2];            // read, write; -1 when closed
    i32 vibrate_ms;            // atomic: the duration of the next 'v' request
    AAsset* pak_asset;
    bmf_file_map pak;
    char arg_text[4096];       // the intent extra bmf_args, split in place (task 3-35)
    const char* arg_values[ANDROID_ARG_MAX];
    i32 arg_count;
#endif
} android;

// ---------------------------------------------------------------- the activity (APK only)
#if defined(BMF_ANDROID_ACTIVITY)
static void android_logf(i32 priority, const char* fmt, ...) {
    char line[512];
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    bmf_fmt_va(line, (i32)sizeof line, fmt, args);
    __builtin_va_end(args);
    __android_log_write(priority, "bmf", line);
}

static void android_lock(i32* word) {
    if (bmf_atomic_cas_i32(word, 0, 1)) return;
    while (bmf_atomic_exchange_i32(word, 2) != 0) bmf_platform_futex_wait(word, 2);
}

static void android_unlock(i32* word) {
    if (bmf_atomic_exchange_i32(word, 0) == 2) bmf_platform_futex_wake_one(word);
}

// Waits while *word == expected, at most `ms` milliseconds (or less: spurious wakes). Any thread.
static void android_futex_wait_ms(i32* word, i32 expected, i32 ms) {
    linux_timespec timeout = { ms / 1000, (i64)(ms % 1000) * 1000000 };
    linux_syscall4(LINUX_SYS_futex, (i64)word, LINUX_FUTEX_WAIT_PRIVATE, expected, (i64)&timeout);
}

static i32 android_data_dir(char* out, i32 capacity) {
    i32 n = bmf_cstr_len(android.data_dir);
    if (n == 0 || n + 1 > capacity) return 0;
    bmf_memcpy(out, android.data_dir, n + 1);
    return n;
}

static void android_ui_request(u8 request);   // the UI thread's JNI work (below)
static void android_audio_set_paused(b32 paused);   // android_audio.c (task 3-34): no stream while the activity does not run

// UI thread: queues a command for the engine and wakes it; with `wait`, returns once the engine
// applied it (or after ANDROID_HANDSHAKE_MS, or when the engine is gone).
static void android_post(bmf_android_command_type type, i32 width, i32 height, i32 density, void* handle, b32 wait) {
    if (!bmf_atomic_load_i32(&android.engine_running)) return;
    bmf_android_command command;
    bmf_memset(&command, 0, sizeof command);
    command.type = type;
    command.width = width;
    command.height = height;
    command.density = density;
    command.handle = handle;
    android_lock(&android.lock);
    b32 full = android.queue_count == ANDROID_COMMAND_CAPACITY;
    if (!full) android.queue[android.queue_count++] = command;
    i32 sequence = full ? 0 : ++android.posted;
    android_unlock(&android.lock);
    if (full) { android_logf(ANDROID_LOG_ERROR, "android: the command queue is full, %s dropped (the engine is stuck?)", bmf_android_command_name(type)); return; }
    bmf_atomic_add_i32(&android.wake, 1);
    bmf_platform_futex_wake_one(&android.wake);
    if (!wait) return;
    i64 deadline = bmf_platform_time_ns() + (i64)ANDROID_HANDSHAKE_MS * 1000000;
    for (;;) {
        i32 seen = bmf_atomic_load_i32(&android.acknowledged);
        if (seen - sequence >= 0 || !bmf_atomic_load_i32(&android.engine_running)) return;
        if (bmf_platform_time_ns() > deadline) {
            android_logf(ANDROID_LOG_WARN, "android: the engine did not take %s within %i ms (the UI thread goes on)", bmf_android_command_name(type), ANDROID_HANDSHAKE_MS);
            return;
        }
        android_futex_wait_ms(&android.acknowledged, seen, 10);
    }
}

// Engine thread: applies every queued command (waiting up to wait_ms for one when none is
// queued), moves the resulting events into the platform queue, then acknowledges the commands.
static void android_take_commands(i32 wait_ms) {
    bmf_android_command taken[ANDROID_COMMAND_CAPACITY];
    i32 seen = bmf_atomic_load_i32(&android.wake);
    android_lock(&android.lock);
    i32 count = android.queue_count;
    bmf_memcpy(taken, android.queue, (i64)count * (i64)sizeof taken[0]);
    android.queue_count = 0;
    i32 sequence = android.posted;
    android_unlock(&android.lock);
    if (count == 0 && wait_ms > 0) {
        android_futex_wait_ms(&android.wake, seen, wait_ms);
        android_lock(&android.lock);
        count = android.queue_count;
        bmf_memcpy(taken, android.queue, (i64)count * (i64)sizeof taken[0]);
        android.queue_count = 0;
        sequence = android.posted;
        android_unlock(&android.lock);
    }
    for (i32 i = 0; i < count; i++) {
        const bmf_android_command* c = &taken[i];
        switch (c->type) {
        case BMF_ANDROID_CMD_WINDOW_CREATED:
            if (android.window && android.window != c->handle && android.gpu_window_lost) android.gpu_window_lost();   // a new window without a destroy (never seen)
            if (android.window) ANativeWindow_release(android.window);
            android.window = (ANativeWindow*)c->handle;
            if (android.window) ANativeWindow_acquire(android.window);
            android.placeholder_needed = 1;
            break;
        case BMF_ANDROID_CMD_WINDOW_RESIZED:
            android.placeholder_needed = 1;
            break;
        case BMF_ANDROID_CMD_WINDOW_DESTROYED:
            // Task 3-33: the GPU's swapchain and surface on this window go away here, before the
            // acknowledgement lets onNativeWindowDestroyed return (the window is invalid after it).
            if (android.gpu_window_lost) android.gpu_window_lost();
            if (android.window) ANativeWindow_release(android.window);
            android.window = 0;
            break;
        case BMF_ANDROID_CMD_INPUT_QUEUE_CREATED:
            if (android.input_queue) AInputQueue_detachLooper(android.input_queue);
            android.input_queue = (AInputQueue*)c->handle;
            if (android.input_queue && android.looper) AInputQueue_attachLooper(android.input_queue, android.looper, 1, 0, 0);
            break;
        case BMF_ANDROID_CMD_INPUT_QUEUE_DESTROYED:
            if (android.input_queue) AInputQueue_detachLooper(android.input_queue);
            android.input_queue = 0;
            break;
        case BMF_ANDROID_CMD_LOW_MEMORY:
            bmf_log(BMF_LOG_WARN, "android: low memory (onLowMemory)");
            break;
        case BMF_ANDROID_CMD_FOCUS_GAINED:
            if (android.fullscreen) android_ui_request('f');   // the system may have shown its bars meanwhile
            break;
        default: break;
        }
        bmf_android_lifecycle(&android.state, c);
        // One line per callback (logcat -s bmf): the owner's lifecycle checklist reads them.
        bmf_log(BMF_LOG_INFO, "android: %s -> %s, window %ix%i, scale %f", bmf_android_command_name(c->type),
                bmf_android_running(&android.state) ? "running" : "suspended", android.state.width, android.state.height, (f64)android.state.dpi_scale);
    }
    android_audio_set_paused(!bmf_android_running(&android.state));   // task 3-34: pause stops the stream, resume restarts it
    if (count > 0) {
        bmf_atomic_store_i32(&android.acknowledged, sequence);
        bmf_platform_futex_wake_all(&android.acknowledged);
    }
}

// Engine thread: the input queue's events, translated by android_input.c's rules from the fields
// read here (task 3-32b); each is finished as handled or not, so the system's input dispatcher
// never waits on us and acts on what we leave (volume keys, system gestures).
static void android_take_input(void) {
    if (!android.input_queue) return;
    AInputEvent* event = 0;
    while (AInputQueue_getEvent(android.input_queue, &event) >= 0) {
        if (AInputQueue_preDispatchEvent(android.input_queue, event)) continue;   // the IME took it
        b32 handled = 0;
#if BMF_DEBUG
        i32 first_event = android.state.event_count;
#endif
        i32 type = AInputEvent_getType(event);
        if (type == ANDROID_AINPUT_EVENT_TYPE_KEY) {
            bmf_android_key k;
            k.source = AInputEvent_getSource(event);
            k.device_id = AInputEvent_getDeviceId(event);
            k.action = AKeyEvent_getAction(event);
            k.key_code = AKeyEvent_getKeyCode(event);
            k.repeat_count = AKeyEvent_getRepeatCount(event);
            handled = bmf_android_key_event(&android.state, &k);
        } else if (type == ANDROID_AINPUT_EVENT_TYPE_MOTION) {
            bmf_android_motion m;
            bmf_memset(&m, 0, sizeof m);
            m.source = AInputEvent_getSource(event);
            m.device_id = AInputEvent_getDeviceId(event);
            m.action = AMotionEvent_getAction(event);
            size_t count = AMotionEvent_getPointerCount(event);
            m.pointer_count = count < BMF_ANDROID_MOTION_POINTERS ? (i32)count : BMF_ANDROID_MOTION_POINTERS;
            for (i32 i = 0; i < m.pointer_count; i++) {
                m.pointer_id[i] = AMotionEvent_getPointerId(event, (size_t)i);
                m.tool_type[i] = AMotionEvent_getToolType(event, (size_t)i);
                m.x[i] = AMotionEvent_getX(event, (size_t)i);
                m.y[i] = AMotionEvent_getY(event, (size_t)i);
                m.pressure[i] = AMotionEvent_getPressure(event, (size_t)i);
            }
            if ((m.source & BMF_ANDROID_SOURCE_CLASS_JOYSTICK) == BMF_ANDROID_SOURCE_CLASS_JOYSTICK && m.pointer_count > 0)
                for (i32 a = 0; a < BMF_ANDROID_AXIS_COUNT; a++) m.axis[a] = AMotionEvent_getAxisValue(event, BMF_ANDROID_AXIS_IDS[a], 0);
            handled = bmf_android_motion_event(&android.state, &m);
        }
        AInputQueue_finishEvent(android.input_queue, event, handled ? 1 : 0);
#if BMF_DEBUG
        // Debug builds: the discrete input in logcat (moves left out), for checklists on a phone.
        for (i32 i = first_event; i < android.state.event_count; i++) {
            const bmf_event* e = &android.state.events[i];
            if (e->type == BMF_EVENT_POINTER_DOWN || e->type == BMF_EVENT_POINTER_UP)
                bmf_log(BMF_LOG_INFO, "android: pointer %s slot %i at %f,%f", e->type == BMF_EVENT_POINTER_DOWN ? "down" : "up", e->pointer.slot, (f64)e->pointer.x, (f64)e->pointer.y);
            else if (e->type == BMF_EVENT_KEY_DOWN || e->type == BMF_EVENT_KEY_UP)
                bmf_log(BMF_LOG_INFO, "android: key %s %s%s", bmf_key_name(e->key.key), e->type == BMF_EVENT_KEY_DOWN ? "down" : "up", e->key.repeat ? " (repeat)" : "");
            else if (e->type == BMF_EVENT_GAMEPAD_CONNECTED)
                bmf_log(BMF_LOG_INFO, "android: gamepad %i connected", e->gamepad.index);
        }
#endif
    }
}

// UI thread: the configuration's density in dpi (AConfiguration from the asset manager: the
// activity's current configuration), 0 when unknown.
static i32 android_density(ANativeActivity* activity) {
    if (!activity->assetManager) return 0;
    AConfiguration* config = AConfiguration_new();
    if (!config) return 0;
    AConfiguration_fromAssetManager(config, activity->assetManager);
    i32 density = AConfiguration_getDensity(config);
    AConfiguration_delete(config);
    return density > 0 && density < 0xfffe ? density : 0;   // DENSITY_DEFAULT 0, ANY 0xfffe, NONE 0xffff
}

// ---------------------------------------------------------------- JNI work on the UI thread (3-32b)
// Vibration and immersive fullscreen are Java calls; views may be touched only by the UI thread,
// so the engine writes a request byte into a pipe whose read end is on the UI thread's looper
// (ALooper_addFd in onCreate): 'v' vibrates for android.vibrate_ms, 'f' and 'n' set or clear the
// immersive system-UI flags. The callback runs on the UI thread with the activity's JNIEnv.
enum { ANDROID_IMMERSIVE_FLAGS = 0x1706 };   // View.SYSTEM_UI_FLAG_ IMMERSIVE_STICKY 0x1000 | LAYOUT_FULLSCREEN 0x400 |
                                             // LAYOUT_HIDE_NAVIGATION 0x200 | LAYOUT_STABLE 0x100 | FULLSCREEN 4 | HIDE_NAVIGATION 2

typedef android_jobject (*android_jni_object_fn)(android_jni_env*, android_jobject);
typedef android_jmethod (*android_jni_method_fn)(android_jni_env*, android_jobject, const char*, const char*);
typedef android_jobject (*android_jni_call_object_fn)(android_jni_env*, android_jobject, android_jmethod, const android_jvalue*);
typedef void (*android_jni_call_void_fn)(android_jni_env*, android_jobject, android_jmethod, const android_jvalue*);
typedef android_jobject (*android_jni_string_fn)(android_jni_env*, const char*);
typedef u8 (*android_jni_check_fn)(android_jni_env*);
typedef void (*android_jni_env_fn)(android_jni_env*);
typedef void (*android_jni_delete_fn)(android_jni_env*, android_jobject);

// Calls `object.name()` (signature `signature`, no arguments, returning an object), or 0. Clears a
// Java exception. A local reference: delete it.
static android_jobject android_jni_get(android_jni_env* env, android_jobject object, const char* name, const char* signature) {
    const void* const* table = *env;
    if (!object) return 0;
    android_jobject klass = ((android_jni_object_fn)table[ANDROID_JNI_GET_OBJECT_CLASS])(env, object);
    android_jmethod method = klass ? ((android_jni_method_fn)table[ANDROID_JNI_GET_METHOD_ID])(env, klass, name, signature) : 0;
    android_jobject result = method ? ((android_jni_call_object_fn)table[ANDROID_JNI_CALL_OBJECT_METHOD_A])(env, object, method, 0) : 0;
    if (((android_jni_check_fn)table[ANDROID_JNI_EXCEPTION_CHECK])(env)) { ((android_jni_env_fn)table[ANDROID_JNI_EXCEPTION_CLEAR])(env); result = 0; }
    if (klass) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, klass);
    return result;
}

// Calls `object.name(argument)` (a void method with one argument). Returns 0 when Java threw.
static b32 android_jni_call(android_jni_env* env, android_jobject object, const char* name, const char* signature, android_jvalue argument) {
    const void* const* table = *env;
    if (!object) return 0;
    android_jobject klass = ((android_jni_object_fn)table[ANDROID_JNI_GET_OBJECT_CLASS])(env, object);
    android_jmethod method = klass ? ((android_jni_method_fn)table[ANDROID_JNI_GET_METHOD_ID])(env, klass, name, signature) : 0;
    if (method) ((android_jni_call_void_fn)table[ANDROID_JNI_CALL_VOID_METHOD_A])(env, object, method, &argument);
    b32 threw = ((android_jni_check_fn)table[ANDROID_JNI_EXCEPTION_CHECK])(env) != 0;
    if (threw) ((android_jni_env_fn)table[ANDROID_JNI_EXCEPTION_CLEAR])(env);
    if (klass) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, klass);
    return method && !threw;
}

static void android_jni_vibrate(ANativeActivity* activity, i32 ms) {
    android_jni_env* env = activity->env;
    const void* const* table = *env;
    android_jobject name = ((android_jni_string_fn)table[ANDROID_JNI_NEW_STRING_UTF])(env, "vibrator");   // Context.VIBRATOR_SERVICE
    android_jobject klass = ((android_jni_object_fn)table[ANDROID_JNI_GET_OBJECT_CLASS])(env, activity->clazz);
    android_jmethod get = klass ? ((android_jni_method_fn)table[ANDROID_JNI_GET_METHOD_ID])(env, klass, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;") : 0;
    android_jvalue argument;
    argument.l = name;
    android_jobject vibrator = get ? ((android_jni_call_object_fn)table[ANDROID_JNI_CALL_OBJECT_METHOD_A])(env, activity->clazz, get, &argument) : 0;
    if (((android_jni_check_fn)table[ANDROID_JNI_EXCEPTION_CHECK])(env)) { ((android_jni_env_fn)table[ANDROID_JNI_EXCEPTION_CLEAR])(env); vibrator = 0; }
    argument.j = ms;
    b32 done = android_jni_call(env, vibrator, "vibrate", "(J)V", argument);   // Vibrator.vibrate(long): needs android.permission.VIBRATE
    if (!done) __android_log_write(ANDROID_LOG_WARN, "bmf", "bmf_vibrate: Vibrator.vibrate failed (no vibrator, or no VIBRATE permission)");
    if (vibrator) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, vibrator);
    if (klass) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, klass);
    if (name) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, name);
}

static void android_jni_immersive(ANativeActivity* activity, b32 on) {
    android_jni_env* env = activity->env;
    const void* const* table = *env;
    android_jobject window = android_jni_get(env, activity->clazz, "getWindow", "()Landroid/view/Window;");
    android_jobject decor = android_jni_get(env, window, "getDecorView", "()Landroid/view/View;");
    android_jvalue flags;
    flags.i = on ? ANDROID_IMMERSIVE_FLAGS : 0;
    b32 done = android_jni_call(env, decor, "setSystemUiVisibility", "(I)V", flags);
    if (!done) __android_log_write(ANDROID_LOG_WARN, "bmf", "fullscreen: View.setSystemUiVisibility failed");
    if (decor) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, decor);
    if (window) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, window);
}

// The run's arguments (task 3-35): "libbmf.so", then the launching intent's string extra
// "bmf_args" split by android_input.c's rule (`adb shell am start -n org.bmf.<g>/android.app.
// NativeActivity --es bmf_args '--control socket'`; build android-control writes it). A launch
// from the home screen has none. UI thread (onCreate), before the engine starts; JNI by table index.
typedef const char* (*android_jni_get_chars_fn)(android_jni_env*, android_jobject, u8*);
typedef void (*android_jni_release_chars_fn)(android_jni_env*, android_jobject, const char*);
static void android_intent_args(ANativeActivity* activity) {
    android.arg_text[0] = 0;
    android.arg_values[0] = "libbmf.so";
    android.arg_count = 1;
    android_jni_env* env = activity->env;
    const void* const* table = *env;
    android_jobject intent = android_jni_get(env, activity->clazz, "getIntent", "()Landroid/content/Intent;");
    android_jobject klass = intent ? ((android_jni_object_fn)table[ANDROID_JNI_GET_OBJECT_CLASS])(env, intent) : 0;
    android_jmethod get = klass ? ((android_jni_method_fn)table[ANDROID_JNI_GET_METHOD_ID])(env, klass, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;") : 0;
    android_jobject key = ((android_jni_string_fn)table[ANDROID_JNI_NEW_STRING_UTF])(env, "bmf_args");
    android_jvalue argument;
    argument.l = key;
    android_jobject value = get && key ? ((android_jni_call_object_fn)table[ANDROID_JNI_CALL_OBJECT_METHOD_A])(env, intent, get, &argument) : 0;
    if (((android_jni_check_fn)table[ANDROID_JNI_EXCEPTION_CHECK])(env)) { ((android_jni_env_fn)table[ANDROID_JNI_EXCEPTION_CLEAR])(env); value = 0; }
    if (value) {
        const char* chars = ((android_jni_get_chars_fn)table[ANDROID_JNI_GET_STRING_UTF_CHARS])(env, value, 0);
        if (chars) {
            i32 n = 0;
            while (chars[n] && n < (i32)sizeof android.arg_text - 1) { android.arg_text[n] = chars[n]; n++; }
            android.arg_text[n] = 0;
            ((android_jni_release_chars_fn)table[ANDROID_JNI_RELEASE_STRING_UTF_CHARS])(env, value, chars);
        }
        ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, value);
    }
    if (key) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, key);
    if (klass) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, klass);
    if (intent) ((android_jni_delete_fn)table[ANDROID_JNI_DELETE_LOCAL_REF])(env, intent);
    if (android.arg_text[0]) android_logf(ANDROID_LOG_INFO, "ANativeActivity_onCreate: arguments (intent extra bmf_args): %s", android.arg_text);
    android.arg_count = 1 + bmf_android_split_args(android.arg_text, android.arg_values + 1, ANDROID_ARG_MAX - 2);
    android.arg_values[android.arg_count] = 0;
}

// linux_core.c's bmf_platform_init (every engine start): the arguments android_intent_args made.
static i32 android_args(const char* const** values) {
    *values = android.arg_values;
    return android.arg_count;
}

// The UI looper's callback for the request pipe (returns 1: stay registered).
static i32 android_ui_requests(i32 fd, i32 events, void* data) {
    (void)events; (void)data;
    u8 requests[64];
    i64 got = linux_syscall3(LINUX_SYS_read, fd, (i64)requests, (i64)sizeof requests);
    for (i64 i = 0; i < got && android.activity; i++) {
        if (requests[i] == 'v') android_jni_vibrate(android.activity, bmf_atomic_load_i32(&android.vibrate_ms));
        else if (requests[i] == 'f' || requests[i] == 'n') android_jni_immersive(android.activity, requests[i] == 'f');
    }
    return 1;
}

// Engine side: one request byte (non-blocking; a full pipe drops it).
static void android_ui_request(u8 request) {
    if (android.ui_pipe[1] > 0) linux_syscall3(LINUX_SYS_write, android.ui_pipe[1], (i64)&request, 1);
}

// Engine thread: one black frame into the window through the CPU path (ANativeWindow_lock): the
// placeholder while no GPU presents (see `gpu_presents`). Opaque black in the window's format.
static void android_window_placeholder(void) {
    android_window_buffer buffer;
    bmf_memset(&buffer, 0, sizeof buffer);
    if (ANativeWindow_lock(android.window, &buffer, 0) != 0 || !buffer.bits) return;
    i32 bytes = buffer.format == ANDROID_WINDOW_FORMAT_RGB_565 ? 2 : 4;
    u8* row = (u8*)buffer.bits;
    for (i32 y = 0; y < buffer.height; y++) {
        if (bytes == 2) bmf_memset(row, 0, (i64)buffer.width * 2);
        else for (i32 x = 0; x < buffer.width; x++) ((u32*)row)[x] = 0xFF000000u;
        row += (i64)buffer.stride * bytes;
    }
    ANativeWindow_unlockAndPost(android.window);
}

// The engine thread: bmf's main thread in the APK.
static void android_engine_main(void* user) {
    (void)user;
    bmf_platform_init();   // FPCR, the main thread id; once per process: the vDSO clock
    bmf_android_state_init(&android.state);
    android_audio_set_paused(1);   // the engine starts suspended: no stream before the first RESUMED (task 3-34)
    android.window_open = 0;
    android.fullscreen = 0;
    android.failure[0] = 0;
    android.looper = ALooper_prepare(ANDROID_ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    bmf_log_set_echo(1);   // log messages to stderr, so to logcat
    // The pak: stored in the APK, so AASSET_MODE_BUFFER maps it (not a copy).
    android.pak.data = 0;
    android.pak.size = 0;
    android.pak_asset = android.activity->assetManager ? AAssetManager_open(android.activity->assetManager, "game.pak", ANDROID_AASSET_MODE_BUFFER) : 0;
    if (android.pak_asset) {
        android.pak.data = (const u8*)AAsset_getBuffer(android.pak_asset);
        android.pak.size = android.pak.data ? AAsset_getLength64(android.pak_asset) : 0;
        bmf_log(BMF_LOG_INFO, "android: assets/game.pak, %li bytes, %s", android.pak.size,
                AAsset_isAllocated(android.pak_asset) ? "copied (a compressed entry?)" : "mapped from the APK");
    }
    bmf_core_options options;
    char error[BMF_CORE_ERROR_MAX];
    bmf_platform_args args = bmf_platform_get_args();
    const bmf_game_desc* game = bmf_game();
    i32 code = 1;
    if (bmf_core_parse_args(args.count, args.values, &options, error, (i32)sizeof error) != BMF_OK) bmf_core_print_error("bad_args", error);
    else if (!game) bmf_core_print_error("game_missing", "bmf_game() returned 0");
    else code = bmf_core_run(game, &options);
    bmf_log(BMF_LOG_INFO, "android: the engine stopped (code %i)", code);
    if (android.pak_asset) AAsset_close(android.pak_asset);
    android.pak_asset = 0;
    android.pak.data = 0;
    android.pak.size = 0;
    if (android.input_queue) AInputQueue_detachLooper(android.input_queue);
    android.input_queue = 0;
    if (android.window) ANativeWindow_release(android.window);
    android.window = 0;
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    // The run ended by itself (the game quit, or it could not start): close the activity too. The
    // activity is alive here: onDestroy waits for engine_running 0 below.
    if (!bmf_atomic_load_i32(&android.destroy_requested)) ANativeActivity_finish(android.activity);
    bmf_atomic_store_i32(&android.engine_running, 0);
    bmf_platform_futex_wake_all(&android.acknowledged);
}

// ---------------------------------------------------------------- the activity's callbacks (UI thread)
static void android_on_start(ANativeActivity* a) { (void)a; android_post(BMF_ANDROID_CMD_START, 0, 0, 0, 0, 0); }
static void android_on_resume(ANativeActivity* a) { (void)a; android_post(BMF_ANDROID_CMD_RESUME, 0, 0, 0, 0, 0); }
static void android_on_pause(ANativeActivity* a) { (void)a; android_post(BMF_ANDROID_CMD_PAUSE, 0, 0, 0, 0, 0); }
static void android_on_stop(ANativeActivity* a) { (void)a; android_post(BMF_ANDROID_CMD_STOP, 0, 0, 0, 0, 0); }
static void android_on_low_memory(ANativeActivity* a) { (void)a; android_post(BMF_ANDROID_CMD_LOW_MEMORY, 0, 0, 0, 0, 0); }
static void android_on_focus(ANativeActivity* a, i32 has_focus) { (void)a; android_post(has_focus ? BMF_ANDROID_CMD_FOCUS_GAINED : BMF_ANDROID_CMD_FOCUS_LOST, 0, 0, 0, 0, 0); }
static void android_on_configuration(ANativeActivity* a) { android_post(BMF_ANDROID_CMD_CONFIG_CHANGED, 0, 0, android_density(a), 0, 0); }

static void android_on_window_created(ANativeActivity* a, ANativeWindow* window) {
    (void)a;
    i32 width = ANativeWindow_getWidth(window);
    i32 height = ANativeWindow_getHeight(window);
    android_post(BMF_ANDROID_CMD_WINDOW_CREATED, width, height, 0, window, 0);
}
static void android_on_window_resized(ANativeActivity* a, ANativeWindow* window) {
    (void)a;
    i32 width = ANativeWindow_getWidth(window);
    i32 height = ANativeWindow_getHeight(window);
    android_post(BMF_ANDROID_CMD_WINDOW_RESIZED, width, height, 0, window, 0);
}
static void android_on_window_destroyed(ANativeActivity* a, ANativeWindow* window) { (void)a; android_post(BMF_ANDROID_CMD_WINDOW_DESTROYED, 0, 0, 0, window, 1); }
static void android_on_input_created(ANativeActivity* a, AInputQueue* queue) { (void)a; android_post(BMF_ANDROID_CMD_INPUT_QUEUE_CREATED, 0, 0, 0, queue, 1); }
static void android_on_input_destroyed(ANativeActivity* a, AInputQueue* queue) { (void)a; android_post(BMF_ANDROID_CMD_INPUT_QUEUE_DESTROYED, 0, 0, 0, queue, 1); }

static void* android_on_save_state(ANativeActivity* a, size_t* out_size) {
    (void)a;
    *out_size = 0;
    return 0;   // no instance state: games persist with bmf_save_* (see the top)
}

static void android_on_destroy(ANativeActivity* a) {
    (void)a;
    bmf_atomic_store_i32(&android.destroy_requested, 1);
    android_post(BMF_ANDROID_CMD_DESTROY, 0, 0, 0, 0, 0);
    // CLOSE_REQUESTED ends the run at the engine's next frame; wait for the thread, then join it.
    while (bmf_atomic_load_i32(&android.engine_running)) android_futex_wait_ms(&android.acknowledged, bmf_atomic_load_i32(&android.acknowledged), 10);
    if (android.engine.handle) bmf_platform_thread_join(&android.engine);
    __android_log_write(ANDROID_LOG_INFO, "bmf", "ANativeActivity onDestroy: the engine thread ended");
    if (android.ui_looper && android.ui_pipe[0] >= 0) ALooper_removeFd(android.ui_looper, android.ui_pipe[0]);
    for (i32 i = 0; i < 2; i++) if (android.ui_pipe[i] >= 0) linux_syscall1(LINUX_SYS_close, android.ui_pipe[i]);
    android.ui_pipe[0] = android.ui_pipe[1] = -1;
    android.activity = 0;
}

// The only export of libbmf.so (build.c's version script; the android_build host check reads it).
__attribute__((visibility("default"))) void ANativeActivity_onCreate(ANativeActivity* activity, void* saved_state, size_t saved_state_size);
void ANativeActivity_onCreate(ANativeActivity* activity, void* saved_state, size_t saved_state_size) {
    (void)saved_state; (void)saved_state_size;
    const bmf_game_desc* game = bmf_game();
    android_logf(ANDROID_LOG_INFO, "ANativeActivity_onCreate: game \"%s\", build %016lx, sdk %i", game && game->name ? game->name : "?", (u64)BMF_BUILD_ID, activity->sdkVersion);
    if (bmf_atomic_load_i32(&android.engine_running)) {
        // A second instance while the first one's engine still runs (onDestroy not yet called):
        // one engine per process, so this instance closes at once.
        android_logf(ANDROID_LOG_WARN, "android: a second activity instance while the engine runs: finishing it");
        ANativeActivity_finish(activity);
        return;
    }
    android.activity = activity;
    ANativeActivityCallbacks* callbacks = activity->callbacks;
    callbacks->onStart = android_on_start;
    callbacks->onResume = android_on_resume;
    callbacks->onSaveInstanceState = android_on_save_state;
    callbacks->onPause = android_on_pause;
    callbacks->onStop = android_on_stop;
    callbacks->onDestroy = android_on_destroy;
    callbacks->onWindowFocusChanged = android_on_focus;
    callbacks->onNativeWindowCreated = android_on_window_created;
    callbacks->onNativeWindowResized = android_on_window_resized;
    callbacks->onNativeWindowRedrawNeeded = 0;
    callbacks->onNativeWindowDestroyed = android_on_window_destroyed;
    callbacks->onInputQueueCreated = android_on_input_created;
    callbacks->onInputQueueDestroyed = android_on_input_destroyed;
    callbacks->onContentRectChanged = 0;
    callbacks->onConfigurationChanged = android_on_configuration;
    callbacks->onLowMemory = android_on_low_memory;
    // Saves and crash dumps under internalDataPath (A-20): "<path>/".
    const char* data = activity->internalDataPath ? activity->internalDataPath : "";
    i32 n = bmf_cstr_len(data);
    android.data_dir[0] = 0;
    if (n > 0 && n + 2 < (i32)sizeof android.data_dir) {
        bmf_memcpy(android.data_dir, data, n);
        linux_syscall3(LINUX_SYS_mkdirat, LINUX_AT_FDCWD, (i64)android.data_dir, 0700);   // getFilesDir made it; EEXIST is fine
        if (android.data_dir[n - 1] != '/') android.data_dir[n++] = '/';
        android.data_dir[n] = 0;
    }
    ANativeActivity_setWindowFlags(activity, ANDROID_AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
    android.lock = 0;
    android.queue_count = 0;
    android.posted = 0;
    bmf_atomic_store_i32(&android.acknowledged, 0);
    bmf_atomic_store_i32(&android.destroy_requested, 0);
    // The request pipe for the JNI work on this (the UI) thread's looper (3-32b).
    android.ui_pipe[0] = android.ui_pipe[1] = -1;
    android.ui_looper = ALooper_forThread();
    i32 pipe[2] = { -1, -1 };
    if (android.ui_looper && linux_syscall2(LINUX_SYS_pipe2, (i64)pipe, LINUX_O_CLOEXEC | LINUX_O_NONBLOCK) == 0) {
        android.ui_pipe[0] = pipe[0];
        android.ui_pipe[1] = pipe[1];
        ALooper_addFd(android.ui_looper, pipe[0], ANDROID_ALOOPER_POLL_CALLBACK, ANDROID_ALOOPER_EVENT_INPUT, android_ui_requests, 0);
    }
    android_intent_args(activity);   // the run's flags (task 3-35), before the engine reads them
    bmf_atomic_store_i32(&android.engine_running, 1);
    android.engine = bmf_platform_thread_start(android_engine_main, 0, ANDROID_ENGINE_STACK, "bmf engine");
    android_post(BMF_ANDROID_CMD_CONFIG_CHANGED, 0, 0, android_density(activity), 0, 0);   // the first density (3-32b)
}

bmf_file_map bmf_android_pak(void) { return android.pak; }
#else
bmf_file_map bmf_android_pak(void) { bmf_file_map none = { 0, 0 }; return none; }
#endif // BMF_ANDROID_ACTIVITY

// ---------------------------------------------------------------- platform.h: window and events
// The APK's "window" is the activity's: open waits (up to ANDROID_FIRST_WINDOW_MS) for its first
// ANativeWindow so the run starts with its size; it may come and go afterwards (SUSPENDED while
// there is none). The runner and the test runner have no activity: open fails.
b32 bmf_platform_window_open(const bmf_window_desc* desc) {
    BMF_ASSERT(desc && desc->width > 0 && desc->height > 0);
    BMF_ASSERT(!android.window_open && "bmf_platform_window_open: one window at a time");
#if defined(BMF_ANDROID_ACTIVITY)
    android.failure[0] = 0;
    android.opening = 1;   // no placeholder before the GPU starts (it may present itself)
    android.window_open = 1;
    i64 deadline = bmf_platform_time_ns() + (i64)ANDROID_FIRST_WINDOW_MS * 1000000;
    while (!(android.state.has_window && android.state.width > 0) && !android.state.destroyed && bmf_platform_time_ns() < deadline)
        bmf_platform_poll_events();   // waits up to ANDROID_IDLE_WAIT_MS per call while the activity does not run
    android.opening = 0;
    return 1;
#else
    bmf_fmt_buf(android.failure, (i32)sizeof android.failure, "no window in the adb shell runner: run it with --headless (the APK has the activity's window)");
    return 0;
#endif
}

void bmf_platform_window_close(void) {
    android.window_open = 0;
    android.fullscreen = 0;
}

bmf_window_size bmf_platform_window_size(void) {
    bmf_window_size size = { 0, 0, 0.0f };
    if (!android.window_open) return size;
    size.width = android.state.width;
    size.height = android.state.height;
    size.dpi_scale = android.state.dpi_scale;
    return size;
}

// Immersive mode (3-32b): the system bars hidden, shown again by a swipe from the edge and hidden
// again by themselves (IMMERSIVE_STICKY); applied on the UI thread, again at every focus gain.
void bmf_platform_window_set_fullscreen(b32 fullscreen) {
    fullscreen = android.window_open && fullscreen;
#if defined(BMF_ANDROID_ACTIVITY)
    if (fullscreen != android.fullscreen) android_ui_request(fullscreen ? 'f' : 'n');
#endif
    android.fullscreen = fullscreen;
}
b32 bmf_platform_window_is_fullscreen(void) { return android.fullscreen; }

void* bmf_platform_window_native(void) {
#if defined(BMF_ANDROID_ACTIVITY)
    return android.window_open && android.state.has_window ? (void*)android.window : 0;
#else
    return 0;
#endif
}

const char* bmf_platform_window_system(void) { return android.window_open ? "android" : "none"; }

// The GPU backend presents into the window itself (1: before it connects to it, 0: shut down), so
// no placeholder is drawn while it does (task 3-33: the Vulkan backend, from its surface's creation;
// the null GPU never does); `window_lost` releases its swapchain and surface at WINDOW_DESTROYED.
// Main thread.
void bmf_android_window_gpu_presents(b32 presents, void (*window_lost)(void)) {
#if defined(BMF_ANDROID_ACTIVITY)
    android.gpu_presents = presents != 0;
    android.gpu_window_lost = presents ? window_lost : 0;
    if (!presents) android.placeholder_needed = 1;
#else
    (void)presents;
    (void)window_lost;
#endif
}
const char* bmf_platform_window_failure(void) { return android.failure; }

void bmf_platform_poll_events(void) {
#if defined(BMF_ANDROID_ACTIVITY)
    android_take_commands(bmf_android_running(&android.state) ? 0 : ANDROID_IDLE_WAIT_MS);
    android_take_input();
    if (android.placeholder_needed && android.window && !android.gpu_presents && !android.opening) {
        android_window_placeholder();
        android.placeholder_needed = 0;
    }
#endif
    for (i32 i = 0; i < android.state.event_count; i++) platform_event_push(&android.state.events[i]);
    android.state.event_count = 0;   // the runner: never any
}

b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) {
    BMF_ASSERT(index >= 0 && index < BMF_GAMEPAD_MAX);
    bmf_memset(out, 0, sizeof *out);
    return 0;
}

// bmf.h (tasks 1B-44, 1B-51; on Android 3-32b): fullscreen is immersive mode, vibration the
// system Vibrator (android.permission.VIBRATE is in every manifest), both through JNI on the UI
// thread. Presentation only (nothing recorded). The adb shell runner has neither: no-ops.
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

void bmf_request_fullscreen(void) { bmf_platform_window_set_fullscreen(1); }
void bmf_vibrate(i32 ms) {
    BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms");
#if defined(BMF_ANDROID_ACTIVITY)
    bmf_atomic_store_i32(&android.vibrate_ms, ms);
    android_ui_request('v');
#else
    (void)ms;
#endif
}
