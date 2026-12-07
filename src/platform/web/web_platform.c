// web_platform.c: the platform contract (platform.h) on wasm32 in a browser (tasks 1B-40, 1B-41).
// Everything the module needs from the page comes through the JS imports declared below with
// import_module("env"); their names are listed in imports.txt, which build.c checks the linked
// module against (any other import is a build error). bmf_web.js implements them.
//
// Web Phase 1 (D-29): one thread. No worker threads (bmf_platform_cpu_count is 1, so the job
// system runs inline), no blocking (sleep returns at once, a wait that would block is a panic),
// no stdin (the control protocol is native only), no writable files. Readable files are the
// ones the page fetched before start (game.pak): bmf_web.js keeps them by name.
//
// Memory: one imported WebAssembly.Memory. Reserve hands out 64 KiB-aligned ranges above
// __heap_base without touching memory; commit grows the memory to cover the range (memory.grow
// gives zeroed pages); decommit zeroes the range, since grown memory cannot shrink.

// ---------------------------------------------------------------- JS imports (imports.txt)
#define BMF_WEB_IMPORT(name) __attribute__((import_module("env"), import_name(#name)))
BMF_WEB_IMPORT(bmf_js_write) void bmf_js_write(i32 stream, const char* data, i32 length);
BMF_WEB_IMPORT(bmf_js_exit) void bmf_js_exit(i32 code);
BMF_WEB_IMPORT(bmf_js_time_ms) f64 bmf_js_time_ms(void);
BMF_WEB_IMPORT(bmf_js_utc_ms) f64 bmf_js_utc_ms(void);
BMF_WEB_IMPORT(bmf_js_args) i32 bmf_js_args(char* out, i32 capacity);
BMF_WEB_IMPORT(bmf_js_file_size) f64 bmf_js_file_size(const char* path, i32 path_length);
BMF_WEB_IMPORT(bmf_js_file_read) i32 bmf_js_file_read(const char* path, i32 path_length, u8* out, i32 capacity);
BMF_WEB_IMPORT(bmf_js_canvas_size) void bmf_js_canvas_size(i32* out_width, i32* out_height, f32* out_dpi_scale);
// Writes a file through the dev server (relative to its working directory). The file may come in
// parts: `flags` bit 0 = first part, bit 1 = last part (the page sends the whole file then).
// Returns 0 when it was handed to the server, -1 without one (a page not served by tools/serve).
BMF_WEB_IMPORT(bmf_js_file_write) i32 bmf_js_file_write(const char* path, i32 path_length, const void* data, i32 size, i32 flags);
BMF_WEB_IMPORT(bmf_js_fullscreen) void bmf_js_fullscreen(void);
BMF_WEB_IMPORT(bmf_js_store_read) i32 bmf_js_store_read(const char* key, i32 key_length, void* out, i32 capacity);
BMF_WEB_IMPORT(bmf_js_store_write) i32 bmf_js_store_write(const char* key, i32 key_length, const void* data, i32 size);

// The save store (task 1B-51): localStorage through the page.
i32 bmf_platform_store_read(const char* key, void* out, i32 capacity) { return bmf_js_store_read(key, bmf_cstr_len(key), out, capacity); }
b32 bmf_platform_store_write(const char* key, const void* data, i32 size) { return bmf_js_store_write(key, bmf_cstr_len(key), data, size) == 1; }

BMF_WEB_IMPORT(bmf_js_vibrate) void bmf_js_vibrate(i32 ms);

// bmf.h (task 1B-51).
void bmf_vibrate(i32 ms) {
    BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms");
    bmf_js_vibrate(ms);
}

// bmf.h (task 1B-44): the page tries now and again at the next pointer or key event.
void bmf_request_fullscreen(void) { bmf_js_fullscreen(); }

