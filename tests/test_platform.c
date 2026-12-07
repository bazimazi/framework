// Tests for src/platform/platform.h on win32 (task 1A-11) and Linux (task 3-22): command-line
// splitting (win32) or the start data (Linux), file round trips, atomic write, file-change
// polling, threads with atomics, futex semaphore, FPU state in spawned threads, time and sleep,
// buffered stdio, library loading; on Linux also the vDSO clock and the signal handlers.
// Temporary files go next to the runner exe and are deleted by the test that made them.

// Full path "<exe dir><name>" into out.
static void platform_test_path(char* out, i32 capacity, const char* name) {
    i32 n = bmf_platform_exe_dir(out, capacity);
    bmf_fmt_buf(out + n, capacity - n, "%s", name);
}

// ---------------------------------------------------------------- command line
#if BMF_OS_WINDOWS
static void test_platform_command_line_split(bmf_test* t) {
    // Expected results follow the Universal CRT (the same rules as CommandLineToArgvW for
    // arguments after the first). Each expected list is '|'-separated.
    static const struct { const WCHAR* line; const char* expected; } cases[] = {
        { u"prog.exe", "prog.exe" },
        { u"prog.exe a b  c", "prog.exe|a|b|c" },
        { u"prog.exe\ta\t\tb   ", "prog.exe|a|b" },
        { u"\"C:\\Program Files\\x.exe\" --flag", "C:\\Program Files\\x.exe|--flag" },
        { u"C:\\dir\\x.exe \"a b\" c", "C:\\dir\\x.exe|a b|c" },
        { u"p \"a\\\"b\"", "p|a\"b" },                       // \" inside quotes: literal quote
        { u"p a\\\\\"b c\"", "p|a\\b c" },                   // 2 backslashes + quote: 1 backslash, quote opens
        { u"p a\\\\\\\"b", "p|a\\\"b" },                     // 3 backslashes + quote: 1 backslash + literal quote
        { u"p a\\b\\\\c", "p|a\\b\\\\c" },                   // backslashes without a quote stay literal
        { u"p \"a\"\"b\"", "p|a\"b" },                       // "" inside quotes: literal quote
        { u"p \"\" x", "p||x" },                             // empty quoted argument
        { u"p \"ab", "p|ab" },                               // unterminated quote runs to the end
        { u"p a\"b c\"d", "p|ab cd" },                       // quotes in the middle of an argument
        { u"p \x00e9\x4e2d \xd83d\xde00", "p|\xc3\xa9\xe4\xb8\xad|\xf0\x9f\x98\x80" },   // UTF-16 to UTF-8, surrogate pair
        { u"p \xd800x", "p|\xef\xbf\xbdx" },                 // unpaired surrogate becomes U+FFFD
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        char bytes[256];
        const char* argv[16];
        i32 count = bmf_win32_split_command_line(cases[c].line, bytes, (i32)sizeof bytes, argv, 16);
        char joined[256];
        i32 len = 0;
        for (i32 i = 0; i < count; i++) len += bmf_fmt_buf(joined + len, (i32)sizeof joined - len, i ? "|%s" : "%s", argv[i]);
        joined[len] = 0;
        char message[512];
        bmf_fmt_buf(message, (i32)sizeof message, "case %i: got [%s], expected [%s]", c, joined, cases[c].expected);
        bmf_check(t, count > 0 && bmf_cstr_eq(joined, cases[c].expected), __FILE__, __LINE__, message);
    }
    // Capacity overflow reports -1 instead of writing out of bounds.
    char small[8];
    const char* argv[4];
    bmf_check_eq_i64(t, bmf_win32_split_command_line(u"p abcdefghij", small, 8, argv, 4), -1, __FILE__, __LINE__, "bytes overflow");
    char bytes[64];
    bmf_check_eq_i64(t, bmf_win32_split_command_line(u"p a b c d e", bytes, 64, argv, 4), -1, __FILE__, __LINE__, "argv overflow");

    // The runner's own arguments came through the same function.
    bmf_platform_args args = bmf_platform_get_args();
    bmf_check(t, args.count >= 1 && bmf_str_ends_with(bmf_str_from_cstr(args.values[0]), bmf_str_from_cstr("test.exe")),
              __FILE__, __LINE__, "argv[0] is test.exe");
}
#endif

#if BMF_OS_LINUX || BMF_OS_ANDROID
// The start data _start read from the initial stack (task 3-21) and what bmf_platform_init found
// in it (task 3-22): arguments, environment, the auxiliary vector's vDSO, the exe folder.
static void test_platform_linux_start(bmf_test* t) {
    bmf_platform_args args = bmf_platform_get_args();
    bmf_check(t, args.count >= 1 && args.values[args.count] == 0, __FILE__, __LINE__, "argv ends with a null pointer");
    bmf_check(t, bmf_str_ends_with(bmf_str_from_cstr(args.values[0]), bmf_str_from_cstr("test")) ||
                 bmf_cstr_eq(args.values[0], "/proc/self/exe"), __FILE__, __LINE__, args.values[0]);
    i32 environment = 0;
    b32 has_path = 0;
    for (const char* const* e = linux_core.environment; *e; e++) { environment++; has_path |= bmf_str_starts_with(bmf_str_from_cstr(*e), bmf_str_from_cstr("PATH=")); }
    bmf_check(t, environment > 0 && has_path, __FILE__, __LINE__, "the environment follows argv (PATH is in it)");
    i32 auxiliary = 0;
    b32 page_size = 0;
    for (const u64* a = linux_core.auxiliary; a[0] != 0; a += 2) { auxiliary++; page_size |= a[0] == 6 && a[1] == 4096; }   // AT_PAGESZ
    bmf_check(t, auxiliary >= 10 && page_size, __FILE__, __LINE__, "the auxiliary vector follows the environment (AT_PAGESZ 4096)");
    char dir[BMF_PLATFORM_PATH_MAX];
    i32 n = bmf_platform_exe_dir(dir, (i32)sizeof dir);
    bmf_check(t, n > 1 && dir[0] == '/' && dir[n - 1] == '/' && dir[n] == 0, __FILE__, __LINE__, dir);
    bmf_check_eq_i64(t, bmf_platform_exe_dir(dir, 4), 0, __FILE__, __LINE__, "a folder that does not fit gives 0");
    bmf_check(t, bmf_platform_cpu_count() >= 1 && bmf_platform_is_main_thread(), __FILE__, __LINE__, "cpu count, main thread");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i arguments, %i environment strings, %i auxiliary entries, %i CPUs", args.count, environment, auxiliary, bmf_platform_cpu_count());
    bmf_test_note(t, note);
}

