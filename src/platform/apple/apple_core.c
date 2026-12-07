// apple_core.c: the platform contract (platform.h) on macOS (arm64, x86_64) and iOS (arm64). Task
// 3-40 made the runtime link as a Mach-O executable with a skeleton; task 3-42 completes the core:
// files, folders, saves, the exe folder (A-20's app data folder inside a bundle), threads with a
// guard region and the FPU mode set at every start, the futex (os_sync_wait_on_address, else a
// pthread condition-variable table), the semaphore, the CPU count and crash signals with the
// replay dump. The window, events and gamepads are in macos_window.c (included after this file on
// macOS; iOS's in ios_main.c, task 3-45), the audio device in apple_audio.c (task 3-44).
//
// D-03 (A-16): Apple platforms have no stable system-call ABI, so libSystem is the system-call
// interface and only its system-call wrappers are used (no stdio, malloc or string functions),
// plus pthread_create/pthread_join with the attribute calls, the pthread mutex and condition
// variable of the futex fallback and pthread_setname_np (threads must be pthreads on Darwin, as
// on Linux under A-16). They are declared here by hand from the documented ABI (no SDK headers,
// R1) and linked through .tbd stubs that build.c generates from apple_imports.txt (A-17). Every
// libSystem function this file calls is listed there; a call missing from the list fails the link.
// Variadic functions (open) are declared variadic: arm64 Darwin passes variadic arguments on the
// stack, so a non-variadic prototype would hand open() its mode in the wrong place.
//
// Entry: LC_MAIN; dyld calls bmf_apple_main(argc, argv, envp, apple) on the main thread after
// libSystem's initializers. The `apple` strings carry "executable_path=<path>" (the exe folder and
// bundle without another import); envp gives HOME (the app data folder, A-20).
//
// Stack overflow (3-40's open item, docs/decisions.md 2026-12-06 "Apple stack frames"): upstream
// clang emits no stack probes for Darwin (no ___chkstk_darwin; -fstack-clash-protection is
// ignored), so a frame larger than the guard below a stack could step over it. Every Apple build
// therefore compiles with -Wframe-larger-than=APPLE_FRAME_LIMIT as an error (build.c; LTO links
// with -fatal_warnings so release frames are checked too), and every thread bmf starts gets its
// own stack (mmap) with APPLE_THREAD_GUARD bytes of PROT_NONE below it: the largest allowed frame
// plus one 16 KiB page (the red zone, the outgoing arguments and a frame's first touch at any
// offset all land in it). The main thread's stack is the kernel's: xnu reserves the hard
// RLIMIT_STACK (64 MiB by default) and leaves everything past the soft limit (8 MiB) PROT_NONE, so
// its guard is hard - soft (56 MiB by default; apple_core.main_guard, read at startup with
// getrlimit and checked by the Mac unit test platform.apple_stack_guards). A user who raises the
// soft limit to the hard one leaves the main thread one page of guard: frames up to
// APPLE_FRAME_LIMIT are then no longer guaranteed to fault there.
//
// FPU (D-37 rule 10): bmf_platform_init sets MXCSR on x86_64 and FPCR on arm64 (bmf_fpu_setup), and
// so does every thread bmf starts (apple_thread_main) before any other code: a Darwin thread
// inherits its creator's mode. apple_build checks the disassembly of both.

#if !BMF_ARCH_X64 && !BMF_ARCH_ARM64
#error "apple_core.c: x86_64 and arm64 only (the signal context is per architecture)"
#endif

// ---------------------------------------------------------------- libSystem (apple_imports.txt)
// Declarations as in the macOS and iOS ABIs (LP64: long and size_t are 64-bit; mode_t is u16,
// off_t and time_t i64, pid_t i32).
extern __attribute__((noreturn)) void _exit(i32 code);
extern i64 write(i32 fd, const void* data, u64 size);
extern i64 read(i32 fd, void* data, u64 size);
extern i32 open(const char* path, i32 flags, ...);   // variadic in the ABI: the mode travels as a variadic int
extern i32 close(i32 fd);
extern i32 rename(const char* from, const char* to);
extern i32 unlink(const char* path);
extern i32 mkdir(const char* path, u16 mode);
extern i32 getpid(void);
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

// struct stat with 64-bit inodes (the only layout on arm64; x86_64's `$INODE64` symbols), 144 bytes.
typedef struct apple_timespec { i64 seconds; i64 nanoseconds; } apple_timespec;
typedef struct apple_stat {
    i32 dev;
    u16 mode, nlink;
    u64 inode;
    u32 uid, gid;
    i32 rdev, padding;
    apple_timespec accessed, modified, changed, born;
    i64 size, blocks;
    i32 block_size;
    u32 flags, generation;
    i32 spare;
    i64 more_spare[2];
} apple_stat;
_Static_assert(sizeof(apple_stat) == 144, "struct stat (64-bit inode) is 144 bytes");
_Static_assert(__builtin_offsetof(apple_stat, modified) == 48 && __builtin_offsetof(apple_stat, size) == 96, "st_mtimespec at 48, st_size at 96");
#if BMF_ARCH_X64
extern i32 apple_fstat(i32 fd, apple_stat* out) __asm__("_fstat$INODE64");
extern i32 apple_stat_path(const char* path, apple_stat* out) __asm__("_stat$INODE64");
#else
extern i32 apple_fstat(i32 fd, apple_stat* out) __asm__("_fstat");
extern i32 apple_stat_path(const char* path, apple_stat* out) __asm__("_stat");
#endif

// getattrlistbulk(2): the public folder listing (macOS 10.10, iOS 8).
typedef struct apple_attrlist { u16 bitmap_count, reserved; u32 common, volume, directory, file, fork; } apple_attrlist;
extern i32 getattrlistbulk(i32 dirfd, apple_attrlist* list, void* buffer, u64 size, u64 options);

typedef struct apple_rlimit { u64 current, maximum; } apple_rlimit;
extern i32 getrlimit(i32 resource, apple_rlimit* out);

// Signals: struct sigaction (the user-level one libSystem's wrapper takes) and stack_t.
typedef struct apple_sigaction { void* handler; u32 mask; i32 flags; } apple_sigaction;
typedef struct apple_stack { void* base; u64 size; i32 flags; i32 padding; } apple_stack;
_Static_assert(sizeof(apple_sigaction) == 16 && sizeof(apple_stack) == 24, "sigaction 16 bytes, stack_t 24");
extern i32 sigaction(i32 signal, const apple_sigaction* action, apple_sigaction* previous);
extern i32 sigaltstack(const apple_stack* stack, apple_stack* previous);

// pthreads: opaque blocks at least as large as the ABI's (pthread_attr_t 64 bytes, pthread_mutex_t
// 64, pthread_cond_t 48 on 64-bit Darwin: a long signature plus the opaque bytes).
typedef struct apple_pthread_attr { u64 words[8]; } apple_pthread_attr;
typedef struct apple_pthread_mutex { u64 words[8]; } apple_pthread_mutex;
typedef struct apple_pthread_cond { u64 words[6]; } apple_pthread_cond;
extern i32 pthread_create(u64* thread, const apple_pthread_attr* attr, void* (*start)(void*), void* arg);
extern i32 pthread_join(u64 thread, void** result);
extern i32 pthread_attr_init(apple_pthread_attr* attr);
extern i32 pthread_attr_setstack(apple_pthread_attr* attr, void* lowest, u64 size);
extern i32 pthread_attr_destroy(apple_pthread_attr* attr);
extern i32 pthread_setname_np(const char* name);   // names the calling thread
extern u64 pthread_self(void);                     // pthread_t (a pointer); async-signal-safe (a thread register read)
extern i32 pthread_mutex_init(apple_pthread_mutex* mutex, const void* attr);
extern i32 pthread_mutex_lock(apple_pthread_mutex* mutex);
extern i32 pthread_mutex_unlock(apple_pthread_mutex* mutex);
extern i32 pthread_cond_init(apple_pthread_cond* cond, const void* attr);
extern i32 pthread_cond_wait(apple_pthread_cond* cond, apple_pthread_mutex* mutex);
extern i32 pthread_cond_broadcast(apple_pthread_cond* cond);
extern i32 pthread_cond_timedwait_relative_np(apple_pthread_cond* cond, apple_pthread_mutex* mutex, const apple_timespec* relative);   // task 3-44

