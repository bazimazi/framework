// linux_core.c: the platform contract (platform.h) on Linux x86_64 (task 3-21 started it, task
// 3-22 completes the core). D-03 as amended by A-16: the exe is a dynamic ELF started by the
// system loader at our own `_start` (below); libc is used only for dlopen/dlsym/dlerror and
// pthread_create/pthread_join with the pthread_attr_* calls (linked through stubs generated from
// linux_imports.txt); every other OS service is a raw system call (linux_syscall.h).
//
// Here: the entry (`_start`, the start data from the initial stack: arguments, environment,
// auxiliary vector), the virtual-memory hooks, line-buffered stdio and stdin, exit through
// exit_group (never ld.so's destructors: docs/decisions.md 2026-12-05 "Linux exit"), the exe
// folder, time (CLOCK_MONOTONIC through the vDSO, found by our own ELF lookup, with the system
// call as the fallback), sleep, files (3-22a), futex and semaphore, threads with MXCSR and an
// alternate signal stack set at every start, the CPU count, libraries, saves (3-22b). Crash
// reports (signals) are in linux_crash.c, included after this file.
// The window, events and gamepads are in linux_window.c, linux_x11.c, linux_wayland.c and
// linux_gamepad.c (3-24 onwards), the audio device in linux_audio.c (3-28).
//
// Android arm64 compiles this file too (task 3-31; 3-32a): the headless runner `game` that adb
// shell starts (PT_INTERP /system/bin/linker64) enters at the aarch64 `_start` below like Linux;
// the APK's libbmf.so (BMF_ANDROID_ACTIVITY) has no `_start`: android_main.c starts the engine on
// its own thread, which calls bmf_platform_init at every engine start (an activity can be created
// again in a process that keeps the library), with argv from the intent extra bmf_args (3-35), the auxiliary vector read from
// /proc/self/auxv (for the vDSO), the app's internalDataPath as the "exe folder" (saves and crash
// dumps, A-20) and stdout/stderr lines going to logcat (liblog, tag "bmf"). FPCR is written at
// every thread start (bmf_fpu_setup, platform.h). bionic is reached through the same calls (stubs
// from src/platform/android/android_imports.txt).

#if !BMF_ARCH_X64 && !BMF_ARCH_ARM64
#error "linux_core.c: x86_64 and arm64 only (the entry and the signal context are per architecture; arm64 glibc Linux since task 3-36)"
#endif

// ---------------------------------------------------------------- libc (stubs at link time)
// The only libc functions the runtime calls (linux_imports.txt); glibc's at run time.
extern void* dlopen(const char* file, i32 mode);
extern void* dlsym(void* handle, const char* name);
extern char* dlerror(void);
typedef struct linux_pthread_attr { u64 words[8]; } linux_pthread_attr;   // glibc: 56 bytes on x86_64, 64 on aarch64
extern i32 pthread_create(u64* thread, const linux_pthread_attr* attr, void* (*start)(void*), void* arg);
extern i32 pthread_join(u64 thread, void** result);
extern i32 pthread_attr_init(linux_pthread_attr* attr);
extern i32 pthread_attr_setstacksize(linux_pthread_attr* attr, u64 size);
extern i32 pthread_attr_destroy(linux_pthread_attr* attr);
enum { LINUX_RTLD_NOW = 2 };

enum {
    LINUX_STDIO_BUFFER = 64 * 1024,
    LINUX_ARG_MAX = 1024,
    LINUX_ALT_STACK = 64 * 1024,   // the alternate signal stack of every thread: a stack overflow can still be reported
};

typedef i32 (*linux_clock_fn)(i32 clock, linux_timespec* out);

static struct {
    b32 initialized;
    i32 main_thread_id;
    i32 arg_count;
    const char* const* arg_values;   // the argv strings on the initial stack: valid for the whole process
    const char* const* environment;
    const u64* auxiliary;            // {type, value} pairs, ended by type 0
    linux_clock_fn vdso_clock;       // __vdso_clock_gettime, 0 when the lookup failed (then: the system call)
    char stdio_buffer[2][LINUX_STDIO_BUFFER];
    i32 stdio_len[2];
} linux_core;

// Crash reports live in linux_crash.c (included after this file).
static void linux_crash_install(void);
static void linux_crash_thread_begin(void* stack);
static void linux_crash_thread_end(void* stack);
// linux_control.c (included after this file): `--control socket` (task 3-35).
static b32 linux_control_active(void);
static b32 linux_control_stdout(const char* data, i64 length);
static i32 linux_control_read(void* buffer, i32 capacity);
#if defined(BMF_ANDROID_ACTIVITY)
// android_main.c (included after this file): the app's internalDataPath with a trailing '/' (A-20).
static i32 android_data_dir(char* out, i32 capacity);
// android_main.c: the run's arguments (the intent extra bmf_args, task 3-35).
static i32 android_args(const char* const** values);
#endif

// ---------------------------------------------------------------- entry
// The program's entry point (linked with -e _start; no crt1.o, no __libc_start_main). The system
// loader has initialized glibc (TCB, TLS, environ) and the DT_NEEDED libraries; rdx holds ld.so's
// _dl_fini, which is never called. The kernel starts us with rsp 16-byte aligned at argc; the call
// pushes 8 bytes, so the C entry sees the alignment the ABI requires; rbp = 0 ends frame-pointer
// walks; hlt is never reached. bmf_linux_entry is the exe's own: linux_main.c (runtime) or
// tools/test/test_main.c (the test runner).
// arm64 (Android's linker64, task 3-31): sp is 16-byte aligned at argc by the ABI; x29 = 0 and
// x30 = 0 end frame-pointer walks; x0 carries the stack to linux_start; brk is never reached.
#if !defined(BMF_ANDROID_ACTIVITY)
__attribute__((noreturn, visibility("hidden"))) void bmf_linux_entry(void);   // hidden: the debug exe exports bmf_* for game.so only
__attribute__((noreturn, used, visibility("hidden"))) void linux_start(const u64* stack);

