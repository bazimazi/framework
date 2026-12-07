// test_main.c: the bmf unit-test runner (task 1A-08). Built by `build test` as one translation
// unit: generated root -> src/bmf.c (BMF_BUILD_TESTS) -> this file -> tests/tests.c.
//
//   test.exe [filter] [--update-golden NAME]   run every test whose name contains `filter`;
//                             NAME selects engine golden images to rewrite (tools/test/golden.c)
//   test.exe --golden [filter] [--update-golden NAME]   game goldens and the lint (golden.c)
//   test.exe --perf [filter]  perf budgets of games and bench scenes, benchmark history (perf.c)
//   test --golden-linux [filter]   (the linux64 runner, in WSL) golden shots on lavapipe vs d3d11 (golden.c, 3-29)
//   test --golden-macos [filter]   (the macOS runner, on a Mac) golden shots on Metal vs d3d11 (golden.c, 3-43)
//   test.exe --run-one NAME   run exactly one test in this process (used for expected-crash tests)
//   test --control-client NAME   (Linux, Android) relay stdin and stdout through the abstract socket @NAME
//                             (`--control socket`'s client; host check linux_control_socket, task 3-35)
//   test --ios-bridge GAME [--device UDID] [--bundle-id ID] [--local]   (macOS) the iOS device control
//                             bridge: stdin and stdout to a run's `--control socket` over usbmuxd (task 3-45a; ios_bridge.c)
//   test.exe --audio-soak SECONDS   play silence on the default audio device and count underruns
//                             (task 1B-22; test_audio_soak_main in tests/test_platform_audio.c)
//   test.exe --music-track SECONDS PATH   write the codec's fixture track as a stereo 48 kHz WAV
//                             (task 2-30; test_music_track_main in tests/audio/test_adpcm.c)
//   test.exe --music-soak SECONDS   play that track (ADPCM, decoded by the mixer) once on the default
//                             audio device; count underruns (task 2-30; tests/audio/test_adpcm.c)
//   test.exe --game-child GAME FLAGS...   run a test game with bmf_core_run (protocol process tests;
//                             tests/test_protocol.c: test_game_child_main)
//
// Output: one JSON line per test, then one summary line. Exit code: 0 if all passed, else 1.
// Expected-crash tests run in a child process (the runner re-invokes itself with --run-one);
// they pass when the child dies with a Windows exception code (>= 0xC0000000), on Linux with
// exit code 128 + a signal (linux_crash.c) or killed by a signal (task 3-22b).
// On Linux (task 3-22b) the runner is an ELF started at linux_core.c's _start (bmf_linux_entry
// below); tests marked Windows-only in tests/tests.c are not in its table.
//
// Output goes through bmf_json_writer and messages through bmf_fmt (src/base/base_string.h).
//
// Test API (used by tests/test_*.c). Checks take the call site explicitly (__FILE__, __LINE__):
// SPEC §16 allows no function-like macro that could capture it.

typedef struct bmf_test {
    const char* name;
    i32 check_count;
    i32 failure_count;
    const char* first_file;    // location and message of the first failed check
    i32 first_line;
    char first_message[512];
    char note[512];            // optional measurement text, printed as "note" (bmf_test_note)
} bmf_test;

static void test_out(const char* s) {
    bmf_platform_write(BMF_STREAM_STDOUT, s, bmf_cstr_len(s));
}

// ---------------------------------------------------------------- checks
// Records one check. On failure, keeps the first failing location and message.
// Cost O(1). Never stops the test: later checks still run.
static inline void bmf_check_at(bmf_test* t, b32 cond, const char* file, i32 line, const char* message) {
    t->check_count++;
    if (cond) return;
    t->failure_count++;
    if (t->failure_count > 1) return;
    t->first_file = file;
    t->first_line = line;
    bmf_fmt_buf(t->first_message, (i32)sizeof t->first_message, "%s", message);
}