// os_sync_wait_on_address (macOS 14.4, iOS 17.4): weak, 0 at run time on older systems (then the
// condition-variable table below).
extern i32 os_sync_wait_on_address(void* address, u64 value, u64 size, u32 flags) __attribute__((weak_import));
extern i32 os_sync_wake_by_address_any(void* address, u64 size, u32 flags) __attribute__((weak_import));
extern i32 os_sync_wake_by_address_all(void* address, u64 size, u32 flags) __attribute__((weak_import));
// The timed wait (task 3-44, the audio thread): clockid OS_CLOCK_MACH_ABSOLUTE_TIME (32), a relative timeout in ns.
extern i32 os_sync_wait_on_address_with_timeout(void* address, u64 value, u64 size, u32 flags, u32 clockid, u64 timeout_ns) __attribute__((weak_import));

enum {
    APPLE_PROT_NONE = 0, APPLE_PROT_READ = 1, APPLE_PROT_WRITE = 2,
    APPLE_MAP_PRIVATE = 0x0002, APPLE_MAP_FIXED = 0x0010, APPLE_MAP_ANON = 0x1000,
    APPLE_O_RDONLY = 0, APPLE_O_WRONLY = 1, APPLE_O_CREAT = 0x0200, APPLE_O_TRUNC = 0x0400,
    APPLE_O_DIRECTORY = 0x00100000, APPLE_O_CLOEXEC = 0x01000000,
    APPLE_ENOENT = 2, APPLE_EINTR = 4, APPLE_EEXIST = 17, APPLE_ENOTDIR = 20, APPLE_ENAMETOOLONG = 63,
    APPLE_S_IFMT = 0170000, APPLE_S_IFDIR = 0040000,
    APPLE_RLIMIT_STACK = 3,
    APPLE_SIGILL = 4, APPLE_SIGTRAP = 5, APPLE_SIGABRT = 6, APPLE_SIGFPE = 8, APPLE_SIGBUS = 10, APPLE_SIGSEGV = 11,
    APPLE_SA_ONSTACK = 0x0001, APPLE_SA_NODEFER = 0x0010, APPLE_SA_SIGINFO = 0x0040, APPLE_SS_DISABLE = 0x0004,
    APPLE_FPE_INTDIV = 7, APPLE_FPE_INTOVF = 8,
    APPLE_STDIO_BUFFER = 64 * 1024,
    APPLE_ARG_MAX = 1024,
    APPLE_PAGE = 16 * 1024,                                    // arm64's page (a multiple of x86_64's 4 KiB)
    APPLE_FRAME_LIMIT = 32 * 1024,                             // build.c: -Wframe-larger-than (docs/decisions.md "Apple stack frames")
    APPLE_THREAD_GUARD = APPLE_FRAME_LIMIT + APPLE_PAGE,       // PROT_NONE below every stack bmf starts
    APPLE_ALT_STACK = 64 * 1024,                               // the alternate signal stack of every thread (MINSIGSTKSZ is 32 KiB)
    APPLE_THREAD_RECORDS = 128,                                // threads alive at once (64 may be starting, BMF_THREAD_MAX_STARTING)
    APPLE_FUTEX_BUCKETS = 64,
    APPLE_OS_CLOCK_MACH_ABSOLUTE_TIME = 32,                    // os_clockid_t (os/clock.h)
};
#define APPLE_MAP_FAILED ((void*)-1)
#define APPLE_RLIM_INFINITY 0x7FFFFFFFFFFFFFFFull

static struct {
    b32 initialized;
    i32 arg_count;
    const char* const* arg_values;   // dyld's argv: valid for the whole process
    const char* const* environment;
    char exe_path[BMF_PLATFORM_PATH_MAX];   // from the apple strings' executable_path (else argv[0])
    char data_dir[BMF_PLATFORM_PATH_MAX];   // bmf_platform_exe_dir: the exe folder, or A-20's app data folder in a bundle
    char resource_dir[BMF_PLATFORM_PATH_MAX];   // bmf_apple_resource_dir: game.pak's folder
    apple_timebase timebase;         // mach_absolute_time ticks to ns: * numer / denom
    char stdio_buffer[2][APPLE_STDIO_BUFFER];
    i32 stdio_len[2];
    u64 main_guard;                  // bytes of PROT_NONE the kernel keeps below the main stack (hard - soft RLIMIT_STACK)
    b32 futex_native;                // os_sync_wait_on_address present (and not switched off by a test)
    i32 temp_counter;                // atomic: the per-process part of temp file names
} apple_core;

// The futex fallback, crash reports (below).
static void apple_futex_init(void);
static void apple_crash_install(void);
static void apple_crash_thread_begin(void* stack);
static void apple_crash_thread_end(void* stack);
// `--control socket` (apple_control.c, task 3-45a; included after this file).
static b32 apple_control_active(void);
static b32 apple_control_stdout(const char* data, i64 length);
static i32 apple_control_read(void* buffer, i32 capacity);