#if BMF_ARCH_X64
__asm__(
    ".text\n"
    ".globl _start\n"
    ".hidden _start\n"
    ".type _start,@function\n"
    "_start:\n"
    "    xor %ebp, %ebp\n"
    "    mov %rsp, %rdi\n"
    "    and $-16, %rsp\n"
    "    call linux_start\n"
    "    hlt\n"
    ".size _start, .-_start\n"
);
#else
__asm__(
    ".text\n"
    ".globl _start\n"
    ".hidden _start\n"
    ".type _start,%function\n"
    "_start:\n"
    "    mov x29, #0\n"
    "    mov x30, #0\n"
    "    mov x0, sp\n"
    "    bl linux_start\n"
    "    brk #0\n"
    ".size _start, .-_start\n"
);
#endif

// `stack` is the stack pointer at `_start`: argc, argv[], 0, envp[], 0, auxv pairs, as the kernel
// lays it out.
void linux_start(const u64* stack) {
    i64 count = (i64)stack[0];
    const char* const* argv = (const char* const*)(stack + 1);
    const char* const* envp = argv + count + 1;
    const char* const* env_end = envp;
    while (*env_end) env_end++;
    linux_core.arg_count = (i32)count;
    linux_core.arg_values = argv;
    linux_core.environment = envp;
    linux_core.auxiliary = (const u64*)(env_end + 1);
    bmf_linux_entry();
}
#endif // !BMF_ANDROID_ACTIVITY

// ---------------------------------------------------------------- memory (base_memory.h)
// Reservations are aligned to BMF_PAGE_GRANULE (64 KiB) like on win32: the kernel's mapping is
// 4 KiB aligned, so one granule more is reserved and the unaligned head and tail are unmapped.
void* bmf_platform_reserve(i64 size) {
    BMF_ASSERT(size > 0 && size % BMF_PAGE_GRANULE == 0);
    i64 mapped = size + BMF_PAGE_GRANULE;
    i64 result = linux_syscall6(LINUX_SYS_mmap, 0, mapped, LINUX_PROT_NONE, LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS | LINUX_MAP_NORESERVE, -1, 0);
    if (linux_failed(result)) return 0;
    u64 start = (u64)result;
    u64 aligned = (start + BMF_PAGE_GRANULE - 1) & ~(u64)(BMF_PAGE_GRANULE - 1);
    if (aligned > start) linux_syscall2(LINUX_SYS_munmap, (i64)start, (i64)(aligned - start));
    u64 end = start + (u64)mapped;
    if (end > aligned + (u64)size) linux_syscall2(LINUX_SYS_munmap, (i64)(aligned + (u64)size), (i64)(end - aligned - (u64)size));
    return (void*)aligned;
}

// Fresh anonymous pages read as zero, and so do pages after MADV_DONTNEED (decommit).
b32 bmf_platform_commit(void* base, i64 size) {
    return linux_syscall3(LINUX_SYS_mprotect, (i64)base, size, LINUX_PROT_READ | LINUX_PROT_WRITE) == 0;
}

void bmf_platform_decommit(void* base, i64 size) {
    linux_syscall3(LINUX_SYS_madvise, (i64)base, size, LINUX_MADV_DONTNEED);
    linux_syscall3(LINUX_SYS_mprotect, (i64)base, size, LINUX_PROT_NONE);
}

void bmf_platform_protect(void* base, i64 size, b32 accessible) {
    i64 result = linux_syscall3(LINUX_SYS_mprotect, (i64)base, size, accessible ? LINUX_PROT_READ | LINUX_PROT_WRITE : LINUX_PROT_NONE);
    BMF_ASSERT(result == 0 && "bmf_platform_protect: mprotect failed");
    (void)result;
}

// ---------------------------------------------------------------- vDSO clock (task 3-22a)
// The kernel maps a small ELF library (the vDSO) into every process and names it in the auxiliary
// vector (AT_SYSINFO_EHDR). Its clock_gettime reads the clock without entering the kernel (spike
// 3-20: 12.7 ns per call against 82 to 99 ns for the system call). The lookup reads the vDSO's
// own ELF tables: the load bias from the first PT_LOAD, PT_DYNAMIC's string table, symbol table,
// symbol count (DT_HASH's nchain, else the highest index DT_GNU_HASH reaches) and versions
// (DT_VERSYM, DT_VERDEF). Fields are read with memcpy (no alignment assumptions). Returns the
// symbol's address, or 0.
static u64 linux_read_u64(const u8* p) { u64 v; bmf_memcpy(&v, p, 8); return v; }
static u32 linux_read_u32(const u8* p) { u32 v; bmf_memcpy(&v, p, 4); return v; }
static u16 linux_read_u16(const u8* p) { u16 v; bmf_memcpy(&v, p, 2); return v; }

