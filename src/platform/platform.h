// platform.h: the internal platform contract (SPEC §9). Every OS folder under src/platform/
// implements it; nothing here is in bmf.h. Task 1A-11 covers process start, stdio, time, files,
// threads, atomics, futex, semaphore, FPU state and DLL loading. Window and events (1A-12), the
// audio device (1B-22) and stdin for the control protocol (1A-3x) are added by their tasks.
// Virtual memory hooks (bmf_platform_reserve/commit/decommit) are declared in base/base_memory.h.
//
// Thread rules: functions marked "main thread only" must be called from the thread that called
// bmf_platform_init. Everything else is safe from any thread.
#ifndef BMF_PLATFORM_H
#define BMF_PLATFORM_H

#include "../bmf.h"
#include "../base/base_string.h"
#include "../base/base_memory.h"

// ================================================================ process
// First call of every entry point (runtime exe, test runner). Sets this thread's FPU state
// (bmf_fpu_setup), reads the clock frequency, splits the command line into UTF-8 arguments and
// prepares stdout/stderr and the sleep timer. Main thread only, once. O(command line length).
void bmf_platform_init(void);

typedef struct bmf_platform_args {
    i32 count;                  // >= 1; values[0] is the program as typed on the command line
    const char* const* values;  // UTF-8, NUL-terminated, valid for the whole process
} bmf_platform_args;

// The process arguments, split with the Windows CRT rules (quotes, backslash escapes) on win32.
// Valid after bmf_platform_init. O(1).
bmf_platform_args bmf_platform_get_args(void);

// Flushes stdout and stderr, then ends the process with `code`. Never returns.
__attribute__((noreturn)) void bmf_platform_exit(i32 code);

// Writes the folder of the running executable as UTF-8 with a trailing separator, plus a NUL,
// into out[0..capacity). Returns the length without the NUL, or 0 if it does not fit. O(path).
i32 bmf_platform_exe_dir(char* out, i32 capacity);

// ================================================================ stdio
typedef enum bmf_stream {
    BMF_STREAM_STDOUT = 0,
    BMF_STREAM_STDERR = 1,
} bmf_stream;

// Appends bytes to the stream's 64 KiB buffer. Line-buffered: when the appended bytes contain
// a newline, everything up to and including the last newline is written to the OS; a full
// buffer is written too. Main thread only (bmf_platform_fatal writes stderr directly from any
// thread). O(len).
void bmf_platform_write(bmf_stream stream, const char* data, i32 len);

// Crash reports (task 1A-35). An assert, a bmf_panic or an exception nobody handles (access
// violation, integer division by zero, illegal instruction: UBSan traps and __builtin_trap, stack
// overflow) writes one JSON line to stderr and ends the process (exit code: the exception code,
// for asserts and panics 0xC000001D from the trap that follows them; Linux: 128 + the signal,
// asserts and panics 132 from SIGILL):
//   {"event":"crash","reason":"assert"|"panic"|"exception","detail":TEXT,"file":F,"line":N
//    [,"code":"0xC0000005"|"SIGSEGV","address":"0x..."] [hook keys]}
// "code" is the exception code on win32 and the signal's name on Linux; the detail texts are the
// same on both (access_violation writing 0x..., int_divide_by_zero, stack_overflow, ...).
// The first crash wins: a crash on another thread meanwhile waits for the process to end; a crash
// inside the report itself ends the process at once. Installed by bmf_platform_init (win32: a
// vectored exception handler for faults in our own modules, and a 64 KiB stack guarantee on every
// platform thread so a stack overflow can still be reported; Linux: signal handlers for every
// fault of the process and a 64 KiB alternate signal stack on every platform thread).
//
// The hook runs once, on the crashing thread, before the line's closing brace: it may write files
// and appends more keys (",\"tick\":12,...") to out[0..capacity), returning their length. It must
// use only memory that exists already (no arena growth). 0 = none (the default). Any thread. O(1).
typedef i32 (*bmf_platform_crash_hook)(char* out, i32 capacity);
void bmf_platform_set_crash_hook(bmf_platform_crash_hook hook);

// Wall-clock time: nanoseconds since 1970-01-01 00:00 UTC (100 ns steps on Windows). For names
// and reports only, never for the simulation (R2). Any thread. O(1).
i64 bmf_platform_utc_ns(void);

// Writes any buffered bytes of the stream to the OS. Main thread only. O(buffered bytes).
void bmf_platform_flush(bmf_stream stream);

// Reads up to `capacity` bytes of standard input (unbuffered), blocking until at least one byte
// is available. Returns the byte count, 0 at the end of input (closed pipe, end of file), -1 on
// another error. Any thread: the control protocol reads on its own thread (task 1A-31). O(bytes).
i32 bmf_platform_stdin_read(void* buffer, i32 capacity);

// ================================================================ time
// Monotonic time in nanoseconds since an arbitrary start (QueryPerformanceCounter on win32,
// CLOCK_MONOTONIC through the vDSO on Linux). Never decreases. Not allowed in simulation code
// (D-37 rule 1). O(1), about 20 ns.
i64 bmf_platform_time_ns(void);