// ---------------------------------------------------------------- entry
// LC_MAIN's entry (build.c links with -e _bmf_apple_main). dyld has run libSystem's initializers;
// the exe's own flow (apple_main.c, or a test runner's) is bmf_apple_entry, which never returns.
__attribute__((noreturn, visibility("hidden"))) void bmf_apple_entry(void);
__attribute__((visibility("hidden"))) i32 bmf_apple_main(i32 argc, const char* const* argv, const char* const* envp, const char* const* apple);
i32 bmf_apple_main(i32 argc, const char* const* argv, const char* const* envp, const char* const* apple) {
    apple_core.arg_count = argc;
    apple_core.arg_values = argv;
    apple_core.environment = envp;
    static const char key[] = "executable_path=";
    const char* path = argc > 0 ? argv[0] : "";
    for (const char* const* a = apple; a && *a; a++)
        if (bmf_str_starts_with(bmf_str_from_cstr(*a), bmf_str_from_cstr(key))) { path = *a + sizeof key - 1; break; }
    i32 n = bmf_cstr_len(path);
    if (n >= (i32)sizeof apple_core.exe_path) n = 0;
    bmf_memcpy(apple_core.exe_path, path, n);
    apple_core.exe_path[n] = 0;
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
// inaccessible zero pages and returns the old ones to the system (macOS's MADV_DONTNEED does not zero).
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

// ---------------------------------------------------------------- folders (A-20)
// The environment variable `name`, or 0.
static const char* apple_getenv(const char* name) {
    i32 n = bmf_cstr_len(name);
    for (const char* const* e = apple_core.environment; e && *e; e++)
        if (bmf_memcmp(*e, name, n) == 0 && (*e)[n] == '=') return *e + n + 1;
    return 0;
}

// The exe folder, the resource folder and the data folder from the exe path:
//   macOS bundle <X>.app/Contents/MacOS/<exe>: resources <X>.app/Contents/Resources/, data
//     $HOME/Library/Application Support/<X>/ (created; A-20: a signed bundle is read-only);
//   iOS: resources = the bundle (the exe's folder), data $HOME/Documents/ (the app's sandbox);
//   anything else (a thin slice, the test runner): the exe folder for both, as on Linux.
// A relative exe path (dyld normally gives an absolute one) keeps folders relative to the
// current folder, which bmf never changes; a bare name is "./".
static void apple_folders_init(void) {
    char exe_dir[BMF_PLATFORM_PATH_MAX];
    i32 n = bmf_cstr_len(apple_core.exe_path);
    while (n > 0 && apple_core.exe_path[n - 1] != '/') n--;
    if (n == 0) { exe_dir[0] = '.'; exe_dir[1] = '/'; n = 2; }
    else bmf_memcpy(exe_dir, apple_core.exe_path, n);
    exe_dir[n] = 0;
    bmf_fmt_buf(apple_core.resource_dir, (i32)sizeof apple_core.resource_dir, "%s", exe_dir);
    bmf_fmt_buf(apple_core.data_dir, (i32)sizeof apple_core.data_dir, "%s", exe_dir);
    const char* home = apple_getenv("HOME");
#if BMF_OS_IOS
    if (home && home[0]) bmf_fmt_buf(apple_core.data_dir, (i32)sizeof apple_core.data_dir, "%s/Documents/", home);
#else
    static const char macos[] = "/Contents/MacOS/";
    i32 tail = (i32)sizeof macos - 1;
    if (n > tail && bmf_memcmp(exe_dir + n - tail, macos, tail) == 0) {
        i32 bundle_end = n - tail;   // exe_dir[0..bundle_end) = ".../<X>.app"
        if (bundle_end > 4 && bmf_memcmp(exe_dir + bundle_end - 4, ".app", 4) == 0) {
            i32 name_start = bundle_end - 4;
            while (name_start > 0 && exe_dir[name_start - 1] != '/') name_start--;
            bmf_fmt_buf(apple_core.resource_dir, (i32)sizeof apple_core.resource_dir, "%S/Contents/Resources/", bmf_str_make(exe_dir, bundle_end));
            if (home && home[0]) {
                char folder[BMF_PLATFORM_PATH_MAX];
                bmf_fmt_buf(folder, (i32)sizeof folder, "%s/Library/Application Support/%S", home, bmf_str_make(exe_dir + name_start, bundle_end - 4 - name_start));
                bmf_platform_dir_create(folder);   // Library/Application Support exists in every user's home
                bmf_fmt_buf(apple_core.data_dir, (i32)sizeof apple_core.data_dir, "%s/", folder);
            }
        }
    }
#endif
}

// ---------------------------------------------------------------- process
void bmf_platform_init(void) {
    BMF_ASSERT(!apple_core.initialized && apple_core.arg_values && "bmf_platform_init: once, after bmf_apple_main");
    bmf_fpu_setup();   // D-37 rule 10
    apple_core.initialized = 1;
    mach_timebase_info(&apple_core.timebase);
    if (apple_core.timebase.denom == 0) { apple_core.timebase.numer = 1; apple_core.timebase.denom = 1; }
    if (apple_core.arg_count < 1 || apple_core.arg_count > APPLE_ARG_MAX) bmf_panic("apple: argument count out of range (1..1024)");
    apple_folders_init();
    apple_rlimit stack = { 0, 0 };
    if (getrlimit(APPLE_RLIMIT_STACK, &stack) == 0 && stack.maximum != APPLE_RLIM_INFINITY && stack.maximum > stack.current)
        apple_core.main_guard = stack.maximum - stack.current;
    apple_core.futex_native = os_sync_wait_on_address != 0 && os_sync_wake_by_address_any != 0 && os_sync_wake_by_address_all != 0 && os_sync_wait_on_address_with_timeout != 0;
    apple_futex_init();
    apple_objc_init();   // the selector and class tables (apple_objc.h): the CPU count and the window use them
    apple_crash_install();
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

// The exe folder, or in a bundle A-20's app data folder (saves and crash dumps go there: the
// bundle is read-only once signed). game.pak's folder is bmf_apple_resource_dir.
i32 bmf_platform_exe_dir(char* out, i32 capacity) {
    i32 n = bmf_cstr_len(apple_core.data_dir);
    if (n == 0 || n + 1 > capacity) return 0;
    bmf_memcpy(out, apple_core.data_dir, n + 1);
    return n;
}

i32 bmf_apple_resource_dir(char* out, i32 capacity) {
    i32 n = bmf_cstr_len(apple_core.resource_dir);
    if (n == 0 || n + 1 > capacity) return 0;
    bmf_memcpy(out, apple_core.resource_dir, n + 1);
    return n;
}

// The exe's own path (the test runner starts itself as a child: tools/test/test_main.c).
const char* bmf_apple_exe_path(void) { return apple_core.exe_path; }

// ---------------------------------------------------------------- stdio
#if BMF_OS_IOS
// iOS (task 3-45): every output line also goes to the device log through NSLog (Console.app, `log
// stream` on the Mac), as Android's go to logcat: an app started from the home screen has no
// stdout. Lines over 1023 bytes are cut. Main thread (bmf_platform_write's rule), never at crash
// time (NSLog is not async-signal-safe: crash lines go to stderr only).
extern void NSLog(apple_id format, ...);
static void apple_ios_log(const char* data, i64 len) {
    if (!apple_objc.initialized || len <= 0) return;
    static apple_id format;   // "%s", made once and kept
    void* pool = apple_objc_pool_push();
    if (!format) format = apple_msg_id(apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), "%s"), apple_objc_sel(APPLE_SEL_retain));
    char line[1024];
    for (i64 start = 0; start < len && format;) {
        i64 end = start;
        while (end < len && data[end] != '\n') end++;
        i64 n = end - start < (i64)sizeof line - 1 ? end - start : (i64)sizeof line - 1;
        if (n > 0) {
            bmf_memcpy(line, data + start, n);
            line[n] = 0;
            NSLog(format, line);
        }
        start = end + 1;
    }
    apple_objc_pool_pop(pool);
}
#endif

// Writes all bytes to file descriptor `fd`, retrying partial writes and EINTR. Async-signal-safe.
static b32 apple_write_all(i32 fd, const void* data, i64 len) {
    const u8* bytes = (const u8*)data;
    while (len > 0) {
        i64 chunk = len < (1 << 30) ? len : (1 << 30);
        i64 written = write(fd, bytes, (u64)chunk);
        if (written < 0 && *__error() == APPLE_EINTR) continue;
        if (written <= 0) return 0;   // a closed pipe or a full disk: output is lost, as on win32
        bytes += written;
        len -= written;
    }
    return 1;
}

// Complete output lines of a stream: with `--control socket` stdout goes to the connection once a
// client is connected (until then also here); else the descriptor, and on iOS the device log.
static void apple_stdio_out(bmf_stream stream, const char* data, i64 len) {
    if (stream == BMF_STREAM_STDOUT && apple_control_active() && apple_control_stdout(data, len)) return;
    apple_write_all(stream == BMF_STREAM_STDOUT ? 1 : 2, data, len);
#if BMF_OS_IOS
    apple_ios_log(data, len);
#endif
}

void bmf_platform_flush(bmf_stream stream) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    if (apple_core.stdio_len[stream] > 0) apple_stdio_out(stream, apple_core.stdio_buffer[stream], apple_core.stdio_len[stream]);
    apple_core.stdio_len[stream] = 0;
}