static void* linux_vdso_symbol(const u8* image, const char* name, const char* version) {
    if (!image || bmf_memcmp(image, "\x7f" "ELF", 4) != 0 || image[4] != 2) return 0;   // ELFCLASS64
    // e_machine: our own architecture only (EM_X86_64 62, EM_AARCH64 183). An arm64 binary run by
    // a binary translator on an x86_64 kernel (Android emulator images: ndk_translation) sees the
    // host's vDSO, whose code it must never call: the system call clock then.
    if (linux_read_u16(image + 18) != (BMF_ARCH_X64 ? 62 : 183)) return 0;
    u64 phoff = linux_read_u64(image + 32);
    u16 phentsize = linux_read_u16(image + 54), phnum = linux_read_u16(image + 56);
    i64 bias = 0;
    b32 loaded = 0;
    const u8* dynamic = 0;
    for (u16 i = 0; i < phnum; i++) {
        const u8* ph = image + phoff + (u64)i * phentsize;
        u32 type = linux_read_u32(ph);
        if (type == 1 && !loaded) { bias = (i64)(u64)image + (i64)linux_read_u64(ph + 8) - (i64)linux_read_u64(ph + 16); loaded = 1; }   // PT_LOAD: offset - vaddr
        if (type == 2) dynamic = ph;   // PT_DYNAMIC, resolved after the bias is known
    }
    if (!loaded || !dynamic) return 0;
    const u8* dyn = (const u8*)(bias + (i64)linux_read_u64(dynamic + 16));
    const char* strings = 0;
    const u8 *symbols = 0, *hash = 0, *gnu_hash = 0, *versym = 0, *verdef = 0;
    for (const u8* d = dyn; linux_read_u64(d) != 0; d += 16) {
        u64 tag = linux_read_u64(d);
        const u8* value = (const u8*)(bias + (i64)linux_read_u64(d + 8));
        if (tag == 5) strings = (const char*)value;           // DT_STRTAB
        else if (tag == 6) symbols = value;                   // DT_SYMTAB
        else if (tag == 4) hash = value;                      // DT_HASH
        else if (tag == 0x6ffffef5) gnu_hash = value;         // DT_GNU_HASH
        else if (tag == 0x6ffffff0) versym = value;           // DT_VERSYM
        else if (tag == 0x6ffffffc) verdef = value;           // DT_VERDEF
    }
    if (!strings || !symbols || (!hash && !gnu_hash)) return 0;
    u32 count = 0;
    if (hash) {
        count = linux_read_u32(hash + 4);   // nchain = the number of symbols
    } else {
        u32 buckets = linux_read_u32(gnu_hash), offset = linux_read_u32(gnu_hash + 4), bloom = linux_read_u32(gnu_hash + 8);
        const u8* bucket = gnu_hash + 16 + (u64)bloom * 8;
        const u8* chain = bucket + (u64)buckets * 4;
        u32 last = 0;
        for (u32 b = 0; b < buckets; b++) { u32 v = linux_read_u32(bucket + (u64)b * 4); if (v > last) last = v; }
        if (last >= offset) while (!(linux_read_u32(chain + (u64)(last - offset) * 4) & 1)) last++;   // the chain's end bit
        count = last + 1;
    }
    for (u32 i = 0; i < count; i++) {
        const u8* sym = symbols + (u64)i * 24;
        u8 info = sym[4];
        u16 section = linux_read_u16(sym + 6);
        if (section == 0 || (info >> 4) == 0 || ((info & 0xF) != 2 && (info & 0xF) != 0)) continue;   // defined, not local, FUNC or NOTYPE
        if (!bmf_cstr_eq(strings + linux_read_u32(sym), name)) continue;
        if (versym && verdef && version) {
            u16 index = linux_read_u16(versym + (u64)i * 2) & 0x7FFF;
            b32 matches = 0;
            for (const u8* v = verdef;; v += linux_read_u32(v + 16)) {
                if (linux_read_u16(v + 4) == index && !(linux_read_u16(v + 2) & 1)) {   // vd_ndx, not VER_FLG_BASE
                    const u8* aux = v + linux_read_u32(v + 12);
                    matches = bmf_cstr_eq(strings + linux_read_u32(aux), version);
                    break;
                }
                if (linux_read_u32(v + 16) == 0) break;   // vd_next
            }
            if (!matches) continue;
        }
        return (void*)(bias + (i64)linux_read_u64(sym + 8));
    }
    return 0;
}

// ---------------------------------------------------------------- process
#if defined(BMF_ANDROID_ACTIVITY)
// The APK has no argv and no initial stack of its own (the process is Android's app_process): the
// arguments are "libbmf.so" and the launching intent's extra bmf_args (android_main.c, task 3-35;
// set at every engine start), and the auxiliary vector (for the vDSO) comes from /proc/self/auxv,
// read once into this buffer.
static u64 linux_android_auxv[512];

static void linux_android_read_auxv(void) {
    static const char path[] = "/proc/self/auxv";
    i64 fd = linux_syscall4(LINUX_SYS_openat, LINUX_AT_FDCWD, (i64)path, LINUX_O_RDONLY | LINUX_O_CLOEXEC, 0);
    i64 done = 0;
    if (fd >= 0) {
        for (;;) {   // leaves at least one zero pair at the end (the vector's terminator)
            i64 got = linux_syscall3(LINUX_SYS_read, fd, (i64)((u8*)linux_android_auxv + done), (i64)sizeof linux_android_auxv - 16 - done);
            if (got == -LINUX_EINTR) continue;
            if (got <= 0) break;
            done += got;
        }
        linux_syscall1(LINUX_SYS_close, fd);
    }
    linux_core.auxiliary = linux_android_auxv;   // all zero when unreadable: no vDSO, the system call clock
}
#endif