// Blocks the calling thread for at least `ns` nanoseconds (high-resolution waitable timer on
// win32, typically < 0.5 ms late). ns <= 0 returns at once. Main thread only (one shared timer).
void bmf_platform_sleep_ns(i64 ns);

// ================================================================ files
// Paths are UTF-8, relative to the current directory or absolute; '/' and '\' both work on win32
// ('\' is an ordinary character in a Linux name: use '/'). Maximum path length:
// BMF_PLATFORM_PATH_MAX UTF-16 units on win32, bytes on Linux (BMF_ERR_RANGE when longer).
enum { BMF_PLATFORM_PATH_MAX = 2048 };

// Reads a whole file into `arena` (16-byte aligned, plus one NUL byte after the data that is
// not counted in out->len). On failure nothing stays allocated in the arena and *out is empty.
// Errors: BMF_ERR_NOT_FOUND, BMF_ERR_RANGE (path too long, or file >= 2 GiB), BMF_ERR_IO.
// O(file size).
bmf_err bmf_platform_file_read(const char* path, bmf_arena* arena, bmf_str* out);

typedef struct bmf_file_map {
    const u8* data;   // read-only; 0 for an empty file
    i64 size;
} bmf_file_map;

// Maps a whole file read-only into memory. The view stays valid until bmf_platform_file_unmap,
// even if the file is replaced on disk meanwhile. Errors as bmf_platform_file_read (no size
// limit). O(1) plus page faults on first touch.
bmf_err bmf_platform_file_map(const char* path, bmf_file_map* out);

// Releases a mapping from bmf_platform_file_map and clears *map. Safe on an empty map.
void bmf_platform_file_unmap(bmf_file_map* map);

// Writes `size` bytes to `path` so that readers see either the old file or the complete new
// one, never a partial file: the data goes to "<path>.<pid>-<thread>.tmp" in the same folder,
// which then replaces `path` in one rename. The temp file is deleted on failure. Atomic against
// a crash of this process, not against power loss (no flush to disk: it costs milliseconds).
// When another process holds `path` open without delete sharing (virus scanners do this for a
// moment after a write), the rename is retried for up to 63 ms (win32; on Linux nothing blocks a
// rename). Errors: BMF_ERR_NOT_FOUND (folder
// missing), BMF_ERR_RANGE (path too long), BMF_ERR_IO (for example `path` stays locked). O(size).
bmf_err bmf_platform_file_write_atomic(const char* path, const void* data, i64 size);

// bmf_platform_file_write_atomic for a file given as `count` parts (parts[i], sizes[i] bytes),
// written in order: no buffer to assemble them in. Uses only stack memory (crash dumps call it).
// Same errors. O(total size).
bmf_err bmf_platform_file_write_atomic_parts(const char* path, const void* const* parts, const i64* sizes, i32 count);

// Creates the folder `path` (its parent must exist). BMF_OK when it exists already. Errors:
// BMF_ERR_NOT_FOUND (parent missing), BMF_ERR_RANGE, BMF_ERR_IO. Uses only stack memory. O(1).
bmf_err bmf_platform_dir_create(const char* path);

// Makes committed pages [base, base + size) inaccessible (`accessible` 0) or read-write again
// (1). base and size are page-granule aligned. Debug aid (task 2-01: the presentation block during
// tick); on the web it does nothing. O(pages).
void bmf_platform_protect(void* base, i64 size, b32 accessible);

// The per-game persistent store behind bmf_save_read/write (task 1B-51): one blob per `key` (the
// game name). Natively (win32, Linux) <exe folder>/save/<key>.sav, replaced atomically; on the web localStorage
// "bmf-save:<key>" (base64). Read returns the size copied into out[0..capacity), 0 when there is
// none, -1 when it is larger than capacity. Write returns 1 on success. Main thread. O(size).
i32 bmf_platform_store_read(const char* key, void* out, i32 capacity);
b32 bmf_platform_store_write(const char* key, const void* data, i32 size);

typedef struct bmf_dir_entry {
    const char* name;   // UTF-8, NUL-terminated, without the folder
    b32 is_dir;
} bmf_dir_entry;

// Lists the folder `path` (not recursive; no "." or ".."), sorted by name in byte order so the
// result never depends on the file system's order (task 1B-31). The entries and their names
// are pushed on `arena`. Errors: BMF_ERR_NOT_FOUND (no such folder), BMF_ERR_RANGE (path too
// long), BMF_ERR_IO; on an error nothing stays on the arena. Tools (the baker); any thread that
// owns the arena. O(entries * log entries + name bytes), plus one insertion sort (O(n^2)).
bmf_err bmf_platform_dir_list(const char* path, bmf_arena* arena, bmf_dir_entry** entries, i32* count);

// Deletes a file. Errors: BMF_ERR_NOT_FOUND, BMF_ERR_RANGE, BMF_ERR_IO. O(1).
bmf_err bmf_platform_file_delete(const char* path);