// Mouse capture (task B-21a): Pointer Lock on the canvas. The page asks at once and again at the
// next pointer or key event (browsers need a user gesture), and reports pointerlockchange as
// MOUSE_CAPTURED / MOUSE_RELEASED; a release exits the lock. The cursor: canvas.style.cursor.
BMF_WEB_IMPORT(bmf_js_mouse_capture) void bmf_js_mouse_capture(i32 capture);
BMF_WEB_IMPORT(bmf_js_mouse_cursor) void bmf_js_mouse_cursor(i32 show);
void bmf_platform_mouse_capture(b32 capture) { bmf_js_mouse_capture(capture ? 1 : 0); }
void bmf_platform_mouse_show_cursor(b32 show) { bmf_js_mouse_cursor(show ? 1 : 0); }

extern u8 __heap_base;   // wasm-ld: first byte after the static data and the stack

enum {
    WEB_STDIO_BUFFER = 64 * 1024,
    WEB_ARG_BYTES = 8 * 1024,
    WEB_ARG_MAX = 256,
};

static struct {
    b32 initialized;
    u8* reserve_next;           // next free reserve address (64 KiB aligned)
    i32 arg_count;
    const char* arg_values[WEB_ARG_MAX];
    char arg_bytes[WEB_ARG_BYTES];
    char stdio_buffer[2][WEB_STDIO_BUFFER];
    i32 stdio_len[2];
    bmf_platform_crash_hook crash_hook;
    b32 crashing;
    b32 window_open;
    bmf_window_size window_size;
} web;

// ---------------------------------------------------------------- memory (base_memory.h)
void* bmf_platform_reserve(i64 size) {
    BMF_ASSERT(size > 0 && size % BMF_PAGE_GRANULE == 0);
    if (!web.reserve_next) web.reserve_next = (u8*)(((size_t)&__heap_base + BMF_PAGE_GRANULE - 1) & ~(size_t)(BMF_PAGE_GRANULE - 1));
    u64 start = (u64)(size_t)web.reserve_next;
    if (start + (u64)size > 0x100000000ull) return 0;   // beyond the 4 GiB address space of wasm32
    web.reserve_next += size;
    return (void*)(size_t)start;
}

b32 bmf_platform_commit(void* base, i64 size) {
    u64 end = (u64)(size_t)base + (u64)size;
    u64 have = (u64)__builtin_wasm_memory_size(0) * BMF_PAGE_GRANULE;
    if (end <= have) return 1;
    u64 pages = (end - have + BMF_PAGE_GRANULE - 1) / BMF_PAGE_GRANULE;
    return __builtin_wasm_memory_grow(0, (size_t)pages) != (size_t)-1;
}

void bmf_platform_decommit(void* base, i64 size) { bmf_memset(base, 0, size); }

void bmf_platform_protect(void* base, i64 size, b32 accessible) { (void)base; (void)size; (void)accessible; }   // no page protection in wasm

// ---------------------------------------------------------------- process
void bmf_platform_init(void) {
    BMF_ASSERT(!web.initialized);
    web.initialized = 1;
    // Arguments: NUL-separated UTF-8 from the page (its URL query); values[0] is "game".
    i32 length = bmf_js_args(web.arg_bytes, WEB_ARG_BYTES - 1);
    if (length < 0 || length > WEB_ARG_BYTES - 1) bmf_panic("web: arguments longer than 8 KiB");
    web.arg_bytes[length] = 0;
    i32 at = 0;
    while (at < length && web.arg_count < WEB_ARG_MAX) {
        web.arg_values[web.arg_count++] = web.arg_bytes + at;
        while (at < length && web.arg_bytes[at]) at++;
        at++;
    }
    if (web.arg_count == 0) {
        static const char* const program = "game";
        web.arg_values[web.arg_count++] = program;
    }
}

bmf_platform_args bmf_platform_get_args(void) {
    BMF_ASSERT(web.initialized);
    bmf_platform_args args = { web.arg_count, web.arg_values };
    return args;
}

void bmf_platform_exit(i32 code) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    bmf_js_exit(code);   // throws in JS: the module stops here
    __builtin_trap();
}

// The page's files are named relative to the page: "./game.pak".
i32 bmf_platform_exe_dir(char* out, i32 capacity) {
    if (capacity < 3) return 0;
    out[0] = '.'; out[1] = '/'; out[2] = 0;
    return 2;
}

// ---------------------------------------------------------------- stdio and crashes
void bmf_platform_flush(bmf_stream stream) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    if (web.stdio_len[stream] > 0) bmf_js_write((i32)stream, web.stdio_buffer[stream], web.stdio_len[stream]);
    web.stdio_len[stream] = 0;
}