void bmf_platform_init(void) {
#if defined(BMF_ANDROID_ACTIVITY)
    // Every engine start (android_main.c): the engine thread becomes bmf's main thread; the
    // process-wide parts below run once, the crash handlers among them (linux_crash.c: through
    // libc's sigaction, which ART's libsigchain interposes, so ART's SIGSEGV handler stays first;
    // D-03 as amended 2026-12-06, task 3-32c).
    bmf_fpu_setup();
    linux_core.main_thread_id = (i32)linux_syscall1(LINUX_SYS_gettid, 0);
    linux_core.arg_count = android_args(&linux_core.arg_values);   // this activity's intent (task 3-35)
    if (linux_core.initialized) return;
    linux_core.initialized = 1;
    linux_android_read_auxv();
#else
    BMF_ASSERT(!linux_core.initialized && linux_core.arg_values && "bmf_platform_init: once, after _start");
    bmf_fpu_setup();   // D-37 rule 10 (x86_64: MXCSR is 0x1F80 at _start already; arm64: FPCR as bionic left it)
    linux_core.initialized = 1;
    linux_core.main_thread_id = (i32)linux_syscall1(LINUX_SYS_gettid, 0);
#endif
    if (linux_core.arg_count < 1 || linux_core.arg_count > LINUX_ARG_MAX) bmf_panic("linux: argument count out of range (1..1024)");
    const u8* vdso = 0;
    for (const u64* a = linux_core.auxiliary; a && a[0] != 0; a += 2) if (a[0] == LINUX_AT_SYSINFO_EHDR) vdso = (const u8*)a[1];
    // The vDSO names its clock per architecture: x86_64 __vdso_clock_gettime@LINUX_2.6, arm64
    // __kernel_clock_gettime@LINUX_2.6.39 (the kernel's vdso.lds files).
    if (BMF_ARCH_X64) linux_core.vdso_clock = (linux_clock_fn)linux_vdso_symbol(vdso, "__vdso_clock_gettime", "LINUX_2.6");
    else linux_core.vdso_clock = (linux_clock_fn)linux_vdso_symbol(vdso, "__kernel_clock_gettime", "LINUX_2.6.39");
    linux_crash_install();   // linux_crash.c: signal handlers (and, outside the APK, the main thread's alternate stack)
}

bmf_platform_args bmf_platform_get_args(void) {
    BMF_ASSERT(linux_core.initialized);
    bmf_platform_args args = { linux_core.arg_count, linux_core.arg_values };
    return args;
}

// exit_group only: ld.so's destructors (_dl_fini) are never run (docs/decisions.md 2026-12-05).
void bmf_platform_exit(i32 code) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    linux_syscall1(LINUX_SYS_exit_group, code);
    __builtin_unreachable();
}

i32 bmf_platform_exe_dir(char* out, i32 capacity) {
#if defined(BMF_ANDROID_ACTIVITY)
    return android_data_dir(out, capacity);   // the APK: internalDataPath (saves, crash dumps; A-20)
#endif
    static const char self[] = "/proc/self/exe";
    char path[BMF_PLATFORM_PATH_MAX];
    i64 length = linux_syscall4(LINUX_SYS_readlinkat, LINUX_AT_FDCWD, (i64)self, (i64)path, (i64)sizeof path);
    if (length <= 0 || length >= (i64)sizeof path) return 0;
    while (length > 0 && path[length - 1] != '/') length--;   // keep the trailing separator
    if (length == 0 || length + 1 > capacity) return 0;
    bmf_memcpy(out, path, length);
    out[length] = 0;
    return (i32)length;
}

// ---------------------------------------------------------------- stdio
// Writes all bytes to file descriptor `fd`, retrying partial writes and EINTR.
static b32 linux_write_all(i32 fd, const void* data, i64 len) {
    const u8* bytes = (const u8*)data;
    while (len > 0) {
        i64 chunk = len < (1 << 30) ? len : (1 << 30);
        i64 written = linux_syscall3(LINUX_SYS_write, fd, (i64)bytes, chunk);
        if (written == -LINUX_EINTR) continue;
        if (written <= 0) return 0;   // a closed pipe or a full disk: output is lost, as on win32
        bytes += written;
        len -= written;
    }
    return 1;
}

// Standard output and error: file descriptors 1 and 2; in the APK (task 3-32a) logcat instead, where
// an app's descriptors 1 and 2 go nowhere: one log entry per line, tag "bmf", stdout at INFO and
// stderr at WARN (log echo lines, crash lines). Lines are cut at 4000 bytes (logcat keeps about 4 KiB
// per entry); a trailing partial line is logged as it is. Uses only the stack.
static void linux_stdio_out(i32 fd, const char* data, i64 len) {
    if (fd == 1 && linux_control_active() && linux_control_stdout(data, len)) return;   // `--control socket`: to the connection (task 3-35)
#if defined(BMF_ANDROID_ACTIVITY)
    char line[4001];
    i64 at = 0;
    while (at < len) {
        i32 n = 0;
        while (at + n < len && data[at + n] != '\n' && n < 4000) n++;
        bmf_memcpy(line, data + at, n);
        line[n] = 0;
        if (n > 0) __android_log_write(fd == 1 ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, "bmf", line);
        at += n;
        if (at < len && data[at] == '\n') at++;
    }
#else
    linux_write_all(fd, data, len);
#endif
}

void bmf_platform_flush(bmf_stream stream) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    if (linux_core.stdio_len[stream] > 0) linux_stdio_out(stream == BMF_STREAM_STDOUT ? 1 : 2, linux_core.stdio_buffer[stream], linux_core.stdio_len[stream]);
    linux_core.stdio_len[stream] = 0;
}