typedef struct bmf_file_info {
    i64 size;
    u64 modified;   // last write time; opaque units (100 ns on win32, 1 ns on Linux), only compare for equality/order
} bmf_file_info;

// Size and last write time of a file. Errors: BMF_ERR_NOT_FOUND, BMF_ERR_RANGE, BMF_ERR_IO.
// O(1), one metadata syscall (no file open).
bmf_err bmf_platform_file_info(const char* path, bmf_file_info* out);

// ---------------------------------------------------------------- file-change polling
enum { BMF_FILE_WATCH_INTERVAL_MS = 250 };

// Polls one file for changes by comparing size and last write time, at most once every
// BMF_FILE_WATCH_INTERVAL_MS. A missing file counts as size -1, modified 0, so appearing and
// disappearing are changes too. Used for hot reload of the game DLL and assets.
typedef struct bmf_file_watch {
    const char* path;      // caller-owned, must outlive the watch
    bmf_file_info last;    // state seen at the previous check
    i64 next_check_ns;
} bmf_file_watch;

// Records the file's current state; the first poll reports changes after this point. O(1).
void bmf_platform_file_watch_init(bmf_file_watch* watch, const char* path, i64 now_ns);

// Returns 1 once per observed change. Returns 0 without a syscall when called again within the
// interval. `now_ns` is bmf_platform_time_ns(). O(1).
b32 bmf_platform_file_watch_poll(bmf_file_watch* watch, i64 now_ns);

// ================================================================ dynamic libraries
typedef void* bmf_library;   // 0 = not loaded

// Loads a DLL by UTF-8 path (a bare name searches the system folders). Returns 0 on failure. O(load).
bmf_library bmf_platform_library_load(const char* path);
// Address of an exported symbol, or 0. O(exports) once per name: cache the result.
void* bmf_platform_library_symbol(bmf_library library, const char* name);
// Unloads a library from bmf_platform_library_load. Pointers into it become invalid. Linux never
// unloads (dlclose is not an allowed libc call, A-16): the call does nothing there.
void bmf_platform_library_unload(bmf_library library);

// ================================================================ FPU state (D-37 rule 10)
// Required on every thread that runs simulation or math: round-to-nearest-even, denormals kept
// (FTZ and DAZ off), all floating-point exceptions masked. x64: MXCSR = 0x1F80.
// arm64 (task 3-32a): FPCR = 0, the same IEEE mode: RMode (bits 23:22) 00 = round to nearest
// even; FZ (24) 0 = denormal results and inputs kept; DN (25) 0 = NaN operands propagate (no
// default NaN); AHP (26) 0 = IEEE half precision; FZ16 (19) 0; the trap enables IOE, DZE, OFE,
// UFE, IXE, IDE (8..12, 15) 0 = exceptions masked; FEAT_AFP's FIZ (0), AH (1) and NEP (2) 0 =
// the classic Arm behaviour. Linux and Android start a thread with its creator's FPCR (a thread
// that set FZ would pass it on), so every platform thread writes it at its start.
// bmf_platform_init and bmf_platform_thread_start apply it; call it yourself only on threads
// you did not start through the platform (an OS callback thread: AAudio's, 3-34).
enum { BMF_MXCSR_REQUIRED = 0x1F80, BMF_MXCSR_STATUS_FLAGS = 0x3F };
enum { BMF_FPCR_REQUIRED = 0, BMF_FPCR_CONTROL_MASK = 0x07C89F07 };   // AHP DN FZ RMode FZ16 IDE IXE UFE OFE DZE IOE NEP AH FIZ

static inline void bmf_fpu_setup(void) {
#if BMF_ARCH_X64
    __builtin_ia32_ldmxcsr(BMF_MXCSR_REQUIRED);
#elif BMF_ARCH_ARM64
    u64 fpcr = BMF_FPCR_REQUIRED;
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr) : "memory");
#endif
}

// The calling thread's FPU control register (x64 MXCSR, arm64 FPCR; 0 on wasm32), and putting a
// saved value back (task 3-36a). For callbacks on threads the OS made (PipeWire's data thread,
// AAudio's, later CoreAudio's): `u64 saved = bmf_fpu_save(); bmf_fpu_setup(); ...render...;
// bmf_fpu_restore(saved);` so bmf's mode holds while we compute and the OS thread gets its own
// back. O(1); the one shared pair for every such callback.
static inline u64 bmf_fpu_save(void) {
#if BMF_ARCH_X64
    return __builtin_ia32_stmxcsr();
#elif BMF_ARCH_ARM64
    u64 fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr) : : "memory");
    return fpcr;
#else
    return 0;
#endif
}

static inline void bmf_fpu_restore(u64 saved) {
#if BMF_ARCH_X64
    __builtin_ia32_ldmxcsr((u32)saved);
#elif BMF_ARCH_ARM64
    __asm__ volatile("msr fpcr, %0" : : "r"(saved) : "memory");
#else
    (void)saved;
#endif
}

