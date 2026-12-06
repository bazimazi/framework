// apple_core.c: the platform contract (platform.h) on macOS (arm64, x86_64) and iOS (arm64): the
// skeleton of task 3-40, which makes the runtime link as a Mach-O executable; task 3-42 completes
// it (files, threads, futex, saves, crash signals, the exe folder) and adds the window
// (macos_window.c), task 3-44 the audio device, task 3-45 iOS's UIKit entry.
//
// D-03 (A-16): Apple platforms have no stable system-call ABI, so libSystem is the system-call
// interface and only its system-call wrappers are used (no stdio, malloc or string functions).
// They are declared here by hand (no SDK headers, R1) and linked through .tbd stubs that build.c
// generates from apple_imports.txt (A-17). Every libSystem function this file calls is listed
// there; a call missing from the list fails the link naming it.
//
// Here (3-40): the entry (LC_MAIN: dyld calls bmf_apple_main(argc, argv, envp, apple) on the main
// thread after libSystem's initializers), the virtual-memory hooks (mmap, mprotect; decommit maps
// fresh zero pages over the range, because macOS's MADV_DONTNEED does not zero), line-buffered
// stdio through write and read, exit through _exit, time from mach_absolute_time scaled by
// mach_timebase_info, UTC from gettimeofday, sleep with mach_wait_until, the main-thread test with
// pthread_main_np, the crash line for asserts and panics (as the web's: no signal handlers yet).
// One thread until 3-42 (bmf_platform_cpu_count is 1, so the job system runs inline, as on the
// web): a wait that would block is a panic. Not yet (each names its task): files, saves, the exe
// folder, libraries, the window and events (headless runs only), gamepads, the audio device (the
// stream reports null mode and renders nothing), the control socket.
//
// FPU (D-37 rule 10): bmf_platform_init sets MXCSR on x86_64 and FPCR on arm64 (bmf_fpu_setup).

// ---------------------------------------------------------------- libSystem (apple_imports.txt)
// Declarations as in the macOS and iOS ABIs (LP64: long and size_t are 64-bit).
extern __attribute__((noreturn)) void _exit(i32 code);
extern i64 write(i32 fd, const void* data, u64 size);
extern i64 read(i32 fd, void* data, u64 size);
extern void* mmap(void* address, u64 size, i32 protection, i32 flags, i32 fd, i64 offset);
extern i32 munmap(void* address, u64 size);
extern i32 mprotect(void* address, u64 size, i32 protection);
extern i32* __error(void);   // the calling thread's errno, set by the wrappers above
extern u64 mach_absolute_time(void);
typedef struct apple_timebase { u32 numer, denom; } apple_timebase;
extern i32 mach_timebase_info(apple_timebase* info);
extern i32 mach_wait_until(u64 deadline);
typedef struct apple_timeval { i64 seconds; i32 microseconds; i32 padding; } apple_timeval;   // struct timeval: time_t, suseconds_t (int)
extern i32 gettimeofday(apple_timeval* now, void* zone);
extern i32 pthread_main_np(void);

enum {
    APPLE_PROT_NONE = 0, APPLE_PROT_READ = 1, APPLE_PROT_WRITE = 2,
    APPLE_MAP_PRIVATE = 0x0002, APPLE_MAP_FIXED = 0x0010, APPLE_MAP_ANON = 0x1000,
    APPLE_EINTR = 4,
    APPLE_STDIO_BUFFER = 64 * 1024,
    APPLE_ARG_MAX = 1024,
};
#define APPLE_MAP_FAILED ((void*)-1)

static struct {
    b32 initialized;
    i32 arg_count;
    const char* const* arg_values;   // dyld's argv: valid for the whole process
    apple_timebase timebase;         // mach_absolute_time ticks to ns: * numer / denom
    char stdio_buffer[2][APPLE_STDIO_BUFFER];
    i32 stdio_len[2];
    bmf_platform_crash_hook crash_hook;
    b32 crashing;
} apple_core;

// ---------------------------------------------------------------- entry
// LC_MAIN's entry (build.c links with -e _bmf_apple_main). dyld has run libSystem's initializers;
// the exe's own flow (apple_main.c, or a test runner's) is bmf_apple_entry, which never returns.
__attribute__((noreturn, visibility("hidden"))) void bmf_apple_entry(void);
__attribute__((visibility("hidden"))) i32 bmf_apple_main(i32 argc, const char* const* argv, const char* const* envp, const char* const* apple);
i32 bmf_apple_main(i32 argc, const char* const* argv, const char* const* envp, const char* const* apple) {
    (void)envp;
    (void)apple;
    apple_core.arg_count = argc;
    apple_core.arg_values = argv;
    bmf_apple_entry();
}