i32 bmf_platform_stdin_read(void* buffer, i32 capacity) {
    BMF_ASSERT(buffer && capacity > 0);
    if (linux_control_active()) return linux_control_read(buffer, capacity);   // `--control socket` (task 3-35)
    for (;;) {
        i64 got = linux_syscall3(LINUX_SYS_read, 0, (i64)buffer, capacity);
        if (got == -LINUX_EINTR) continue;
        return got < 0 ? -1 : (i32)got;
    }
}

// Line-buffered like win32: complete lines go out at once, the rest waits.
void bmf_platform_write(bmf_stream stream, const char* data, i32 len) {
    BMF_ASSERT(stream == BMF_STREAM_STDOUT || stream == BMF_STREAM_STDERR);
    BMF_ASSERT(linux_core.initialized && bmf_platform_is_main_thread());
    i32 fd = stream == BMF_STREAM_STDOUT ? 1 : 2;
    char* buffer = linux_core.stdio_buffer[stream];
    if (len > LINUX_STDIO_BUFFER - linux_core.stdio_len[stream]) {
        bmf_platform_flush(stream);
        if (len >= LINUX_STDIO_BUFFER) { linux_stdio_out(fd, data, len); return; }
    }
    bmf_memcpy(buffer + linux_core.stdio_len[stream], data, len);
    linux_core.stdio_len[stream] += len;
    i32 last_newline = -1;
    for (i32 i = len - 1; i >= 0; i--) if (data[i] == '\n') { last_newline = linux_core.stdio_len[stream] - len + i; break; }
    if (last_newline < 0) return;
    linux_stdio_out(fd, buffer, last_newline + 1);
    i32 rest = linux_core.stdio_len[stream] - (last_newline + 1);
    bmf_memmove(buffer, buffer + last_newline + 1, rest);
    linux_core.stdio_len[stream] = rest;
}

// ---------------------------------------------------------------- time
// CLOCK_MONOTONIC through the vDSO when the lookup found it (bmf_platform_init), else the system call.
i64 bmf_platform_time_ns(void) {
    linux_timespec now = { 0, 0 };
    if (!linux_core.vdso_clock || linux_core.vdso_clock(LINUX_CLOCK_MONOTONIC, &now) != 0)
        linux_syscall2(LINUX_SYS_clock_gettime, LINUX_CLOCK_MONOTONIC, (i64)&now);
    return now.seconds * 1000000000 + now.nanoseconds;
}

i64 bmf_platform_utc_ns(void) {
    linux_timespec now = { 0, 0 };
    if (!linux_core.vdso_clock || linux_core.vdso_clock(LINUX_CLOCK_REALTIME, &now) != 0)
        linux_syscall2(LINUX_SYS_clock_gettime, LINUX_CLOCK_REALTIME, (i64)&now);
    return now.seconds * 1000000000 + now.nanoseconds;
}

// Any thread (unlike the contract's main-thread rule, which win32's one shared timer needs):
// linux_sleep_any is also used by the crash report's wait.
static void linux_sleep_any(i64 ns) {
    if (ns <= 0) return;
    linux_timespec wait = { ns / 1000000000, ns % 1000000000 };
    linux_timespec rest = { 0, 0 };
    while (linux_syscall4(LINUX_SYS_clock_nanosleep, LINUX_CLOCK_MONOTONIC, 0, (i64)&wait, (i64)&rest) == -LINUX_EINTR) wait = rest;
}

void bmf_platform_sleep_ns(i64 ns) {
    BMF_ASSERT(linux_core.initialized && bmf_platform_is_main_thread());
    linux_sleep_any(ns);
}

// ---------------------------------------------------------------- files (task 3-22a)
// Paths are UTF-8 bytes as the kernel takes them ('\' is an ordinary character on Linux). Every
// call is a raw *at system call relative to the current folder (AT_FDCWD); the aarch64 kernel has
// no open/stat/rename/unlink/mkdir without "at".

// A path as the kernel needs it: NUL-terminated, shorter than BMF_PLATFORM_PATH_MAX. 0 when too long.
// In the APK a relative path is under internalDataPath (task 3-35: an app's working folder is `/`,
// where nothing can be written; `shot x.png` and `record start x.bmfr` land in the app's folder).
static b32 linux_path(const char* path, char* out, i32 capacity) {
    i32 n = bmf_cstr_len(path);
#if defined(BMF_ANDROID_ACTIVITY)
    if (path[0] != '/') {
        i32 folder = android_data_dir(out, capacity);
        if (folder > 0) {
            if (folder + n + 1 > capacity) return 0;
            bmf_memcpy(out + folder, path, n + 1);
            return 1;
        }
    }
#endif
    if (n + 1 > capacity) return 0;
    bmf_memcpy(out, path, n + 1);
    return 1;
}

static bmf_err linux_file_error(i64 result) {
    if (result == -LINUX_ENOENT || result == -LINUX_ENOTDIR) return BMF_ERR_NOT_FOUND;
    if (result == -LINUX_ENAMETOOLONG) return BMF_ERR_RANGE;
    return BMF_ERR_IO;
}

static i64 linux_open(const char* path, i64 flags, i64 mode) {
    for (;;) {
        i64 fd = linux_syscall4(LINUX_SYS_openat, LINUX_AT_FDCWD, (i64)path, flags | LINUX_O_CLOEXEC, mode);
        if (fd != -LINUX_EINTR) return fd;
    }
}