i32 bmf_platform_stdin_read(void* buffer, i32 capacity) {
    BMF_ASSERT(buffer && capacity > 0);
    return 0;   // no stdin in a browser: end of input
}

// Line-buffered like win32: complete lines go to JS (console and the test server), the rest waits.
void bmf_platform_write(bmf_stream stream, const char* data, i32 len) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    char* buffer = web.stdio_buffer[stream];
    if (len > WEB_STDIO_BUFFER - web.stdio_len[stream]) {
        bmf_platform_flush(stream);
        if (len >= WEB_STDIO_BUFFER) { bmf_js_write((i32)stream, data, len); return; }
    }
    bmf_memcpy(buffer + web.stdio_len[stream], data, len);
    web.stdio_len[stream] += len;
    i32 last_newline = -1;
    for (i32 i = len - 1; i >= 0; i--) if (data[i] == '\n') { last_newline = web.stdio_len[stream] - len + i; break; }
    if (last_newline < 0) return;
    bmf_js_write((i32)stream, buffer, last_newline + 1);
    i32 rest = web.stdio_len[stream] - (last_newline + 1);
    bmf_memmove(buffer, buffer + last_newline + 1, rest);
    web.stdio_len[stream] = rest;
}

void bmf_platform_set_crash_hook(bmf_platform_crash_hook hook) { web.crash_hook = hook; }

// Asserts and panics: the crash line on stderr (same keys as win32, no exception code), then the
// caller traps (wasm `unreachable`), which bmf_web.js reports as the end of the run. A trap
// without a line before it (out-of-bounds access, stack overflow) is reported by bmf_web.js alone.
void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    if (web.crashing) return;
    web.crashing = 1;
    static char report[4096];
    bmf_json_writer w;
    bmf_json_init(&w, report, (i32)sizeof report - 2);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "crash");
    bmf_json_key(&w, "reason"); bmf_json_string(&w, kind);
    bmf_json_key(&w, "detail"); bmf_json_string(&w, what);
    bmf_json_key(&w, "file"); bmf_json_string(&w, file);
    bmf_json_key(&w, "line"); bmf_json_i64(&w, line < 0 ? 0 : line);
    i32 len = w.len;
    if (web.crash_hook) {
        i32 room = (i32)sizeof report - 4 - len;
        i32 added = room > 0 ? web.crash_hook(report + len, room) : 0;
        if (added > 0 && added <= room) len += added;
    }
    report[len++] = '}';
    report[len++] = '\n';
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    bmf_js_write((i32)BMF_STREAM_STDERR, report, len);
}

// ---------------------------------------------------------------- time
i64 bmf_platform_utc_ns(void) { return (i64)bmf_js_utc_ms() * 1000000; }

// performance.now(): milliseconds as f64, microsecond resolution or coarser (browsers clamp it).
i64 bmf_platform_time_ns(void) { return (i64)(bmf_js_time_ms() * 1000000.0); }

// The browser's main thread cannot block: the frame loop is paced by requestAnimationFrame.
void bmf_platform_sleep_ns(i64 ns) { (void)ns; }

// ---------------------------------------------------------------- files (read-only, fetched by the page)
static bmf_err web_file_size(const char* path, i64* out_size) {
    i32 length = bmf_cstr_len(path);
    if (length >= BMF_PLATFORM_PATH_MAX) return BMF_ERR_RANGE;
    f64 size = bmf_js_file_size(path, length);
    if (size < 0.0) return BMF_ERR_NOT_FOUND;
    *out_size = (i64)size;
    return BMF_OK;
}

bmf_err bmf_platform_file_read(const char* path, bmf_arena* arena, bmf_str* out) {
    out->ptr = 0;
    out->len = 0;
    i64 size = 0;
    bmf_err err = web_file_size(path, &size);
    if (err != BMF_OK) return err;
    if (size >= 0x7FFFFFFF) return BMF_ERR_RANGE;
    i64 mark = bmf_arena_mark(arena);
    char* data = (char*)bmf_arena_push_aligned(arena, size + 1, 16);
    if (bmf_js_file_read(path, bmf_cstr_len(path), (u8*)data, (i32)size) != (i32)size) {
        bmf_arena_pop_to(arena, mark);
        return BMF_ERR_IO;
    }
    data[size] = 0;
    out->ptr = (const u8*)data;
    out->len = (i32)size;
    return BMF_OK;
}