// Checks that `cond` is true.
static inline void bmf_check(bmf_test* t, b32 cond, const char* file, i32 line, const char* message) {
    bmf_check_at(t, cond, file, line, message);
}

// Checks actual == expected for signed integers; the failure message shows both values.
static inline void bmf_check_eq_i64(bmf_test* t, i64 actual, i64 expected, const char* file, i32 line, const char* message) {
    if (actual == expected) { bmf_check_at(t, 1, file, line, message); return; }
    char buf[512];
    bmf_fmt_buf(buf, (i32)sizeof buf, "%s: expected %li, got %li", message, expected, actual);
    bmf_check_at(t, 0, file, line, buf);
}

// Checks actual == expected for unsigned values (bits, hashes, handles); shown in hex.
static inline void bmf_check_eq_u64(bmf_test* t, u64 actual, u64 expected, const char* file, i32 line, const char* message) {
    if (actual == expected) { bmf_check_at(t, 1, file, line, message); return; }
    char buf[512];
    bmf_fmt_buf(buf, (i32)sizeof buf, "%s: expected 0x%016lx, got 0x%016lx", message, expected, actual);
    bmf_check_at(t, 0, file, line, buf);
}

// Checks that two byte ranges are identical; the failure message shows the first differing offset.
static inline void bmf_check_eq_mem(bmf_test* t, const void* actual, const void* expected, i64 size, const char* file, i32 line, const char* message) {
    const u8* a = (const u8*)actual;
    const u8* e = (const u8*)expected;
    for (i64 i = 0; i < size; i++) {
        if (a[i] == e[i]) continue;
        char buf[512];
        bmf_fmt_buf(buf, (i32)sizeof buf, "%s: first difference at byte %li (expected %u, got %u)", message, i, (u32)e[i], (u32)a[i]);
        bmf_check_at(t, 0, file, line, buf);
        return;
    }
    bmf_check_at(t, 1, file, line, message);
}

// Attaches a measurement (for example a max ULP error) to the test's JSON line as "note",
// whether the test passes or fails. The last call wins.
static inline void bmf_test_note(bmf_test* t, const char* text) {
    bmf_fmt_buf(t->note, (i32)sizeof t->note, "%s", text);
}

// ---------------------------------------------------------------- registry
typedef void (*bmf_test_fn)(bmf_test* t);
typedef struct {
    const char* name;      // "<module>.<what>", unique
    bmf_test_fn fn;
    b32 expect_crash;      // runs in a child process; passes if the child dies with an exception
} bmf_test_entry;

// ---------------------------------------------------------------- child processes on Linux (task 3-22b)
#if BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS   // the Linux core (processes, files) is Android's too (task 3-32); the split is macOS's too (3-42)
// Splits `text` into words at spaces and tabs; double quotes group (and are dropped), as the flags
// strings the tests pass ("--replay \"path\" --verify"). Writes the words NUL-terminated into
// bytes[0..capacity) and pointers into words[0..word_capacity). Returns the word count.
static i32 test_linux_split(const char* text, char* bytes, i32 capacity, const char** words, i32 word_capacity) {
    i32 count = 0, used = 0;
    const char* c = text;
    for (;;) {
        while (*c == ' ' || *c == '\t') c++;
        if (!*c || count >= word_capacity || used >= capacity - 1) break;
        words[count++] = bytes + used;
        b32 quoted = 0;
        while (*c && (quoted || (*c != ' ' && *c != '\t')) && used < capacity - 1) {
            if (*c == '"') { quoted = !quoted; c++; continue; }
            bytes[used++] = *c++;
        }
        bytes[used++] = 0;
    }
    return count;
}
#endif