// The vDSO clock (task 3-22a): the lookup must find __vdso_clock_gettime (every x86_64 kernel
// maps it; a lookup that failed would fall back to the system call silently, 7 times slower), and
// it must agree with the system call. The note has both costs per call.
// arm64 (the Android runner, task 3-32a): __kernel_clock_gettime@LINUX_2.6.39; when the vDSO is of
// another architecture (an emulator image's binary translation), the lookup must refuse it.
static void test_platform_linux_clock(bmf_test* t) {
    const u8* vdso = 0;
    for (const u64* a = linux_core.auxiliary; a && a[0] != 0; a += 2) if (a[0] == LINUX_AT_SYSINFO_EHDR) vdso = (const u8*)a[1];
    u16 machine = 0;
    if (vdso) bmf_memcpy(&machine, vdso + 18, 2);
    b32 native = machine == (BMF_ARCH_X64 ? 62 : 183);
    if (native) bmf_check(t, linux_core.vdso_clock != 0, __FILE__, __LINE__, BMF_ARCH_X64 ? "__vdso_clock_gettime@LINUX_2.6 found in the vDSO" : "__kernel_clock_gettime@LINUX_2.6.39 found in the vDSO");
    else bmf_check(t, linux_core.vdso_clock == 0, __FILE__, __LINE__, "a vDSO of another architecture is not used");
    linux_timespec by_call = { 0, 0 };
    linux_syscall2(LINUX_SYS_clock_gettime, LINUX_CLOCK_MONOTONIC, (i64)&by_call);
    i64 vdso_now = bmf_platform_time_ns();
    i64 call_now = by_call.seconds * 1000000000 + by_call.nanoseconds;
    bmf_check(t, vdso_now >= call_now && vdso_now - call_now < 100000000, __FILE__, __LINE__, "the vDSO and the system call read the same clock");
    i64 utc = bmf_platform_utc_ns();
    bmf_check(t, utc > 1700000000ll * 1000000000ll, __FILE__, __LINE__, "UTC after 2023");
    enum { CALLS = 1000000 };
    i64 start = bmf_platform_time_ns();
    i64 sink = 0;
    for (i32 i = 0; i < CALLS; i++) sink += bmf_platform_time_ns();
    i64 vdso_ns = bmf_platform_time_ns() - start;
    start = bmf_platform_time_ns();
    for (i32 i = 0; i < CALLS / 10; i++) {
        linux_timespec now = { 0, 0 };
        linux_syscall2(LINUX_SYS_clock_gettime, LINUX_CLOCK_MONOTONIC, (i64)&now);
        sink += now.nanoseconds;
    }
    i64 call_ns = (bmf_platform_time_ns() - start) * 10;
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "time_ns: vDSO %i.%i ns/call, system call %i.%i ns/call (sink %i)",
                (i32)(vdso_ns / CALLS), (i32)(vdso_ns * 10 / CALLS % 10), (i32)(call_ns / CALLS), (i32)(call_ns * 10 / CALLS % 10), (i32)(sink & 1));
    bmf_test_note(t, note);
}

// Signals (task 3-22b): every crash signal reads back with our handler, flags and restorer, the
// main thread has its alternate stack, and a handler that returns resumes the interrupted code
// through our restorer (x86_64 needs one; a wrong one crashes here).
static i32 platform_signal_count;
static void platform_signal_handler(i32 signal, void* info, void* context) {
    (void)info; (void)context;
    platform_signal_count += signal == LINUX_SIGUSR1;
}

static void test_platform_linux_signals(bmf_test* t) {
    bmf_check_eq_i64(t, linux_crash.installed, 5, __FILE__, __LINE__, "five crash signals installed");
    for (i32 i = 0; i < 5; i++) {
        linux_sigaction current;
        bmf_memset(&current, 0, sizeof current);
        linux_syscall4(LINUX_SYS_rt_sigaction, LINUX_CRASH_SIGNALS[i], 0, (i64)&current, 8);
#if BMF_ARCH_X64
        b32 restorer = current.restorer == (void*)linux_restorer && (current.flags & LINUX_SA_RESTORER);
#else
        b32 restorer = 1;   // arm64 (the Android runner): no restorer, the kernel returns through the vDSO
#endif
        bmf_check(t, current.handler == (void*)linux_crash_handler && restorer &&
                     (current.flags & (LINUX_SA_SIGINFO | LINUX_SA_ONSTACK)) == (LINUX_SA_SIGINFO | LINUX_SA_ONSTACK),
                  __FILE__, __LINE__, linux_signal_name(LINUX_CRASH_SIGNALS[i]));
    }
    linux_stack alt;
    bmf_memset(&alt, 0, sizeof alt);
    linux_syscall2(LINUX_SYS_sigaltstack, 0, (i64)&alt);
    bmf_check(t, alt.base == (void*)linux_crash_main_stack && alt.size == LINUX_ALT_STACK && alt.flags == 0, __FILE__, __LINE__, "the main thread's alternate signal stack");
    platform_signal_count = 0;
    bmf_check_eq_i64(t, linux_signal_set(LINUX_SIGUSR1, platform_signal_handler), 0, __FILE__, __LINE__, "install a returning handler");
    i64 pid = linux_syscall1(LINUX_SYS_getpid, 0), tid = linux_syscall1(LINUX_SYS_gettid, 0);
    for (i32 i = 0; i < 3; i++) linux_syscall3(LINUX_SYS_tgkill, pid, tid, LINUX_SIGUSR1);   // delivered before tgkill returns
    linux_signal_set(LINUX_SIGUSR1, 0);
    bmf_check_eq_i64(t, platform_signal_count, 3, __FILE__, __LINE__, "three signals handled, each resumed through linux_restorer");
}
#endif