// ---------------------------------------------------------------- memory (base_memory.h)
// Reservations are aligned to BMF_PAGE_GRANULE (64 KiB) like on win32 and Linux: one granule
// more is mapped and the unaligned head and tail are unmapped.
void* bmf_platform_reserve(i64 size) {
    BMF_ASSERT(size > 0 && size % BMF_PAGE_GRANULE == 0);
    i64 mapped = size + BMF_PAGE_GRANULE;
    void* result = mmap(0, (u64)mapped, APPLE_PROT_NONE, APPLE_MAP_PRIVATE | APPLE_MAP_ANON, -1, 0);
    if (result == APPLE_MAP_FAILED) return 0;
    u64 start = (u64)result;
    u64 aligned = (start + BMF_PAGE_GRANULE - 1) & ~(u64)(BMF_PAGE_GRANULE - 1);
    if (aligned > start) munmap((void*)start, aligned - start);
    u64 end = start + (u64)mapped;
    if (end > aligned + (u64)size) munmap((void*)(aligned + (u64)size), end - aligned - (u64)size);
    return (void*)aligned;
}

b32 bmf_platform_commit(void* base, i64 size) {
    return mprotect(base, (u64)size, APPLE_PROT_READ | APPLE_PROT_WRITE) == 0;
}

// Fresh anonymous pages read as zero (the contract): MAP_FIXED replaces the range with new
// inaccessible zero pages and returns the old ones to the system.
void bmf_platform_decommit(void* base, i64 size) {
    void* result = mmap(base, (u64)size, APPLE_PROT_NONE, APPLE_MAP_PRIVATE | APPLE_MAP_ANON | APPLE_MAP_FIXED, -1, 0);
    BMF_ASSERT(result == base && "bmf_platform_decommit: mmap MAP_FIXED failed");
    (void)result;
}

void bmf_platform_protect(void* base, i64 size, b32 accessible) {
    i32 result = mprotect(base, (u64)size, accessible ? APPLE_PROT_READ | APPLE_PROT_WRITE : APPLE_PROT_NONE);
    BMF_ASSERT(result == 0 && "bmf_platform_protect: mprotect failed");
    (void)result;
}

// ---------------------------------------------------------------- process
void bmf_platform_init(void) {
    BMF_ASSERT(!apple_core.initialized && apple_core.arg_values && "bmf_platform_init: once, after bmf_apple_main");
    bmf_fpu_setup();   // D-37 rule 10
    apple_core.initialized = 1;
    mach_timebase_info(&apple_core.timebase);
    if (apple_core.timebase.denom == 0) { apple_core.timebase.numer = 1; apple_core.timebase.denom = 1; }
    if (apple_core.arg_count < 1 || apple_core.arg_count > APPLE_ARG_MAX) bmf_panic("apple: argument count out of range (1..1024)");
}

bmf_platform_args bmf_platform_get_args(void) {
    BMF_ASSERT(apple_core.initialized);
    bmf_platform_args args = { apple_core.arg_count, apple_core.arg_values };
    return args;
}

// _exit only: libSystem's atexit handlers and stdio are not ours to run.
void bmf_platform_exit(i32 code) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    _exit(code);
}

// Task 3-42 (the bundle's folder, A-20's Application Support folder): unknown until then.
i32 bmf_platform_exe_dir(char* out, i32 capacity) {
    (void)out;
    (void)capacity;
    return 0;
}

// ---------------------------------------------------------------- stdio
// Writes all bytes to file descriptor `fd`, retrying partial writes and EINTR.
static void apple_write_all(i32 fd, const void* data, i64 len) {
    const u8* bytes = (const u8*)data;
    while (len > 0) {
        i64 chunk = len < (1 << 30) ? len : (1 << 30);
        i64 written = write(fd, bytes, (u64)chunk);
        if (written < 0 && *__error() == APPLE_EINTR) continue;
        if (written <= 0) return;   // a closed pipe or a full disk: output is lost, as on win32
        bytes += written;
        len -= written;
    }
}

void bmf_platform_flush(bmf_stream stream) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    if (apple_core.stdio_len[stream] > 0) apple_write_all(stream == BMF_STREAM_STDOUT ? 1 : 2, apple_core.stdio_buffer[stream], apple_core.stdio_len[stream]);
    apple_core.stdio_len[stream] = 0;
}

i32 bmf_platform_stdin_read(void* buffer, i32 capacity) {
    BMF_ASSERT(buffer && capacity > 0);
    for (;;) {
        i64 got = read(0, buffer, (u64)capacity);
        if (got < 0 && *__error() == APPLE_EINTR) continue;
        return got < 0 ? -1 : (i32)got;
    }
}