i32 bmf_platform_stdin_read(void* buffer, i32 capacity) {
    BMF_ASSERT(buffer && capacity > 0);
    if (apple_control_active()) return apple_control_read(buffer, capacity);   // `--control socket` (task 3-45a)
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
    char* buffer = apple_core.stdio_buffer[stream];
    if (len > APPLE_STDIO_BUFFER - apple_core.stdio_len[stream]) {
        bmf_platform_flush(stream);
        if (len >= APPLE_STDIO_BUFFER) {
            apple_stdio_out(stream, data, len);
            return;
        }
    }
    bmf_memcpy(buffer + apple_core.stdio_len[stream], data, len);
    apple_core.stdio_len[stream] += len;
    i32 last_newline = -1;
    for (i32 i = len - 1; i >= 0; i--) if (data[i] == '\n') { last_newline = apple_core.stdio_len[stream] - len + i; break; }
    if (last_newline < 0) return;
    apple_stdio_out(stream, buffer, last_newline + 1);
    i32 rest = apple_core.stdio_len[stream] - (last_newline + 1);
    bmf_memmove(buffer, buffer + last_newline + 1, rest);
    apple_core.stdio_len[stream] = rest;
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

// Any thread (the crash report's wait uses it too); the contract's main-thread rule is win32's.
static void apple_sleep_any(i64 ns) {
    if (ns <= 0) return;
    u64 numer = apple_core.timebase.numer, denom = apple_core.timebase.denom;
    u64 ticks = ((u64)ns / numer) * denom + ((u64)ns % numer) * denom / numer;
    mach_wait_until(mach_absolute_time() + ticks);
}

void bmf_platform_sleep_ns(i64 ns) {
    BMF_ASSERT(apple_core.initialized && bmf_platform_is_main_thread());
    apple_sleep_any(ns);
}

// ---------------------------------------------------------------- files
// Paths are UTF-8 bytes as the kernel takes them ('\' is an ordinary character: use '/').

// A path as the kernel needs it: NUL-terminated, shorter than `capacity`. 0 when too long. On iOS
// (task 3-45a) a relative path is under the data folder (Documents/): an app's working folder is
// "/", so the files of a control session (`shot`, `record`, `audio export`) land where `xcrun
// devicectl device copy from --domain-type appDataContainer` reaches them (Android's rule, 3-35).
static b32 apple_path(const char* path, char* out, i32 capacity) {
    i32 n = bmf_cstr_len(path);
#if BMF_OS_IOS
    if (path[0] != '/' && apple_core.data_dir[0] == '/') {
        i32 folder = bmf_cstr_len(apple_core.data_dir);
        if (folder + n + 1 > capacity) return 0;
        bmf_memcpy(out, apple_core.data_dir, folder);
        bmf_memcpy(out + folder, path, n + 1);
        return 1;
    }
#endif
    if (n + 1 > capacity) return 0;
    bmf_memcpy(out, path, n + 1);
    return 1;
}

static bmf_err apple_file_error(void) {
    i32 code = *__error();
    if (code == APPLE_ENOENT || code == APPLE_ENOTDIR) return BMF_ERR_NOT_FOUND;
    if (code == APPLE_ENAMETOOLONG) return BMF_ERR_RANGE;
    return BMF_ERR_IO;
}

static i32 apple_open(const char* path, i32 flags, i32 mode) {
    for (;;) {
        i32 fd = open(path, flags | APPLE_O_CLOEXEC, mode);
        if (fd >= 0 || *__error() != APPLE_EINTR) return fd;
    }
}

bmf_err bmf_platform_file_read(const char* path, bmf_arena* arena, bmf_str* out) {
    out->ptr = 0;
    out->len = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i32 fd = apple_open(name, APPLE_O_RDONLY, 0);
    if (fd < 0) return apple_file_error();
    apple_stat st;
    if (apple_fstat(fd, &st) != 0) { close(fd); return BMF_ERR_IO; }
    i64 size = st.size;
    if (size >= 0x7FFFFFFF) { close(fd); return BMF_ERR_RANGE; }
    i64 mark = bmf_arena_mark(arena);
    u8* data = (u8*)bmf_arena_push_aligned(arena, size + 1, 16);
    i64 done = 0;
    while (done < size) {
        i64 got = read(fd, data + done, (u64)(size - done));
        if (got < 0 && *__error() == APPLE_EINTR) continue;
        if (got <= 0) break;
        done += got;
    }
    close(fd);
    if (done != size) { bmf_arena_pop_to(arena, mark); return BMF_ERR_IO; }   // shrank or failed meanwhile (or a folder: EISDIR)
    data[size] = 0;
    out->ptr = data;
    out->len = (i32)size;
    return BMF_OK;
}

// MAP_PRIVATE of the file: the view keeps the file's vnode alive, so an atomic replace (a rename
// over the path) leaves it unchanged; bmf never writes files in place.
bmf_err bmf_platform_file_map(const char* path, bmf_file_map* out) {
    out->data = 0;
    out->size = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i32 fd = apple_open(name, APPLE_O_RDONLY, 0);
    if (fd < 0) return apple_file_error();
    apple_stat st;
    if (apple_fstat(fd, &st) != 0 || (st.mode & APPLE_S_IFMT) == APPLE_S_IFDIR) { close(fd); return BMF_ERR_IO; }
    i64 size = st.size;
    if (size == 0) { close(fd); return BMF_OK; }   // an empty file maps to nothing (as win32)
    void* view = mmap(0, (u64)size, APPLE_PROT_READ, APPLE_MAP_PRIVATE, fd, 0);
    close(fd);   // the mapping keeps the file referenced
    if (view == APPLE_MAP_FAILED) return BMF_ERR_IO;
    out->data = (const u8*)view;
    out->size = size;
    return BMF_OK;
}

void bmf_platform_file_unmap(bmf_file_map* map) {
    if (map->data) munmap((void*)map->data, (u64)map->size);
    map->data = 0;
    map->size = 0;
}

bmf_err bmf_platform_file_write_atomic(const char* path, const void* data, i64 size) {
    const void* parts[1] = { data };
    i64 sizes[1] = { size };
    return bmf_platform_file_write_atomic_parts(path, parts, sizes, 1);
}

// The data goes to "<path>.<pid>-<n>.tmp" in the same folder (n: a per-process counter, unique
// across threads without a thread-id call), which rename then moves over `path` in one step.
// Only system calls and stack memory: crash dumps call it from the signal handler.
bmf_err bmf_platform_file_write_atomic_parts(const char* path, const void* const* parts, const i64* sizes, i32 count) {
    char target[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, target, BMF_PLATFORM_PATH_MAX - 40)) return BMF_ERR_RANGE;   // room for the temp suffix
    char temp[BMF_PLATFORM_PATH_MAX];
    i32 n = bmf_cstr_len(target);
    bmf_memcpy(temp, target, n);
    bmf_fmt_buf(temp + n, (i32)sizeof temp - n, ".%i-%i.tmp", getpid(), bmf_atomic_add_i32(&apple_core.temp_counter, 1));
    i32 fd = apple_open(temp, APPLE_O_WRONLY | APPLE_O_CREAT | APPLE_O_TRUNC, 0666);   // the umask applies
    if (fd < 0) return apple_file_error();
    b32 complete = 1;
    for (i32 p = 0; p < count && complete; p++) complete = apple_write_all(fd, parts[p], sizes[p]);
    close(fd);
    if (!complete) { unlink(temp); return BMF_ERR_IO; }
    if (rename(temp, target) == 0) return BMF_OK;
    bmf_err error = apple_file_error();
    unlink(temp);
    return error;
}

bmf_err bmf_platform_dir_create(const char* path) {
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    if (mkdir(name, 0777) == 0 || *__error() == APPLE_EEXIST) return BMF_OK;   // the umask applies
    return apple_file_error();
}