// A "mapping" is a copy in reserved memory (no address space is ever returned: the pak is opened
// once per run).
bmf_err bmf_platform_file_map(const char* path, bmf_file_map* out) {
    out->data = 0;
    out->size = 0;
    i64 size = 0;
    bmf_err err = web_file_size(path, &size);
    if (err != BMF_OK) return err;
    if (size == 0) return BMF_OK;
    if (size >= 0x7FFFFFFF) return BMF_ERR_RANGE;
    i64 reserved = (size + BMF_PAGE_GRANULE - 1) / BMF_PAGE_GRANULE * BMF_PAGE_GRANULE;
    u8* data = (u8*)bmf_platform_reserve(reserved);
    if (!data || !bmf_platform_commit(data, reserved)) return BMF_ERR_IO;
    if (bmf_js_file_read(path, bmf_cstr_len(path), data, (i32)size) != (i32)size) return BMF_ERR_IO;
    out->data = data;
    out->size = size;
    return BMF_OK;
}

void bmf_platform_file_unmap(bmf_file_map* map) {
    map->data = 0;
    map->size = 0;
}

// Writes go to the dev server, which writes the file (in one piece) relative to its working
// directory, like a native run writes relative to its own; without the server they fail.
bmf_err bmf_platform_file_write_atomic_parts(const char* path, const void* const* parts, const i64* sizes, i32 count) {
    i32 path_length = bmf_cstr_len(path);
    if (path_length >= BMF_PLATFORM_PATH_MAX) return BMF_ERR_RANGE;
    if (count == 0) return bmf_js_file_write(path, path_length, 0, 0, 3) == 0 ? BMF_OK : BMF_ERR_IO;
    for (i32 i = 0; i < count; i++) {
        if (sizes[i] > 0x7FFFFFFF) return BMF_ERR_RANGE;
        i32 flags = (i == 0 ? 1 : 0) | (i == count - 1 ? 2 : 0);
        if (bmf_js_file_write(path, path_length, parts[i], (i32)sizes[i], flags) != 0) return BMF_ERR_IO;
    }
    return BMF_OK;
}

bmf_err bmf_platform_file_write_atomic(const char* path, const void* data, i64 size) {
    const void* parts[1] = { data };
    i64 sizes[1] = { size };
    return bmf_platform_file_write_atomic_parts(path, parts, sizes, 1);
}
bmf_err bmf_platform_dir_create(const char* path) { (void)path; return BMF_ERR_IO; }
bmf_err bmf_platform_dir_list(const char* path, bmf_arena* arena, bmf_dir_entry** entries, i32* count) {
    (void)path; (void)arena;
    *entries = 0;
    *count = 0;
    return BMF_ERR_IO;
}
bmf_err bmf_platform_file_delete(const char* path) { (void)path; return BMF_ERR_IO; }

bmf_err bmf_platform_file_info(const char* path, bmf_file_info* out) {
    i64 size = 0;
    bmf_err err = web_file_size(path, &size);
    if (err != BMF_OK) return err;
    out->size = size;
    out->modified = 0;   // fetched files never change during a run
    return BMF_OK;
}

void bmf_platform_file_watch_init(bmf_file_watch* watch, const char* path, i64 now_ns) {
    watch->path = path;
    if (bmf_platform_file_info(path, &watch->last) != BMF_OK) { watch->last.size = -1; watch->last.modified = 0; }
    watch->next_check_ns = now_ns + (i64)BMF_FILE_WATCH_INTERVAL_MS * 1000000;
}

b32 bmf_platform_file_watch_poll(bmf_file_watch* watch, i64 now_ns) {
    (void)watch; (void)now_ns;
    return 0;
}