// ---------------------------------------------------------------- files
static void test_platform_file_roundtrip(bmf_test* t) {
    char path[1024];
    platform_test_path(path, (i32)sizeof path, "platform_roundtrip.tmp");
    static u8 data[100000];   // static: Apple builds refuse frames over 32 KiB (task 3-42)
    for (i32 i = 0; i < (i32)sizeof data; i++) data[i] = (u8)(i * 31 + (i >> 8));
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, data, sizeof data), BMF_OK, __FILE__, __LINE__, "write");

    bmf_file_info info;
    bmf_check_eq_i64(t, bmf_platform_file_info(path, &info), BMF_OK, __FILE__, __LINE__, "info");
    bmf_check_eq_i64(t, info.size, (i64)sizeof data, __FILE__, __LINE__, "info size");
    bmf_check(t, info.modified != 0, __FILE__, __LINE__, "info modified time");

    bmf_arena arena = memory_test_arena(1 << 20);
    bmf_str read;
    bmf_check_eq_i64(t, bmf_platform_file_read(path, &arena, &read), BMF_OK, __FILE__, __LINE__, "read");
    bmf_check_eq_i64(t, read.len, (i64)sizeof data, __FILE__, __LINE__, "read size");
    bmf_check_eq_mem(t, read.ptr, data, sizeof data, __FILE__, __LINE__, "read content");
    bmf_check_eq_i64(t, read.ptr[read.len], 0, __FILE__, __LINE__, "read adds a NUL");
    bmf_check_eq_u64(t, (u64)read.ptr & 15, 0, __FILE__, __LINE__, "read is 16-byte aligned");

    bmf_file_map map;
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &map), BMF_OK, __FILE__, __LINE__, "map");
    bmf_check_eq_i64(t, map.size, (i64)sizeof data, __FILE__, __LINE__, "map size");
    bmf_check_eq_mem(t, map.data, data, sizeof data, __FILE__, __LINE__, "map content");
    bmf_platform_file_unmap(&map);
    bmf_check(t, map.data == 0 && map.size == 0, __FILE__, __LINE__, "unmap clears");

    // Empty file: read gives an empty string, map gives no data.
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, 0, 0), BMF_OK, __FILE__, __LINE__, "write empty");
    bmf_check_eq_i64(t, bmf_platform_file_read(path, &arena, &read), BMF_OK, __FILE__, __LINE__, "read empty");
    bmf_check_eq_i64(t, read.len, 0, __FILE__, __LINE__, "read empty size");
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &map), BMF_OK, __FILE__, __LINE__, "map empty");
    bmf_check(t, map.data == 0 && map.size == 0, __FILE__, __LINE__, "map empty is null");
    bmf_platform_file_unmap(&map);

    // Missing file: every call reports NOT_FOUND and allocates nothing.
    bmf_check_eq_i64(t, bmf_platform_file_delete(path), BMF_OK, __FILE__, __LINE__, "delete");
    i64 mark = bmf_arena_mark(&arena);
    bmf_check_eq_i64(t, bmf_platform_file_read(path, &arena, &read), BMF_ERR_NOT_FOUND, __FILE__, __LINE__, "read missing");
    bmf_check_eq_i64(t, bmf_arena_mark(&arena), mark, __FILE__, __LINE__, "failed read frees");
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &map), BMF_ERR_NOT_FOUND, __FILE__, __LINE__, "map missing");
    bmf_check_eq_i64(t, bmf_platform_file_info(path, &info), BMF_ERR_NOT_FOUND, __FILE__, __LINE__, "info missing");
    bmf_check_eq_i64(t, info.size, -1, __FILE__, __LINE__, "info missing size");
    bmf_check_eq_i64(t, bmf_platform_file_delete(path), BMF_ERR_NOT_FOUND, __FILE__, __LINE__, "delete missing");
    char no_dir[1024];
    platform_test_path(no_dir, (i32)sizeof no_dir, "no_such_folder/x.tmp");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(no_dir, data, 10), BMF_ERR_NOT_FOUND, __FILE__, __LINE__, "write into missing folder");

    // Non-ASCII file names go through UTF-16.
    char unicode[1024];
    platform_test_path(unicode, (i32)sizeof unicode, "platform_\xc3\xa9\xe4\xb8\xad\xf0\x9f\x98\x80.tmp");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(unicode, "x", 1), BMF_OK, __FILE__, __LINE__, "write unicode name");
    bmf_check_eq_i64(t, bmf_platform_file_info(unicode, &info), BMF_OK, __FILE__, __LINE__, "info unicode name");
    bmf_check_eq_i64(t, bmf_platform_file_delete(unicode), BMF_OK, __FILE__, __LINE__, "delete unicode name");
}

// Counts files matching "<exe dir>platform_atomic.tmp.*.tmp" (leftover temp files).
#if BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS
static i32 platform_count_temp_files(void) {
    char dir[1024];
    bmf_platform_exe_dir(dir, (i32)sizeof dir);
    bmf_arena arena = memory_test_arena(1 << 20);
    bmf_dir_entry* entries = 0;
    i32 entry_count = 0, count = 0;
    bmf_platform_dir_list(dir, &arena, &entries, &entry_count);
    for (i32 i = 0; i < entry_count; i++)
        count += bmf_str_starts_with(bmf_str_from_cstr(entries[i].name), bmf_str_from_cstr("platform_atomic.tmp.")) &&
                 bmf_str_ends_with(bmf_str_from_cstr(entries[i].name), bmf_str_from_cstr(".tmp"));
    return count;
}
#else
static i32 platform_count_temp_files(void) {
    char pattern[1024];
    platform_test_path(pattern, (i32)sizeof pattern, "platform_atomic.tmp.*.tmp");
    WCHAR wide[1024];
    i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(pattern), wide, 1023);
    wide[n] = 0;
    WIN32_FIND_DATAW found;
    HANDLE find = FindFirstFileW(wide, &found);
    if (find == WIN32_INVALID_HANDLE_VALUE) return 0;
    i32 count = 1;
    while (FindNextFileW(find, &found)) count++;
    FindClose(find);
    return count;
}
#endif

static void test_platform_atomic_write(bmf_test* t) {
    char path[1024];
    platform_test_path(path, (i32)sizeof path, "platform_atomic.tmp");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, "old contents", 12), BMF_OK, __FILE__, __LINE__, "write old");

    // A reader that has the old file mapped keeps seeing the old bytes; the replace still succeeds.
    bmf_file_map old_map;
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &old_map), BMF_OK, __FILE__, __LINE__, "map old");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, "new", 3), BMF_OK, __FILE__, __LINE__, "replace while mapped");
    bmf_check_eq_mem(t, old_map.data, "old contents", 12, __FILE__, __LINE__, "old view unchanged");
    bmf_platform_file_unmap(&old_map);

    bmf_arena arena = memory_test_arena(1 << 20);
    bmf_str read;
    bmf_check_eq_i64(t, bmf_platform_file_read(path, &arena, &read), BMF_OK, __FILE__, __LINE__, "read new");
    bmf_check(t, bmf_str_eq(read, bmf_str_from_cstr("new")), __FILE__, __LINE__, "new contents");

#if BMF_OS_WINDOWS
    // A destination held open without delete sharing cannot be replaced: IO error, old file intact,
    // temp file removed.
    WCHAR wide[1024];
    i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(path), wide, 1023);
    wide[n] = 0;
    HANDLE locked = CreateFileW(wide, (u32)WIN32_GENERIC_READ, WIN32_FILE_SHARE_READ, 0, WIN32_OPEN_EXISTING, WIN32_FILE_ATTRIBUTE_NORMAL, 0);
    bmf_check(t, locked != WIN32_INVALID_HANDLE_VALUE, __FILE__, __LINE__, "lock destination");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, "blocked", 7), BMF_ERR_IO, __FILE__, __LINE__, "replace locked file");
    CloseHandle(locked);
#elif BMF_OS_MACOS
    // macOS (task 3-42): as Linux, no reader blocks a rename; a folder in the destination's place
    // does, after the data went to the temp file, which must be removed.
    char folder[1024];
    platform_test_path(folder, (i32)sizeof folder, "platform_atomic.tmp.dir");
    bmf_check_eq_i64(t, bmf_platform_dir_create(folder), BMF_OK, __FILE__, __LINE__, "a folder");
    bmf_check_eq_i64(t, bmf_platform_dir_create(folder), BMF_OK, __FILE__, __LINE__, "a folder that exists already is fine");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(folder, "blocked", 7), BMF_ERR_IO, __FILE__, __LINE__, "replace a folder");
    extern i32 rmdir(const char* path);   // test-runner only (apple_imports.txt)
    bmf_check_eq_i64(t, rmdir(folder), 0, __FILE__, __LINE__, "remove the folder");
#else
    // Linux: no reader blocks a rename; a folder in the destination's place does (EISDIR), after
    // the data went to the temp file, which must be removed.
    char folder[1024];
    platform_test_path(folder, (i32)sizeof folder, "platform_atomic.tmp.dir");
    bmf_check_eq_i64(t, bmf_platform_dir_create(folder), BMF_OK, __FILE__, __LINE__, "a folder");
    bmf_check_eq_i64(t, bmf_platform_dir_create(folder), BMF_OK, __FILE__, __LINE__, "a folder that exists already is fine");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(folder, "blocked", 7), BMF_ERR_IO, __FILE__, __LINE__, "replace a folder");
    bmf_check_eq_i64(t, linux_syscall3(LINUX_SYS_unlinkat, LINUX_AT_FDCWD, (i64)folder, LINUX_AT_REMOVEDIR), 0, __FILE__, __LINE__, "remove the folder");