#if BMF_OS_LINUX || BMF_OS_ANDROID
// Runs argv[0] (a path; argv ends with 0) as a child process with the runner's environment:
// stdin from stdin_text[0..stdin_length) (then closed), stdout and stderr into out[0..capacity)
// (NUL-terminated). The child is a raw fork (clone with SIGCHLD) that only calls dup3 and execve.
// Returns the exit status (0..255), 256 + the signal when a signal ended the child, 0xFFFFFFFF
// when it did not start. Like the win32 helpers, all of stdin is written before the output is
// read: scripts stay far below the 64 KiB pipe buffer.
static u32 test_linux_spawn(const char* const* argv, const char* stdin_text, i32 stdin_length, char* out, i32 capacity) {
    i32 in_pipe[2] = { -1, -1 }, out_pipe[2] = { -1, -1 };
    out[0] = 0;
    if (linux_syscall2(LINUX_SYS_pipe2, (i64)in_pipe, LINUX_O_CLOEXEC) != 0) return 0xFFFFFFFFu;
    if (linux_syscall2(LINUX_SYS_pipe2, (i64)out_pipe, LINUX_O_CLOEXEC) != 0) {
        linux_close(in_pipe[0]); linux_close(in_pipe[1]);
        return 0xFFFFFFFFu;
    }
    i64 pid = linux_syscall5(LINUX_SYS_clone, LINUX_SIGCHLD, 0, 0, 0, 0);
    if (pid == 0) {   // the child: no glibc, no locks, only system calls until execve
        linux_syscall3(LINUX_SYS_dup3, in_pipe[0], 0, 0);
        linux_syscall3(LINUX_SYS_dup3, out_pipe[1], 1, 0);
        linux_syscall3(LINUX_SYS_dup3, out_pipe[1], 2, 0);
        linux_syscall3(LINUX_SYS_execve, (i64)argv[0], (i64)argv, (i64)linux_core.environment);
        linux_syscall1(LINUX_SYS_exit_group, 127);
    }
    linux_close(in_pipe[0]);
    linux_close(out_pipe[1]);
    if (pid > 0) linux_write_all(in_pipe[1], stdin_text, stdin_length);
    linux_close(in_pipe[1]);   // end of stdin
    i32 used = 0;
    char sink[4096];   // output beyond `capacity` is read and dropped, so the child never blocks on a full pipe
    while (pid > 0) {
        b32 full = used >= capacity - 1;
        i64 got = linux_syscall3(LINUX_SYS_read, out_pipe[0], full ? (i64)sink : (i64)(out + used), full ? (i64)sizeof sink : capacity - 1 - used);
        if (got == -LINUX_EINTR) continue;
        if (got <= 0) break;
        if (!full) used += (i32)got;
    }
    out[used] = 0;
    linux_close(out_pipe[0]);
    if (pid < 0) return 0xFFFFFFFFu;
    i32 status = 0;
    while (linux_syscall4(LINUX_SYS_wait4, pid, (i64)&status, 0, 0) == -LINUX_EINTR) {}
    return (status & 0x7F) == 0 ? (u32)((status >> 8) & 0xFF) : 256u + (u32)(status & 0x7F);
}
#endif

#if BMF_OS_MACOS
// ---------------------------------------------------------------- child processes on macOS (task 3-42)
// libSystem's process calls (apple_imports.txt marks them test-runner only; apple_build refuses
// them in a runtime): fork, then in the child only dup2, execve and _exit (async-signal-safe: the
// runner may have threads), the parent writes all of stdin, reads the output and waits.
extern i32 fork(void);
extern i32 execve(const char* path, const char* const* argv, const char* const* envp);
extern i32 pipe(i32 fds[2]);
extern i32 dup2(i32 from, i32 to);
extern i32 waitpid(i32 pid, i32* status, i32 options);