// ---------------------------------------------------------------- dynamic libraries (none on the web)
bmf_library bmf_platform_library_load(const char* path) { (void)path; return 0; }
void* bmf_platform_library_symbol(bmf_library library, const char* name) { (void)library; (void)name; return 0; }
void bmf_platform_library_unload(bmf_library library) { (void)library; }

// ---------------------------------------------------------------- threads (one on web Phase 1)
// With one thread a wait that would block can never end: it is a bug, so it panics.
void bmf_platform_futex_wait(i32* address, i32 expected) {
    if (bmf_atomic_load_i32(address) == expected) bmf_panic("web: futex wait would block forever (one thread)");
}
void bmf_platform_futex_wake_one(i32* address) { (void)address; }
void bmf_platform_futex_wake_all(i32* address) { (void)address; }

void bmf_semaphore_signal(bmf_semaphore* semaphore, i32 count) {
    BMF_ASSERT(count >= 1);
    semaphore->count += count;
}

void bmf_semaphore_wait(bmf_semaphore* semaphore) {
    if (semaphore->count <= 0) bmf_panic("web: semaphore wait would block forever (one thread)");
    semaphore->count--;
}

bmf_thread bmf_platform_thread_start(bmf_thread_fn fn, void* user, i64 stack_size, const char* name) {
    (void)fn; (void)user; (void)stack_size; (void)name;
    bmf_panic("web: no threads in Phase 1 (D-29)");
    bmf_thread none = { 0 };
    return none;
}

void bmf_platform_thread_join(bmf_thread* thread) { (void)thread; }
i32 bmf_platform_cpu_count(void) { return 1; }
b32 bmf_platform_is_main_thread(void) { return 1; }

// ---------------------------------------------------------------- window, events, gamepads (task 1B-41)
// The window is the page's canvas. bmf_web.js writes DOM input into `web_input` (an event ring in
// linear memory: no call per event) and the gamepads into `web_pads` every animation frame;
// bmf_platform_poll_events turns them into platform events. Record fields by type:
//   KEY_DOWN a = key, b = repeat; KEY_UP a = key; TEXT a = code point;
//   MOUSE_MOVE x, y (canvas pixels); MOUSE_DELTA x, y (summed into one per poll);
//   MOUSE_BUTTON_DOWN/UP a = bmf_mouse_button; MOUSE_WHEEL x, y (notches);
//   POINTER_DOWN/MOVE/UP a = slot, b = kind, x, y, z = pressure;
//   FOCUS_GAINED, FOCUS_LOST, SUSPENDED, RESUMED, MOUSE_LEAVE, MOUSE_CAPTURED, MOUSE_RELEASED (no fields).
// Key numbers come from bmf_web_key (the protocol key names), so the JS table holds names only.
enum { WEB_EVENT_CAPACITY = 256 };

typedef struct web_event_record {
    i32 type, a, b, pad;
    f32 x, y, z, pad2;
} web_event_record;

typedef struct web_pad_record {   // the Standard Gamepad mapping, written by JS
    i32 connected;
    i32 buttons;                  // bits 0..16 = standard buttons pressed
    f32 axes[4];                  // left x, left y, right x, right y: -1..1, +y = down
    f32 triggers[2];              // left, right: 0..1
} web_pad_record;

static struct {
    i32 count;                    // records written by JS since the last poll
    i32 dropped;                  // records JS could not write (ring full); for diagnostics only
    web_event_record records[WEB_EVENT_CAPACITY];
} web_input;

static web_pad_record web_pads[BMF_GAMEPAD_MAX];

static struct {
    u64 keys_down[2];             // held keys, to release them before FOCUS_LOST
    u32 buttons_down;             // held mouse buttons
    u32 pointers_down;            // held pointer slots
    bmf_gamepad pads[BMF_GAMEPAD_MAX];
} web_events;

__attribute__((export_name("bmf_web_events"))) void* bmf_web_events(void);
void* bmf_web_events(void) { return &web_input; }

__attribute__((export_name("bmf_web_event_capacity"))) i32 bmf_web_event_capacity(void);
i32 bmf_web_event_capacity(void) { return WEB_EVENT_CAPACITY; }

__attribute__((export_name("bmf_web_pads"))) void* bmf_web_pads(void);
void* bmf_web_pads(void) { return web_pads; }