// 1 when a sorts after b (unsigned byte order).
static b32 apple_name_after(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a > (u8)*b;
}

// getattrlistbulk(2) with ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_OBJTYPE: each record is
// u32 length, the returned attribute_set_t (5 x u32), the name's attrreference_t (i32 offset from
// that field, u32 length with the NUL), then the object type (u32; VDIR = 2) when returned. No "."
// or "..". Two passes (count, then fill; the folder is opened again), then win32's insertion sort.
enum { APPLE_ATTR_CMN_NAME = 0x00000001, APPLE_ATTR_CMN_OBJTYPE = 0x00000008, APPLE_ATTR_CMN_RETURNED_ATTRS = 0x80000000, APPLE_VDIR = 2 };

bmf_err bmf_platform_dir_list(const char* path, bmf_arena* arena, bmf_dir_entry** entries, i32* count) {
    *entries = 0;
    *count = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 mark = bmf_arena_mark(arena);
    i32 total = 0;
    i64 name_bytes = 0;
    bmf_dir_entry* list = 0;
    char* names = 0;
    i32 filled = 0;
    i64 used = 0;
    u8 records[8192] __attribute__((aligned(8)));   // a whole number of records per call
    for (i32 pass = 0; pass < 2; pass++) {
        i32 fd = apple_open(name, APPLE_O_RDONLY | APPLE_O_DIRECTORY, 0);
        if (fd < 0) { bmf_arena_pop_to(arena, mark); return apple_file_error(); }
        if (pass == 1) {
            list = (bmf_dir_entry*)bmf_arena_push(arena, (i64)(total > 0 ? total : 1) * (i64)sizeof(bmf_dir_entry));
            names = (char*)bmf_arena_push(arena, name_bytes > 0 ? name_bytes : 1);
        }
        apple_attrlist request = { 5, 0, APPLE_ATTR_CMN_RETURNED_ATTRS | APPLE_ATTR_CMN_NAME | APPLE_ATTR_CMN_OBJTYPE, 0, 0, 0, 0 };
        for (;;) {
            i32 got = getattrlistbulk(fd, &request, records, sizeof records, 0);
            if (got < 0 && *__error() == APPLE_EINTR) continue;
            if (got < 0) { close(fd); bmf_arena_pop_to(arena, mark); return BMF_ERR_IO; }
            if (got == 0) break;
            u8* record = records;
            for (i32 r = 0; r < got; r++) {
                u32 length = 0, returned = 0, name_length = 0, type = 0;
                i32 name_offset = 0;
                bmf_memcpy(&length, record, 4);
                bmf_memcpy(&returned, record + 4, 4);
                const u8* field = record + 24;   // after the length and attribute_set_t
                if (returned & APPLE_ATTR_CMN_NAME) {
                    bmf_memcpy(&name_offset, field, 4);
                    bmf_memcpy(&name_length, field + 4, 4);
                }
                const char* entry = (const char*)(field + name_offset);
                field += 8;
                if (returned & APPLE_ATTR_CMN_OBJTYPE) bmf_memcpy(&type, field, 4);
                i32 bytes = name_length > 0 ? (i32)name_length - 1 : 0;
                if (bytes > 0 && !(entry[0] == '.' && (bytes == 1 || (bytes == 2 && entry[1] == '.')))) {
                    if (pass == 0) {
                        total++;
                        name_bytes += bytes + 1;
                    } else if (filled < total && used + bytes + 1 <= name_bytes) {
                        bmf_memcpy(names + used, entry, bytes);
                        names[used + bytes] = 0;
                        list[filled].name = names + used;
                        list[filled].is_dir = type == APPLE_VDIR;
                        used += bytes + 1;
                        filled++;
                    }
                }
                if (length == 0) break;
                record += length;
            }
        }
        close(fd);
    }
    for (i32 i = 1; i < filled; i++) {   // insertion sort by name, byte order
        bmf_dir_entry key = list[i];
        i32 j = i - 1;
        while (j >= 0 && apple_name_after(list[j].name, key.name)) { list[j + 1] = list[j]; j--; }
        list[j + 1] = key;
    }
    *entries = list;
    *count = filled;
    return BMF_OK;
}

bmf_err bmf_platform_file_delete(const char* path) {
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    return unlink(name) == 0 ? BMF_OK : apple_file_error();
}

// `modified` is the modification time in nanoseconds since 1970 (st_mtimespec).
bmf_err bmf_platform_file_info(const char* path, bmf_file_info* out) {
    out->size = -1;
    out->modified = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!apple_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    apple_stat st;
    if (apple_stat_path(name, &st) != 0) return apple_file_error();
    out->size = st.size;
    out->modified = (u64)st.modified.seconds * 1000000000ull + (u64)st.modified.nanoseconds;
    return BMF_OK;
}

void bmf_platform_file_watch_init(bmf_file_watch* watch, const char* path, i64 now_ns) {
    watch->path = path;
    bmf_platform_file_info(path, &watch->last);   // a missing file reads as size -1, modified 0
    watch->next_check_ns = now_ns + (i64)BMF_FILE_WATCH_INTERVAL_MS * 1000000;
}

b32 bmf_platform_file_watch_poll(bmf_file_watch* watch, i64 now_ns) {
    if (now_ns < watch->next_check_ns) return 0;
    watch->next_check_ns = now_ns + (i64)BMF_FILE_WATCH_INTERVAL_MS * 1000000;
    bmf_file_info info;
    bmf_platform_file_info(watch->path, &info);
    if (info.size == watch->last.size && info.modified == watch->last.modified) return 0;
    watch->last = info;
    return 1;
}

// ---------------------------------------------------------------- the save store (task 1B-51, A-20)
// <data folder>/save/<key>.sav: inside a macOS bundle ~/Library/Application Support/<X>/save, on
// iOS Documents/save, otherwise the exe folder's save/ as on win32 and Linux.
static b32 apple_store_path(const char* key, char* out, i32 capacity, b32 create_dir) {
    i32 n = bmf_platform_exe_dir(out, capacity - 16);
    if (n <= 0) return 0;
    i32 used = n + bmf_fmt_buf(out + n, capacity - n, "save");
    if (create_dir) bmf_platform_dir_create(out);
    return bmf_fmt_buf(out + used, capacity - used, "/%s.sav", key) < capacity - used;
}

i32 bmf_platform_store_read(const char* key, void* out, i32 capacity) {
    char path[BMF_PLATFORM_PATH_MAX];
    if (!apple_store_path(key, path, (i32)sizeof path, 0)) return 0;
    bmf_file_map map;
    if (bmf_platform_file_map(path, &map) != BMF_OK) return 0;
    i64 size = map.size;
    if (size > capacity) { bmf_platform_file_unmap(&map); return -1; }
    bmf_memcpy(out, map.data, size);
    bmf_platform_file_unmap(&map);
    return (i32)size;
}

b32 bmf_platform_store_write(const char* key, const void* data, i32 size) {
    char path[BMF_PLATFORM_PATH_MAX];
    if (!apple_store_path(key, path, (i32)sizeof path, 1)) return 0;
    return bmf_platform_file_write_atomic(path, data, size) == BMF_OK;
}

// ---------------------------------------------------------------- dynamic libraries
// Not on Apple (docs/decisions.md 2026-12-06): every system library the runtime calls is linked
// (apple_imports.txt) and the game is always linked in, so dlopen is not among the imports.
bmf_library bmf_platform_library_load(const char* path) { (void)path; return 0; }
void* bmf_platform_library_symbol(bmf_library library, const char* name) { (void)library; (void)name; return 0; }
void bmf_platform_library_unload(bmf_library library) { (void)library; }