// Line-buffered like win32 and Linux: complete lines go out at once, the rest waits.
void bmf_platform_write(bmf_stream stream, const char* data, i32 len) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    BMF_ASSERT(apple_core.initialized && bmf_platform_is_main_thread());
    i32 fd = stream == BMF_STREAM_STDOUT ? 1 : 2;
    char* buffer = apple_core.stdio_buffer[stream];
    if (len > APPLE_STDIO_BUFFER - apple_core.stdio_len[stream]) {
        bmf_platform_flush(stream);
        if (len >= APPLE_STDIO_BUFFER) { apple_write_all(fd, data, len); return; }
    }
    bmf_memcpy(buffer + apple_core.stdio_len[stream], data, len);
    apple_core.stdio_len[stream] += len;
    i32 last_newline = -1;
    for (i32 i = len - 1; i >= 0; i--) if (data[i] == '\n') { last_newline = apple_core.stdio_len[stream] - len + i; break; }
    if (last_newline < 0) return;
    apple_write_all(fd, buffer, last_newline + 1);
    i32 rest = apple_core.stdio_len[stream] - (last_newline + 1);
    bmf_memmove(buffer, buffer + last_newline + 1, rest);
    apple_core.stdio_len[stream] = rest;
}

// ---------------------------------------------------------------- crash line (signals: 3-42)
void bmf_platform_set_crash_hook(bmf_platform_crash_hook hook) { apple_core.crash_hook = hook; }

// Asserts and panics: the crash line on stderr (the keys of win32's, no exception code), then the
// caller traps. Signal handlers and the replay dump arrive with 3-42 (as on Linux).
void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    if (apple_core.crashing) return;
    apple_core.crashing = 1;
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
    if (apple_core.crash_hook) {
        i32 room = (i32)sizeof report - 4 - len;
        i32 added = room > 0 ? apple_core.crash_hook(report + len, room) : 0;
        if (added > 0 && added <= room) len += added;
    }
    report[len++] = '}';
    report[len++] = '\n';
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    apple_write_all(2, report, len);
}

// ---------------------------------------------------------------- time
// mach_absolute_time ticks (24 MHz on Apple silicon, numer/denom 125/3; 1/1 on Intel) to ns
// without overflow: whole denominators first, then the remainder.
i64 bmf_platform_time_ns(void) {
    u64 ticks = mach_absolute_time();
    u64 numer = apple_core.timebase.numer, denom = apple_core.timebase.denom;
    return (i64)((ticks / denom) * numer + (ticks % denom) * numer / denom);
}

i64 bmf_platform_utc_ns(void) {
    apple_timeval now = { 0, 0, 0 };
    gettimeofday(&now, 0);
    return now.seconds * 1000000000 + (i64)now.microseconds * 1000;
}

void bmf_platform_sleep_ns(i64 ns) {
    BMF_ASSERT(apple_core.initialized && bmf_platform_is_main_thread());
    if (ns <= 0) return;
    u64 numer = apple_core.timebase.numer, denom = apple_core.timebase.denom;
    u64 ticks = ((u64)ns / numer) * denom + ((u64)ns % numer) * denom / numer;
    mach_wait_until(mach_absolute_time() + ticks);
}

// ---------------------------------------------------------------- files, saves, libraries (3-42)
static bmf_err apple_not_yet(void) { return BMF_ERR_UNSUPPORTED; }

bmf_err bmf_platform_file_read(const char* path, bmf_arena* arena, bmf_str* out) { (void)path; (void)arena; out->ptr = 0; out->len = 0; return apple_not_yet(); }
bmf_err bmf_platform_file_map(const char* path, bmf_file_map* out) { (void)path; bmf_memset(out, 0, sizeof *out); return apple_not_yet(); }
void bmf_platform_file_unmap(bmf_file_map* map) { bmf_memset(map, 0, sizeof *map); }
bmf_err bmf_platform_file_write_atomic(const char* path, const void* data, i64 size) { (void)path; (void)data; (void)size; return apple_not_yet(); }
bmf_err bmf_platform_file_write_atomic_parts(const char* path, const void* const* parts, const i64* sizes, i32 count) { (void)path; (void)parts; (void)sizes; (void)count; return apple_not_yet(); }
bmf_err bmf_platform_dir_create(const char* path) { (void)path; return apple_not_yet(); }
bmf_err bmf_platform_dir_list(const char* path, bmf_arena* arena, bmf_dir_entry** entries, i32* count) { (void)path; (void)arena; *entries = 0; *count = 0; return apple_not_yet(); }
bmf_err bmf_platform_file_delete(const char* path) { (void)path; return apple_not_yet(); }
bmf_err bmf_platform_file_info(const char* path, bmf_file_info* out) { (void)path; bmf_memset(out, 0, sizeof *out); return apple_not_yet(); }
void bmf_platform_file_watch_init(bmf_file_watch* watch, const char* path, i64 now_ns) { (void)path; (void)now_ns; bmf_memset(watch, 0, sizeof *watch); }
b32 bmf_platform_file_watch_poll(bmf_file_watch* watch, i64 now_ns) { (void)watch; (void)now_ns; return 0; }
i32 bmf_platform_store_read(const char* key, void* out, i32 capacity) { (void)key; (void)out; (void)capacity; return -1; }
b32 bmf_platform_store_write(const char* key, const void* data, i32 size) { (void)key; (void)data; (void)size; return 0; }
bmf_library bmf_platform_library_load(const char* path) { (void)path; return 0; }
void* bmf_platform_library_symbol(bmf_library library, const char* name) { (void)library; (void)name; return 0; }
void bmf_platform_library_unload(bmf_library library) { (void)library; }