static void linux_close(i64 fd) { linux_syscall1(LINUX_SYS_close, fd); }

bmf_err bmf_platform_file_read(const char* path, bmf_arena* arena, bmf_str* out) {
    out->ptr = 0;
    out->len = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 fd = linux_open(name, LINUX_O_RDONLY, 0);
    if (fd < 0) return linux_file_error(fd);
    linux_stat st;
    i64 result = linux_syscall2(LINUX_SYS_fstat, fd, (i64)&st);
    if (result < 0) { linux_close(fd); return BMF_ERR_IO; }
    i64 size = linux_stat_size(&st);
    if (size >= 0x7FFFFFFF) { linux_close(fd); return BMF_ERR_RANGE; }
    i64 mark = bmf_arena_mark(arena);
    u8* data = (u8*)bmf_arena_push_aligned(arena, size + 1, 16);
    i64 done = 0;
    while (done < size) {
        i64 got = linux_syscall3(LINUX_SYS_read, fd, (i64)(data + done), size - done);
        if (got == -LINUX_EINTR) continue;
        if (got <= 0) break;
        done += got;
    }
    linux_close(fd);
    if (done != size) { bmf_arena_pop_to(arena, mark); return BMF_ERR_IO; }   // shrank or failed meanwhile (or a folder: EISDIR)
    data[size] = 0;
    out->ptr = data;
    out->len = (i32)size;
    return BMF_OK;
}

// MAP_PRIVATE of the file: the view keeps the file's inode alive, so an atomic replace (a rename
// over the path) leaves it unchanged. A file truncated in place would make the view's tail fault
// (SIGBUS); bmf never writes files in place.
bmf_err bmf_platform_file_map(const char* path, bmf_file_map* out) {
    out->data = 0;
    out->size = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 fd = linux_open(name, LINUX_O_RDONLY, 0);
    if (fd < 0) return linux_file_error(fd);
    linux_stat st;
    if (linux_syscall2(LINUX_SYS_fstat, fd, (i64)&st) < 0 || (linux_stat_mode(&st) & LINUX_S_IFMT) == LINUX_S_IFDIR) { linux_close(fd); return BMF_ERR_IO; }
    i64 size = linux_stat_size(&st);
    if (size == 0) { linux_close(fd); return BMF_OK; }   // an empty file maps to nothing (as win32)
    i64 view = linux_syscall6(LINUX_SYS_mmap, 0, size, LINUX_PROT_READ, LINUX_MAP_PRIVATE, fd, 0);
    linux_close(fd);   // the mapping keeps the file referenced
    if (linux_failed(view)) return BMF_ERR_IO;
    out->data = (const u8*)view;
    out->size = size;
    return BMF_OK;
}

void bmf_platform_file_unmap(bmf_file_map* map) {
    if (map->data) linux_syscall2(LINUX_SYS_munmap, (i64)map->data, map->size);
    map->data = 0;
    map->size = 0;
}

bmf_err bmf_platform_file_write_atomic(const char* path, const void* data, i64 size) {
    const void* parts[1] = { data };
    i64 sizes[1] = { size };
    return bmf_platform_file_write_atomic_parts(path, parts, sizes, 1);
}

// The data goes to "<path>.<pid>-<tid>.tmp" in the same folder (a rename across file systems is
// not atomic), which renameat2 then moves over `path` in one step: readers (and mappings) see the
// old file or the new one. Unlike Windows no reader can block the rename, so there is no retry.
bmf_err bmf_platform_file_write_atomic_parts(const char* path, const void* const* parts, const i64* sizes, i32 count) {
    char target[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, target, BMF_PLATFORM_PATH_MAX - 40)) return BMF_ERR_RANGE;   // room for the temp suffix
    char temp[BMF_PLATFORM_PATH_MAX];
    i32 n = bmf_cstr_len(target);
    bmf_memcpy(temp, target, n);
    bmf_fmt_buf(temp + n, (i32)sizeof temp - n, ".%i-%i.tmp", (i32)linux_syscall1(LINUX_SYS_getpid, 0), (i32)linux_syscall1(LINUX_SYS_gettid, 0));
    i64 fd = linux_open(temp, LINUX_O_WRONLY | LINUX_O_CREAT | LINUX_O_TRUNC, 0666);   // the umask applies
    if (fd < 0) return linux_file_error(fd);
    b32 complete = 1;
    for (i32 p = 0; p < count && complete; p++) complete = linux_write_all((i32)fd, parts[p], sizes[p]);
    linux_close(fd);
    if (!complete) { linux_syscall3(LINUX_SYS_unlinkat, LINUX_AT_FDCWD, (i64)temp, 0); return BMF_ERR_IO; }
    i64 renamed = linux_syscall5(LINUX_SYS_renameat2, LINUX_AT_FDCWD, (i64)temp, LINUX_AT_FDCWD, (i64)target, 0);
    if (renamed == 0) return BMF_OK;
    linux_syscall3(LINUX_SYS_unlinkat, LINUX_AT_FDCWD, (i64)temp, 0);
    return linux_file_error(renamed);
}

bmf_err bmf_platform_dir_create(const char* path) {
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 result = linux_syscall3(LINUX_SYS_mkdirat, LINUX_AT_FDCWD, (i64)name, 0777);   // the umask applies
    if (result == 0 || result == -LINUX_EEXIST) return BMF_OK;
    return linux_file_error(result);
}

// 1 when a sorts after b (unsigned byte order).
static b32 linux_name_after(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a > (u8)*b;
}