// ---------------------------------------------------------------- futex and semaphore
// os_sync_wait_on_address / os_sync_wake_by_address_* (macOS 14.4, iOS 17.4) compare the word in
// the kernel like Linux's FUTEX_WAIT. Older systems: a table of APPLE_FUTEX_BUCKETS mutex and
// condition-variable pairs hashed by address. The wait checks the word under the bucket's mutex and
// sleeps in pthread_cond_wait (which releases it atomically); a wake takes the same mutex before
// broadcasting, so a waiter between its check and its sleep cannot miss it. Waiters of other
// addresses in the bucket wake spuriously and re-check (the contract allows it); wake_one
// broadcasts too.
static struct {
    apple_pthread_mutex mutex;
    apple_pthread_cond cond;
} apple_futex_buckets[APPLE_FUTEX_BUCKETS] __attribute__((aligned(64)));

static void apple_futex_init(void) {
    for (i32 i = 0; i < APPLE_FUTEX_BUCKETS; i++) {
        if (pthread_mutex_init(&apple_futex_buckets[i].mutex, 0) != 0 || pthread_cond_init(&apple_futex_buckets[i].cond, 0) != 0)
            bmf_panic("apple: pthread_mutex_init or pthread_cond_init failed");
    }
}

// The bucket of an address: its 4-byte word index mixed (Fibonacci hashing), top 6 bits.
static i32 apple_futex_bucket(const i32* address) {
    u64 word = (u64)address >> 2;
    return (i32)((word * 0x9E3779B97F4A7C15ull) >> 58);
}

// Tests on a Mac (platform.apple_futex_fallback): the condition-variable table even where
// os_sync_wait_on_address exists. Only while no thread waits. Returns the previous mode.
b32 bmf_apple_futex_native(b32 native) {
    b32 previous = apple_core.futex_native;
    apple_core.futex_native = native && os_sync_wait_on_address != 0 && os_sync_wait_on_address_with_timeout != 0;
    return previous;
}

void bmf_platform_futex_wait(i32* address, i32 expected) {
    if (apple_core.futex_native) {
        os_sync_wait_on_address(address, (u64)(u32)expected, 4, 0);   // EINTR, EFAULT, a changed word: the caller re-checks
        return;
    }
    i32 b = apple_futex_bucket(address);
    pthread_mutex_lock(&apple_futex_buckets[b].mutex);
    if (bmf_atomic_load_i32(address) == expected) pthread_cond_wait(&apple_futex_buckets[b].cond, &apple_futex_buckets[b].mutex);
    pthread_mutex_unlock(&apple_futex_buckets[b].mutex);
}

// The same wait with a timeout (task 3-44: the audio thread's rounds): returns after a wake, a
// changed word, `timeout_ns` (relative) or spuriously; the caller re-checks. Any thread.
static void apple_futex_wait_timeout(i32* address, i32 expected, i64 timeout_ns) {
    if (timeout_ns <= 0) return;
    if (apple_core.futex_native) {
        os_sync_wait_on_address_with_timeout(address, (u64)(u32)expected, 4, 0, APPLE_OS_CLOCK_MACH_ABSOLUTE_TIME, (u64)timeout_ns);
        return;
    }
    i32 b = apple_futex_bucket(address);
    apple_timespec relative = { timeout_ns / 1000000000, timeout_ns % 1000000000 };
    pthread_mutex_lock(&apple_futex_buckets[b].mutex);
    if (bmf_atomic_load_i32(address) == expected) pthread_cond_timedwait_relative_np(&apple_futex_buckets[b].cond, &apple_futex_buckets[b].mutex, &relative);
    pthread_mutex_unlock(&apple_futex_buckets[b].mutex);
}

void bmf_platform_futex_wake_one(i32* address) {
    if (apple_core.futex_native) { os_sync_wake_by_address_any(address, 4, 0); return; }   // ENOENT (nobody waits) is fine
    i32 b = apple_futex_bucket(address);
    pthread_mutex_lock(&apple_futex_buckets[b].mutex);
    pthread_cond_broadcast(&apple_futex_buckets[b].cond);
    pthread_mutex_unlock(&apple_futex_buckets[b].mutex);
}

void bmf_platform_futex_wake_all(i32* address) {
    if (apple_core.futex_native) { os_sync_wake_by_address_all(address, 4, 0); return; }
    i32 b = apple_futex_bucket(address);
    pthread_mutex_lock(&apple_futex_buckets[b].mutex);
    pthread_cond_broadcast(&apple_futex_buckets[b].cond);
    pthread_mutex_unlock(&apple_futex_buckets[b].mutex);
}

// win32's algorithm (its lost-wakeup argument is above bmf_semaphore_signal in win32_core.c);
// both futex paths compare the word atomically with going to sleep, so it holds here.
void bmf_semaphore_signal(bmf_semaphore* semaphore, i32 count) {
    BMF_ASSERT(count >= 1);
    bmf_atomic_add_i32(&semaphore->count, count);
    if (__atomic_load_n(&semaphore->waiters, __ATOMIC_SEQ_CST) == 0) return;
    if (count == 1) bmf_platform_futex_wake_one(&semaphore->count);
    else bmf_platform_futex_wake_all(&semaphore->count);
}

void bmf_semaphore_wait(bmf_semaphore* semaphore) {
    for (;;) {
        i32 available = bmf_atomic_load_i32(&semaphore->count);
        while (available > 0) {
            if (bmf_atomic_cas_i32(&semaphore->count, available, available - 1)) return;
            available = bmf_atomic_load_i32(&semaphore->count);
        }
        bmf_atomic_add_i32(&semaphore->waiters, 1);
        bmf_platform_futex_wait(&semaphore->count, 0);
        bmf_atomic_add_i32(&semaphore->waiters, -1);
    }
}

b32 bmf_platform_is_main_thread(void) { return pthread_main_np() == 1; }

// ---------------------------------------------------------------- threads
// Every thread runs on a stack bmf maps itself: APPLE_THREAD_GUARD bytes of PROT_NONE, then the
// stack (rounded up to 16 KiB), given to pthread_create with pthread_attr_setstack (libpthread
// then adds no guard of its own and never frees the mapping: bmf_platform_thread_join unmaps it).
// A starting thread gets its function, argument and name through one of 64 slots (as win32 and
// Linux) and frees the slot before user code; a live thread's mapping is kept in a record, which
// the bmf_thread handle points at.
static struct {
    i32 in_use;   // 0 free, 1 claimed (atomic)
    bmf_thread_fn fn;
    void* user;
    char name[64];   // Darwin keeps 63 bytes of a thread name
} apple_thread_slots[BMF_THREAD_MAX_STARTING];

static struct apple_thread_record {
    i32 in_use;   // 0 free, 1 claimed (atomic)
    u64 pthread;
    u8* mapping;  // [mapping, mapping + APPLE_THREAD_GUARD) PROT_NONE, then the stack
    u64 mapping_size;
} apple_thread_records[APPLE_THREAD_RECORDS];

// The trampoline: the FPU mode before anything else (a Darwin thread inherits its creator's;
// apple_build checks this function's disassembly), then the name and the alternate signal stack.
__attribute__((used)) static void* apple_thread_main(void* parameter) {
    bmf_fpu_setup();   // D-37 rule 10: before any user code
    i32 slot = (i32)(i64)parameter;
    bmf_thread_fn fn = apple_thread_slots[slot].fn;
    void* user = apple_thread_slots[slot].user;
    char name[64];
    bmf_memcpy(name, apple_thread_slots[slot].name, sizeof name);
    bmf_atomic_store_i32(&apple_thread_slots[slot].in_use, 0);
    if (name[0]) pthread_setname_np(name);
    void* stack = mmap(0, APPLE_ALT_STACK, APPLE_PROT_READ | APPLE_PROT_WRITE, APPLE_MAP_PRIVATE | APPLE_MAP_ANON, -1, 0);
    if (stack == APPLE_MAP_FAILED) bmf_panic("apple: no memory for a thread's signal stack");
    apple_crash_thread_begin(stack);
    fn(user);
    apple_crash_thread_end(stack);
    return 0;
}