#endif
    bmf_check_eq_i64(t, platform_count_temp_files(), 0, __FILE__, __LINE__, "no temp file left after failure");
    bmf_check_eq_i64(t, bmf_platform_file_read(path, &arena, &read), BMF_OK, __FILE__, __LINE__, "read after failed replace");
    bmf_check(t, bmf_str_eq(read, bmf_str_from_cstr("new")), __FILE__, __LINE__, "contents intact after failed replace");

    // Many replaces in a row: always complete contents, no temp files.
    char text[64];
    char failure[128] = "";
    for (i32 i = 0; i < 200 && !failure[0]; i++) {
        i32 len = bmf_fmt_buf(text, (i32)sizeof text, "generation %i with some padding %i", i, i * 7);
        bmf_err err = bmf_platform_file_write_atomic(path, text, len);
        if (err != BMF_OK) { bmf_fmt_buf(failure, (i32)sizeof failure, "replace %i: write error %i", i, (i32)err); break; }
        bmf_arena_reset(&arena);
        err = bmf_platform_file_read(path, &arena, &read);
        if (err != BMF_OK) bmf_fmt_buf(failure, (i32)sizeof failure, "replace %i: read error %i", i, (i32)err);
        else if (!bmf_str_eq(read, bmf_str_make(text, len))) bmf_fmt_buf(failure, (i32)sizeof failure, "replace %i: contents differ", i);
    }
    bmf_check(t, failure[0] == 0, __FILE__, __LINE__, failure[0] ? failure : "200 replaces read back complete");
    bmf_check_eq_i64(t, platform_count_temp_files(), 0, __FILE__, __LINE__, "no temp files left");
    bmf_platform_file_delete(path);
}

static void test_platform_file_watch(bmf_test* t) {
    char path[1024];
    platform_test_path(path, (i32)sizeof path, "platform_watch.tmp");
    bmf_platform_file_delete(path);
    i64 now = 1000000000;   // the watch takes time as input, so the test controls it
    i64 interval = (i64)BMF_FILE_WATCH_INTERVAL_MS * 1000000;
    bmf_file_watch watch;
    bmf_platform_file_watch_init(&watch, path, now);
    bmf_check_eq_i64(t, watch.last.size, -1, __FILE__, __LINE__, "missing file at init");

    bmf_platform_file_write_atomic(path, "1", 1);
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + interval - 1), 0, __FILE__, __LINE__, "no check inside the interval");
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + interval), 1, __FILE__, __LINE__, "file appeared");
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + 2 * interval), 0, __FILE__, __LINE__, "reported once");

    // Same size, new write time: compare against an explicitly older write time so the test does
    // not depend on the file system's timestamp granularity.
    watch.last.modified -= 1;
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + 3 * interval), 1, __FILE__, __LINE__, "write time change");
    bmf_platform_file_write_atomic(path, "22", 2);
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + 4 * interval), 1, __FILE__, __LINE__, "size change");
    bmf_platform_file_delete(path);
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + 5 * interval), 1, __FILE__, __LINE__, "file removed");
    bmf_check_eq_i64(t, bmf_platform_file_watch_poll(&watch, now + 6 * interval), 0, __FILE__, __LINE__, "stays removed");
}

// ---------------------------------------------------------------- threads, atomics, semaphore
typedef struct {
    i32 counter;
    i64 counter64;
    i32 increments_per_thread;
} platform_counter_test;

static void platform_counter_thread(void* user) {
    platform_counter_test* c = (platform_counter_test*)user;
    for (i32 i = 0; i < c->increments_per_thread; i++) {
        bmf_atomic_add_i32(&c->counter, 1);
        i64 seen = bmf_atomic_load_i64(&c->counter64);
        while (!bmf_atomic_cas_i64(&c->counter64, seen, seen + 2)) seen = bmf_atomic_load_i64(&c->counter64);
    }
}

static void test_platform_threads_atomic_counter(bmf_test* t) {
    platform_counter_test c = { 0, 0, 20000 };
    bmf_thread threads[8];
    for (i32 i = 0; i < 8; i++) threads[i] = bmf_platform_thread_start(platform_counter_thread, &c, 256 * 1024, "bmf test counter");
    for (i32 i = 0; i < 8; i++) bmf_platform_thread_join(&threads[i]);
    bmf_check_eq_i64(t, c.counter, 160000, __FILE__, __LINE__, "fetch_add counter");
    bmf_check_eq_i64(t, c.counter64, 320000, __FILE__, __LINE__, "cas counter");
    bmf_check(t, threads[0].handle == 0, __FILE__, __LINE__, "join clears the handle");
    bmf_check(t, bmf_platform_cpu_count() >= 1, __FILE__, __LINE__, "cpu count");

    // More threads than start slots, started and joined in waves: slots are recycled.
    for (i32 wave = 0; wave < 3; wave++) {
        bmf_thread many[BMF_THREAD_MAX_STARTING];
        platform_counter_test small = { 0, 0, 10 };
        for (i32 i = 0; i < BMF_THREAD_MAX_STARTING; i++) many[i] = bmf_platform_thread_start(platform_counter_thread, &small, 64 * 1024, 0);
        for (i32 i = 0; i < BMF_THREAD_MAX_STARTING; i++) bmf_platform_thread_join(&many[i]);
        bmf_check_eq_i64(t, small.counter, BMF_THREAD_MAX_STARTING * 10, __FILE__, __LINE__, "wave counter");
    }
}

typedef struct {
    bmf_semaphore ping, pong;
    i32 rounds;
    bmf_semaphore items;
    i32 consumed;
    i32 items_per_consumer;
} platform_semaphore_test;

static void platform_pong_thread(void* user) {
    platform_semaphore_test* s = (platform_semaphore_test*)user;
    for (i32 i = 0; i < s->rounds; i++) {
        bmf_semaphore_wait(&s->ping);
        bmf_semaphore_signal(&s->pong, 1);
    }
}

static void platform_consumer_thread(void* user) {
    platform_semaphore_test* s = (platform_semaphore_test*)user;
    for (i32 i = 0; i < s->items_per_consumer; i++) {
        bmf_semaphore_wait(&s->items);
        bmf_atomic_add_i32(&s->consumed, 1);
    }
}