// Two passes over getdents64 (count entries and name bytes, rewind, fill), then the insertion sort
// of win32. Entries whose type the file system does not report (DT_UNKNOWN) are asked with
// newfstatat relative to the open folder.
bmf_err bmf_platform_dir_list(const char* path, bmf_arena* arena, bmf_dir_entry** entries, i32* count) {
    *entries = 0;
    *count = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 fd = linux_open(name, LINUX_O_RDONLY | LINUX_O_DIRECTORY, 0);
    if (fd < 0) return linux_file_error(fd);
    i64 mark = bmf_arena_mark(arena);
    i32 total = 0;
    i64 name_bytes = 0;
    u8 records[8192];   // linux_dirent64 records
    for (i32 pass = 0; pass < 2; pass++) {
        if (pass == 1 && linux_syscall3(LINUX_SYS_lseek, fd, 0, 0) != 0) { linux_close(fd); bmf_arena_pop_to(arena, mark); return BMF_ERR_IO; }
        bmf_dir_entry* list = pass == 1 ? (bmf_dir_entry*)bmf_arena_push(arena, (i64)(total > 0 ? total : 1) * (i64)sizeof(bmf_dir_entry)) : 0;
        char* names = pass == 1 ? (char*)bmf_arena_push(arena, name_bytes > 0 ? name_bytes : 1) : 0;
        i32 n = 0;
        i64 used = 0;
        for (;;) {
            i64 got = linux_syscall3(LINUX_SYS_getdents64, fd, (i64)records, (i64)sizeof records);
            if (got == -LINUX_EINTR) continue;
            if (got < 0) { linux_close(fd); bmf_arena_pop_to(arena, mark); return BMF_ERR_IO; }
            if (got == 0) break;
            for (i64 at = 0; at < got;) {
                const u8* record = records + at;
                at += linux_read_u16(record + 16);   // d_reclen
                u8 type = record[18];
                const char* entry = (const char*)(record + 19);
                if (entry[0] == '.' && (entry[1] == 0 || (entry[1] == '.' && entry[2] == 0))) continue;
                i32 bytes = bmf_cstr_len(entry);
                if (pass == 0) {
                    total++;
                    name_bytes += bytes + 1;
                } else if (n < total && used + bytes + 1 <= name_bytes) {
                    b32 is_dir = type == LINUX_DT_DIR;
                    if (type == LINUX_DT_UNKNOWN) {
                        linux_stat st;
                        is_dir = linux_syscall4(LINUX_SYS_newfstatat, fd, (i64)entry, (i64)&st, 0) == 0 && (linux_stat_mode(&st) & LINUX_S_IFMT) == LINUX_S_IFDIR;
                    }
                    bmf_memcpy(names + used, entry, bytes + 1);
                    list[n].name = names + used;
                    list[n].is_dir = is_dir;
                    used += bytes + 1;
                    n++;
                }
            }
        }
        if (pass == 1) {
            for (i32 i = 1; i < n; i++) {   // insertion sort by name, byte order
                bmf_dir_entry key = list[i];
                i32 j = i - 1;
                while (j >= 0 && linux_name_after(list[j].name, key.name)) { list[j + 1] = list[j]; j--; }
                list[j + 1] = key;
            }
            *entries = list;
            *count = n;
        }
    }
    linux_close(fd);
    return BMF_OK;
}

bmf_err bmf_platform_file_delete(const char* path) {
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    i64 result = linux_syscall3(LINUX_SYS_unlinkat, LINUX_AT_FDCWD, (i64)name, 0);
    return result == 0 ? BMF_OK : linux_file_error(result);
}