bmf_thread bmf_platform_thread_start(bmf_thread_fn fn, void* user, i64 stack_size, const char* name) {
    BMF_ASSERT(fn && stack_size >= 64 * 1024);
    i32 slot = -1, record = -1;
    for (i32 i = 0; i < BMF_THREAD_MAX_STARTING && slot < 0; i++)
        if (bmf_atomic_cas_i32(&apple_thread_slots[i].in_use, 0, 1)) slot = i;
    if (slot < 0) bmf_panic("bmf_platform_thread_start: more than 64 threads starting at once");
    for (i32 i = 0; i < APPLE_THREAD_RECORDS && record < 0; i++)
        if (bmf_atomic_cas_i32(&apple_thread_records[i].in_use, 0, 1)) record = i;
    if (record < 0) bmf_panic("bmf_platform_thread_start: more than 128 threads alive at once");
    apple_thread_slots[slot].fn = fn;
    apple_thread_slots[slot].user = user;
    i32 n = 0;
    for (; name && name[n] && n < 63; n++) apple_thread_slots[slot].name[n] = name[n];
    apple_thread_slots[slot].name[n] = 0;
    u64 stack = ((u64)stack_size + APPLE_PAGE - 1) & ~(u64)(APPLE_PAGE - 1);
    u64 size = APPLE_THREAD_GUARD + stack;
    u8* mapping = (u8*)mmap(0, size, APPLE_PROT_READ | APPLE_PROT_WRITE, APPLE_MAP_PRIVATE | APPLE_MAP_ANON, -1, 0);
    if ((void*)mapping == APPLE_MAP_FAILED) bmf_panic("apple: no memory for a thread stack");
    if (mprotect(mapping, APPLE_THREAD_GUARD, APPLE_PROT_NONE) != 0) bmf_panic("apple: mprotect of a thread's guard failed");
    struct apple_thread_record* r = &apple_thread_records[record];
    r->mapping = mapping;
    r->mapping_size = size;
    // The slot and record fields are published by pthread_create before the thread runs.
    apple_pthread_attr attr;
    bmf_memset(&attr, 0, sizeof attr);
    if (pthread_attr_init(&attr) != 0 || pthread_attr_setstack(&attr, mapping + APPLE_THREAD_GUARD, stack) != 0 ||
        pthread_create(&r->pthread, &attr, apple_thread_main, (void*)(i64)slot) != 0) bmf_panic("pthread_create failed");
    pthread_attr_destroy(&attr);
    bmf_thread thread = { r };
    return thread;
}

void bmf_platform_thread_join(bmf_thread* thread) {
    BMF_ASSERT(thread->handle);
    struct apple_thread_record* r = (struct apple_thread_record*)thread->handle;
    if (pthread_join(r->pthread, 0) != 0) bmf_panic("pthread_join failed");
    munmap(r->mapping, r->mapping_size);
    r->mapping = 0;
    r->mapping_size = 0;
    bmf_atomic_store_i32(&r->in_use, 0);
    thread->handle = 0;
}

// The guards (tests on a Mac: platform.apple_stack_guards): the kernel's below the main stack,
// and bmf's below every thread it starts.
u64 bmf_apple_main_stack_guard(void) { return apple_core.main_guard; }
u64 bmf_apple_thread_stack_guard(void) { return APPLE_THREAD_GUARD; }
u64 bmf_apple_frame_limit(void) { return APPLE_FRAME_LIMIT; }

// Logical processors: NSProcessInfo's activeProcessorCount (the processors the system lets this
// process use). Foundation is linked into every Apple binary.
i32 bmf_platform_cpu_count(void) {
    void* pool = apple_objc_pool_push();
    apple_id info = apple_msg_id(apple_objc_class(APPLE_CLASS_NSProcessInfo), apple_objc_sel(APPLE_SEL_processInfo));
    u64 count = info ? apple_msg_u64(info, apple_objc_sel(APPLE_SEL_activeProcessorCount)) : 1;
    apple_objc_pool_pop(pool);
    return count >= 1 && count <= 1024 ? (i32)count : 1;
}

// ---------------------------------------------------------------- crash reports
// The twin of linux_crash.c (contracts in platform.h, "Crash reports"). Everything here runs at
// crash time, possibly on the alternate signal stack after a stack overflow or with corrupt memory
// around it: static buffers only, no arena, no buffered stdio (stderr through write).
//
// The faults are signals: SIGSEGV and SIGBUS (Darwin raises SIGBUS for a protection fault on a
// mapped page, a guard page among them), SIGILL (x86_64: ud2, UBSan traps and the trap after an
// assert or panic), SIGTRAP (arm64: brk, the same traps), SIGFPE (x86_64 integer division by zero;
// arm64 does not trap on it) and SIGABRT (abort() in a system library: an uncaught Objective-C
// exception, a Metal validation failure). One handler through libSystem's sigaction (its _sigtramp
// trampoline returns through sigreturn): SA_SIGINFO, SA_ONSTACK (every platform thread has an
// alternate stack, the main thread the static one below), SA_NODEFER (a fault inside the report
// enters the handler again, which then ends the process). Every fault of the process is reported,
// also one in a system library.
//
// Exit: _exit with 128 + the signal (SIGSEGV 139, SIGBUS 138, SIGILL 132, SIGTRAP 133, SIGFPE 136,
// SIGABRT 134), the code a shell shows for a process killed by that signal; asserts and panics are
// 132 on x86_64 and 133 on arm64.
//
// siginfo_t (Darwin): si_signo, si_errno, si_code, si_pid, si_uid, si_status (i32 each), si_addr at
// 24. ucontext_t: uc_onstack, uc_sigmask (i32 each), uc_stack (24), uc_link (8), uc_mcsize (8), then
// the pointer uc_mcontext at 48. mcontext on x86_64: the exception state (trapno u16, cpu u16, err
// u32 (the page-fault error code: bit 1 write, bit 4 instruction fetch), faultvaddr u64), then the
// thread state rax, rbx, rcx, rdx, rdi, rsi, rbp, rsp (72), r8..r15, rip (144). On arm64: the
// exception state (far u64, esr u32, exception u32), then x0..x28, fp (248), lr (256), sp (264),
// pc (272); the ESR's exception class (bits 31:26) 0x20/0x21 is an instruction abort, 0x24/0x25 a
// data abort with WnR (bit 6) set for a write.
static struct {
    i64 owner;                      // pthread_self of the thread writing the report, 0 = no crash yet (atomic)
    i32 printed;                    // 1 once the report line is out
    bmf_platform_crash_hook hook;
    i32 installed;                  // signals with our handler
} apple_crash;

static char apple_crash_line[16 * 1024];
static u8 apple_crash_main_stack[APPLE_ALT_STACK] __attribute__((aligned(16)));   // the main thread's alternate signal stack

enum { APPLE_CRASH_SIGNAL_COUNT = 6 };
static const i32 APPLE_CRASH_SIGNALS[APPLE_CRASH_SIGNAL_COUNT] = { APPLE_SIGSEGV, APPLE_SIGBUS, APPLE_SIGILL, APPLE_SIGTRAP, APPLE_SIGFPE, APPLE_SIGABRT };