static void test_platform_semaphore(bmf_test* t) {
    platform_semaphore_test s;
    bmf_memset(&s, 0, sizeof s);
    s.rounds = 20000;
    bmf_thread pong = bmf_platform_thread_start(platform_pong_thread, &s, 64 * 1024, "bmf test pong");
    for (i32 i = 0; i < s.rounds; i++) {
        bmf_semaphore_signal(&s.ping, 1);
        bmf_semaphore_wait(&s.pong);
    }
    bmf_platform_thread_join(&pong);
    bmf_check_eq_i64(t, s.ping.count + s.pong.count, 0, __FILE__, __LINE__, "ping-pong balanced");

    // 4 consumers block on an empty semaphore; batches of signals (count > 1 wakes all) feed them.
    s.items_per_consumer = 5000;
    bmf_thread consumers[4];
    for (i32 i = 0; i < 4; i++) consumers[i] = bmf_platform_thread_start(platform_consumer_thread, &s, 64 * 1024, "bmf test consumer");
    for (i32 i = 0; i < 4 * 5000 / 10; i++) {
        bmf_semaphore_signal(&s.items, (i & 1) ? 1 : 2);
        bmf_semaphore_signal(&s.items, (i & 1) ? 9 : 8);
    }
    for (i32 i = 0; i < 4; i++) bmf_platform_thread_join(&consumers[i]);
    bmf_check_eq_i64(t, s.consumed, 20000, __FILE__, __LINE__, "all items consumed");
    bmf_check_eq_i64(t, s.items.count, 0, __FILE__, __LINE__, "no units left");
    bmf_check_eq_i64(t, s.items.waiters, 0, __FILE__, __LINE__, "no waiters left");

    // futex_wait returns at once when the value already differs.
    i32 word = 5;
    bmf_platform_futex_wait(&word, 4);
    bmf_check(t, 1, __FILE__, __LINE__, "futex_wait with a stale value returns");
}

#if BMF_OS_MACOS || BMF_OS_IOS
// ---------------------------------------------------------------- Apple (task 3-42; run on a Mac)
// The stack guards apple_core.c relies on (docs/decisions.md "Apple stack frames"): the build's
// frame limit, bmf's guard below every thread stack (the limit plus a 16 KiB page), and the
// kernel's below the main stack (hard minus soft RLIMIT_STACK, 56 MiB by default; a raised soft
// limit shrinks it, which this test reports).
static void test_platform_apple_stack_guards(bmf_test* t) {
    bmf_check_eq_i64(t, (i64)bmf_apple_frame_limit(), 32 * 1024, __FILE__, __LINE__, "frame limit (-Wframe-larger-than)");
    bmf_check_eq_i64(t, (i64)bmf_apple_thread_stack_guard(), 32 * 1024 + 16 * 1024, __FILE__, __LINE__, "thread guard: the limit plus a page");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "main stack guard %li bytes (hard - soft RLIMIT_STACK)", (i64)bmf_apple_main_stack_guard());
    bmf_test_note(t, note);
    bmf_check(t, bmf_apple_main_stack_guard() >= bmf_apple_thread_stack_guard(), __FILE__, __LINE__, note);
}

// The futex's condition-variable fallback (macOS before 14.4) under the semaphore test's load,
// also where os_sync_wait_on_address exists; then the native path again.
static void test_platform_apple_futex_fallback(bmf_test* t) {
    b32 native = bmf_apple_futex_native(0);
    test_platform_semaphore(t);
    bmf_apple_futex_native(native);
    bmf_test_note(t, native ? "os_sync_wait_on_address present; the fallback was forced" : "no os_sync_wait_on_address (macOS before 14.4): the fallback is the only path");
}
#endif

// ---------------------------------------------------------------- FPU state (D-37 rule 10)
// The control word: MXCSR on x86_64, FPCR on arm64 (the Android test runner, task 3-32a), read
// and written with bmf_fpu_save and bmf_fpu_restore (platform.h, task 3-36a).
// The control bits bmf_fpu_setup sets, without status flags; and a wrong state to break it with:
// x86_64 FTZ, DAZ and round toward zero; arm64 FZ, DN and round toward zero (RMode 11).
static u64 platform_fpu_control(u64 value) { return BMF_ARCH_ARM64 ? value & (u64)BMF_FPCR_CONTROL_MASK : value & ~(u64)BMF_MXCSR_STATUS_FLAGS; }
static const u64 PLATFORM_FPU_REQUIRED = BMF_ARCH_ARM64 ? (u64)BMF_FPCR_REQUIRED : (u64)BMF_MXCSR_REQUIRED;
static const u64 PLATFORM_FPU_BROKEN = BMF_ARCH_ARM64 ? (1u << 24) | (1u << 25) | (3u << 22) : 0x1F80 | 0x8000 | 0x0040 | 0x6000;

typedef struct {
    u64 control;
    b32 check;
    f32 denormal_product;
} platform_fpu_test;

static void platform_fpu_thread(void* user) {
    platform_fpu_test* f = (platform_fpu_test*)user;
    f->control = bmf_fpu_save();
    f->check = bmf_fpu_check();
    volatile f32 small = 1e-38f;   // normal; the product is a denormal (flushed to 0 under FTZ / FZ)
    volatile f32 scale = 1e-3f;
    f->denormal_product = small * scale;
}

static void test_platform_thread_fpu_state(bmf_test* t) {
    bmf_check(t, bmf_fpu_check(), __FILE__, __LINE__, "main thread FPU state after bmf_platform_init");
    // Break the creating thread's state: a new thread must not inherit it. Windows itself starts
    // threads with MXCSR 0x1F80, so there this cannot prove that the trampoline's bmf_fpu_setup
    // ran; it proves the state user code sees in a platform thread. A Linux thread inherits its
    // creator's MXCSR (spike 3-20) and an arm64 one its FPCR, so there it proves the trampoline.
    u64 saved = bmf_fpu_save();
    bmf_fpu_restore(PLATFORM_FPU_BROKEN);
    bmf_check(t, !bmf_fpu_check(), __FILE__, __LINE__, "check detects a wrong state");
    platform_fpu_test f = { 0, 0, 0.0f };
    bmf_thread thread = bmf_platform_thread_start(platform_fpu_thread, &f, 64 * 1024, "bmf test fpu");
    bmf_platform_thread_join(&thread);
    bmf_fpu_restore(saved);
    bmf_check_eq_u64(t, platform_fpu_control(f.control), PLATFORM_FPU_REQUIRED, __FILE__, __LINE__, BMF_ARCH_ARM64 ? "spawned thread FPCR" : "spawned thread MXCSR");
    bmf_check(t, f.check, __FILE__, __LINE__, "bmf_fpu_check in spawned thread");
    bmf_check(t, f.denormal_product != 0.0f, __FILE__, __LINE__, "denormal kept in spawned thread");
    bmf_check(t, bmf_fpu_check(), __FILE__, __LINE__, "main thread restored");
}

// The save/set/restore shape of an OS callback thread (task 3-36a: PipeWire's data thread and
// AAudio's share bmf_fpu_save and bmf_fpu_restore): bmf's mode holds inside, the caller's comes
// back after, and the hardware really runs in each (a denormal product is flushed only under the
// caller's FTZ/FZ mode).
static void test_platform_fpu_save_restore(bmf_test* t) {
    u64 saved = bmf_fpu_save();
    bmf_check_eq_u64(t, platform_fpu_control(saved), PLATFORM_FPU_REQUIRED, __FILE__, __LINE__, "bmf_fpu_save reads bmf's mode after bmf_platform_init");
    bmf_fpu_restore(PLATFORM_FPU_BROKEN);   // the OS thread's own mode
    u64 foreign = bmf_fpu_save();
    volatile f32 small = 1e-38f, scale = 1e-3f;
    volatile f32 foreign_product = small * scale;   // volatile stores: each product happens in its mode
    // The callback.
    u64 callback_saved = bmf_fpu_save();
    bmf_fpu_setup();
    b32 inside_check = bmf_fpu_check();
    volatile f32 inside_product = small * scale;
    bmf_fpu_restore(callback_saved);
    u64 after = bmf_fpu_save();
    volatile f32 after_product = small * scale;
    bmf_fpu_restore(saved);
    bmf_check_eq_u64(t, platform_fpu_control(foreign), platform_fpu_control(PLATFORM_FPU_BROKEN), __FILE__, __LINE__, "bmf_fpu_restore writes the register");
    bmf_check(t, inside_check && inside_product != 0.0f, __FILE__, __LINE__, "inside the callback: bmf's mode, the denormal kept");
    bmf_check_eq_u64(t, platform_fpu_control(after), platform_fpu_control(PLATFORM_FPU_BROKEN), __FILE__, __LINE__, "after the callback: the caller's mode again");
    bmf_check(t, foreign_product == 0.0f && after_product == 0.0f, __FILE__, __LINE__, "the caller's flush-to-zero mode really runs before and after");
    bmf_check(t, bmf_fpu_check(), __FILE__, __LINE__, "the test thread restored");
}