// ---------------------------------------------------------------- threads (one until 3-42)
void bmf_platform_futex_wait(i32* address, i32 expected) {
    if (bmf_atomic_load_i32(address) == expected) bmf_panic("apple: futex wait would block forever (one thread until task 3-42)");
}
void bmf_platform_futex_wake_one(i32* address) { (void)address; }
void bmf_platform_futex_wake_all(i32* address) { (void)address; }

void bmf_semaphore_signal(bmf_semaphore* semaphore, i32 count) {
    BMF_ASSERT(count >= 1);
    semaphore->count += count;
}

void bmf_semaphore_wait(bmf_semaphore* semaphore) {
    if (semaphore->count <= 0) bmf_panic("apple: semaphore wait would block forever (one thread until task 3-42)");
    semaphore->count--;
}

bmf_thread bmf_platform_thread_start(bmf_thread_fn fn, void* user, i64 stack_size, const char* name) {
    (void)fn; (void)user; (void)stack_size; (void)name;
    bmf_panic("apple: threads arrive with task 3-42");
    bmf_thread none = { 0 };
    return none;
}

void bmf_platform_thread_join(bmf_thread* thread) { (void)thread; }
i32 bmf_platform_cpu_count(void) { return 1; }
b32 bmf_platform_is_main_thread(void) { return pthread_main_np() == 1; }

// ---------------------------------------------------------------- window, events, gamepads (3-42, 3-45)
b32 bmf_platform_window_open(const bmf_window_desc* desc) { (void)desc; return 0; }
void bmf_platform_window_close(void) {}
bmf_window_size bmf_platform_window_size(void) { bmf_window_size none = { 0, 0, 0.0f }; return none; }
void bmf_platform_window_set_fullscreen(b32 fullscreen) { (void)fullscreen; }
b32 bmf_platform_window_is_fullscreen(void) { return 0; }
void* bmf_platform_window_native(void) { return 0; }
const char* bmf_platform_window_system(void) { return "none"; }
const char* bmf_platform_window_failure(void) { return "macOS and iOS windows arrive with tasks 3-42 and 3-45: run with --headless"; }
void bmf_platform_poll_events(void) { (void)platform_event_push; }   // no events until 3-42 (platform_common.c's queue stays empty)
b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) { (void)index; bmf_memset(out, 0, sizeof *out); return 0; }
void bmf_request_fullscreen(void) {}
void bmf_vibrate(i32 ms) { BMF_ASSERT(ms >= 1 && ms <= 1000 && "bmf_vibrate: 1..1000 ms"); (void)ms; }

// `--control socket` (task 3-35) is Linux's and Android's.
bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity) {
    bmf_fmt_buf(error, error_capacity, "--control socket (@%s) is for Linux and Android runs", name);
    return BMF_ERR_UNSUPPORTED;
}
void bmf_platform_control_socket_close(void) {}

// ---------------------------------------------------------------- audio (3-44)
// No device and no thread yet: the stream reports null mode and the callback is not called.
static struct { b32 open; } apple_audio;
void bmf_platform_audio_open(const bmf_audio_desc* desc) { BMF_ASSERT(desc && desc->render && !apple_audio.open); apple_audio.open = 1; }
void bmf_platform_audio_close(void) { apple_audio.open = 0; }
bmf_audio_stats bmf_platform_audio_stats(void) {
    bmf_audio_stats stats;
    bmf_memset(&stats, 0, sizeof stats);
    stats.mode = apple_audio.open ? BMF_AUDIO_MODE_NULL : BMF_AUDIO_MODE_CLOSED;
    stats.period_frames = apple_audio.open ? BMF_AUDIO_TARGET_PERIOD_FRAMES : 0;
    return stats;
}
void bmf_platform_audio_reopen(void) {}