// The bmf_key of a protocol key name ("space", "left_shift"), BMF_KEY_NONE when unknown. The page
// resolves its KeyboardEvent.code table with it once at start.
__attribute__((export_name("bmf_web_key"))) i32 bmf_web_key(const char* name, i32 length);
i32 bmf_web_key(const char* name, i32 length) { return (i32)bmf_key_from_name(bmf_str_make(name, length)); }

BMF_STATIC_ASSERT(sizeof(web_event_record) == 32 && sizeof(web_pad_record) == 32, "bmf_web.js writes these layouts");
// bmf_web.js writes these numbers (EVENT in its source): change both together.
BMF_STATIC_ASSERT(BMF_EVENT_KEY_DOWN == 1 && BMF_EVENT_KEY_UP == 2 && BMF_EVENT_TEXT == 3 && BMF_EVENT_MOUSE_MOVE == 4 &&
                  BMF_EVENT_MOUSE_DELTA == 5 && BMF_EVENT_MOUSE_BUTTON_DOWN == 6 && BMF_EVENT_MOUSE_BUTTON_UP == 7 &&
                  BMF_EVENT_MOUSE_WHEEL == 8 && BMF_EVENT_POINTER_DOWN == 9 && BMF_EVENT_POINTER_MOVE == 10 &&
                  BMF_EVENT_POINTER_UP == 11 && BMF_EVENT_FOCUS_GAINED == 14 && BMF_EVENT_FOCUS_LOST == 15 &&
                  BMF_EVENT_SUSPENDED == 17 && BMF_EVENT_RESUMED == 18 && BMF_EVENT_MOUSE_LEAVE == 20 &&
                  BMF_EVENT_MOUSE_CAPTURED == 21 && BMF_EVENT_MOUSE_RELEASED == 22 && BMF_MOUSE_BUTTON_RIGHT == 1 && BMF_MOUSE_BUTTON_MIDDLE == 2 &&
                  BMF_POINTER_MAX == 10 && BMF_GAMEPAD_MAX == 4, "bmf_web.js EVENT numbers");

b32 bmf_platform_window_open(const bmf_window_desc* desc) {
    BMF_ASSERT(desc && !web.window_open);
    web.window_open = 1;
    bmf_js_canvas_size(&web.window_size.width, &web.window_size.height, &web.window_size.dpi_scale);
    bmf_memset(&web_events, 0, sizeof web_events);
    web_input.count = 0;
    return 1;
}

void bmf_platform_window_close(void) { web.window_open = 0; }

bmf_window_size bmf_platform_window_size(void) {
    bmf_window_size none = { 0, 0, 0.0f };
    return web.window_open ? web.window_size : none;
}

void bmf_platform_window_set_fullscreen(b32 fullscreen) { (void)fullscreen; }
b32 bmf_platform_window_is_fullscreen(void) { return 0; }
// A token for the page's canvas (never dereferenced: JS owns the canvas; the WebGPU backend,
// task 1B-42, configures it). Non-zero, so the GPU layer makes a surface as for a native window.
void* bmf_platform_window_native(void) { return web.window_open ? (void*)&web.window_open : 0; }
const char* bmf_platform_window_system(void) { return web.window_open ? "web" : "none"; }
const char* bmf_platform_window_failure(void) { return ""; }   // the page's canvas always opens

static void web_push(bmf_event* event) { platform_event_push(event); }

// Releases every held key, mouse button and pointer (before FOCUS_LOST, as on win32).
static void web_release_all(void) {
    bmf_event e;
    for (i32 k = 1; k < BMF_KEY_COUNT; k++) {
        if (!(web_events.keys_down[k >> 6] & (1ull << (k & 63)))) continue;
        bmf_memset(&e, 0, sizeof e);
        e.type = BMF_EVENT_KEY_UP;
        e.key.key = (bmf_key)k;
        web_push(&e);
    }
    for (i32 b = 0; b < BMF_MOUSE_BUTTON_COUNT; b++) {
        if (!(web_events.buttons_down & (1u << b))) continue;
        bmf_memset(&e, 0, sizeof e);
        e.type = BMF_EVENT_MOUSE_BUTTON_UP;
        e.mouse.button = (bmf_mouse_button)b;
        web_push(&e);
    }
    for (i32 s = 0; s < BMF_POINTER_MAX; s++) {
        if (!(web_events.pointers_down & (1u << s))) continue;
        bmf_memset(&e, 0, sizeof e);
        e.type = BMF_EVENT_POINTER_UP;
        e.pointer.slot = s;
        web_push(&e);
    }
    web_events.keys_down[0] = web_events.keys_down[1] = 0;
    web_events.buttons_down = 0;
    web_events.pointers_down = 0;
}