// ---------------------------------------------------------------- control socket (task 3-45a)
// src/platform/control_socket.c, the rules `--control socket` shares on Linux, Android, macOS and
// iOS, against a fake transport: the early output that waits for the connection and goes out
// first, the overflow warning, one connection (the listening socket closed after the accept),
// stdout to the connection once connected, EOT as the end of input, the reader's and stop()'s
// hand-over of the connection, a stop before any client; and the loopback port of a game name.
enum { CONTROL_TEST_HELLO_PORT = 47827 };   // bmf_control_tcp_port("bmf.hello"), pinned below
static struct {
    char log[2048];          // every call, in order: "accept 5; send 9 6; read 9; ..."
    i32 log_length;
    char sent[80 * 1024];    // the bytes sent on the connection
    i32 sent_length;
    i64 accept_result;       // what accept returns
    const char* reads[4];    // what each read returns (0: the end of input)
    i32 read_count, read_at;
} control_fake;

static void control_fake_log(const char* text, i64 a, i64 b) {
    control_fake.log_length += bmf_fmt_buf(control_fake.log + control_fake.log_length, (i32)sizeof control_fake.log - control_fake.log_length, "%s %li %li; ", text, a, b);
}
static i64 control_fake_accept(i64 listen_fd) { control_fake_log("accept", listen_fd, control_fake.accept_result); return control_fake.accept_result; }
static i64 control_fake_read(i64 fd, void* buffer, i32 capacity) {
    const char* next = control_fake.read_at < control_fake.read_count ? control_fake.reads[control_fake.read_at++] : 0;
    i32 n = next ? bmf_cstr_len(next) : 0;
    if (n > capacity) n = capacity;
    if (n > 0) bmf_memcpy(buffer, next, n);
    control_fake_log("read", fd, n);
    return n;
}
static b32 control_fake_send(i64 fd, const char* data, i64 length) {
    control_fake_log("send", fd, length);
    i64 room = (i64)sizeof control_fake.sent - control_fake.sent_length;
    i64 take = length < room ? length : room;
    bmf_memcpy(control_fake.sent + control_fake.sent_length, data, take);
    control_fake.sent_length += (i32)take;
    return 1;
}
static void control_fake_shutdown(i64 fd) { control_fake_log("shutdown", fd, 0); }
static void control_fake_close(i64 fd) { control_fake_log("close", fd, 0); }

static void control_fake_reset(i64 accept_result) {
    bmf_memset(&control_fake, 0, sizeof control_fake);
    control_fake.accept_result = accept_result;
}

static void test_platform_control_socket_rules(bmf_test* t) {
    static bmf_control_socket s;
    static const bmf_control_socket_ops ops = { control_fake_accept, control_fake_read, control_fake_send, control_fake_shutdown, control_fake_close };
    char buffer[64], message[2400];
    // A session: the start line before the client, a request, a response, EOT, the quit line, stop.
    control_fake_reset(9);
    control_fake.reads[0] = "get tick\n";
    control_fake.reads[1] = "quit\n\x04ignored";
    control_fake.read_count = 2;
    bmf_control_socket_start(&s, &ops, 5);
    bmf_check(t, bmf_control_socket_active(&s), __FILE__, __LINE__, "active after start");
    b32 early = bmf_control_socket_stdout(&s, "{\"start\":1}\n", 12);
    i32 got1 = bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    b32 first_request = got1 == 9 && bmf_memcmp(buffer, "get tick\n", 9) == 0;
    b32 response = bmf_control_socket_stdout(&s, "{\"ok\":1,\"tick\":0}\n", 18);
    i32 got2 = bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    b32 quit_request = got2 == 5 && bmf_memcmp(buffer, "quit\n", 5) == 0;
    i32 got3 = bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    b32 quit_line = bmf_control_socket_stdout(&s, "{\"event\":\"quit\"}\n", 17);
    bmf_control_socket_stop(&s);
    b32 after_stop = bmf_control_socket_stdout(&s, "late\n", 5);
    bmf_check(t, !early && first_request && response && quit_request && got3 == 0 && quit_line && !after_stop && !bmf_control_socket_active(&s), __FILE__, __LINE__,
              "early output waits; requests in; responses out; EOT ends the input (the bytes after it dropped); nothing after stop");
    static const char expected_sent[] = "{\"start\":1}\n{\"ok\":1,\"tick\":0}\n{\"event\":\"quit\"}\n";
    bmf_check(t, control_fake.sent_length == (i32)sizeof expected_sent - 1 && bmf_memcmp(control_fake.sent, expected_sent, control_fake.sent_length) == 0, __FILE__, __LINE__,
              "the start line first, then the run's lines in order");
    static const char expected_log[] = "accept 5 9; close 5 0; send 9 12; read 9 9; send 9 18; read 9 13; send 9 17; shutdown 9 0; close 9 0; ";
    bmf_fmt_buf(message, (i32)sizeof message, "calls: %s", control_fake.log);
    bmf_check(t, bmf_cstr_eq(control_fake.log, expected_log), __FILE__, __LINE__, message);
    bmf_check(t, s.connection_fd == -2 && s.listen_fd == -1, __FILE__, __LINE__, "the listening socket closed after the accept, the connection by stop() (the reader was done)");

    // stop() while the reader still reads: shutdown only; the reader's next return closes it.
    control_fake_reset(11);
    control_fake.reads[0] = "step 1\n";
    control_fake.read_count = 1;
    bmf_control_socket_start(&s, &ops, 6);
    bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    bmf_control_socket_stop(&s);
    i32 woke = bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);   // shutdown woke it: the end of input
    static const char expected_reader[] = "accept 6 11; close 6 0; read 11 7; shutdown 11 0; read 11 0; close 11 0; ";
    bmf_fmt_buf(message, (i32)sizeof message, "calls: %s", control_fake.log);
    bmf_check(t, woke == 0 && bmf_cstr_eq(control_fake.log, expected_reader) && s.connection_fd == -2, __FILE__, __LINE__, message);

    // More early output than the buffer holds: the rest is dropped and a warning line follows it.
    control_fake_reset(12);
    control_fake.read_count = 0;
    bmf_control_socket_start(&s, &ops, 7);
    static char big[BMF_CONTROL_PENDING_MAX];
    bmf_memset(big, 'x', sizeof big);
    bmf_control_socket_stdout(&s, big, (i64)sizeof big - 10);
    bmf_control_socket_stdout(&s, "0123456789abcdef\n", 17);
    bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    b32 warned = control_fake.sent_length > BMF_CONTROL_PENDING_MAX &&
                 bmf_str_find(bmf_str_make(control_fake.sent + BMF_CONTROL_PENDING_MAX, control_fake.sent_length - BMF_CONTROL_PENDING_MAX), bmf_str_from_cstr("7 bytes of early output dropped"), 0) >= 0;
    bmf_check(t, warned && control_fake.sent[BMF_CONTROL_PENDING_MAX - 1] == '9', __FILE__, __LINE__, "64 KiB kept, then the warning naming the 7 dropped bytes");
    bmf_control_socket_stop(&s);

    // A stop before any client: the listening socket is shut down; the reader's accept then fails
    // and closes it; the run's output is never sent.
    control_fake_reset(-1);
    bmf_control_socket_start(&s, &ops, 8);
    bmf_control_socket_stdout(&s, "{\"start\":1}\n", 12);
    bmf_control_socket_stop(&s);
    i32 failed = bmf_control_socket_read(&s, buffer, (i32)sizeof buffer);
    static const char expected_early_stop[] = "shutdown 8 0; accept 8 -1; close 8 0; ";
    bmf_fmt_buf(message, (i32)sizeof message, "calls: %s", control_fake.log);
    bmf_check(t, failed == -1 && control_fake.sent_length == 0 && bmf_cstr_eq(control_fake.log, expected_early_stop), __FILE__, __LINE__, message);

    // The loopback port of macOS and iOS: in 47000..47999, the same for the same name, pinned.
    i32 port = bmf_control_tcp_port("bmf.hello");
    bmf_fmt_buf(message, (i32)sizeof message, "bmf_control_tcp_port(\"bmf.hello\") = %i", port);
    bmf_check(t, port >= 47000 && port <= 47999 && port == bmf_control_tcp_port("bmf.hello") && port != bmf_control_tcp_port("bmf.emberdeck"), __FILE__, __LINE__, message);
    bmf_check_eq_i64(t, port, CONTROL_TEST_HELLO_PORT, __FILE__, __LINE__, "bmf.hello's port, pinned (the bridge on the Mac and the run on the phone must agree)");
    // Darwin's sockaddr_in for 127.0.0.1:47827 (0xBAD3), hand-checked: sin_len, AF_INET, the port big-endian, the address, zeros.
    u8 address[16];
    static const u8 expected_address[16] = { 16, 2, 0xBA, 0xD3, 127, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
    bmf_control_loopback_address(47827, address);
    bmf_check_eq_mem(t, address, expected_address, 16, __FILE__, __LINE__, "the loopback address of macOS and iOS");
}