// `modified` is the modification time in nanoseconds since 1970 (st_mtim).
bmf_err bmf_platform_file_info(const char* path, bmf_file_info* out) {
    out->size = -1;
    out->modified = 0;
    char name[BMF_PLATFORM_PATH_MAX];
    if (!linux_path(path, name, BMF_PLATFORM_PATH_MAX)) return BMF_ERR_RANGE;
    linux_stat st;
    i64 result = linux_syscall4(LINUX_SYS_newfstatat, LINUX_AT_FDCWD, (i64)name, (i64)&st, 0);
    if (result != 0) return linux_file_error(result);
    linux_timespec modified = linux_stat_mtime(&st);
    out->size = linux_stat_size(&st);
    out->modified = (u64)modified.seconds * 1000000000ull + (u64)modified.nanoseconds;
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

// ---------------------------------------------------------------- the save store (task 1B-51)
// <exe folder>/save/<key>.sav, as win32 (A-20: Linux keeps the exe folder).
static b32 linux_store_path(const char* key, char* out, i32 capacity, b32 create_dir) {
    i32 n = bmf_platform_exe_dir(out, capacity - 16);
    if (n <= 0) return 0;
    i32 used = n + bmf_fmt_buf(out + n, capacity - n, "save");
    if (create_dir) bmf_platform_dir_create(out);
    return bmf_fmt_buf(out + used, capacity - used, "/%s.sav", key) < capacity - used;
}

i32 bmf_platform_store_read(const char* key, void* out, i32 capacity) {
    char path[BMF_PLATFORM_PATH_MAX];
    if (!linux_store_path(key, path, (i32)sizeof path, 0)) return 0;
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
    if (!linux_store_path(key, path, (i32)sizeof path, 1)) return 0;
    return bmf_platform_file_write_atomic(path, data, size) == BMF_OK;
}

// ---------------------------------------------------------------- dynamic libraries
bmf_library bmf_platform_library_load(const char* path) { return dlopen(path, LINUX_RTLD_NOW); }
void* bmf_platform_library_symbol(bmf_library library, const char* name) { return library ? dlsym(library, name) : 0; }
// Libraries stay loaded: dlclose is not in the allowed libc calls (A-16), and hot reload loads
// each new game.so under a new name (src/core/core.c).
void bmf_platform_library_unload(bmf_library library) { (void)library; }

// ---------------------------------------------------------------- futex and semaphore
void bmf_platform_futex_wait(i32* address, i32 expected) {
    linux_syscall4(LINUX_SYS_futex, (i64)address, LINUX_FUTEX_WAIT_PRIVATE, expected, 0);   // EAGAIN, EINTR: the caller re-checks
}
void bmf_platform_futex_wake_one(i32* address) { linux_syscall3(LINUX_SYS_futex, (i64)address, LINUX_FUTEX_WAKE_PRIVATE, 1); }
void bmf_platform_futex_wake_all(i32* address) { linux_syscall3(LINUX_SYS_futex, (i64)address, LINUX_FUTEX_WAKE_PRIVATE, 0x7FFFFFFF); }

// win32's algorithm (its lost-wakeup argument is above bmf_semaphore_signal in win32_core.c).
// FUTEX_WAIT compares the word inside the kernel, so the argument holds the same way here.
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

b32 bmf_platform_is_main_thread(void) { return (i32)linux_syscall1(LINUX_SYS_gettid, 0) == linux_core.main_thread_id; }

// ---------------------------------------------------------------- threads (task 3-22b)
// pthread_create with an explicit stack size (glibc then owns the stack and the TCB, which only
// pthread_join can free). A starting thread gets its function, argument and name through one of
// 64 slots (as win32) and frees the slot before user code. The trampoline sets MXCSR first: a
// Linux thread inherits its creator's MXCSR (spike 3-20: 0x9FC0 came through), unlike Windows.
static struct {
    i32 in_use;   // 0 free, 1 claimed (atomic)
    bmf_thread_fn fn;
    void* user;
    char name[16];   // the kernel keeps 15 bytes of a thread name
} linux_thread_slots[BMF_THREAD_MAX_STARTING];

static void* linux_thread_main(void* parameter) {
    bmf_fpu_setup();   // D-37 rule 10: before any user code
    i32 slot = (i32)(i64)parameter;
    bmf_thread_fn fn = linux_thread_slots[slot].fn;
    void* user = linux_thread_slots[slot].user;
    char name[16];
    bmf_memcpy(name, linux_thread_slots[slot].name, sizeof name);
    bmf_atomic_store_i32(&linux_thread_slots[slot].in_use, 0);
    if (name[0]) linux_syscall2(LINUX_SYS_prctl, LINUX_PR_SET_NAME, (i64)name);
    // The alternate signal stack: a stack overflow on this thread can still be reported (linux_crash.c).
    i64 stack = linux_syscall6(LINUX_SYS_mmap, 0, LINUX_ALT_STACK, LINUX_PROT_READ | LINUX_PROT_WRITE, LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS, -1, 0);
    if (linux_failed(stack)) bmf_panic("linux: no memory for a thread's signal stack");
    linux_crash_thread_begin((void*)stack);
    fn(user);
    linux_crash_thread_end((void*)stack);
    return 0;
}

bmf_thread bmf_platform_thread_start(bmf_thread_fn fn, void* user, i64 stack_size, const char* name) {
    BMF_ASSERT(fn && stack_size >= 64 * 1024);
    i32 slot = -1;
    for (i32 i = 0; i < BMF_THREAD_MAX_STARTING && slot < 0; i++)
        if (bmf_atomic_cas_i32(&linux_thread_slots[i].in_use, 0, 1)) slot = i;
    if (slot < 0) bmf_panic("bmf_platform_thread_start: more than 64 threads starting at once");
    linux_thread_slots[slot].fn = fn;
    linux_thread_slots[slot].user = user;
    i32 n = 0;
    for (; name && name[n] && n < 15; n++) linux_thread_slots[slot].name[n] = name[n];
    linux_thread_slots[slot].name[n] = 0;
    // The slot fields are published by pthread_create (the clone system call orders them) before the thread runs.
    linux_pthread_attr attr;
    bmf_memset(&attr, 0, sizeof attr);
    u64 handle = 0;
    if (pthread_attr_init(&attr) != 0 || pthread_attr_setstacksize(&attr, (u64)stack_size) != 0 ||
        pthread_create(&handle, &attr, linux_thread_main, (void*)(i64)slot) != 0) bmf_panic("pthread_create failed");
    pthread_attr_destroy(&attr);
    bmf_thread thread = { (void*)handle };
    return thread;
}

void bmf_platform_thread_join(bmf_thread* thread) {
    BMF_ASSERT(thread->handle);
    if (pthread_join((u64)thread->handle, 0) != 0) bmf_panic("pthread_join failed");
    thread->handle = 0;
}

// The CPUs this process may run on (sched_getaffinity: honors taskset and cgroup CPU sets).
i32 bmf_platform_cpu_count(void) {
    u64 mask[16];   // 1024 CPUs
    bmf_memset(mask, 0, sizeof mask);
    i64 bytes = linux_syscall3(LINUX_SYS_sched_getaffinity, 0, (i64)sizeof mask, (i64)mask);
    if (bytes <= 0) return 1;
    i32 count = 0;
    for (i32 i = 0; i < 16; i++) count += __builtin_popcountll(mask[i]);
    return count > 0 ? count : 1;
}