// Radial dead zone like win32 (bmf_win32_stick): inside `dead_zone` 0, outside rescaled to 0..1.
static void web_stick(f32 x, f32 y, f32 dead_zone, f32* out_x, f32* out_y) {
    f32 magnitude = bmf_sqrtf(x * x + y * y);
    *out_x = 0.0f;
    *out_y = 0.0f;
    if (magnitude <= dead_zone) return;
    f32 clamped = magnitude > 1.0f ? 1.0f : magnitude;
    f32 scale = (clamped - dead_zone) / (1.0f - dead_zone) / magnitude;
    *out_x = x * scale;
    *out_y = y * scale;
}

void bmf_platform_poll_events(void) {
    if (!web.window_open) { web_input.count = 0; return; }
    bmf_window_size size;
    bmf_js_canvas_size(&size.width, &size.height, &size.dpi_scale);
    if (size.width != web.window_size.width || size.height != web.window_size.height || size.dpi_scale != web.window_size.dpi_scale) {
        web.window_size = size;
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_RESIZED;
        event.size = size;
        web_push(&event);
    }
    i32 count = web_input.count < WEB_EVENT_CAPACITY ? web_input.count : WEB_EVENT_CAPACITY;
    f32 delta_x = 0.0f, delta_y = 0.0f;
    b32 has_delta = 0;
    for (i32 i = 0; i < count; i++) {
        const web_event_record* r = &web_input.records[i];
        bmf_event e;
        bmf_memset(&e, 0, sizeof e);
        e.type = (bmf_event_type)r->type;
        switch (e.type) {
        case BMF_EVENT_KEY_DOWN:
        case BMF_EVENT_KEY_UP:
            if (r->a <= 0 || r->a >= BMF_KEY_COUNT) continue;
            e.key.key = (bmf_key)r->a;
            e.key.repeat = r->b != 0;
            if (e.type == BMF_EVENT_KEY_DOWN) web_events.keys_down[r->a >> 6] |= 1ull << (r->a & 63);
            else web_events.keys_down[r->a >> 6] &= ~(1ull << (r->a & 63));
            break;
        case BMF_EVENT_TEXT:
            if (r->a < 0x20 || r->a > 0x10FFFF || r->a == 0x7F) continue;
            e.text.codepoint = (u32)r->a;
            break;
        case BMF_EVENT_MOUSE_MOVE: e.position.x = r->x; e.position.y = r->y; break;
        case BMF_EVENT_MOUSE_DELTA: delta_x += r->x; delta_y += r->y; has_delta = 1; continue;
        case BMF_EVENT_MOUSE_BUTTON_DOWN:
        case BMF_EVENT_MOUSE_BUTTON_UP:
            if (r->a < 0 || r->a >= BMF_MOUSE_BUTTON_COUNT) continue;
            e.mouse.button = (bmf_mouse_button)r->a;
            if (e.type == BMF_EVENT_MOUSE_BUTTON_DOWN) web_events.buttons_down |= 1u << r->a;
            else web_events.buttons_down &= ~(1u << r->a);
            break;
        case BMF_EVENT_MOUSE_WHEEL: e.delta.x = r->x; e.delta.y = r->y; break;
        case BMF_EVENT_POINTER_DOWN:
        case BMF_EVENT_POINTER_MOVE:
        case BMF_EVENT_POINTER_UP:
            if (r->a < 0 || r->a >= BMF_POINTER_MAX) continue;
            e.pointer.slot = r->a;
            e.pointer.kind = r->b ? BMF_POINTER_PEN : BMF_POINTER_TOUCH;
            e.pointer.x = r->x;
            e.pointer.y = r->y;
            e.pointer.pressure = r->z;
            if (e.type == BMF_EVENT_POINTER_DOWN) web_events.pointers_down |= 1u << r->a;
            if (e.type == BMF_EVENT_POINTER_UP) web_events.pointers_down &= ~(1u << r->a);
            break;
        case BMF_EVENT_FOCUS_LOST: web_release_all(); break;
        case BMF_EVENT_FOCUS_GAINED:
        case BMF_EVENT_SUSPENDED:
        case BMF_EVENT_RESUMED:
        case BMF_EVENT_MOUSE_LEAVE:
        case BMF_EVENT_MOUSE_CAPTURED:
        case BMF_EVENT_MOUSE_RELEASED: break;
        default: continue;   // nothing else comes from the page
        }
        web_push(&e);
    }
    web_input.count = 0;
    if (has_delta) {
        bmf_event e;
        bmf_memset(&e, 0, sizeof e);
        e.type = BMF_EVENT_MOUSE_DELTA;
        e.delta.x = delta_x;
        e.delta.y = delta_y;
        web_push(&e);
    }
    // Gamepads: the Standard Gamepad mapping, XInput's dead zones (7849 and 8689 of 32767, trigger 30 of 255).
    static const u32 standard_to_bmf[17] = {
        BMF_GAMEPAD_A, BMF_GAMEPAD_B, BMF_GAMEPAD_X, BMF_GAMEPAD_Y, BMF_GAMEPAD_LEFT_SHOULDER, BMF_GAMEPAD_RIGHT_SHOULDER,
        0, 0, BMF_GAMEPAD_BACK, BMF_GAMEPAD_START, BMF_GAMEPAD_LEFT_STICK, BMF_GAMEPAD_RIGHT_STICK,
        BMF_GAMEPAD_DPAD_UP, BMF_GAMEPAD_DPAD_DOWN, BMF_GAMEPAD_DPAD_LEFT, BMF_GAMEPAD_DPAD_RIGHT, 0,
    };
    for (i32 p = 0; p < BMF_GAMEPAD_MAX; p++) {
        const web_pad_record* r = &web_pads[p];
        bmf_gamepad* pad = &web_events.pads[p];
        b32 was = pad->connected;
        bmf_memset(pad, 0, sizeof *pad);
        pad->connected = r->connected != 0;
        if (pad->connected) {
            for (i32 b = 0; b < 17; b++) if (r->buttons & (1 << b)) pad->buttons |= standard_to_bmf[b];
            web_stick(r->axes[0], -r->axes[1], 7849.0f / 32767.0f, &pad->left_x, &pad->left_y);
            web_stick(r->axes[2], -r->axes[3], 8689.0f / 32767.0f, &pad->right_x, &pad->right_y);
            f32 threshold = 30.0f / 255.0f;
            for (i32 t = 0; t < 2; t++) {
                f32 v = r->triggers[t];
                f32 out = v <= threshold ? 0.0f : (v > 1.0f ? 1.0f : (v - threshold) / (1.0f - threshold));
                if (t == 0) pad->left_trigger = out; else pad->right_trigger = out;
            }
        }
        if (pad->connected != was) {
            bmf_event e;
            bmf_memset(&e, 0, sizeof e);
            e.type = pad->connected ? BMF_EVENT_GAMEPAD_CONNECTED : BMF_EVENT_GAMEPAD_DISCONNECTED;
            e.gamepad.index = p;
            web_push(&e);
        }
    }
}

b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) {
    BMF_ASSERT(index >= 0 && index < BMF_GAMEPAD_MAX && out);
    if (!web.window_open) { bmf_memset(out, 0, sizeof *out); return 0; }
    *out = web_events.pads[index];
    return out->connected;
}

// `--control socket` (task 3-35) is Linux's and Android's: a page is driven through the dev server.
bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity) {
    bmf_fmt_buf(error, error_capacity, "--control socket (@%s) is for Linux and Android runs; on the web use build serve --control", name);
    return BMF_ERR_UNSUPPORTED;
}
void bmf_platform_control_socket_close(void) {}