// ---------------------------------------------------------------- time
static void test_platform_time_and_sleep(bmf_test* t) {
    i64 previous = bmf_platform_time_ns();
    i64 loop_start = previous;
    b32 monotonic = 1;
    for (i32 i = 0; i < 100000; i++) {
        i64 now = bmf_platform_time_ns();
        if (now < previous) monotonic = 0;
        previous = now;
    }
    bmf_check(t, monotonic, __FILE__, __LINE__, "time never decreases");
    i64 ns_per_call = (previous - loop_start) / 100000;

    i64 worst_late = 0, worst_early = 0;
    for (i32 i = 0; i < 10; i++) {
        i64 request = 2000000;   // 2 ms
        i64 start = bmf_platform_time_ns();
        bmf_platform_sleep_ns(request);
        i64 elapsed = bmf_platform_time_ns() - start;
        if (elapsed - request > worst_late) worst_late = elapsed - request;
        if (request - elapsed > worst_early) worst_early = request - elapsed;
    }
    bmf_check_eq_i64(t, worst_early, 0, __FILE__, __LINE__, "sleep never returns early");
    i64 start = bmf_platform_time_ns();
    bmf_platform_sleep_ns(0);
    bmf_platform_sleep_ns(-5);
    bmf_check(t, bmf_platform_time_ns() - start < 1000000, __FILE__, __LINE__, "sleep(<=0) returns at once");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "time_ns %i ns/call; 2 ms sleep: worst late %i us", (i32)ns_per_call, (i32)(worst_late / 1000));
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- stdio buffering (white box)
#if BMF_OS_LINUX || BMF_OS_ANDROID
// Bytes waiting in a pipe (ioctl FIONREAD, 0x541B on x86_64 and arm64).
static i32 platform_pipe_available(i32 fd) {
    i32 available = 0;
    linux_syscall3(LINUX_SYS_ioctl, fd, 0x541B, (i64)&available);
    return available;
}

static void test_platform_stdio_line_buffering(bmf_test* t) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 pipe[2] = { -1, -1 };
    bmf_check_eq_i64(t, linux_syscall2(LINUX_SYS_pipe2, (i64)pipe, LINUX_O_CLOEXEC), 0, __FILE__, __LINE__, "pipe");
    // F_SETPIPE_SZ: room for the large write. Where it is refused (the Android emulator's binary
    // translation of the test runner), the 64 KiB pipe would block the write: that part is skipped.
    b32 roomy = linux_syscall3(LINUX_SYS_fcntl, pipe[1], 1031, 1 << 20) >= 1 << 17;
    i32 saved = 100;   // fd 1 moves to fd 100 for the test and back afterwards
    linux_syscall3(LINUX_SYS_dup3, 1, saved, LINUX_O_CLOEXEC);
    linux_syscall3(LINUX_SYS_dup3, pipe[1], 1, 0);

    bmf_platform_write(BMF_STREAM_STDOUT, "ab", 2);
    i32 after_partial = platform_pipe_available(pipe[0]);
    bmf_platform_write(BMF_STREAM_STDOUT, "c\nd", 3);
    i32 after_newline = platform_pipe_available(pipe[0]);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 after_flush = platform_pipe_available(pipe[0]);
    static char big[70000];
    bmf_memset(big, 'x', sizeof big);
    bmf_platform_write(BMF_STREAM_STDOUT, "e", 1);
    if (roomy) bmf_platform_write(BMF_STREAM_STDOUT, big, (i32)sizeof big);
    else bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 after_big = platform_pipe_available(pipe[0]);

    linux_syscall3(LINUX_SYS_dup3, saved, 1, 0);
    linux_close(saved);
    char got[16];
    i64 got_len = linux_syscall3(LINUX_SYS_read, pipe[0], (i64)got, 6);
    linux_close(pipe[0]);
    linux_close(pipe[1]);
    bmf_check_eq_i64(t, after_partial, 0, __FILE__, __LINE__, "partial line stays buffered");
    bmf_check_eq_i64(t, after_newline, 4, __FILE__, __LINE__, "newline writes through the last newline");
    bmf_check_eq_i64(t, after_flush, 5, __FILE__, __LINE__, "flush writes the rest");
    bmf_check_eq_i64(t, after_big, 5 + 1 + (roomy ? (i32)sizeof big : 0), __FILE__, __LINE__, "large write goes through");
    bmf_check(t, got_len == 6, __FILE__, __LINE__, "read back");
    bmf_check_eq_mem(t, got, "abc\nde", 6, __FILE__, __LINE__, "byte order");
    if (!roomy) bmf_test_note(t, "F_SETPIPE_SZ refused: the 70000-byte write is not tested here");
}
#elif BMF_OS_MACOS
// macOS (task 3-42): the Linux test through libSystem (pipe, dup, dup2, ioctl FIONREAD =
// _IOR('f', 127, int) = 0x4004667F; ioctl is variadic in the ABI). A macOS pipe holds 64 KiB
// (and grows to 16 KiB more for one large write at most), so the 70000-byte write is left out.
extern i32 pipe(i32 fds[2]);
extern i32 dup(i32 fd);
extern i32 dup2(i32 from, i32 to);
extern i32 ioctl(i32 fd, u64 request, ...);
static i32 platform_pipe_available(i32 fd) {
    i32 available = 0;
    ioctl(fd, 0x4004667Full, &available);
    return available;
}