// True when this thread's FPU control state matches bmf_fpu_setup. Exception status flags (set
// by ordinary inexact results; FPSR on arm64) are ignored. The engine asserts it in debug at
// every tick. O(1).
static inline b32 bmf_fpu_check(void) {
#if BMF_ARCH_X64
    return (__builtin_ia32_stmxcsr() & ~(u32)BMF_MXCSR_STATUS_FLAGS) == BMF_MXCSR_REQUIRED;
#elif BMF_ARCH_ARM64
    u64 fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr) : : "memory");
    return (fpcr & (u64)BMF_FPCR_CONTROL_MASK) == BMF_FPCR_REQUIRED;
#else
    return 1;   // wasm32: IEEE default mode only
#endif
}

// ================================================================ atomics
// Thin wrappers over the clang __atomic builtins. Read-modify-write operations and bmf_atomic_fence
// are sequentially consistent; loads are acquire and stores are release. Addresses must be
// naturally aligned. All O(1).
static inline i32  bmf_atomic_load_i32(const i32* p)                { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void bmf_atomic_store_i32(i32* p, i32 value)          { __atomic_store_n(p, value, __ATOMIC_RELEASE); }
// Adds and returns the previous value.
static inline i32  bmf_atomic_add_i32(i32* p, i32 value)            { return __atomic_fetch_add(p, value, __ATOMIC_SEQ_CST); }
// Stores and returns the previous value.
static inline i32  bmf_atomic_exchange_i32(i32* p, i32 value)       { return __atomic_exchange_n(p, value, __ATOMIC_SEQ_CST); }
// Stores `desired` if *p == expected. Returns 1 if it did.
static inline b32  bmf_atomic_cas_i32(i32* p, i32 expected, i32 desired) {
    return __atomic_compare_exchange_n(p, &expected, desired, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
static inline i64  bmf_atomic_load_i64(const i64* p)                { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void bmf_atomic_store_i64(i64* p, i64 value)          { __atomic_store_n(p, value, __ATOMIC_RELEASE); }
static inline i64  bmf_atomic_add_i64(i64* p, i64 value)            { return __atomic_fetch_add(p, value, __ATOMIC_SEQ_CST); }
static inline i64  bmf_atomic_exchange_i64(i64* p, i64 value)       { return __atomic_exchange_n(p, value, __ATOMIC_SEQ_CST); }
static inline b32  bmf_atomic_cas_i64(i64* p, i64 expected, i64 desired) {
    return __atomic_compare_exchange_n(p, &expected, desired, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
// Full sequentially consistent fence.
static inline void bmf_atomic_fence(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
// Spin-wait hint (x64 `pause`). Use inside busy loops.
static inline void bmf_cpu_pause(void) {
#if BMF_ARCH_X64
    __builtin_ia32_pause();
#endif
}

// ================================================================ futex and semaphore
// Blocks while *address == expected. Returns when woken, or spuriously: always re-check the
// value in a loop. O(1) when the value already differs (no syscall). Not on web Phase 1.
void bmf_platform_futex_wait(i32* address, i32 expected);
// Wakes one / all threads blocked in bmf_platform_futex_wait on `address`. O(1) syscall.
void bmf_platform_futex_wake_one(i32* address);
void bmf_platform_futex_wake_all(i32* address);

// Counting semaphore on the futex. Zero-initialize (count 0) or set `count` before use; no
// destroy. Holds no OS handle, so it can live in any memory. signal and wait make a syscall
// only when a thread must block or be woken.
typedef struct bmf_semaphore {
    i32 count;     // available units, never negative
    i32 waiters;   // threads in (or about to enter) futex_wait
} bmf_semaphore;

// Adds `count` units (>= 1) and wakes waiting threads. O(1).
void bmf_semaphore_signal(bmf_semaphore* semaphore, i32 count);
// Takes one unit, blocking while none is available. O(1) without contention.
void bmf_semaphore_wait(bmf_semaphore* semaphore);

// ================================================================ threads
typedef void (*bmf_thread_fn)(void* user);
typedef struct bmf_thread {
    void* handle;   // 0 = not started
} bmf_thread;

enum { BMF_THREAD_MAX_STARTING = 64 };   // threads that may be starting (not yet running) at once

// Starts `fn(user)` on a new thread with `stack_size` bytes of reserved stack (>= 64 KiB) and a
// debugger-visible `name` (UTF-8; Linux keeps 15 bytes). The new thread runs bmf_fpu_setup before
// `fn` (a Linux thread would inherit its creator's MXCSR). Panics if the OS refuses. Join every
// started thread. O(1) plus thread creation (~20 us).
bmf_thread bmf_platform_thread_start(bmf_thread_fn fn, void* user, i64 stack_size, const char* name);

// Waits until the thread's function returned, then releases the thread. O(1) plus waiting.
void bmf_platform_thread_join(bmf_thread* thread);

// Logical processors available to this process (all processor groups; Linux: the affinity mask). O(1).
i32 bmf_platform_cpu_count(void);

// 1 on the thread that called bmf_platform_init. Any thread. O(1).
b32 bmf_platform_is_main_thread(void);

// ================================================================ control socket (task 3-35)
// `--control socket`: the control protocol on the abstract Unix socket @<name> instead of stdin and
// stdout (Linux and Android: linux_control.c; elsewhere BMF_ERR_UNSUPPORTED with the reason in
// `error`). Listens at once; the protocol's reader accepts one connection (bmf_platform_stdin_read
// then reads it) and stdout goes to it from then on (what was written before waits and goes out
// first, and also goes where stdout normally goes). The client's end of input is the end of stdin.
// Main thread, before the start line. O(1) system calls.
bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity);
// Ends the connection after the last stdout line (the client sees the end) and wakes the reader.
// Safe when not open. Main thread. O(1).
void bmf_platform_control_socket_close(void);

// ================================================================ audio device (task 1B-22)
// One output stream for the whole process, fed by a render callback on a platform audio thread.
// The stream is always 48 kHz interleaved stereo f32 for the callback; the backend converts to
// the device (win32: WASAPI shared mode, event driven; channel mapping in bmf, other sample rates
// and sample formats through the WASAPI converter; Linux: a PipeWire stream, else the ALSA
// "default" PCM, both converting to the device themselves; Android: an AAudio stream, which
// converts too, task 3-34; macOS and iOS: an output AudioUnit (the default output, RemoteIO on
// iOS) whose own converter takes the stream to the device, task 3-44). Without a usable device (none present,
// unplugged, or `null_device`), the thread keeps calling the callback at real-time pace and
// discards the output, so the producer side behaves the same; it retries the default device every
// BMF_AUDIO_RETRY_MS and at once when the system's default device changes (win32: endpoint
// notifications; Linux: PipeWire and the ALSA default follow the default device themselves;
// Android: AAudio's error callback, e.g. headphones unplugged; macOS: a CoreAudio listener on the
// default output device; iOS: AVAudioSession's route changes), and reopens the stream when the
// device is invalidated or stalls.
enum {
    BMF_AUDIO_SAMPLE_RATE = 48000,
    BMF_AUDIO_TARGET_PERIOD_FRAMES = 480,   // 10 ms: the period asked for when the device allows a choice
    BMF_AUDIO_MAX_CALLBACK_FRAMES = 1024,   // the callback is never asked for more frames at once
    BMF_AUDIO_RETRY_MS = 200,               // default-device retry interval while no device is open
    BMF_AUDIO_STALL_MS = 200,               // an open device silent this long is reopened
};

// Fills frame_count (1..BMF_AUDIO_MAX_CALLBACK_FRAMES) interleaved stereo frames, each sample in
// [-1, 1]. Runs on the audio thread: must not block, allocate, or call main-thread-only functions.
typedef void (*bmf_audio_render_fn)(void* user, f32* out, i32 frame_count);

typedef struct bmf_audio_desc {
    bmf_audio_render_fn render;
    void* user;
    b32 null_device;   // 1: never open a device (headless runs, tests); the callback still runs in real time
} bmf_audio_desc;

typedef enum bmf_audio_mode {
    BMF_AUDIO_MODE_CLOSED = 0,       // bmf_platform_audio_open not called (or closed)
    BMF_AUDIO_MODE_NULL = 1,         // no device: rendered in real time and discarded
    BMF_AUDIO_MODE_LOW_LATENCY = 2,  // WASAPI IAudioClient3 shared stream at the device's own format
    BMF_AUDIO_MODE_SHARED = 3,       // WASAPI IAudioClient event-driven shared stream
    BMF_AUDIO_MODE_WEB = 4,          // Web Audio: an AudioWorklet fed by the main thread (task 1B-43)
    BMF_AUDIO_MODE_PIPEWIRE = 5,     // Linux: a PipeWire pw_stream (task 3-28)
    BMF_AUDIO_MODE_ALSA = 6,         // Linux: the ALSA "default" PCM, written from the audio thread (task 3-28)
    BMF_AUDIO_MODE_AAUDIO = 7,       // Android: an AAudio stream with a data callback (task 3-34)
    BMF_AUDIO_MODE_COREAUDIO = 8,    // macOS and iOS: an output AudioUnit with a render callback (task 3-44)
} bmf_audio_mode;

typedef struct bmf_audio_stats {
    bmf_audio_mode mode;
    i32 device_rate;        // the device's mix format (0 in null mode)
    i32 device_channels;
    i32 period_frames;      // device period in 48 kHz frames (null mode: BMF_AUDIO_TARGET_PERIOD_FRAMES)
    i32 buffer_frames;      // stream buffer in 48 kHz frames (0 in null mode)
    i64 frames_rendered;    // frames the callback produced since open (all modes)
    i64 wakes;              // device buffer events since open (elapsed time / wakes = the measured period)
    i64 underruns;          // device wakes that found the stream buffer already empty: an audible gap
    i64 opens;              // successful device opens (the first one plus every reopen)
    i64 open_failures;      // attempts that found no usable device
    i64 last_open_ns;       // bmf_platform_time_ns() when the current device was opened (0: none)
    i64 wake_max_ns;        // longest time between two device wakes since the last open
    i64 render_max_ns;      // longest single callback since open
} bmf_audio_stats;

// Starts the audio thread, which opens the default output device (or the null device) and calls
// desc->render from then on. Returns at once; the device opens on the audio thread. At most one
// stream at a time. Main thread only. O(1) plus thread start.
void bmf_platform_audio_open(const bmf_audio_desc* desc);
// Stops the stream and joins the audio thread; the callback is not called afterwards. Safe when
// not open. Main thread only. O(1) plus waiting for the thread (< one period).
void bmf_platform_audio_close(void);
// Counters of the current stream (all zero when closed). Each field is read atomically; fields
// may come from slightly different moments. Any thread. O(1).
bmf_audio_stats bmf_platform_audio_stats(void);
// Asks the audio thread to close and reopen the default device, exactly as when the system's
// default device changes. Any thread. O(1).
void bmf_platform_audio_reopen(void);

// ================================================================ keys (task 1A-12)
// bmf_key is public (bmf.h).
// Lowercase name of a key ("a", "1", "space", "left_shift", "kp_enter", "f12"), the spelling the
// control protocol uses (1A-31). BMF_KEY_NONE and out-of-range values give "none". O(1).
const char* bmf_key_name(bmf_key key);
// Inverse of bmf_key_name, ASCII letters in any case ("F", "Left_Shift"); BMF_KEY_NONE for an
// unknown name. O(BMF_KEY_COUNT).
bmf_key bmf_key_from_name(bmf_str name);

typedef enum bmf_mouse_button {
    BMF_MOUSE_BUTTON_LEFT = 0, BMF_MOUSE_BUTTON_RIGHT = 1, BMF_MOUSE_BUTTON_MIDDLE = 2, BMF_MOUSE_BUTTON_X1 = 3, BMF_MOUSE_BUTTON_X2 = 4,
    BMF_MOUSE_BUTTON_COUNT
} bmf_mouse_button;

// ================================================================ gamepads (task 1A-12)
enum { BMF_GAMEPAD_MAX = 4 };

typedef enum bmf_gamepad_button {   // bits of bmf_gamepad.buttons (Xbox names and positions)
    BMF_GAMEPAD_A = 1 << 0, BMF_GAMEPAD_B = 1 << 1, BMF_GAMEPAD_X = 1 << 2, BMF_GAMEPAD_Y = 1 << 3,
    BMF_GAMEPAD_LEFT_SHOULDER = 1 << 4, BMF_GAMEPAD_RIGHT_SHOULDER = 1 << 5,
    BMF_GAMEPAD_BACK = 1 << 6, BMF_GAMEPAD_START = 1 << 7,
    BMF_GAMEPAD_LEFT_STICK = 1 << 8, BMF_GAMEPAD_RIGHT_STICK = 1 << 9,
    BMF_GAMEPAD_DPAD_UP = 1 << 10, BMF_GAMEPAD_DPAD_DOWN = 1 << 11,
    BMF_GAMEPAD_DPAD_LEFT = 1 << 12, BMF_GAMEPAD_DPAD_RIGHT = 1 << 13,
} bmf_gamepad_button;

typedef struct bmf_gamepad {
    b32 connected;
    u32 buttons;                    // bmf_gamepad_button bits
    f32 left_x, left_y;             // sticks after the radial dead zone, each axis in [-1, 1], +y = up
    f32 right_x, right_y;
    f32 left_trigger, right_trigger;   // [0, 1] after the trigger threshold
} bmf_gamepad;

// State of gamepad `index` (0..BMF_GAMEPAD_MAX-1) as of the last bmf_platform_poll_events.
// Returns `connected`. Gamepads are only read while a window is open (never in headless runs,
// so agent runs cannot pick up a real controller). Main thread only. O(1).
b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out);

// ================================================================ window and events (task 1A-12)
// The window system on Linux (task 3-25, the --window flag); other platforms have one and ignore it.
typedef enum bmf_window_system {
    BMF_WINDOW_SYSTEM_DEFAULT = 0,   // Linux: Wayland when WAYLAND_DISPLAY is set (then X11 if it fails), else X11
    BMF_WINDOW_SYSTEM_X11 = 1,
    BMF_WINDOW_SYSTEM_WAYLAND = 2,
} bmf_window_system;

typedef struct bmf_window_desc {
    const char* title;   // UTF-8
    i32 width, height;   // client size in logical pixels (scaled by the monitor's DPI)
    b32 hidden;          // create without showing (tests; Wayland: no buffer, so not mapped)
    bmf_window_system system;
} bmf_window_desc;

typedef struct bmf_window_size {
    i32 width, height;   // client size in physical pixels
    f32 dpi_scale;       // physical pixels per logical pixel (1.0 at 96 DPI)
} bmf_window_size;

// Creates the one window (per-monitor DPI aware v2), registers the raw mouse and loads XInput if
// present. Returns 0 on failure. Main thread only; at most one window at a time.
b32 bmf_platform_window_open(const bmf_window_desc* desc);
// Destroys the window. Pending events stay in the queue. Main thread only.
void bmf_platform_window_close(void);
// Current client size and DPI scale; zeros without a window. O(1).
bmf_window_size bmf_platform_window_size(void);
// Borderless fullscreen on the window's monitor, or back to the previous placement. Main thread only.
void bmf_platform_window_set_fullscreen(b32 fullscreen);
b32 bmf_platform_window_is_fullscreen(void);
// The native handle for the GPU backend (HWND on win32; a bmf_linux_native_window* on Linux; the
// ANativeWindow* on Android, task 3-32a: valid until the engine thread's next poll after the
// activity's window went away, see src/platform/android/android_main.c), 0 without a window.
void* bmf_platform_window_native(void);
// The window system of the open window ("win32", "web", "x11", "wayland", "android"), "none" without one.
// Static text. O(1).
const char* bmf_platform_window_system(void);
// Why the last bmf_platform_window_open failed (static text, e.g. "no X display: DISPLAY is not
// set"); "" after a successful open. O(1).
const char* bmf_platform_window_failure(void);

// Linux (tasks 3-24, 3-25): what bmf_platform_window_native points at, valid while the window is
// open. The Vulkan backend makes its surface from it (VK_KHR_xlib_surface or
// VK_KHR_wayland_surface, task 3-27).
typedef enum bmf_linux_window_kind {
    BMF_LINUX_WINDOW_KIND_NONE = 0,
    BMF_LINUX_WINDOW_KIND_X11 = 1,       // display = Display*, x11_window = the Window (XID)
    BMF_LINUX_WINDOW_KIND_WAYLAND = 2,   // display = wl_display*, wayland_surface = wl_surface*
} bmf_linux_window_kind;
typedef struct bmf_linux_native_window {
    bmf_linux_window_kind kind;
    void* display;
    u64 x11_window;
    void* wayland_surface;
} bmf_linux_native_window;

// Linux (task 3-27): the GPU backend tells the window that it presents into the surface itself
// (1: the Vulkan swapchain exists) or no longer does (0: shut down). While it does, Wayland
// attaches no black placeholder buffer of its own and only commits configures; X11 needs nothing.
// Main thread only. O(1).
void bmf_linux_window_gpu_presents(b32 presents);

// Android (task 3-32a): the APK's assets/game.pak through AAssetManager (AASSET_MODE_BUFFER of the
// stored entry: a read-only view of the APK file, not a copy), opened when the engine starts and
// kept for the run; data 0 when the APK has no pak, and always in the adb shell runner (which maps
// <exe folder>/game.pak like Linux). bmf_core_run_begin opens the assets from it. Main thread. O(1).
#if BMF_OS_ANDROID
bmf_file_map bmf_android_pak(void);
#endif

// Android (task 3-32b): the GPU backend tells the window that it presents into it (1: before its
// swapchain connects to the ANativeWindow) or no longer does (0). While none does, the window shows
// one black frame drawn through ANativeWindow_lock (Android routes touches only to a window that
// showed a buffer); a CPU-connected window cannot take a swapchain, so the Vulkan backend calls
// this when it makes its surface (task 3-33) and keeps it until shutdown. `window_lost` (with 1;
// 0 with 0) is called on the engine thread when the activity's window is destroyed, before the
// UI thread's onNativeWindowDestroyed returns: the GPU releases its swapchain and surface there.
// Main thread only. O(1).
#if BMF_OS_ANDROID
void bmf_android_window_gpu_presents(b32 presents, void (*window_lost)(void));
#endif

// macOS and iOS (task 3-42, src/platform/apple/apple_core.c). bmf_platform_exe_dir is the data
// folder there (A-20): inside a macOS bundle ~/Library/Application Support/<X>/ for <X>.app, on
// iOS the app's Documents/, else the exe folder; game.pak's folder is bmf_apple_resource_dir
// (<X>.app/Contents/Resources/ in a macOS bundle, else the exe folder), with the same return rule.
// bmf_apple_exe_path: the exe's own path (dyld's executable_path). The stack guards (bytes of
// PROT_NONE): the kernel's below the main stack (hard minus soft RLIMIT_STACK; 0 when unknown),
// bmf's below every thread it starts, and the frame limit every Apple build enforces
// (-Wframe-larger-than). bmf_apple_futex_native(0) switches the futex to its condition-variable
// fallback (tests; only while no thread waits) and returns the previous mode. Any thread. O(path).
#if BMF_OS_MACOS || BMF_OS_IOS
i32 bmf_apple_resource_dir(char* out, i32 capacity);
const char* bmf_apple_exe_path(void);
u64 bmf_apple_main_stack_guard(void);
u64 bmf_apple_thread_stack_guard(void);
u64 bmf_apple_frame_limit(void);
b32 bmf_apple_futex_native(b32 native);
#endif

// macOS (task 3-42, macos_window.c): what bmf_platform_window_native points at while the window
// is open. The Metal backend (3-43) presents into `metal_layer` (a CAMetalLayer*; it sets the
// device, pixel format and drawable size) and reads the backing scale from the window's size.
typedef struct bmf_apple_native_window {
    void* ns_window;     // NSWindow*
    void* view;          // our BmfView (NSView subclass), layer-backed by metal_layer
    void* metal_layer;   // CAMetalLayer*
} bmf_apple_native_window;

typedef enum bmf_event_type {
    BMF_EVENT_NONE = 0,
    BMF_EVENT_KEY_DOWN,              // key; repeat = 1 for auto-repeat
    BMF_EVENT_KEY_UP,                // key
    BMF_EVENT_TEXT,                  // codepoint (no control characters)
    BMF_EVENT_MOUSE_MOVE,            // position: client pixels
    BMF_EVENT_MOUSE_DELTA,           // delta: raw mouse counts since the previous poll (summed)
    BMF_EVENT_MOUSE_BUTTON_DOWN,     // button
    BMF_EVENT_MOUSE_BUTTON_UP,       // button
    BMF_EVENT_MOUSE_WHEEL,           // delta: notches (+y = away from the user, +x = right)
    BMF_EVENT_POINTER_DOWN,          // pointer: touch or pen contact starts
    BMF_EVENT_POINTER_MOVE,          // pointer
    BMF_EVENT_POINTER_UP,            // pointer: contact ends (or is canceled)
    BMF_EVENT_GAMEPAD_CONNECTED,     // gamepad
    BMF_EVENT_GAMEPAD_DISCONNECTED,  // gamepad
    BMF_EVENT_FOCUS_GAINED,
    BMF_EVENT_FOCUS_LOST,            // preceded by KEY_UP / MOUSE_BUTTON_UP / POINTER_UP for everything held
    BMF_EVENT_RESIZED,               // size: new client size or DPI scale
    BMF_EVENT_SUSPENDED,             // minimized: stop rendering
    BMF_EVENT_RESUMED,               // restored from minimized
    BMF_EVENT_CLOSE_REQUESTED,       // the user closed the window; the engine decides what happens
    BMF_EVENT_MOUSE_LEAVE,           // the mouse left the view (task B-07); the next MOUSE_MOVE is it coming back
    BMF_EVENT_MOUSE_CAPTURED,        // the window holds the mouse capture now (task B-21a, bmf_platform_mouse_capture)
    BMF_EVENT_MOUSE_RELEASED,        // the capture ended: released on request, refused, or ended by the system
                                     // (Escape in a browser, another grab); FOCUS_LOST ends it too, without this event
    BMF_EVENT_TYPE_COUNT
} bmf_event_type;

typedef enum bmf_pointer_kind { BMF_POINTER_TOUCH = 0, BMF_POINTER_PEN = 1 } bmf_pointer_kind;
enum { BMF_POINTER_MAX = 10 };   // simultaneous touch/pen contacts; more are ignored

typedef struct bmf_event {
    bmf_event_type type;
    union {
        struct { bmf_key key; b32 repeat; } key;
        struct { u32 codepoint; } text;
        struct { f32 x, y; } position;
        struct { f32 x, y; } delta;
        struct { bmf_mouse_button button; } mouse;
        struct { i32 slot; bmf_pointer_kind kind; f32 x, y, pressure; } pointer;   // slot 0..9, x/y client pixels, pressure 0..1
        struct { i32 index; } gamepad;
        bmf_window_size size;
    };
} bmf_event;

enum { BMF_EVENT_QUEUE_CAPACITY = 1024 };

// Mouse capture (task B-21a; bmf.h bmf_mouse_capture, which the engine forwards here only when the
// request changes and the window has the focus). capture = 1: hide the cursor over the window and
// hold it there (Windows: ClipCursor to the client area's middle; X11: a grab confined to the
// window; Wayland: zwp_locked_pointer_v1; the web: Pointer Lock, requested at once and again at
// the next pointer or key event, since browsers need a user gesture; macOS: the cursor dissociated
// from the mouse), keep reporting MOUSE_DELTA, and push MOUSE_CAPTURED once it holds it, or
// MOUSE_RELEASED when it cannot. capture = 0: let it go and push MOUSE_RELEASED. The platform ends a
// capture itself at focus loss (FOCUS_LOST, no MOUSE_RELEASED) and when the system takes it (pushes
// MOUSE_RELEASED). Platforms without a mouse cursor (Android, iOS) push MOUSE_RELEASED for a
// request. No window: nothing. Main thread only. O(1).
void bmf_platform_mouse_capture(b32 capture);
// Shows or hides the cursor while it is over the window (bmf.h bmf_mouse_show_cursor; a capture
// hides it whatever this says). Kept across captures; nothing without a window or a cursor.
// Main thread only. O(1).
void bmf_platform_mouse_show_cursor(b32 show);

// Reads OS messages and gamepads and appends the resulting events to the queue. Raw mouse motion
// is summed into at most one MOUSE_DELTA per poll. Main thread only. O(pending messages).
void bmf_platform_poll_events(void);
// Takes the oldest queued event. Returns 0 when the queue is empty. O(1).
b32 bmf_platform_event_pop(bmf_event* out);
// Events dropped because the queue was full (the newest are dropped), since the process started.
i32 bmf_platform_events_dropped(void);

#endif