// test_linux_spawn's contract: argv[0] is a path; stdin from stdin_text, stdout and stderr into
// out[0..capacity) (NUL-terminated, the rest read and dropped). Returns the exit status (0..255),
// 256 + the signal when a signal ended the child, 0xFFFFFFFF when it did not start.
static u32 test_apple_spawn(const char* const* argv, const char* stdin_text, i32 stdin_length, char* out, i32 capacity) {
    i32 in_pipe[2] = { -1, -1 }, out_pipe[2] = { -1, -1 };
    out[0] = 0;
    if (pipe(in_pipe) != 0) return 0xFFFFFFFFu;
    if (pipe(out_pipe) != 0) { close(in_pipe[0]); close(in_pipe[1]); return 0xFFFFFFFFu; }
    i32 pid = fork();
    if (pid == 0) {
        dup2(in_pipe[0], 0);
        dup2(out_pipe[1], 1);
        dup2(out_pipe[1], 2);
        close(in_pipe[0]); close(in_pipe[1]); close(out_pipe[0]); close(out_pipe[1]);
        execve(argv[0], argv, apple_core.environment);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    if (pid > 0) apple_write_all(in_pipe[1], stdin_text, stdin_length);
    close(in_pipe[1]);   // end of stdin
    i32 used = 0;
    char sink[4096];
    while (pid > 0) {
        b32 full = used >= capacity - 1;
        i64 got = read(out_pipe[0], full ? sink : out + used, full ? sizeof sink : (u64)(capacity - 1 - used));
        if (got < 0 && *__error() == APPLE_EINTR) continue;
        if (got <= 0) break;
        if (!full) used += (i32)got;
    }
    out[used] = 0;
    close(out_pipe[0]);
    if (pid < 0) return 0xFFFFFFFFu;
    i32 status = 0;
    while (waitpid(pid, &status, 0) < 0 && *__error() == APPLE_EINTR) {}
    return (status & 0x7F) == 0 ? (u32)((status >> 8) & 0xFF) : 256u + (u32)(status & 0x7F);
}
#endif
#include "tools/test/ios_bridge.c"   // the iOS device control bridge (task 3-45a): pure parts in every runner, the bridge on macOS
#include "src/base/base_inflate.c"   // tools-only decoders (task 1B-30), tested by the runner
#include "tools/bake/png.c"
#include "tools/bake/wav.c"
#include "tools/bake/ttf.c"      // the TTF reader and MSDF generator (task 2-20)
#include "tools/bake/msdf.c"
#include "tools/bake/adpcm.c"     // the music encoder (task 2-30)
#include "tools/bake/bake.c"
#include "tools/serve/serve_core.c"   // the dev server's protocol pieces (task 1B-45)
#include "tools/shader/shader_main.c"  // the shader language front end and shader.exe's command line (task 3-01)
#include "tools/apk/apk.c"        // the APK writer, signer and checker (tasks 3-30, 3-31)
#include "golden.c"        // golden images for unit tests, the game golden runner and the lint
#include "perf.c"          // perf budgets and the benchmark history (uses golden.c's helpers)
#include "tests/tests.c"   // via -I<root>; defines TESTS[] (explicit table, no auto-registration)

// ---------------------------------------------------------------- running

// Deletes the crash dump files a crash line in `text` names ("replay":"..." and "state":"..."):
// expected crashes leave nothing behind.
static void delete_crash_dump(const char* text) {
    const char* keys[2] = { "\"replay\":\"", "\"state\":\"" };
    for (i32 k = 0; k < 2; k++) {
        i32 at = bmf_str_find(bmf_str_from_cstr(text), bmf_str_from_cstr(keys[k]), 0);
        if (at < 0) continue;
        char path[1024];
        i32 n = 0;
        for (const char* c = text + at + bmf_cstr_len(keys[k]); *c && *c != '"' && n < (i32)sizeof path - 1; c++) {
            if (*c == '\\' && c[1]) c++;
            path[n++] = *c;
        }
        path[n] = 0;
        bmf_platform_file_delete(path);
    }
}

// Runs `--run-one name` as a child process with its output captured (only to delete the crash
// dump it names), and returns the child's exit code.
#if BMF_OS_LINUX || BMF_OS_ANDROID   // the Linux core (processes, files) is Android's too (task 3-32)
static u32 run_child(const char* name) {
    static char output[64 * 1024];
    const char* argv[4] = { "/proc/self/exe", "--run-one", name, 0 };
    u32 code = test_linux_spawn(argv, "", 0, output, (i32)sizeof output);
    delete_crash_dump(output);
    return code;
}

// A crash ends a Linux process with exit_group(128 + the signal) (linux_crash.c), or the kernel
// kills it (256 + the signal from test_linux_spawn).
static b32 run_child_crashed(u32 code) { return code >= 128 && code != 0xFFFFFFFFu; }
#elif BMF_OS_MACOS   // task 3-42: the runner itself, as Linux's
static u32 run_child(const char* name) {
    static char output[64 * 1024];
    const char* argv[4] = { bmf_apple_exe_path(), "--run-one", name, 0 };
    u32 code = test_apple_spawn(argv, "", 0, output, (i32)sizeof output);
    delete_crash_dump(output);
    return code;
}

// A crash ends a macOS process with _exit(128 + the signal) (apple_core.c), or the kernel kills it.
static b32 run_child_crashed(u32 code) { return code >= 128 && code != 0xFFFFFFFFu; }
#else
static b32 run_child_crashed(u32 code) { return code >= 0xC0000000u; }   // a Windows exception code

static u32 run_child(const char* name) {
    WCHAR exe[1024];
    u32 n = GetModuleFileNameW(0, exe, 1024);
    exe[n] = 0;
    WCHAR cmd[2048];
    i32 len = 0;
    cmd[len++] = '"';
    for (u32 i = 0; i < n; i++) cmd[len++] = exe[i];
    const char* rest = "\" --run-one ";
    for (const char* s = rest; *s; s++) cmd[len++] = (WCHAR)*s;
    for (const char* s = name; *s && len < 2000; s++) cmd[len++] = (WCHAR)*s;   // test names are ASCII
    cmd[len] = 0;

    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE pipe_read = 0, pipe_write = 0;
    if (!CreatePipe(&pipe_read, &pipe_write, &sa, 0)) return 0;
    SetHandleInformation(pipe_read, WIN32_HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle((u32)WIN32_STD_INPUT_HANDLE);
    si.hStdOutput = pipe_write;
    si.hStdError = pipe_write;
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(exe, cmd, 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    CloseHandle(pipe_write);
    static char output[64 * 1024];
    i32 used = 0;
    if (started) {
        char sink[4096];
        u32 got = 0;
        while (ReadFile(pipe_read, sink, sizeof sink, &got, 0) && got) {
            for (u32 i = 0; i < got && used < (i32)sizeof output - 1; i++) output[used++] = sink[i];
        }
    }
    output[used] = 0;
    delete_crash_dump(output);
    CloseHandle(pipe_read);
    if (!started) return 0;
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}
#endif

#if BMF_OS_LINUX || BMF_OS_ANDROID
// `test --control-client NAME` (task 3-35): the client side of `--control socket` (adbd's part on
// a phone), for the host check linux_control_socket. Connects to the abstract Unix socket @NAME
// (retrying for up to 10 s while the run starts), then copies stdin to the socket and the socket to
// stdout until the socket ends; the end of stdin shuts the socket's sending side, which ends the
// run as the end of its stdin would. The address is built here, not by linux_control.c, so a run
// listening at the wrong address fails the check. Exit code 0 at the socket's end, 2 when it
// never connected.
static i32 test_control_client_main(const char* name) {
    u8 address[110];   // struct sockaddr_un: u16 family, then sun_path
    bmf_memset(address, 0, sizeof address);
    address[0] = 1;    // AF_UNIX (little-endian u16)
    i32 n = bmf_cstr_len(name);
    if (n < 1 || n > 100) return 2;
    bmf_memcpy(address + 3, name, n);   // sun_path[0] stays 0: the abstract namespace
    i64 fd = -1;
    i64 deadline = bmf_platform_time_ns() + 10ll * 1000000000;
    for (;;) {
        fd = linux_syscall3(LINUX_SYS_socket, 1, 1 | LINUX_O_CLOEXEC, 0);   // AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC (= O_CLOEXEC)
        if (fd >= 0 && linux_syscall3(LINUX_SYS_connect, fd, (i64)address, 2 + 1 + n) == 0) break;
        if (fd >= 0) linux_syscall1(LINUX_SYS_close, fd);
        if (bmf_platform_time_ns() > deadline) {
            char line[256];
            i32 length = bmf_fmt_buf(line, (i32)sizeof line, "{\"control_client\":\"error\",\"detail\":\"nothing serves @%s after 10 s\"}\n", name);
            linux_write_all(2, line, length);
            return 2;
        }
        linux_sleep_any(20000000);
    }
    static char buffer[64 * 1024];
    b32 input_open = 1;
    for (;;) {
        linux_pollfd fds[2] = { { (i32)fd, LINUX_POLLIN, 0 }, { 0, LINUX_POLLIN, 0 } };
        i64 ready = linux_syscall5(LINUX_SYS_ppoll, (i64)fds, input_open ? 2 : 1, 0, 0, 8);
        if (ready == -LINUX_EINTR) continue;
        if (ready < 0) break;
        if (fds[0].revents) {
            i64 got = linux_syscall3(LINUX_SYS_read, fd, (i64)buffer, (i64)sizeof buffer);
            if (got == -LINUX_EINTR) continue;
            if (got <= 0) break;   // the run ended the connection
            linux_write_all(1, buffer, got);
        }
        if (input_open && fds[1].revents) {
            i64 got = linux_syscall3(LINUX_SYS_read, 0, (i64)buffer, (i64)sizeof buffer);
            if (got == -LINUX_EINTR) continue;
            b32 sent = got > 0;
            for (i64 at = 0; sent && at < got;) {
                i64 put = linux_syscall6(LINUX_SYS_sendto, fd, (i64)(buffer + at), got - at, 0x4000, 0, 0);   // MSG_NOSIGNAL
                if (put == -LINUX_EINTR) continue;
                if (put <= 0) sent = 0;
                else at += put;
            }
            if (!sent) {   // the end of stdin (or the run is gone): the run sees the end of its input
                linux_syscall2(LINUX_SYS_shutdown, fd, 1);   // SHUT_WR
                input_open = 0;
            }
        }
    }
    linux_syscall1(LINUX_SYS_close, fd);
    return 0;
}
#endif

#if BMF_OS_LINUX || BMF_OS_ANDROID   // the Linux core (processes, files) is Android's too (task 3-32)
void bmf_linux_entry(void) {   // called by _start (linux_core.c)
#elif BMF_OS_MACOS
void bmf_apple_entry(void) {   // called by bmf_apple_main, LC_MAIN's entry (apple_core.c; task 3-42)
#else
void bmf_win32_entry(void);
void bmf_win32_entry(void) {
#endif
    bmf_platform_init();
    bmf_cpu_init(0);   // dispatched kernels (task 2-50) on their AVX2 path where the CPU has it; tests also call both paths directly
    i64 start = bmf_platform_time_ns();

    // Arguments: [filter] or [--run-one name].
    bmf_platform_args args = bmf_platform_get_args();
    const char* first = args.count > 1 ? args.values[1] : "";
    const char* second = args.count > 2 ? args.values[2] : "";
    i32 test_count = (i32)(sizeof TESTS / sizeof TESTS[0]);

    if (bmf_cstr_eq(first, "--game-child")) bmf_platform_exit(test_game_child_main(args.count, args.values));
#if BMF_OS_LINUX || BMF_OS_ANDROID
    if (bmf_cstr_eq(first, "--control-client")) bmf_platform_exit(args.count == 3 ? test_control_client_main(second) : 2);
#endif
#if BMF_OS_MACOS
    if (bmf_cstr_eq(first, "--ios-bridge")) bmf_platform_exit(test_ios_bridge_main(args.count, args.values));   // task 3-45a
#endif
    if (bmf_cstr_eq(first, "--music-track")) {
        i32 seconds = 0;
        if (args.count != 4 || bmf_parse_i32(bmf_str_from_cstr(args.values[2]), &seconds) != BMF_OK || seconds < 1 || seconds > 600) {
            bmf_platform_write(BMF_STREAM_STDOUT, "usage: test.exe --music-track SECONDS PATH\n", 43);
            bmf_platform_exit(2);
        }
        bmf_platform_exit(test_music_track_main(seconds, args.values[3]));
    }
    if (bmf_cstr_eq(first, "--music-soak")) {
        i32 seconds = 0;
        if (bmf_parse_i32(bmf_str_from_cstr(second), &seconds) != BMF_OK || seconds < 1 || seconds > 600) {
            bmf_platform_write(BMF_STREAM_STDOUT, "usage: test.exe --music-soak SECONDS\n", 37);
            bmf_platform_exit(2);
        }
        bmf_platform_exit(test_music_soak_main(seconds));
    }
    if (bmf_cstr_eq(first, "--audio-soak")) {
        i32 seconds = 0;
        if (bmf_parse_i32(bmf_str_from_cstr(second), &seconds) != BMF_OK || seconds < 1) {
            bmf_platform_write(BMF_STREAM_STDOUT, "usage: test.exe --audio-soak SECONDS\n", 37);
            bmf_platform_exit(2);
        }
        bmf_platform_exit(test_audio_soak_main(seconds));
    }
    // --update-golden NAME (anywhere after the mode) selects goldens to rewrite.
    const char* positional[2] = { "", "" };
    i32 positional_count = 0;
    b32 golden_mode = 0, perf_mode = 0, golden_linux_mode = 0, no_host_checks = 0;
    for (i32 i = 1; i < args.count; i++) {
        if (bmf_cstr_eq(args.values[i], "--update-golden") && i + 1 < args.count) { golden_update_name = args.values[++i]; continue; }
        if (bmf_cstr_eq(args.values[i], "--no-host-checks")) { no_host_checks = 1; continue; }
        if (bmf_cstr_eq(args.values[i], "--golden")) { golden_mode = 1; continue; }
        if (bmf_cstr_eq(args.values[i], "--perf")) { perf_mode = 1; continue; }
        if (bmf_cstr_eq(args.values[i], "--golden-linux")) { golden_linux_mode = 1; continue; }
        if (bmf_cstr_eq(args.values[i], "--golden-macos")) { golden_linux_mode = 1; continue; }   // task 3-43: the same check with the macOS bundles on Metal (.macos)
        if (bmf_cstr_eq(args.values[i], "--reencode-goldens")) bmf_platform_exit(golden_reencode_main());   // 2-12: lossless, see golden.c
        if (positional_count < 2) positional[positional_count++] = args.values[i];
    }
    if (golden_mode) bmf_platform_exit(golden_main(positional[0]));
    if (perf_mode) bmf_platform_exit(perf_main(positional[0]));
    if (golden_linux_mode) bmf_platform_exit(golden_linux_main(positional[0]));   // the linux64 runner in WSL (task 3-29)
    if (bmf_cstr_eq(first, "--run-one")) {
#if BMF_OS_WINDOWS
        // No Windows Error Reporting for expected crashes: it adds ~0.5 s per crash.
        SetErrorMode(WIN32_SEM_FAILCRITICALERRORS | WIN32_SEM_NOGPFAULTERRORBOX | WIN32_SEM_NOOPENFILEERRORBOX);
#endif
        for (i32 i = 0; i < test_count; i++) {
            if (!bmf_cstr_eq(TESTS[i].name, second)) continue;
            bmf_test t;
            bmf_memset(&t, 0, sizeof t);
            t.name = TESTS[i].name;
            TESTS[i].fn(&t);
            bmf_platform_exit(t.failure_count ? 1 : 0);
        }
        bmf_platform_exit(2);
    }

    // --no-host-checks (`build test unit`, task 2-06): tests that check what a host check of
    // build.c produced are not run (they would read an earlier run's files); each is listed as
    // skipped and not counted.
    static const char* const tests_needing_host_checks[] = { "webgpu.goldens", "vulkan.goldens" };
    const char* filter = positional[0];
    i32 run = 0, passed = 0, skipped = 0;
    for (i32 i = 0; i < test_count; i++) {
        const bmf_test_entry* e = &TESTS[i];
        if (bmf_str_find(bmf_str_from_cstr(e->name), bmf_str_from_cstr(filter), 0) < 0) continue;
        b32 needs_host = 0;
        for (i32 k = 0; k < (i32)(sizeof tests_needing_host_checks / sizeof tests_needing_host_checks[0]); k++)
            needs_host |= bmf_cstr_eq(e->name, tests_needing_host_checks[k]);
        if (no_host_checks && needs_host) {
            char skip_line[256];
            bmf_fmt_buf(skip_line, (i32)sizeof skip_line, "{\"test\":\"%s\",\"skipped\":\"it checks a host check's output; build test unit runs no host checks\"}\n", e->name);
            test_out(skip_line);
            skipped++;
            continue;
        }
        run++;
        bmf_test t;
        bmf_memset(&t, 0, sizeof t);
        t.name = e->name;
        i64 t0 = bmf_platform_time_ns();
        u32 child_code = 0;
        if (e->expect_crash) {
            child_code = run_child(e->name);
            bmf_check(&t, run_child_crashed(child_code), __FILE__, __LINE__, "expected the test process to crash");
        } else {
            e->fn(&t);
        }
        i64 ms = (bmf_platform_time_ns() - t0) / 1000000;
        b32 ok = t.failure_count == 0;
        passed += ok;

        char line[2048];
        bmf_json_writer w;
        bmf_json_init(&w, line, (i32)sizeof line - 1);
        bmf_json_object_begin(&w);
        bmf_json_key(&w, "test"); bmf_json_string(&w, e->name);
        bmf_json_key(&w, "ok"); bmf_json_i64(&w, ok ? 1 : 0);
        bmf_json_key(&w, "ms"); bmf_json_i64(&w, ms);
        bmf_json_key(&w, "checks"); bmf_json_i64(&w, t.check_count);
        if (e->expect_crash) {
            char code[24];
            bmf_fmt_buf(code, (i32)sizeof code, "0x%08x", child_code);
            bmf_json_key(&w, "exit_code"); bmf_json_string(&w, code);
        }
        if (t.note[0]) { bmf_json_key(&w, "note"); bmf_json_string(&w, t.note); }
        if (!ok) {
            bmf_json_key(&w, "failures"); bmf_json_i64(&w, t.failure_count);
            bmf_json_key(&w, "file"); bmf_json_string(&w, t.first_file);
            bmf_json_key(&w, "line"); bmf_json_i64(&w, t.first_line);
            bmf_json_key(&w, "msg"); bmf_json_string(&w, t.first_message);
        }
        bmf_json_object_end(&w);
        line[w.len] = '\n';
        line[w.len + 1] = 0;
        test_out(line);
    }
    char summary[512];
    if (run == 0 && skipped == 0 && filter[0])   // say so: a filter that matches no unit test is easy to mistake for a pass
        bmf_fmt_buf(summary, (i32)sizeof summary, "{\"tests\":0,\"passed\":0,\"failed\":0,\"ms\":%li,\"warning\":\"no unit test name contains '%s'\"}\n",
                    (bmf_platform_time_ns() - start) / 1000000, filter);
    else if (skipped)
        bmf_fmt_buf(summary, (i32)sizeof summary, "{\"tests\":%i,\"passed\":%i,\"failed\":%i,\"skipped\":%i,\"ms\":%li}\n",
                    run, passed, run - passed, skipped, (bmf_platform_time_ns() - start) / 1000000);
    else
        bmf_fmt_buf(summary, (i32)sizeof summary, "{\"tests\":%i,\"passed\":%i,\"failed\":%i,\"ms\":%li}\n",
                    run, passed, run - passed, (bmf_platform_time_ns() - start) / 1000000);
    test_out(summary);
    bmf_platform_exit(run == passed ? 0 : 1);
}