static void test_platform_stdio_line_buffering(bmf_test* t) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 fds[2] = { -1, -1 };
    bmf_check_eq_i64(t, pipe(fds), 0, __FILE__, __LINE__, "pipe");
    i32 saved = dup(1);
    dup2(fds[1], 1);
    bmf_platform_write(BMF_STREAM_STDOUT, "ab", 2);
    i32 after_partial = platform_pipe_available(fds[0]);
    bmf_platform_write(BMF_STREAM_STDOUT, "c\nd", 3);
    i32 after_newline = platform_pipe_available(fds[0]);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 after_flush = platform_pipe_available(fds[0]);
    dup2(saved, 1);
    close(saved);
    char got[16];
    i64 got_len = read(fds[0], got, 5);
    close(fds[0]);
    close(fds[1]);
    bmf_check_eq_i64(t, after_partial, 0, __FILE__, __LINE__, "partial line stays buffered");
    bmf_check_eq_i64(t, after_newline, 4, __FILE__, __LINE__, "newline writes through the last newline");
    bmf_check_eq_i64(t, after_flush, 5, __FILE__, __LINE__, "flush writes the rest");
    bmf_check(t, got_len == 5, __FILE__, __LINE__, "read back");
    bmf_check_eq_mem(t, got, "abc\nd", 5, __FILE__, __LINE__, "byte order");
    bmf_test_note(t, "macOS: the 70000-byte write is not tested (a pipe holds 64 KiB)");
}
#else
static i32 platform_pipe_available(HANDLE pipe) {
    u32 available = 0;
    PeekNamedPipe(pipe, 0, 0, 0, &available, 0);
    return (i32)available;
}

static void test_platform_stdio_line_buffering(bmf_test* t) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    HANDLE pipe_read = 0, pipe_write = 0;
    bmf_check(t, CreatePipe(&pipe_read, &pipe_write, 0, 1 << 20) != 0, __FILE__, __LINE__, "pipe");
    HANDLE saved = win32_core.std_handles[BMF_STREAM_STDOUT];
    win32_core.std_handles[BMF_STREAM_STDOUT] = pipe_write;

    bmf_platform_write(BMF_STREAM_STDOUT, "ab", 2);
    i32 after_partial = platform_pipe_available(pipe_read);
    bmf_platform_write(BMF_STREAM_STDOUT, "c\nd", 3);
    i32 after_newline = platform_pipe_available(pipe_read);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    i32 after_flush = platform_pipe_available(pipe_read);
    // A write larger than the buffer goes straight through, after what was buffered.
    static char big[70000];
    bmf_memset(big, 'x', sizeof big);
    bmf_platform_write(BMF_STREAM_STDOUT, "e", 1);
    bmf_platform_write(BMF_STREAM_STDOUT, big, (i32)sizeof big);
    i32 after_big = platform_pipe_available(pipe_read);

    win32_core.std_handles[BMF_STREAM_STDOUT] = saved;
    char got[16];
    u32 got_len = 0;
    ReadFile(pipe_read, got, 6, &got_len, 0);
    CloseHandle(pipe_read);
    CloseHandle(pipe_write);
    bmf_check_eq_i64(t, after_partial, 0, __FILE__, __LINE__, "partial line stays buffered");
    bmf_check_eq_i64(t, after_newline, 4, __FILE__, __LINE__, "newline writes through the last newline");
    bmf_check_eq_i64(t, after_flush, 5, __FILE__, __LINE__, "flush writes the rest");
    bmf_check_eq_i64(t, after_big, 5 + 1 + (i32)sizeof big, __FILE__, __LINE__, "large write goes through");
    bmf_check_eq_mem(t, got, "abc\nde", 6, __FILE__, __LINE__, "byte order");
}
#endif

// ---------------------------------------------------------------- DLLs
#if BMF_OS_LINUX || BMF_OS_ANDROID
static void test_platform_library_load(bmf_test* t) {
    const char* libc_name = BMF_OS_ANDROID ? "libc.so" : "libc.so.6";   // bionic's soname has no version
    bmf_library libc = bmf_platform_library_load(libc_name);   // loaded already: dlopen returns it
    bmf_check(t, libc != 0, __FILE__, __LINE__, libc_name);
    typedef i32 (*get_pid_fn)(void);
    get_pid_fn get_pid = (get_pid_fn)bmf_platform_library_symbol(libc, "getpid");
    bmf_check(t, get_pid && get_pid() == (i32)linux_syscall1(LINUX_SYS_getpid, 0), __FILE__, __LINE__, "symbol works");
    bmf_check(t, bmf_platform_library_symbol(libc, "no_such_function_in_libc") == 0, __FILE__, __LINE__, "missing symbol is 0");
    bmf_platform_library_unload(libc);   // nothing happens: Linux never unloads (A-16)
    bmf_check(t, bmf_platform_library_load("no_such_library_bmf.so") == 0, __FILE__, __LINE__, "missing library is 0");
}
#elif BMF_OS_MACOS || BMF_OS_IOS
// Apple (task 3-42, docs/decisions.md): no library loading (every system library is linked; the
// game is always linked in): load returns 0, symbol 0, unload does nothing.
static void test_platform_library_load(bmf_test* t) {
    bmf_library library = bmf_platform_library_load("/usr/lib/libSystem.B.dylib");
    bmf_check(t, library == 0 && bmf_platform_library_symbol(library, "getpid") == 0, __FILE__, __LINE__, "no library loading on Apple");
    bmf_platform_library_unload(library);
}
#else
static void test_platform_library_load(bmf_test* t) {
    bmf_library kernel = bmf_platform_library_load("kernel32.dll");
    bmf_check(t, kernel != 0, __FILE__, __LINE__, "load kernel32.dll");
    typedef u32 (*get_pid_fn)(void);
    get_pid_fn get_pid = (get_pid_fn)bmf_platform_library_symbol(kernel, "GetCurrentProcessId");
    bmf_check(t, get_pid && get_pid() == GetCurrentProcessId(), __FILE__, __LINE__, "symbol works");
    bmf_check(t, bmf_platform_library_symbol(kernel, "NoSuchFunctionInKernel32") == 0, __FILE__, __LINE__, "missing symbol is 0");
    bmf_platform_library_unload(kernel);
    bmf_check(t, bmf_platform_library_load("no_such_library_bmf.dll") == 0, __FILE__, __LINE__, "missing library is 0");
}
#endif