static const char* apple_signal_name(i32 signal) {
    return signal == APPLE_SIGSEGV ? "SIGSEGV" : signal == APPLE_SIGBUS ? "SIGBUS" : signal == APPLE_SIGILL ? "SIGILL"
         : signal == APPLE_SIGTRAP ? "SIGTRAP" : signal == APPLE_SIGFPE ? "SIGFPE" : signal == APPLE_SIGABRT ? "SIGABRT" : "signal";
}

// The alternate signal stack of the calling thread ([stack, stack + APPLE_ALT_STACK)).
static void apple_crash_thread_begin(void* stack) {
    apple_stack alt = { stack, APPLE_ALT_STACK, 0, 0 };
    if (sigaltstack(&alt, 0) != 0) bmf_panic("apple: sigaltstack failed");
}

// Before a platform thread returns: the stack is unregistered and unmapped.
static void apple_crash_thread_end(void* stack) {
    apple_stack off = { 0, 0, APPLE_SS_DISABLE, 0 };
    sigaltstack(&off, 0);
    munmap(stack, APPLE_ALT_STACK);
}

void bmf_platform_set_crash_hook(bmf_platform_crash_hook hook) { apple_crash.hook = hook; }

// Appends `text` (JSON-escaped when `escape`) to the line; keeps room for the closing "}\n".
static i32 apple_crash_put(i32 len, const char* text, b32 escape) {
    i32 limit = (i32)sizeof apple_crash_line - 4;
    for (const char* c = text; c && *c && len < limit - 1; c++) {
        char ch = *c;
        if (escape && (ch == '"' || ch == '\\')) { apple_crash_line[len++] = '\\'; apple_crash_line[len++] = ch; }
        else if (escape && (u8)ch < 0x20) apple_crash_line[len++] = ' ';
        else apple_crash_line[len++] = ch;
    }
    return len;
}

// 1 when this thread now owns the crash report; 0 when it owns it already (a crash inside the
// report, or the trap after an assert or panic: the caller ends the process). A second crashing
// thread never returns: it waits for the owner to end the process. Threads are told apart by
// pthread_self (a thread-register read, async-signal-safe).
static b32 apple_crash_enter(void) {
    i64 me = (i64)pthread_self();
    if (bmf_atomic_cas_i64(&apple_crash.owner, 0, me)) return 1;
    if (bmf_atomic_load_i64(&apple_crash.owner) == me) {
        if (!bmf_atomic_load_i32(&apple_crash.printed)) {
            const char* fallback = "{\"event\":\"crash\",\"reason\":\"crash_in_crash_report\"}\n";
            apple_write_all(2, fallback, bmf_cstr_len(fallback));
            bmf_atomic_store_i32(&apple_crash.printed, 1);
        }
        return 0;
    }
    for (;;) apple_sleep_any(1000000000);
}

// The report line: own keys, then the hook's (files of the crash dump), then "}\n".
static void apple_crash_report(const char* file, i32 line, const char* kind, const char* what, const char* code, u64 address) {
    char number[128];
    i32 len = 0;
    len = apple_crash_put(len, "{\"event\":\"crash\",\"reason\":\"", 0);
    len = apple_crash_put(len, kind, 1);
    len = apple_crash_put(len, "\",\"detail\":\"", 0);
    len = apple_crash_put(len, what, 1);
    len = apple_crash_put(len, "\",\"file\":\"", 0);
    len = apple_crash_put(len, file, 1);
    bmf_fmt_buf(number, (i32)sizeof number, "\",\"line\":%i", line < 0 ? 0 : line);
    len = apple_crash_put(len, number, 0);
    if (code) {
        bmf_fmt_buf(number, (i32)sizeof number, ",\"code\":\"%s\",\"address\":\"0x%016lx\"", code, address);
        len = apple_crash_put(len, number, 0);
    }
    if (apple_crash.hook) {
        i32 room = (i32)sizeof apple_crash_line - 4 - len;
        i32 added = room > 0 ? apple_crash.hook(apple_crash_line + len, room) : 0;
        if (added > 0 && added <= room) len += added;
    }
    apple_crash_line[len++] = '}';
    apple_crash_line[len++] = '\n';
    apple_write_all(2, apple_crash_line, len);
    bmf_atomic_store_i32(&apple_crash.printed, 1);
}

void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    if (!apple_crash_enter()) return;   // inside the report already: the caller's trap ends the process
    apple_crash_report(file, line, kind, what, 0, 0);
    // The caller traps next (SIGILL on x86_64, SIGTRAP on arm64); the handler sees this thread as
    // the owner and ends the process.
}

static void apple_crash_handler(i32 signal, void* info, void* context) {
    i32 si_code = 0;
    u64 address = 0, pc = 0, sp = 0;
    bmf_memcpy(&si_code, (const u8*)info + 8, 4);
    bmf_memcpy(&address, (const u8*)info + 24, 8);
    const u8* machine = 0;
    bmf_memcpy(&machine, (const u8*)context + 48, 8);
    const char* access = "accessing";
#if BMF_ARCH_X64
    u32 err = 0;
    if (machine) { bmf_memcpy(&err, machine + 4, 4); bmf_memcpy(&sp, machine + 72, 8); bmf_memcpy(&pc, machine + 144, 8); }
    access = (err & 16) ? "executing" : (err & 2) ? "writing" : "reading";
#else
    u32 esr = 0;
    if (machine) { bmf_memcpy(&esr, machine + 8, 4); bmf_memcpy(&sp, machine + 264, 8); bmf_memcpy(&pc, machine + 272, 8); }
    u32 exception_class = esr >> 26;
    access = (exception_class == 0x20 || exception_class == 0x21) ? "executing" : (exception_class == 0x24 || exception_class == 0x25) ? ((esr & 64) ? "writing" : "reading") : "accessing";
#endif
    if (!apple_crash_enter()) _exit(128 + signal);   // the trap after an assert/panic, or a crash in the report
    static char detail[128];
    if ((signal == APPLE_SIGSEGV || signal == APPLE_SIGBUS) && address + 65536 >= sp && address <= sp + 65536) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "stack_overflow");   // the fault is at the stack pointer: the guard below the stack
    } else if (signal == APPLE_SIGSEGV || signal == APPLE_SIGBUS) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "access_violation %s 0x%016lx", access, address);
    } else if (signal == APPLE_SIGFPE) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "%s", si_code == APPLE_FPE_INTDIV ? "int_divide_by_zero" : si_code == APPLE_FPE_INTOVF ? "int_overflow" : "float_exception");
    } else if (signal == APPLE_SIGABRT) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "abort (abort() in a system library: an uncaught Objective-C exception?)");
    } else {
        bmf_fmt_buf(detail, (i32)sizeof detail, "%s", signal == APPLE_SIGILL ? "illegal_instruction (UBSan trap or __builtin_trap)" : "breakpoint (UBSan trap, __builtin_trap or brk)");
    }
    apple_crash_report("?", 0, "exception", detail, apple_signal_name(signal), pc);
    _exit(128 + signal);
}

static void apple_crash_install(void) {
    apple_crash_thread_begin(apple_crash_main_stack);
    for (i32 i = 0; i < APPLE_CRASH_SIGNAL_COUNT; i++) {
        apple_sigaction action = { (void*)apple_crash_handler, 0, APPLE_SA_SIGINFO | APPLE_SA_ONSTACK | APPLE_SA_NODEFER };
        if (sigaction(APPLE_CRASH_SIGNALS[i], &action, 0) != 0) bmf_panic("apple: sigaction failed");
        apple_crash.installed++;
    }
}

